// Replays: recording and playing back the tape (port/replay.h).  Most
// calls come from the game's thread: their allocations go to the host heap.
//
// The tape is a stream of records after an 8-byte magic: a header (tag, id,
// size, ret) and `size` bytes.  A frame record starts each game frame; the
// values the game read in it, its sync points, Mario's position, the pose
// and any settings changed or marks follow it.  Records before the first
// frame record belong to frame 0 (boot).
#include "port/replay.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "port/heap_routing.h"
#include "port/port.h"
#include "port/test_director.h"

namespace {

const char kMagic[8] = {'G', 'Q', 'T', 'A', 'P', 'E', '0', '1'};

enum : uint8_t {
    kFrame = 'F',
    kValue = 'V',
    kRepeat = 'R',  // a value the same as the last of its id (no bytes)
    kSync = 'S',
    kPlayer = 'P',
    kMark = 'M',
    kPose = 'O',
    kSetting = 'E',
};

struct RecHeader {
    uint8_t tag;
    uint8_t id;
    uint16_t size;
    int32_t ret;
};
static_assert(sizeof(RecHeader) == 8, "tape record header");

enum Mode { kOff, kRecording, kPlaying };
Mode sMode = kOff;
std::mutex sLock;
std::thread::id sGameThread;
bool sGameThreadKnown = false;

bool onGameThread() { return sGameThreadKnown && std::this_thread::get_id() == sGameThread; }

// ---------------------------------------------------------------------------
// Recording
// ---------------------------------------------------------------------------
FILE* sOut = nullptr;
std::vector<uint8_t> sBuffer;
uint32_t sFrames = 0;
PortReplayPose sPose;
bool sPoseFresh = false;
int sMarks = 0;

void writeLocked(uint8_t tag, int id, const void* data, size_t size, int ret = 0) {
    if (!sOut) return;
    RecHeader h{tag, (uint8_t)id, (uint16_t)size, ret};
    const uint8_t* p = (const uint8_t*)&h;
    sBuffer.insert(sBuffer.end(), p, p + sizeof(h));
    if (size) sBuffer.insert(sBuffer.end(), (const uint8_t*)data, (const uint8_t*)data + size);
}

// The last value of each id written: a value read again unchanged (the
// culling view, asked for many times a frame) is written as a repeat.
std::vector<uint8_t> sLastValue[256];
int32_t sLastRet[256];
bool sLastKnown[256];

void writeValueLocked(int id, const void* data, size_t size, int ret) {
    uint8_t i = (uint8_t)id;
    if (sLastKnown[i] && sLastRet[i] == ret && sLastValue[i].size() == size && memcmp(sLastValue[i].data(), data, size) == 0) {
        writeLocked(kRepeat, id, nullptr, 0, ret);
        return;
    }
    sLastValue[i].assign((const uint8_t*)data, (const uint8_t*)data + size);
    sLastRet[i] = ret;
    sLastKnown[i] = true;
    writeLocked(kValue, id, data, size, ret);
}

void flushLocked() {
    if (!sOut || sBuffer.empty()) return;
    fwrite(sBuffer.data(), 1, sBuffer.size(), sOut);
    fflush(sOut);
    sBuffer.clear();
}

// ---------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------
struct Value {
    int id;
    int ret;
    std::vector<uint8_t> data;
};
struct TapeFrame {
    std::vector<Value> values;
    std::vector<std::pair<std::string, size_t>> syncs;  // name, values before it in the frame
    bool hasPlayer = false;
    float player[3];
    bool hasPose = false;
    PortReplayPose pose;
    int marks = 0;
    std::vector<std::pair<std::string, float>> settings;
};
std::vector<TapeFrame> sTape;
struct SyncAt {
    std::string name;
    size_t frame, pos;
};
std::vector<SyncAt> sTapeSyncs;
size_t sCur = 0;     // tape frame being played
size_t sCursor = 0;  // next value in it
size_t sEntered = 0;  // frames up to here had their settings and marks applied
// The marks' tape frames, and the milestones lead1, lead2... reached
// PETARI_REPLAY_LEAD seconds (5) before each, to capture the run-up.
std::vector<size_t> sMarkFrames;
size_t sLeadsDone = 0;
size_t sLeadFrames = 300;
bool sTailDone = false;  // the milestone tail: 10 s before the tape's end
size_t sLiveSyncs = 0;
uint64_t sLiveFrames = 0;
bool sEnded = false;
uint64_t sMissed = 0, sSkipped = 0, sHeld = 0, sPins = 0;
int sMissLogs = 0;
bool sDrifted = false;
uint64_t sDriftFrames = 0;
float sDriftMax = 0.0f;
int sPlayedMarks = 0;
PortReplayPose sLastPose;
bool sHasLastPose = false;
void (*sApplySetting)(const char*, float) = nullptr;

const char* idName(int id) {
    static const char* names[] = {"?", "pad0", "pad1", "pad2", "pad3", "?", "?", "?", "skip_a", "diorama", "screen_effects", "cull_view",
                                  "move_axes", "pointer_in_world", "pointer_ray", "target_ray", "dome_grab", "cursor_hidden", "skip_take",
                                  "skip_fast_forward", "skip_interrupt", "pause_request", "camera_inverted", "real_a"};
    return id >= 0 && id < (int)(sizeof(names) / sizeof(names[0])) ? names[id] : "?";
}

// Applies a tape frame's settings and marks, once.
void enterLocked(size_t frame) {
    while (sEntered <= frame && sEntered < sTape.size()) {
        while (sLeadsDone < sMarkFrames.size() && sEntered + sLeadFrames >= sMarkFrames[sLeadsDone]) {
            char name[16];
            snprintf(name, sizeof(name), "lead%zu", ++sLeadsDone);
            port_log("replay: %s at tape frame %zu (mark %zu at %zu)", name, sEntered, sLeadsDone, sMarkFrames[sLeadsDone - 1]);
            port_test_mark(name, "");
        }
        if (!sTailDone && sEntered + 600 >= sTape.size() - 1) {
            sTailDone = true;
            port_test_mark("tail", "");
        }
        TapeFrame& f = sTape[sEntered];
        for (auto& s : f.settings) {
            port_log("replay: setting %s = %g (tape frame %zu)", s.first.c_str(), s.second, sEntered);
            if (sApplySetting) sApplySetting(s.first.c_str(), s.second);
        }
        for (int i = 0; i < f.marks; i++) {
            char name[16];
            snprintf(name, sizeof(name), "mark%d", ++sPlayedMarks);
            port_log("replay: %s at tape frame %zu", name, sEntered);
            port_test_mark(name, "");
        }
        if (f.hasPose) {
            sLastPose = f.pose;
            sHasLastPose = true;
        }
        sEntered++;
    }
}

bool loadTape(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        port_log("replay: no tape at %s", path.c_str());
        return false;
    }
    std::vector<uint8_t> bytes;
    uint8_t chunk[65536];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0) bytes.insert(bytes.end(), chunk, chunk + n);
    fclose(f);
    if (bytes.size() < sizeof(kMagic) || memcmp(bytes.data(), kMagic, sizeof(kMagic)) != 0) {
        port_log("replay: %s is not a tape", path.c_str());
        return false;
    }
    sTape.assign(1, TapeFrame());
    std::vector<uint8_t> last[256];
    size_t p = sizeof(kMagic);
    while (p + sizeof(RecHeader) <= bytes.size()) {
        RecHeader h;
        memcpy(&h, &bytes[p], sizeof(h));
        p += sizeof(h);
        if (p + h.size > bytes.size()) break;  // cut short (the app was closed)
        const uint8_t* d = &bytes[p];
        p += h.size;
        TapeFrame& fr = sTape.back();
        switch (h.tag) {
        case kFrame:
            sTape.emplace_back();
            break;
        case kValue:
            fr.values.push_back(Value{h.id, h.ret, std::vector<uint8_t>(d, d + h.size)});
            last[h.id] = fr.values.back().data;
            break;
        case kRepeat:
            fr.values.push_back(Value{h.id, h.ret, last[h.id]});
            break;
        case kSync:
            fr.syncs.emplace_back(std::string((const char*)d, h.size), fr.values.size());
            sTapeSyncs.push_back(SyncAt{std::string((const char*)d, h.size), sTape.size() - 1, fr.values.size()});
            break;
        case kPlayer:
            if (h.size == sizeof(fr.player)) {
                memcpy(fr.player, d, h.size);
                fr.hasPlayer = true;
            }
            break;
        case kMark:
            fr.marks++;
            break;
        case kPose:
            if (h.size == sizeof(PortReplayPose)) {
                memcpy(&fr.pose, d, h.size);
                fr.hasPose = true;
            }
            break;
        case kSetting:
            if (h.size > sizeof(float)) {
                float v;
                memcpy(&v, d, sizeof(v));
                fr.settings.emplace_back(std::string((const char*)d + sizeof(v), h.size - sizeof(v)), v);
            }
            break;
        default:
            break;
        }
    }
    int marks = 0;
    for (size_t i = 0; i < sTape.size(); i++) {
        marks += sTape[i].marks;
        for (int k = 0; k < sTape[i].marks; k++) sMarkFrames.push_back(i);
    }
    if (const char* lead = getenv("PETARI_REPLAY_LEAD")) sLeadFrames = (size_t)(atof(lead) * 60.0);
    port_log("replay: tape %s: %zu frames (%.1f min at 60 Hz), %zu sync points, %d marks", path.c_str(), sTape.size() - 1,
             (sTape.size() - 1) / 3600.0, sTapeSyncs.size(), marks);
    return true;
}

