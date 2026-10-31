// Desktop (Linux) counterpart of the Android launchers' android_dlopen_ext:
// reserves the game's low address window and loads libgame.so at 0x98000000
// inside it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_WINDOW_BASE ((uintptr_t)0x80000000u)
#define PORT_WINDOW_SIZE ((size_t)0x60010000u)  // up to 0xE0010000 (locked cache)
#define PORT_LIB_BASE ((uintptr_t)0x98000000u)
#define PORT_LIB_SIZE ((size_t)0x08000000u)

// Reserves the window and dlopens `path` into its 0x98000000 slot; returns
// the dlopen handle.  Exits with a message on failure.
void* port_load_game(const char* path);

// libgame.so next to the running executable, in `out`.
void port_game_lib_path(char* out, size_t size);

#ifdef __cplusplus
}
#endif
