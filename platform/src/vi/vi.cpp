// Video interface: the retrace clock driving the game's frame pacing.
// The frame shown to the player is chosen by the renderer from the XFB the
// game flips to here.  A 59.94 Hz clock keeps the game at its own pace.  In
// the headset at 120 Hz the display times the retraces while it keeps up
// (port_vi_retrace, every second refresh), so each game frame is on screen
// for two refreshes; when it falls behind (a GPU too slow for the frame, a
// Quest 2, a headset saving battery), the clock raises the retraces it is
// late for, so the game keeps its speed and only the picture drops frames.
// (At 72 and 90 Hz the clock alone times them.)
#include <string.h>

#include <atomic>
#include <thread>

#include "port/heap_routing.h"
#include "port/port.h"
#include "revolution/os.h"
#include "revolution/vi.h"

static VIRetraceCallback sPreCb;
static VIRetraceCallback sPostCb;
static volatile u32 sRetraceCount;
static OSThreadQueue sRetraceQueue;
static void* sNextFb;
static void* sCurrentFb;
static bool sFlushPending;
static bool sBlack = true;
static bool sPendingBlack = true;
static const GXRenderModeObj* sRenderMode;
static bool sInited;
static std::atomic<int> sPaused{0};
static std::atomic<int64_t> sExternalAt{0};  // host time of the last display-timed retrace
static std::atomic<int64_t> sRaisedAt{0};    // host time of the last retrace raised
// NTSC / EURGB60 field rate.
static const int64_t kPeriod = 16683350;  // ns (1001/60000 s)
// When the next retrace is due on the game's own clock.  A display-timed
// retrace sets it a period on; the clock raises the retrace itself once it is
// kGrace past due, so a display a little late (the frame loop's own jitter)
// keeps the pace.
static std::atomic<int64_t> sDueAt{0};
static const int64_t kGrace = kPeriod / 4;
static std::atomic<int> sClockCovered{0};  // retraces the clock raised for a late display (logged)

// Raises the retrace interrupt, unless one was raised less than 8 ms ago: as
// on the console, retraces are a field apart.  When the display takes the
// retraces back from the fallback clock, the two could otherwise land a
// millisecond apart, and the game drew two frames within one retrace.
static std::atomic<int> sLockstep{0};
// Unbound (port_vi_fast, PETARI_FAST_UNTIL): the clock thread raises a
// retrace as soon as the game waits for one (sWaiting) and the last was
// taken, so the game runs as fast as it can.
static std::atomic<int> sFast{0};
static std::atomic<int> sWaiting{0};
static std::atomic<u32> sFramesDone{0};  // port_vi_frame_done: the game is about to wait

static bool raiseRetrace() {
    int64_t now = port_host_time_ns();
    int64_t last = sRaisedAt.load();
    // (In lockstep the headless loop raises one per game frame, after the
    // last is done, as fast as the game goes: no gap needed.)
    if ((now - last < 8000000 && !sLockstep.load() && !sFast.load()) || !sRaisedAt.compare_exchange_strong(last, now)) {
        return false;
    }
    port_irq_raise(PORT_IRQ_VI);
    return true;
}

// Implemented by the renderer: show the frame the game copied to `xfb`.
extern "C" void port_gx_present_xfb(void* xfb, int black);

static void viIrq() {
    sRetraceCount++;
    if (sPreCb) {
        sPreCb(sRetraceCount);
    }
    if (sFlushPending) {
        sCurrentFb = sNextFb;
        sBlack = sPendingBlack;
        sFlushPending = false;
        port_gx_present_xfb(sCurrentFb, sBlack ? 1 : 0);
    }
    if (sPostCb) {
        sPostCb(sRetraceCount);
    }
    OSWakeupThread(&sRetraceQueue);
}

// Headless lockstep (PETARI_LOCKSTEP_FROM, PETARI_FAST_UNTIL): the retraces
// come only from port_vi_retrace, one game frame at a time (sLockstep,
// above).

static void viClock() {
    u32 fastRaisedAt = ~0u, fastDone = 0;
    int64_t loggedAt = port_host_time_ns();
    u32 loggedCount = sRetraceCount;
    for (;;) {
        int64_t now = port_host_time_ns();
        if (sFast.load()) {
            u32 done = sFramesDone.load();
            if ((sWaiting.load() > 0 || done != fastDone) && sRetraceCount != fastRaisedAt) {
                fastDone = done;
                fastRaisedAt = sRetraceCount;
                raiseRetrace();
            }
            port_host_sleep_ns(50000);
            sDueAt.store(port_host_time_ns() + kPeriod);
            continue;
        }
        if (sPaused.load() || sLockstep.load()) {
            sDueAt.store(now + kPeriod);  // no retrace: the game stays in VIWaitForRetrace
            port_host_sleep_ns(kPeriod / 4);
            continue;
        }
        int64_t due = sDueAt.load();
        if (now < due + kGrace) {
            // (Short naps: a display-timed retrace moves the due time.)
            int64_t wait = due + kGrace - now;
            port_host_sleep_ns(wait < 2000000 ? wait : 2000000);
            continue;
        }
        // Due and not raised: the clock's own pace, or a resync after a long
        // stall (a pause, the app in the background) instead of a burst.
        int64_t next = now - due > kPeriod * 4 ? now + kPeriod : due + kPeriod;
        if (!sDueAt.compare_exchange_strong(due, next)) {
            continue;  // the display raised one meanwhile
        }
        bool displayActive = now - sExternalAt.load() < 1000000000ll;
        if (raiseRetrace() && displayActive) {
            sClockCovered.fetch_add(1);
        }
        if (now - loggedAt > 10000000000ll) {
            int covered = sClockCovered.exchange(0);
            u32 count = sRetraceCount;
            if (covered > 0) {
                port_log("vi: the display fell behind: the clock raised %d of the last 10 s's %u retraces (%.1f a second)", covered, count - loggedCount,
                         (count - loggedCount) * 1e9 / (double)(now - loggedAt));
            }
            loggedAt = now;
            loggedCount = count;
        }
    }
}