void summaryLocked() {
    port_log("replay: played %llu live frames to tape frame %zu of %zu%s; %llu values missed, %llu skipped, %llu frames held for loading; %s",
             (unsigned long long)sLiveFrames, sCur, sTape.size() - 1, sEnded ? " (the end)" : "", (unsigned long long)sMissed,
             (unsigned long long)sSkipped, (unsigned long long)sHeld,
             sDrifted ? "Mario drifted off the tape" : "Mario stayed on the tape");
    if (sDrifted) port_log("replay: drift on %llu frames, at most %.1f units; %llu put back on the tape (PETARI_REPLAY_PIN)", (unsigned long long)sDriftFrames, sDriftMax,
                           (unsigned long long)sPins);
}

}  // namespace

extern "C" {

int port_replay_record(const char* folder, const char* nandRoot, const char* ini) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    namespace fs = std::filesystem;
    std::lock_guard<std::mutex> lock(sLock);
    if (sMode != kOff) return 0;
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (nandRoot && *nandRoot && fs::is_directory(nandRoot, ec)) {
        fs::copy(nandRoot, fs::path(folder) / "nand", fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec) port_log("replay: saves not copied (%s)", ec.message().c_str());
    }
    if (ini && *ini && fs::exists(ini, ec)) {
        fs::copy_file(ini, fs::path(folder) / "petari_vr.ini", fs::copy_options::overwrite_existing, ec);
    }
    std::string tape = (fs::path(folder) / "tape.bin").string();
    sOut = fopen(tape.c_str(), "wb");
    if (!sOut) {
        port_log("replay: cannot write %s", tape.c_str());
        return 0;
    }
    fwrite(kMagic, 1, sizeof(kMagic), sOut);
    sMode = kRecording;
    port_log("replay: recording to %s", folder);
    return 1;
}

