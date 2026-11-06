// Bring-up tool: boots libgame.so from an adb shell, without VR or a window.
//
//   adb push build-android/petari_headless build-android/libgame.so /data/local/tmp/petari/
//   adb shell /data/local/tmp/petari/petari_headless <data root> <save root> [seconds]
//
// Reserves the game's low address window exactly like the NativeActivity
// launcher, loads libgame.so at 0x98000000, calls port_boot() and keeps the
// process alive while the emulated game threads run.  Logs are mirrored to
// stderr.
//
// Controller 0 is a connected Wii remote + Nunchuk at rest.  PETARI_INPUT
// scripts it (see port/input_script.h).
#ifdef __ANDROID__
#include <android/dlext.h>
#else
#include "../desktop/load_game.h"
#endif
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/statvfs.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "port/input.h"
#include "port/input_script.h"

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

// Value of an environment variable, or NULL when unset or empty.
static const char* envSet(const char* name) {
    const char* v = getenv(name);
    return v && *v ? v : NULL;
}

// PETARI_WANDER: deterministic pseudo-random play for soak tests.  The stick
// picks a new direction every 1.5 s; some of those segments also jump, spin
// or crouch; now and then B, which shoots star bits or backs out of dialogs.
static void wander(PortPadState* pad, int ms) {
    unsigned seg = (unsigned)ms / 1500u, t = (unsigned)ms % 1500u;
    unsigned h = (seg + 1u) * 2654435761u;
    float ang = (float)(h % 360u) * 3.14159265f / 180.0f;
    pad->stickX = cosf(ang);
    pad->stickY = sinf(ang);
    if ((h >> 8) % 3u == 0 && t >= 300 && t < 450) pad->buttons |= 0x0800;  // A
    if ((h >> 12) % 4u == 0 && t >= 800 && t < 1000) {                       // spin
        float s = (t / 16u) & 1u ? 2.5f : -2.5f;
        pad->accX = s;
        pad->accY = s;
    }
    if ((h >> 16) % 9u == 0 && t >= 1100 && t < 1400) pad->buttons |= 0x2000;  // Z
    if ((h >> 20) % 7u == 0 && t >= 600 && t < 750) pad->buttons |= 0x0400;     // B: shoots, or backs out of dialogs
}

// Resident and peak memory of this process, from /proc.
static void logMemory(double seconds) {
    FILE* f = fopen("/proc/self/status", "r");
    if (!f) return;
    char line[256];
    long rss = 0, hwm = 0;
    while (fgets(line, sizeof(line), f)) {
        if (!strncmp(line, "VmRSS:", 6)) rss = atol(line + 6);
        if (!strncmp(line, "VmHWM:", 6)) hwm = atol(line + 6);
    }
    fclose(f);
    fprintf(stderr, "headless: %.0f s memory rss %ld MB peak %ld MB\n", seconds, rss / 1024, hwm / 1024);
}

// The test director in libgame (port/test_director.h), through dlsym.
static double (*gAnchorMs)(const char*);
static double (*gSpecMs)(const char*, const char**);
static void (*gSetClock)(double);

// Controller state at `ms` since boot.
static void padAt(const PortInputEvent* ev, int count, int ms, PortPadState* pad) {
    memset(pad, 0, sizeof(*pad));
    pad->connected = 1;
    pad->pointerDist = 2.0f;
    portApplyInputScript(ev, count, ms, pad, gAnchorMs);
}

// Whether a time spec ("12", "play+3") is reached at `ms`; 0 while its
// anchor isn't.
static int specReached(const char* spec, double ms) {
    if (!spec || !gSpecMs) return 0;
    double t = gSpecMs(spec, NULL);
    return t >= 0.0 && ms >= t;
}

static long long nowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// The input thread: feeds controller 0 every 4 ms, so presses land on time
// however long a snapshot keeps the main thread (a simulated headset
// snapshot of the diorama takes seconds).  In lockstep the main thread
// feeds it per game frame instead.
static PortInputEvent gEvents[1024];
static int gEventCount;
static long long gStart;
static int gWanderFrom = -1;
static void (*gInputSet)(int, const PortPadState*);
static volatile int gLockstep;

// Game time gained by running unbound (PETARI_FAST_UNTIL): the clock is
// wall time since the start plus this.
static double gClockOffset = 0.0;

