// Integer division by zero, the headset's way, on the x86 desktop.
//
// The game divides by zero now and then (a particle emitter with one
// division, a flip panel's animation of no frames).  The console and the
// headset's ARM give a quotient of 0 there and carry on; x86 traps
// (SIGFPE), which ended desktop runs and replays.  Here the trap is caught,
// the division given the ARM result (quotient 0, remainder the dividend) and
// the game goes on past the instruction, so a desktop run computes what the
// headset does.
#if defined(__x86_64__) && defined(__linux__) && !defined(__ANDROID__)

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

namespace {

// Length of the DIV / IDIV instruction at `p` and its operand size in bytes
// (0: not one).
int decodeDivide(const uint8_t* p, int* size) {
    int n = 0;
    bool opsize16 = false;
    for (;;) {  // legacy prefixes
        uint8_t b = p[n];
        if (b == 0x66) {
            opsize16 = true;
        } else if (!(b == 0x67 || b == 0xF2 || b == 0xF3 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x26 || b == 0x64 || b == 0x65 || b == 0xF0)) {
            break;
        }
        n++;
    }
    bool rexW = false;
    if ((p[n] & 0xF0) == 0x40) {
        rexW = (p[n] & 0x08) != 0;
        n++;
    }
    uint8_t op = p[n++];
    if (op != 0xF6 && op != 0xF7) return 0;
    uint8_t modrm = p[n++];
    int reg = (modrm >> 3) & 7, mod = modrm >> 6, rm = modrm & 7;
    if (reg != 6 && reg != 7) return 0;  // DIV, IDIV
    if (mod != 3) {
        if (rm == 4) {
            uint8_t sib = p[n++];
            if (mod == 0 && (sib & 7) == 5) n += 4;
        } else if (mod == 0 && rm == 5) {
            n += 4;  // RIP-relative
        }
        if (mod == 1) n += 1;
        if (mod == 2) n += 4;
    }
    *size = op == 0xF6 ? 1 : rexW ? 8 : opsize16 ? 2 : 4;
    return n;
}

void onDivide(int sig, siginfo_t* info, void* context) {
    ucontext_t* uc = (ucontext_t*)context;
    greg_t* r = uc->uc_mcontext.gregs;
    int size = 0;
    int len = decodeDivide((const uint8_t*)r[REG_RIP], &size);
    if (len == 0) {
        // Not a division: the default action (a core dump).
        signal(sig, SIG_DFL);
        return;
    }
    static int sReported = 0;
    if (sReported < 5) {
        sReported++;
        char text[96];
        int k = snprintf(text, sizeof(text), "x86: integer division by zero at %p: 0, as on ARM\n", (void*)r[REG_RIP]);
        if (k > 0) (void)!write(2, text, (size_t)k);
    }
    uint64_t a = (uint64_t)r[REG_RAX];
    switch (size) {
    case 1:  // AX / r8: AL quotient, AH remainder
        r[REG_RAX] = (greg_t)((a & ~0xFFFFull) | ((a & 0xFF) << 8));
        break;
    case 2:
        r[REG_RDX] = (greg_t)(((uint64_t)r[REG_RDX] & ~0xFFFFull) | (a & 0xFFFF));
        r[REG_RAX] = (greg_t)(a & ~0xFFFFull);
        break;
    case 4:  // 32-bit writes clear the upper halves
        r[REG_RDX] = (greg_t)(a & 0xFFFFFFFFull);
        r[REG_RAX] = 0;
        break;
    default:
        r[REG_RDX] = (greg_t)a;
        r[REG_RAX] = 0;
        break;
    }
    r[REG_RIP] += len;
    (void)info;
}

__attribute__((constructor)) void installDivideHandler() {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = onDivide;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGFPE, &sa, nullptr);
}

}  // namespace

#endif