int port_replay_play(const char* folder) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    std::lock_guard<std::mutex> lock(sLock);
    if (sMode != kOff) return 0;
    std::string path = folder;
    if (!std::filesystem::is_regular_file(path)) path += "/tape.bin";
    if (!loadTape(path)) return 0;
    sMode = kPlaying;
    atexit(port_replay_stop);
    return 1;
}

int port_replay_recording(void) { return sMode == kRecording; }
int port_replay_playing(void) { return sMode == kPlaying && !sEnded; }

void port_replay_stop(void) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    std::lock_guard<std::mutex> lock(sLock);
    if (sMode == kRecording && sOut) {
        flushLocked();
        fclose(sOut);
        sOut = nullptr;
        port_log("replay: recorded %u frames, %d marks", sFrames, sMarks);
    } else if (sMode == kPlaying) {
        summaryLocked();
    }
    sMode = kOff;
}

void port_replay_frame(void) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    if (sMode == kOff) return;
    std::lock_guard<std::mutex> lock(sLock);
    if (!sGameThreadKnown) {
        sGameThread = std::this_thread::get_id();
        sGameThreadKnown = true;
    }
    if (sMode == kRecording) {
        sFrames++;
        writeLocked(kFrame, 0, &sFrames, sizeof(sFrames));
        if (sPoseFresh) {
            writeLocked(kPose, 0, &sPose, sizeof(sPose));
            sPoseFresh = false;
        }
        if (sFrames % 60 == 0) flushLocked();
        // Tests: PETARI_REPLAY_MARK_AT=<time spec> marks the recording then
        // (the headset's mark is both thumbsticks pressed in).
        static const char* sMarkAt = getenv("PETARI_REPLAY_MARK_AT");
        static bool sMarkDone = false;
        if (sMarkAt && !sMarkDone && port_test_reached(sMarkAt, nullptr)) {
            sMarkDone = true;
            sMarks++;
            writeLocked(kMark, 0, nullptr, 0);
            port_log("replay: mark %d at frame %u (PETARI_REPLAY_MARK_AT)", sMarks, sFrames);
        }
        return;
    }
    if (sEnded) return;
    sLiveFrames++;
    // A frame holding a sync point the game has not reached yet is played
    // again (the game is still loading); otherwise on to the next.
    bool waiting = sLiveSyncs < sTapeSyncs.size() && sTapeSyncs[sLiveSyncs].frame <= sCur;
    if (waiting) {
        sHeld++;
    } else if (sCur + 1 < sTape.size()) {
        sCur++;
        enterLocked(sCur);
    } else {
        sEnded = true;
        port_log("replay: the tape ends (tape frame %zu, live frame %llu); the game goes on live", sCur, (unsigned long long)sLiveFrames);
        port_test_mark("end", "");
        summaryLocked();
        return;
    }
    sCursor = 0;
}