static void* inputThread(void* arg) {
    (void)arg;
    uint32_t lastButtons = 0;
    for (;;) {
        if (!gLockstep) {
            int ms = (int)(nowMs() - gStart + gClockOffset);
            if (gSetClock) gSetClock((double)ms);
            PortPadState pad;
            padAt(gEvents, gEventCount, ms, &pad);
            if (gWanderFrom >= 0 && ms >= gWanderFrom) wander(&pad, ms - gWanderFrom);
            if (gInputSet) gInputSet(0, &pad);
            if (pad.buttons != lastButtons) {
                fprintf(stderr, "headless: %.2f s buttons %04x\n", ms / 1000.0, pad.buttons);
                lastButtons = pad.buttons;
            }
        }
        usleep(4000);
    }
    return NULL;
}

static const uintptr_t kWindowBase = 0x80000000u;
static const size_t kWindowSize = 0x60010000u;
static const uintptr_t kLibBase = 0x98000000u;
static const size_t kLibSize = 0x08000000u;

// Captures stop (and the run ends, failing) before they fill the disk:
// once free space under the output falls below PETARI_MIN_FREE_GB (20), or
// PETARI_MAX_SHOTS (5000) have been written.  A replay left capturing in
// lockstep for an hour once filled the whole disk (3360x1760 pictures ten
// times a game second).  Free space is checked every 25 captures.
static int gCaptureStop = 0;
static int captureAllowed(const char* nandDir, int written) {
    static int maxShots = -1;
    static double minFreeGb = -1.0;
    if (maxShots < 0) {
        maxShots = getenv("PETARI_MAX_SHOTS") ? atoi(getenv("PETARI_MAX_SHOTS")) : 5000;
        minFreeGb = getenv("PETARI_MIN_FREE_GB") ? atof(getenv("PETARI_MIN_FREE_GB")) : 20.0;
    }
    if (gCaptureStop) return 0;
    if (maxShots > 0 && written >= maxShots) {
        fprintf(stderr, "headless: %d captures written (PETARI_MAX_SHOTS): stopping the run\n", written);
        gCaptureStop = 1;
        return 0;
    }
    if (written % 25 == 0) {
        struct statvfs st;
        if (statvfs(nandDir, &st) == 0) {
            double freeGb = (double)st.f_bavail * (double)st.f_frsize / 1e9;
            if (freeGb < minFreeGb) {
                fprintf(stderr, "headless: %.1f GB free on the output's disk (PETARI_MIN_FREE_GB %.0f): stopping the run\n", freeGb, minFreeGb);
                gCaptureStop = 1;
                return 0;
            }
        }
    }
    return 1;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <data root> <save root> [seconds]\n", argv[0]);
        return 2;
    }
    int seconds = argc > 3 ? atoi(argv[3]) : 60;

