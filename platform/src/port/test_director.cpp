// Test director (port/test_director.h, docs/TESTING.md).
#include "port/test_director.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <mutex>

#include "port/port.h"

namespace {

std::atomic<double> sClockMs{-1.0};  // set by the launcher; -1: wall time since PETARI_T0_MS

struct Milestone {
    char name[16];
    double ms;
    char detail[64];
};
std::mutex sMutex;
Milestone sMilestones[32];
int sMilestoneCount = 0;
int sPlayCount = 0;

double wallMs() {
    static const char* t0 = getenv("PETARI_T0_MS");
    static double base = t0 ? atof(t0) : -1.0;
    double now = port_host_time_ns() / 1000000.0;
    if (base < 0.0) base = now;  // no boot time given: from the first ask
    return now - base;
}

// The PETARI_STAGE galaxy name, without the '@' and the scenario.
const char* targetStage() {
    static char name[64];
    static bool done = false;
    if (!done) {
        done = true;
        const char* s = getenv("PETARI_STAGE");
        snprintf(name, sizeof(name), "%s", s && *s ? (s[0] == '@' ? s + 1 : s) : "");
        if (char* colon = strchr(name, ':')) *colon = 0;
    }
    return name;
}

double findLocked(const char* name) {
    for (int i = 0; i < sMilestoneCount; i++) {
        if (!strcmp(sMilestones[i].name, name)) return sMilestones[i].ms;
    }
    return -1.0;
}

}  // namespace

extern "C" void port_test_set_clock_ms(double ms) { sClockMs.store(ms); }

extern "C" double port_test_now_ms(void) {
    double c = sClockMs.load();
    return c >= 0.0 ? c : wallMs();
}

extern "C" void port_test_mark(const char* name, const char* detail) {
    double now = port_test_now_ms();
    std::lock_guard<std::mutex> lk(sMutex);
    if (findLocked(name) >= 0.0 || sMilestoneCount >= 32) return;
    Milestone& m = sMilestones[sMilestoneCount++];
    snprintf(m.name, sizeof(m.name), "%s", name);
    snprintf(m.detail, sizeof(m.detail), "%s", detail ? detail : "");
    m.ms = now;
    port_log("test: milestone %s at %.2f s%s%s", m.name, now / 1000.0, m.detail[0] ? " " : "", m.detail);
}

extern "C" double port_test_anchor_ms(const char* anchor) {
    if (!anchor || !*anchor || !strcmp(anchor, "boot")) return 0.0;
    std::lock_guard<std::mutex> lk(sMutex);
    return findLocked(anchor);
}

// Parses "[<anchor>+]<seconds>": the anchor's time (-1 not reached, -2
// unparsable) and the seconds after it.
static double parseSpec(const char* spec, double* seconds, const char** rest) {
    const char* p = spec;
    while (*p == ' ') p++;
    char anchor[16] = "";
    if (isalpha((unsigned char)*p)) {
        size_t n = 0;
        while (isalnum((unsigned char)p[n]) && n < sizeof(anchor) - 1) n++;
        memcpy(anchor, p, n);
        anchor[n] = 0;
        p += n;
        if (*p == '+') {
            p++;
        } else if (!(*p == ':' || *p == '-' || *p == ';' || *p == ',' || *p == 0)) {
            if (rest) *rest = p;
            return -2.0;
        }
    }
    char* end = nullptr;
    *seconds = strtod(p, &end);
    if (end == p) {
        *seconds = 0.0;  // a bare anchor: its own time
        if (!anchor[0]) {
            if (rest) *rest = p;
            return -2.0;
        }
    }
    if (rest) *rest = end;
    return port_test_anchor_ms(anchor);
}

extern "C" double port_test_spec_ms(const char* spec, const char** rest) {
    double seconds;
    double base = parseSpec(spec, &seconds, rest);
    return base < 0.0 ? base : base + seconds * 1000.0;
}

