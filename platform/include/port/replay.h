// Replays (docs/TESTING.md, Replays): a tape of everything the game reads
// from outside itself, game frame by game frame, recorded on the headset
// (or the desktop) and played back headless on the desktop.
//
// The game is deterministic given its inputs (its random numbers start from
// a fixed seed), so the tape holds those inputs: the controller as the game
// reads it (wpad.cpp), and every value the VR layer, the cutscene skip and
// the pause request hand it (the port_vr_* queries, port_skip_*...).  A tape
// frame begins where the game reads its controllers (WPadHolder, once per
// update).  Loading takes a different number of frames on each machine:
// sync points (port_replay_sync, a scene starting) line the tape up again,
// the tape waiting for the game or skipping ahead to it.  The tape also
// holds, for the playback's own use: Mario's position each frame (drift is
// reported from the first frame it differs), the headset's and the
// controllers' poses (the simulated headset takes them), settings changed
// on the VR panel, and the player's marks (a button combination, to point
// at the moment something went wrong).
//
// A replay is a folder: tape.bin, nand/ (the saves when recording began)
// and petari_vr.ini (the settings then).
//
// Recording: PETARI_RECORD=<folder>, or on the headset the Dev setting
// dev_record_replays (files/replays/<date-time>/, the last few kept).
// Playback: PETARI_REPLAY=<folder> (tools/replay.sh).
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// What a tape value is (the id of a get / put).
enum {
    PORT_REPLAY_PAD0 = 1,  // + channel (0..3): the controller's state (PortPadState)
    PORT_REPLAY_SKIP_A = 8,
    PORT_REPLAY_VR_VIEW,
    PORT_REPLAY_SCREEN_EFFECTS,
    PORT_REPLAY_CULL_VIEW,
    PORT_REPLAY_MOVE_AXES,
    PORT_REPLAY_POINTER_IN_WORLD,
    PORT_REPLAY_POINTER_RAY,
    PORT_REPLAY_TARGET_RAY,
    PORT_REPLAY_DOME_GRAB,
    PORT_REPLAY_CURSOR_HIDDEN,
    PORT_REPLAY_SKIP_TAKE,
    PORT_REPLAY_SKIP_FAST_FORWARD,
    PORT_REPLAY_SKIP_INTERRUPT,
    PORT_REPLAY_PAUSE_REQUEST,
    PORT_REPLAY_CAMERA_INVERTED,
    PORT_REPLAY_REAL_A,
};

// Starts recording to / playing back from a replay folder (once, before the
// game runs).  Recording copies the saves at `nandRoot` and the settings
// file `ini` into the folder; playback expects the runner to have done the
// reverse.  Returns 0 on failure (logged).
int port_replay_record(const char* folder, const char* nandRoot, const char* ini);
int port_replay_play(const char* folder);
int port_replay_recording(void);
int port_replay_playing(void);
// Ends the recording (flushes the tape).
void port_replay_stop(void);

// The game: a new frame, before it reads its controllers.
void port_replay_frame(void);
// The game's thread asking for value `id`: while playing, fills `out`
// (`size` bytes) and *ret from the tape and returns 1; otherwise returns 0
// and the caller works the value out and hands it to port_replay_put.
// Other threads always get 0, and their puts are ignored.
int port_replay_get(int id, void* out, int size, int* ret);
void port_replay_put(int id, const void* data, int size, int ret);
// A sync point the game reached (a scene starting to update).
void port_replay_sync(const char* what);
// Mario's position this frame (for the drift report).  Playing back with
// PETARI_REPLAY_PIN=1: 1 and the taped position in `pin` when he has drifted
// over a unit from it (the game puts him back there).
int port_replay_player(float x, float y, float z, float* pin);
// The player marks this moment (recording), logged and on the tape;
// playback reaches the milestones mark1, mark2... there.
void port_replay_mark(void);

// The headset's pose and the controllers' this frame (stage space): the
// centre eye's position and orientation (x y z w), the right controller's
// aim origin and direction, its grip squeeze, and the left's aim.  Any
// thread; recorded with the next game frame.
typedef struct PortReplayPose {
    float head[3], headRot[4];
    float aimFrom[3], aimDir[3];
    float grip;
    float leftFrom[3], leftDir[3];
} PortReplayPose;
void port_replay_note_pose(const PortReplayPose* pose);
// Playing back: the pose recorded with the current tape frame (0: none).
int port_replay_pose(PortReplayPose* pose);
// A VR setting changed during the recording (vr::setSetting), and playback
// applying them as the tape reaches them (a callback the VR layer installs).
void port_replay_note_setting(const char* key, float value);
void port_replay_on_setting(void (*apply)(const char* key, float value));

#ifdef __cplusplus
}

// C++ helper: a value the game reads from outside, taped.  `live` works it
// out (when not playing back).
template <class T, class F>
inline T portReplayValue(int id, F live) {
    T v;
    int ret = 0;
    if (port_replay_get(id, &v, (int)sizeof(v), &ret)) return v;
    v = live();
    port_replay_put(id, &v, (int)sizeof(v), 0);
    return v;
}
#endif