extern "C" {

void port_vi_retrace(void) {
    int64_t now = port_host_time_ns();
    int64_t prev = sExternalAt.exchange(now);
    if (sPaused.load()) {
        return;
    }
    if (sLockstep.load() || sFast.load()) {
        raiseRetrace();  // headless: one game frame per call
        return;
    }
    // Too early for the next retrace: the clock has raised this one already
    // (the display is behind).
    int64_t due = sDueAt.load();
    if (now < due - kPeriod / 4 || !raiseRetrace()) {
        return;
    }
    // The display sets the phase while it keeps a steady pace (its 60 Hz is a
    // touch faster than the clock's 59.94, so it is a little early); late, or
    // at an uneven pace, it keeps the clock's, and the clock raises what it
    // misses: the game neither loses time nor gains it.
    bool steady = prev != 0 && now - prev < kPeriod * 11 / 10;
    sDueAt.store(now < due && steady ? now + kPeriod : due + kPeriod);
}

void port_set_paused(int paused) {
    if (sPaused.exchange(paused ? 1 : 0) != (paused ? 1 : 0)) {
        port_log("game %s", paused ? "paused" : "resumed");
    }
}

int port_is_paused(void) { return sPaused.load(); }

// The game's frame is done and it waits for the next retrace (from
// port_perf_frame_work_done): when unbound, that retrace comes at once.
void port_vi_frame_done(void) { sFramesDone.fetch_add(1); }

void port_vi_fast(int on) {
    if (sFast.exchange(on ? 1 : 0) != (on ? 1 : 0)) {
        port_log("vi: %s", on ? "unbound (a retrace whenever the game waits for one)" : "back on the clock");
    }
}

unsigned int port_vi_retrace_count(void) { return sRetraceCount; }

void port_vi_lockstep(int on) {
    if (sLockstep.exchange(on ? 1 : 0) != (on ? 1 : 0)) {
        port_log("vi: lockstep %s", on ? "on (retraces from the headless loop)" : "off");
    }
}

void VIInit(void) {
    if (sInited) {
        return;
    }
    sInited = true;
    OSInitThreadQueue(&sRetraceQueue);
    port_irq_set_handler(PORT_IRQ_VI, viIrq);
    PortHostAllocScope scope;
    std::thread(viClock).detach();
}

void VIConfigure(const GXRenderModeObj* rm) { sRenderMode = rm; }
void VIConfigurePan(u16, u16, u16, u16) {}

void VIFlush(void) {
    BOOL en = OSDisableInterrupts();
    sFlushPending = true;
    OSRestoreInterrupts(en);
}

void VISetNextFrameBuffer(void* fb) {
    BOOL en = OSDisableInterrupts();
    sNextFb = fb;
    OSRestoreInterrupts(en);
}

void* VIGetNextFrameBuffer(void) { return sNextFb; }
void* VIGetCurrentFrameBuffer(void) { return sCurrentFb; }

void VIWaitForRetrace(void) {
    BOOL en = OSDisableInterrupts();
    u32 count = sRetraceCount;
    sWaiting.fetch_add(1);
    do {
        OSSleepThread(&sRetraceQueue);
    } while (count == sRetraceCount);
    sWaiting.fetch_sub(1);
    OSRestoreInterrupts(en);
}

VIRetraceCallback VISetPreRetraceCallback(VIRetraceCallback cb) {
    BOOL en = OSDisableInterrupts();
    VIRetraceCallback old = sPreCb;
    sPreCb = cb;
    OSRestoreInterrupts(en);
    return old;
}

VIRetraceCallback VISetPostRetraceCallback(VIRetraceCallback cb) {
    BOOL en = OSDisableInterrupts();
    VIRetraceCallback old = sPostCb;
    sPostCb = cb;
    OSRestoreInterrupts(en);
    return old;
}

void VISetBlack(BOOL black) {
    BOOL en = OSDisableInterrupts();
    sPendingBlack = black ? true : false;
    OSRestoreInterrupts(en);
}

u32 VIGetRetraceCount(void) { return sRetraceCount; }
u32 VIGetCurrentLine(void) { return 0; }
u32 VIGetTvFormat(void) { return VI_EURGB60; }
u32 VIGetDTVStatus(void) { return 1; }  // component/digital cable: allow progressive
BOOL VIEnableDimming(BOOL enable) {
    (void)enable;
    return FALSE;
}
// Retraces left before the console dims the picture against burn-in (five
// minutes without input).  Never 0 here: at 0 the game takes the screen saver
// to be on and keeps the music at a third of its volume (AudSystem::
// screenSaverProcess).
u32 VIGetDimmingCount(void) { return 18000; }
void VISetTrapFilter(VIBool) {}

}  // extern "C"