int port_replay_get(int id, void* out, int size, int* ret) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    if (sMode != kPlaying || sEnded || !onGameThread() || port_vr_editor_frozen()) return 0;
    std::lock_guard<std::mutex> lock(sLock);
    TapeFrame& f = sTape[sCur];
    for (size_t i = sCursor; i < f.values.size(); i++) {
        const Value& v = f.values[i];
        if (v.id != id) continue;
        if ((int)v.data.size() != size) break;
        sSkipped += i - sCursor;
        memcpy(out, v.data.data(), size);
        if (ret) *ret = v.ret;
        sCursor = i + 1;
        return 1;
    }
    sMissed++;
    // The first 20, and the first of each kind after them (so one kind
    // missed at loading does not hide another later).
    static uint64_t sMissKinds = 0;
    bool newKind = id >= 0 && id < 64 && !(sMissKinds & (1ull << id));
    if (id >= 0 && id < 64) sMissKinds |= 1ull << id;
    if (sMissLogs < 20 || newKind) {
        sMissLogs++;
        port_log("replay: tape frame %zu has no %s here (live frame %llu); live value used", sCur, idName(id), (unsigned long long)sLiveFrames);
    }
    return 0;
}

void port_replay_put(int id, const void* data, int size, int ret) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    // (Not the camera editor's frozen frames: drawn only, the game not
    // running, they read no controller and start no tape frame.)
    if (sMode != kRecording || !onGameThread() || port_vr_editor_frozen()) return;
    std::lock_guard<std::mutex> lock(sLock);
    writeValueLocked(id, data, size, ret);
}

