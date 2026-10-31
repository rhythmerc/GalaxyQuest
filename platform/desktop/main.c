// Desktop launcher: runs the headset app against the desktop's OpenXR runtime
// (Monado, for development).
//
//   galaxyquest [game folder]
//
// The game folder is a converted one (tools/cook/cook.py's output); without
// it the app looks where the headset build does, relative to its files folder:
// $GALAXYQUEST_HOME, else $XDG_DATA_HOME/GalaxyQuest (~/.local/share/
// GalaxyQuest), which also holds the saves (nand/), petari_vr.ini,
// petari_debug.env and petari_log.txt.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "load_game.h"

typedef void (*PortDesktopMain)(uintptr_t windowBase, size_t windowSize, const char* home);

static void mkdirs(const char* path) {
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", path);
    for (char* p = buf + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(buf, 0755);
            *p = '/';
        }
    }
    if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "cannot create %s: %s\n", buf, strerror(errno));
        exit(1);
    }
}

int main(int argc, char** argv) {
    if (argc > 2 || (argc == 2 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")))) {
        fprintf(stderr, "usage: %s [game folder]\n", argv[0]);
        return 2;
    }
    char home[1024];
    const char* env = getenv("GALAXYQUEST_HOME");
    if (env && *env) {
        snprintf(home, sizeof(home), "%s", env);
    } else if ((env = getenv("XDG_DATA_HOME")) && *env) {
        snprintf(home, sizeof(home), "%s/GalaxyQuest", env);
    } else if ((env = getenv("HOME")) && *env) {
        snprintf(home, sizeof(home), "%s/.local/share/GalaxyQuest", env);
    } else {
        fprintf(stderr, "set GALAXYQUEST_HOME\n");
        return 1;
    }
    mkdirs(home);
    if (argc == 2) {
        char* real = realpath(argv[1], NULL);
        if (!real) {
            fprintf(stderr, "%s: %s\n", argv[1], strerror(errno));
            return 1;
        }
        setenv("PETARI_GAME_ROOT", real, 1);
        free(real);
    }

    char path[1024];
    port_game_lib_path(path, sizeof(path));
    void* lib = port_load_game(path);
    PortDesktopMain entry = (PortDesktopMain)dlsym(lib, "port_desktop_main");
    if (!entry) {
        fprintf(stderr, "port_desktop_main not found: %s\n", dlerror());
        return 1;
    }
    int* toStderr = (int*)dlsym(lib, "port_log_to_stderr");
    if (toStderr) *toStderr = 1;
    fprintf(stderr, "libgame.so loaded at %p; files in %s\n", (void*)PORT_LIB_BASE, home);
    entry(PORT_WINDOW_BASE, PORT_WINDOW_SIZE, home);  // does not return
    return 0;
}
