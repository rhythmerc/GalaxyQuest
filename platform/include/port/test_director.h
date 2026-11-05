// Test director: the shared clock, milestones and menu driver behind the
// scripted test hooks (docs/TESTING.md).  Used by the game's debug hooks
// (GameScene.cpp), the input layer (wpad.cpp), the VR app and the headless
// launcher (through dlsym), so a scenario behaves the same everywhere.
//
// Clock: milliseconds since boot on the clock the input script runs on.  The
// headless launcher sets it (wall time, or game time in lockstep); otherwise
// it is wall time since PETARI_T0_MS.
//
// Milestones, recorded once each at the clock's time and logged as
// "test: milestone <name> ...":
//   files   the file select's grid of files is up
//   start   a file's buttons (Start, Copy...) are up
//   select  a galaxy's scenario select (its stars to choose from) is up
//   playN   the Nth start of ordinary gameplay (play1, play2...): a stage's
//           first half second of its action state, out of demos
//   play    play1, or with PETARI_STAGE the first gameplay start in that
//           galaxy (the stage the test asked for)
//
// Time specs: "[<anchor>+]<seconds>", e.g. "12.5" (since boot) or
// "play+2" (two seconds after the play milestone; never reached while the
// milestone isn't).  The anchors are "boot" and the milestones.
#pragma once

#include "port/input.h"

#ifdef __cplusplus
extern "C" {
#endif

void port_test_set_clock_ms(double ms);
double port_test_now_ms(void);

// Records a milestone (only its first time) with a detail for the log.
void port_test_mark(const char* name, const char* detail);
// The time of an anchor, -1 while not reached.
double port_test_anchor_ms(const char* anchor);

// Parses a time spec at `spec` (up to ':', '-', ';' or ',').  Returns the
// time it stands for in clock ms (-1 if its anchor isn't reached yet; -2 if
// unparsable) and sets *rest past it.
double port_test_spec_ms(const char* spec, const char** rest);
// Whether a time spec is reached; *rest as above (NULL allowed).
int port_test_reached(const char* spec, const char** rest);
// A range "[<anchor>+]<t0>-<t1>" (t1 on the same anchor): sets *t0 and *t1
// in clock ms; returns 1, 0 while the anchor isn't reached, -1 unparsable.
int port_test_range_ms(const char* spec, double* t0, double* t1, const char** rest);

// Called by the game each frame of its GameScene: whether the scene is in
// ordinary gameplay, and its stage and scenario (gameplay milestones).
void port_test_scene_frame(const void* scene, int gameplay, const char* stage, int scenario);

// PETARI_BOOT: drives controller 0 through the title and file select into
// the game, by the milestones (wpad.cpp applies it to every pad update).
void port_test_drive_pad(PortPadState* pad);

// Logs every milestone reached (at exit).
void port_test_summary(void);

#ifdef __cplusplus
}
#endif
