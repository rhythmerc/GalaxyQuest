// glibc has no android_dlopen_ext(ANDROID_DLEXT_RESERVED_ADDRESS).  Instead
// libgame.so is linked at 0x98000000 (--image-base), and the executables that
// load it are not position independent: glibc then passes a library's link
// address to mmap as a hint, which the kernel honours when the range is free.
// So the window is reserved around the library's slot, the library is opened
// into the hole, and the rest of the slot is reserved after it.
#define _GNU_SOURCE
#include "load_game.h"

#include <dlfcn.h>
#include <errno.h>
#include <link.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

static void reserve(uintptr_t lo, uintptr_t hi) {
    if (hi <= lo) return;
    void* p = mmap((void*)lo, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (p != (void*)lo) {
        int err = errno;
        if (p != MAP_FAILED) munmap(p, hi - lo);
        fprintf(stderr, "cannot reserve the game address window 0x%08lx-0x%08lx (errno %d: %s)\n", (unsigned long)lo, (unsigned long)hi, err,
                strerror(err));
        exit(1);
    }
}

static void dumpWindowMaps(void) {
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return;
    char line[4352];
    while (fgets(line, sizeof(line), f)) {
        unsigned long long lo, hi;
        if (sscanf(line, "%llx-%llx", &lo, &hi) == 2 && hi > PORT_WINDOW_BASE && lo < PORT_WINDOW_BASE + PORT_WINDOW_SIZE) {
            fprintf(stderr, "  %s", line);
        }
    }
    fclose(f);
}

void port_game_lib_path(char* out, size_t size) {
    ssize_t n = readlink("/proc/self/exe", out, size - 1);
    if (n <= 0) {
        fprintf(stderr, "readlink(/proc/self/exe) failed\n");
        exit(1);
    }
    out[n] = 0;
    char* slash = strrchr(out, '/');
    size_t at = slash ? (size_t)(slash + 1 - out) : 0;
    snprintf(out + at, size - at, "libgame.so");
}

void* port_load_game(const char* path) {
    const uintptr_t winEnd = PORT_WINDOW_BASE + PORT_WINDOW_SIZE, libEnd = PORT_LIB_BASE + PORT_LIB_SIZE;
    reserve(PORT_WINDOW_BASE, PORT_LIB_BASE);
    reserve(libEnd, winEnd);

    void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        fprintf(stderr, "dlopen %s: %s\n", path, dlerror());
        exit(1);
    }
    struct link_map* map = NULL;
    if (dlinfo(lib, RTLD_DI_LINKMAP, &map) != 0 || !map) {
        fprintf(stderr, "dlinfo: %s\n", dlerror());
        exit(1);
    }
    // Linked at PORT_LIB_BASE, so a load bias of 0 means it sits there.
    if (map->l_addr != 0) {
        fprintf(stderr,
                "libgame.so was loaded at bias 0x%lx, not at its link address 0x%08lx: the executable must be non-PIE and the library "
                "linked with --image-base=0x98000000.  Window mappings:\n",
                (unsigned long)map->l_addr, (unsigned long)PORT_LIB_BASE);
        dumpWindowMaps();
        exit(1);
    }

    // The library's own extent, then the rest of its slot.
    uintptr_t top = PORT_LIB_BASE;
    FILE* f = fopen("/proc/self/maps", "r");
    if (f) {
        char line[4352];
        while (fgets(line, sizeof(line), f)) {
            unsigned long long lo, hi;
            if (sscanf(line, "%llx-%llx", &lo, &hi) == 2 && lo >= PORT_LIB_BASE && hi <= libEnd && hi > top) top = (uintptr_t)hi;
        }
        fclose(f);
    }
    if (top > libEnd) {
        fprintf(stderr, "libgame.so is larger than its 0x%zx-byte slot\n", PORT_LIB_SIZE);
        exit(1);
    }
    reserve(top, libEnd);
    return lib;
}