#ifdef __ANDROID__
    void* win = mmap((void*)kWindowBase, kWindowSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (win != (void*)kWindowBase) {
        fprintf(stderr, "cannot reserve %p: got %p errno %d\n", (void*)kWindowBase, win, errno);
        return 1;
    }

    char path[512];
    snprintf(path, sizeof(path), "%s", argv[0]);
    char* slash = strrchr(path, '/');
    snprintf(slash ? slash + 1 : path, sizeof(path) - (slash ? (size_t)(slash + 1 - path) : 0), "libgame.so");

    android_dlextinfo ext;
    memset(&ext, 0, sizeof(ext));
    ext.flags = ANDROID_DLEXT_RESERVED_ADDRESS;
    ext.reserved_addr = (void*)kLibBase;
    ext.reserved_size = kLibSize;
    void* lib = android_dlopen_ext(path, RTLD_NOW | RTLD_LOCAL, &ext);
    if (!lib) {
        fprintf(stderr, "dlopen %s: %s\n", path, dlerror());
        return 1;
    }
#else
    // Desktop (platform/desktop): the same window and library slot.  Test
    // runs are silent (SDL's dummy audio driver, which still drains the
    // game's audio at the device's pace) unless PETARI_AUDIO=1.
    if (!envSet("PETARI_AUDIO")) setenv("SDL_AUDIODRIVER", "dummy", 0);
    char path[512];
    port_game_lib_path(path, sizeof(path));
    void* lib = port_load_game(path);
#endif

    int* toStderr = (int*)dlsym(lib, "port_log_to_stderr");
    if (toStderr) {
        *toStderr = 1;
    }
    void (*setWindow)(uintptr_t, size_t) = (void (*)(uintptr_t, size_t))dlsym(lib, "port_mem_set_reserved_window");
    void (*boot)(const char*, const char*) = (void (*)(const char*, const char*))dlsym(lib, "port_boot");
    if (!setWindow || !boot) {
        fprintf(stderr, "missing entry points: %s\n", dlerror());
        return 1;
    }
    setWindow(kWindowBase, kWindowSize);
    int* traceNerves = (int*)dlsym(lib, "port_trace_nerves");
    if (traceNerves && envSet("PETARI_NERVES")) {
        *traceNerves = atoi(envSet("PETARI_NERVES"));
    }
    void (*inputSet)(int, const PortPadState*) = (void (*)(int, const PortPadState*))dlsym(lib, "port_input_set");
    gInputSet = inputSet;
    gAnchorMs = (double (*)(const char*))dlsym(lib, "port_test_anchor_ms");
    gSpecMs = (double (*)(const char*, const char**))dlsym(lib, "port_test_spec_ms");
    gSetClock = (void (*)(double))dlsym(lib, "port_test_set_clock_ms");
    void (*summary)(void) = (void (*)(void))dlsym(lib, "port_test_summary");
    PortInputEvent* events = gEvents;
    int eventCount = gEventCount = envSet("PETARI_INPUT") ? portParseInputScript(envSet("PETARI_INPUT"), gEvents, 1024) : 0;
    PortPadState pad;
    if (gSetClock) gSetClock(0.0);
    padAt(events, eventCount, 0, &pad);
    if (inputSet) inputSet(0, &pad);

    fprintf(stderr, "libgame.so loaded at %p; booting\n", (void*)kLibBase);
    long long start = gStart = nowMs();
    // The boot time, for debug hooks timed like PETARI_INPUT (PETARI_WARP).
    char startText[32];
    snprintf(startText, sizeof(startText), "%lld", start);
    setenv("PETARI_T0_MS", startText, 1);
    // Replays (port/replay.h): PETARI_RECORD=<folder> records one (the saves
    // in argv[2] and PETARI_VRINI copied in), PETARI_REPLAY=<folder> plays
    // one back (tools/replay.sh).
    int (*replayRecord)(const char*, const char*, const char*) = (int (*)(const char*, const char*, const char*))dlsym(lib, "port_replay_record");
    int (*replayPlay)(const char*) = (int (*)(const char*))dlsym(lib, "port_replay_play");
    void (*replayStop)(void) = (void (*)(void))dlsym(lib, "port_replay_stop");
    if (envSet("PETARI_REPLAY") && replayPlay) {
        if (!replayPlay(envSet("PETARI_REPLAY"))) return 1;
    } else if (envSet("PETARI_RECORD") && replayRecord) {
        replayRecord(envSet("PETARI_RECORD"), argv[2], envSet("PETARI_VRINI"));
    }
    boot(argv[1], argv[2]);

    // Feed the scripted input every 5 ms and render a snapshot of the latest
    // game frame every PETARI_SHOT_MS (default 2 s).
    unsigned long long (*render)(const char*, int) = (unsigned long long (*)(const char*, int))dlsym(lib, "port_headless_render");
    char shot[512];
    int shotIndex = 0;
    int intervalMs = envSet("PETARI_SHOT_MS") ? atoi(envSet("PETARI_SHOT_MS")) : 2000;
    if (intervalMs < 100) intervalMs = 100;
    // PETARI_SHOT_FROM=<spec>: the first snapshot at that time spec
    // ("40", "play+2"; port/test_director.h), none before it (snapshots of
    // the simulated headset are slow: skip the menus).
    const char* shotFrom = envSet("PETARI_SHOT_FROM");
    long long nextShot = shotFrom ? -1 : start + intervalMs;
    long long nextMemory = start + 30000;
    int wanderFrom = gWanderFrom = envSet("PETARI_WANDER") ? atoi(envSet("PETARI_WANDER")) * 1000 : -1;
    // PETARI_EXIT_AT=<spec>: end the run then (e.g. "play+20"), before the
    // seconds given are up.
    const char* exitAt = envSet("PETARI_EXIT_AT");
    pthread_t inputTid;
    pthread_create(&inputTid, NULL, inputThread, NULL);
    // PETARI_XRSIM_FPS=<hz>: keep rendering the simulated headset view at
    // that rate between snapshots (profiling with PETARI_PERFLOG=1).
    double xrsimFps = envSet("PETARI_XRSIM_FPS") ? atof(envSet("PETARI_XRSIM_FPS")) : 0.0;
    long long nextXrsim = start;
    void (*xrsimFn)(const char*, int, float, float) = (void (*)(const char*, int, float, float))dlsym(lib, "port_headless_xrsim");
    // PETARI_LOCKSTEP_FROM=<s>: from then on the game advances one frame per
    // simulated headset frame (both on a 60 Hz clock), however slowly the
    // pictures render, so what moves (the diorama's follow, blinks) reads
    // as in the headset; every PETARI_LOCKSTEP_SHOT frames (6) one is saved.
    // Needs PETARI_XRSIM.
    // A time spec ("30", "play+1"); lockFrom is the clock (s) it was reached at.
    const char* lockSpec = envSet("PETARI_LOCKSTEP_FROM");
    double lockFrom = -1.0;
    int lockShot = envSet("PETARI_LOCKSTEP_SHOT") ? atoi(envSet("PETARI_LOCKSTEP_SHOT")) : 6;
    if (lockShot < 1) lockShot = 1;
    int lockFrames = 0;
    void (*lockstep)(int) = (void (*)(int))dlsym(lib, "port_vi_lockstep");
    void (*retrace)(void) = (void (*)(void))dlsym(lib, "port_vi_retrace");
    unsigned long long (*recordingFrame)(void) = (unsigned long long (*)(void))dlsym(lib, "port_gx_recording_frame");
    // PETARI_FAST_UNTIL=<spec>: until then the game runs unbound, each frame
    // straight after the last (the retraces from here, as in lockstep),
    // nothing drawn, the clock on game time (1/60 s a frame); then on as
    // usual from that game time.  Replays reach their marks this way
    // (tools/replay.sh).
    const char* fastSpec = envSet("PETARI_FAST_UNTIL");
    void (*viFast)(int) = (void (*)(int))dlsym(lib, "port_vi_fast");
    unsigned int (*retraces)(void) = (unsigned int (*)(void))dlsym(lib, "port_vi_retrace_count");
    int fast = fastSpec && *fastSpec && viFast && retraces;
    if (fast) {
        gLockstep = 1;  // the clock below, not the input thread's
        viFast(1);
    }
    for (;;) {
        long long now = nowMs();
        if (now - start >= (long long)seconds * 1000) break;
        if (fast) {
            unsigned int frames = retraces();
            double gameMs = frames * 1000.0 / 60.0;
            if (gSetClock) gSetClock(gameMs);
            if (specReached(fastSpec, gameMs) || (exitAt && specReached(exitAt, gameMs))) {
                fast = 0;
                viFast(0);
                gClockOffset = gameMs - (double)(now - start);
                gLockstep = 0;
                fprintf(stderr, "headless: unbound until %s: %u frames (%.1f s of game) in %.1f s\n", fastSpec, frames, gameMs / 1000.0,
                        (now - start) / 1000.0);
            } else {
                padAt(events, eventCount, (int)gameMs, &pad);
                if (inputSet) inputSet(0, &pad);
                usleep(1000);
                continue;
            }
        }
        double clockMs = lockFrom >= 0.0 && lockFrames > 0 ? lockFrom * 1000.0 + lockFrames * 1000.0 / 60.0 : (double)(now - start) + gClockOffset;
        if (exitAt && specReached(exitAt, clockMs)) {
            fprintf(stderr, "headless: PETARI_EXIT_AT %s reached\n", exitAt);
            break;
        }
        if (nextShot < 0 && specReached(shotFrom, clockMs)) nextShot = now;
        if (lockFrom < 0.0 && lockSpec && specReached(lockSpec, clockMs)) lockFrom = clockMs / 1000.0;
        if (lockFrom >= 0.0 && (double)(now - start) + gClockOffset >= lockFrom * 1000.0 && shotIndex > 0 && lockstep && retrace && recordingFrame && xrsimFn &&
            envSet("PETARI_XRSIM")) {
            if (lockFrames == 0) {
                gLockstep = 1;
                lockstep(1);
                setenv("PETARI_XRSIM_HZ", "60", 1);
            }
            // The input script (and the test clock) runs on game time from
            // here (a frame is 1/60 s), so presses land where they would in
            // real time.
            int gameMs = (int)(lockFrom * 1000.0 + lockFrames * 1000.0 / 60.0);
            if (gSetClock) gSetClock((double)gameMs);
            padAt(events, eventCount, gameMs, &pad);
            if (wanderFrom >= 0 && gameMs >= wanderFrom) wander(&pad, gameMs - wanderFrom);
            if (inputSet) inputSet(0, &pad);
            // One game frame: a retrace, then until it is recorded.
            unsigned long long before = recordingFrame();
            retrace();
            for (int wait = 0; wait < 2000 && recordingFrame() == before; wait++) usleep(500);
            if (lockFrames % lockShot == 0) {
                if (!captureAllowed(argv[2], shotIndex + lockFrames / lockShot)) break;
                snprintf(shot, sizeof(shot), "%s/../shots/lock_%05d_xr.png", argv[2], lockFrames / lockShot);
                xrsimFn(shot, 1, 0.0f, -20.0f);
            } else {
                xrsimFn(NULL, 1, 0.0f, -20.0f);
            }
            lockFrames++;
            continue;
        }
        if (now >= nextMemory) {
            nextMemory += 30000;
            logMemory((now - start) / 1000.0);
        }
        if (xrsimFps > 0.0 && xrsimFn && shotIndex > 0 && now >= nextXrsim && now < nextShot) {  // after the first snapshot made the GL context; a due snapshot comes first
            nextXrsim += (long long)(1000.0 / xrsimFps);
            if (nextXrsim < now) nextXrsim = now;
            xrsimFn(NULL, 1, 0.0f, -20.0f);
            continue;
        }
        if (nextShot < 0 || now < nextShot) {
            usleep(xrsimFps > 0.0 ? 1000 : 5000);
            continue;
        }
        nextShot += intervalMs;
        if (render && !captureAllowed(argv[2], shotIndex + (lockFrames + lockShot - 1) / lockShot)) break;
        if (render) {
            snprintf(shot, sizeof(shot), "%s/../shots/frame_%03d.png", argv[2], shotIndex);
            render(shot, 2);
            if (envSet("PETARI_XRSIM")) {
                // The headset presentation (vr_game.cpp) with simulated eyes.
                void (*xrsim)(const char*, int, float, float) = (void (*)(const char*, int, float, float))dlsym(lib, "port_headless_xrsim");
                float yaw = 0, pitch = -20;
                if (envSet("PETARI_XRHEAD")) sscanf(envSet("PETARI_XRHEAD"), "%f,%f", &yaw, &pitch);
                snprintf(shot, sizeof(shot), "%s/../shots/frame_%03d_xr.png", argv[2], shotIndex);
                // PETARI_XRSIM_STEPS: display frames simulated per snapshot
                // (1 with PETARI_XRSIM_FPS for a continuous sequence).
                int steps = envSet("PETARI_XRSIM_STEPS") ? atoi(envSet("PETARI_XRSIM_STEPS")) : 40;
                if (xrsim) xrsim(shot, steps > 0 ? steps : 1, yaw, pitch);
            }
            if (envSet("PETARI_DUMP")) {
                void (*dump)(const char*) = (void (*)(const char*))dlsym(lib, "port_headless_dump");
                snprintf(shot, sizeof(shot), "%s/../shots/frame_%03d", argv[2], shotIndex);
                if (dump) dump(shot);
            }
            shotIndex++;
        }
    }
    if (envSet("PETARI_THREADS")) {
        void (*dumpThreads)(void) = (void (*)(void))dlsym(lib, "port_debug_dump_threads");
        if (dumpThreads) dumpThreads();
    }
    if (summary) summary();
    if (replayStop) replayStop();
    fprintf(stderr, "headless: %.1f s elapsed, exiting\n", (nowMs() - start) / 1000.0);
    _exit(gCaptureStop ? 3 : 0);
}