extern "C" int port_test_range_ms(const char* spec, double* t0, double* t1, const char** rest) {
    const char* p = spec;
    double from;
    double base = parseSpec(spec, &from, &p);
    if (base == -2.0 || *p != '-') {
        if (rest) *rest = p;
        return -1;
    }
    char* end = nullptr;
    double to = strtod(p + 1, &end);  // on the same anchor
    if (end == p + 1) {
        if (rest) *rest = p;
        return -1;
    }
    if (rest) *rest = end;
    if (base < 0.0) return 0;
    *t0 = base + from * 1000.0;
    *t1 = base + to * 1000.0;
    return 1;
}

extern "C" int port_test_reached(const char* spec, const char** rest) {
    double t = port_test_spec_ms(spec, rest);
    return t >= 0.0 && port_test_now_ms() >= t;
}

extern "C" void port_test_scene_frame(const void* scene, int gameplay, const char* stage, int scenario) {
    // A new scene or stage starts a new count; half a second of gameplay in
    // it is a gameplay start (past the frames a scene settles in).
    static const void* sScene = nullptr;
    static char sStage[64];
    static int sFrames = 0;
    static bool sMarked = false;
    if (scene != sScene || strcmp(stage ? stage : "", sStage)) {
        sScene = scene;
        snprintf(sStage, sizeof(sStage), "%s", stage ? stage : "");
        sFrames = 0;
        sMarked = false;
    }
    if (sMarked) return;
    sFrames = gameplay ? sFrames + 1 : 0;
    if (sFrames < 30) return;
    sMarked = true;
    char name[16], detail[64];
    snprintf(name, sizeof(name), "play%d", ++sPlayCount);
    snprintf(detail, sizeof(detail), "%s:%d", sStage, scenario);
    port_test_mark(name, detail);
    const char* target = targetStage();
    if (!target[0] ? sPlayCount == 1 : !strcmp(target, sStage)) port_test_mark("play", detail);
}

extern "C" void port_test_drive_pad(PortPadState* pad) {
    static const char* boot = getenv("PETARI_BOOT");
    if (!boot || !*boot) return;
    // Done once gameplay has started.
    static std::atomic<bool> sDone{false};
    if (sDone.load()) return;
    if (port_test_anchor_ms("play1") >= 0.0) {
        sDone.store(true);
        port_log("test: PETARI_BOOT done");
        return;
    }
    // The file's place on the grid: slot 1 or 2 (the bottom row), or an
    // explicit pointer position "x,y".
    static float slotX = -0.25f, slotY = 0.27f;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        float x, y;
        if (sscanf(boot, "%f,%f", &x, &y) == 2) {
            slotX = x, slotY = y;
        } else if (atoi(boot) == 2) {
            slotX = 0.21f, slotY = 0.27f;
        }
    }
    double now = port_test_now_ms();
    bool pulse = fmod(now, 1500.0) < 300.0;  // a 0.3 s press every 1.5 s
    pad->connected = 1;
    if (port_test_anchor_ms("start") >= 0.0) {
        // The file's Start button (then A through whatever follows).
        pad->pointerValid = 1, pad->pointerX = 0.52f, pad->pointerY = 0.78f;
        if (pulse) pad->buttons |= 0x0800;
    } else if (port_test_anchor_ms("files") >= 0.0) {
        pad->pointerValid = 1, pad->pointerX = slotX, pad->pointerY = slotY;
        if (pulse) pad->buttons |= 0x0800;
    } else if (pulse) {
        pad->buttons |= 0x0800 | 0x0400;  // A and B: the strap screen and the title
    }
}

extern "C" void port_test_summary(void) {
    std::lock_guard<std::mutex> lk(sMutex);
    char line[1024];
    size_t n = (size_t)snprintf(line, sizeof(line), "test: summary at %.2f s:", port_test_now_ms() / 1000.0);
    for (int i = 0; i < sMilestoneCount && n < sizeof(line); i++) {
        const Milestone& m = sMilestones[i];
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %s %.2f%s%s", m.name, m.ms / 1000.0, m.detail[0] ? " " : "", m.detail);
    }
    if (sMilestoneCount == 0 && n < sizeof(line)) snprintf(line + n, sizeof(line) - n, " no milestones");
    port_log("%s", line);
}