void port_replay_sync(const char* what) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    if (sMode == kOff || !onGameThread()) return;
    std::lock_guard<std::mutex> lock(sLock);
    if (sMode == kRecording) {
        writeLocked(kSync, 0, what, strlen(what));
        return;
    }
    if (sEnded) return;
    size_t k = sLiveSyncs++;
    if (k >= sTapeSyncs.size()) {
        port_log("replay: sync %zu (%s) is past the tape's last", k, what);
        return;
    }
    const SyncAt& s = sTapeSyncs[k];
    if (s.name != what) port_log("replay: sync %zu is %s here but %s on the tape", k, what, s.name.c_str());
    if (s.frame != sCur) {
        port_log("replay: sync %zu (%s): tape frame %zu -> %zu", k, what, sCur, s.frame);
        if (s.frame > sCur) sSkipped += s.frame - sCur;
        sCur = s.frame;
        enterLocked(sCur);
    }
    sCursor = s.pos;
}

int port_replay_player(float x, float y, float z, float* pin) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    if (sMode == kOff || !onGameThread()) return 0;
    std::lock_guard<std::mutex> lock(sLock);
    float p[3] = {x, y, z};
    if (sMode == kRecording) {
        writeLocked(kPlayer, 0, p, sizeof(p));
        return 0;
    }
    if (sEnded) return 0;
    const TapeFrame& f = sTape[sCur];
    if (!f.hasPlayer) return 0;
    float d = sqrtf((x - f.player[0]) * (x - f.player[0]) + (y - f.player[1]) * (y - f.player[1]) + (z - f.player[2]) * (z - f.player[2]));
    if (d > 1.0f) {
        sDriftFrames++;
        if (d > sDriftMax) sDriftMax = d;
        if (!sDrifted) {
            sDrifted = true;
            port_log("replay: Mario drifts off the tape at tape frame %zu (live frame %llu): %.1f %.1f %.1f, tape %.1f %.1f %.1f (%.1f units)", sCur,
                     (unsigned long long)sLiveFrames, x, y, z, f.player[0], f.player[1], f.player[2], d);
            port_test_mark("drift", "");
        }
        // Pinned: back onto the tape (the headset's arithmetic differs from
        // the desktop's in the last bits, and a gravity edge makes that
        // units within seconds), so a replay reaches its later marks.
        static const bool sPin = getenv("PETARI_REPLAY_PIN") != nullptr && atoi(getenv("PETARI_REPLAY_PIN")) != 0;
        if (sPin && pin != nullptr) {
            sPins++;
            memcpy(pin, f.player, sizeof(f.player));
            return 1;
        }
    }
    return 0;
}

void port_replay_mark(void) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    std::lock_guard<std::mutex> lock(sLock);
    if (sMode != kRecording) return;
    sMarks++;
    writeLocked(kMark, 0, nullptr, 0);
    flushLocked();
    port_log("replay: mark %d at frame %u", sMarks, sFrames);
}

void port_replay_note_pose(const PortReplayPose* pose) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    if (sMode != kRecording) return;
    std::lock_guard<std::mutex> lock(sLock);
    sPose = *pose;
    sPoseFresh = true;
}

int port_replay_pose(PortReplayPose* pose) {
    if (sMode != kPlaying) return 0;
    std::lock_guard<std::mutex> lock(sLock);
    if (!sHasLastPose) return 0;
    *pose = sLastPose;
    return 1;
}

void port_replay_note_setting(const char* key, float value) {
    PortHostAllocScope hostHeap;  // the tape is no game memory (heap_routing.h)
    if (sMode != kRecording) return;
    std::lock_guard<std::mutex> lock(sLock);
    std::vector<uint8_t> d(sizeof(value) + strlen(key));
    memcpy(d.data(), &value, sizeof(value));
    memcpy(d.data() + sizeof(value), key, strlen(key));
    writeLocked(kSetting, 0, d.data(), d.size());
}

void port_replay_on_setting(void (*apply)(const char* key, float value)) { sApplySetting = apply; }

}  // extern "C"
