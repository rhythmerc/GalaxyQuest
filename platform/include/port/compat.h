// Force-included into every decompiled translation unit (-include port/compat.h).
// Bridges CodeWarrior/PowerPC assumptions to a 64-bit little-endian Clang target.
#pragma once

#ifndef TARGET_PC
#define TARGET_PC 1
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
// Declare the C library's printf family (including bionic's FORTIFY inline
// wrappers) before the renames below, so the macros only affect game code.
#include <stdio.h>
#ifndef __ANDROID__
// Likewise glibc's wide-string functions (noexcept, and const overloads in
// C++), which the renames below would otherwise turn into clashing
// declarations of the port_ ones.  bionic's headers bring in <float.h> by
// themselves.
#include <wchar.h>
#include <float.h>
#endif
#if !defined(__aarch64__) && !defined(__ANDROID__)
// AArch64's va_list type, which some game headers name directly.
typedef __builtin_va_list __va_list;
#endif

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// 16-bit wide strings.  CodeWarrior's wchar_t is 16 bits and the game stores
// UTF-16 text in its data files; we build with -fshort-wchar, so the host
// libc's (32-bit) wide-string functions must not be used.
// ---------------------------------------------------------------------------
size_t port_wcslen(const wchar_t* s);
wchar_t* port_wcsncpy(wchar_t* dst, const wchar_t* src, size_t n);
wchar_t* port_wcscpy(wchar_t* dst, const wchar_t* src);
int port_wcscmp(const wchar_t* a, const wchar_t* b);
int port_wcsncmp(const wchar_t* a, const wchar_t* b, size_t n);
wchar_t* port_wcschr(const wchar_t* s, wchar_t c);
wchar_t* port_wcscat(wchar_t* dst, const wchar_t* src);
int port_swprintf(wchar_t* dst, size_t n, const wchar_t* fmt, ...);
int port_vswprintf(wchar_t* dst, size_t n, const wchar_t* fmt, va_list args);

#define wcslen port_wcslen
#define wcsncpy port_wcsncpy
#define wcscpy port_wcscpy
#define wcscmp port_wcscmp
#define wcsncmp port_wcsncmp
#define wcschr port_wcschr
#define wcscat port_wcscat
#define swprintf port_swprintf
#define vswprintf port_vswprintf

// CodeWarrior MSL printf semantics for game code (NULL "%s" prints nothing,
// "l" is 32-bit, "%ls" is 16-bit); see platform/src/port/msl_printf.cpp.
int port_vsnprintf(char* dst, size_t n, const char* fmt, va_list args);
int port_snprintf(char* dst, size_t n, const char* fmt, ...);
int port_vsprintf(char* dst, const char* fmt, va_list args);
int port_sprintf(char* dst, const char* fmt, ...);
#ifndef PORT_PLATFORM_CODE
#define vsnprintf port_vsnprintf
#define snprintf port_snprintf
#define vsprintf port_vsprintf
#define sprintf port_sprintf
#endif

// Renderer hooks called from game code (platform/src/gx/gx_recorder.cpp):
// markers around HUD drawing and the main camera, both kept in order with
// the GX commands issued before them.
void port_gx_marker(unsigned int kind);
// Frame-time statistics (see port/port.h).
void port_perf_frame_begin(void);
void port_perf_frame_work_done(void);
void port_gx_camera(const float* camera);  // PORT_GX_CAMERA_WORDS words
// Called where the game steers with the Wii remote's tilt (Star Ball, Ray
// surfing).  While it keeps being called, the controller's orientation feeds
// the accelerometer; otherwise the remote reads as held level and still, so
// ordinary pointing never registers as a shake.  neutralPitchDeg: remote
// pitch (0 = level, 90 = pointing up) that a level-held controller stands
// for (platform/src/input/wpad.cpp).
void port_input_use_tilt(float neutralPitchDeg);
#define PORT_GX_MARK_HUD_BEGIN 1
#define PORT_GX_MARK_HUD_END 2
#define PORT_GX_MARK_SKY_BEGIN 3  // skies drawn around the game camera
#define PORT_GX_MARK_SKY_END 4
#define PORT_GX_MARK_PLAYER_BEGIN 5  // the player's model and what it carries (motion vectors of their own)
#define PORT_GX_MARK_PLAYER_END 6
#define PORT_GX_MARK_SCENE_DEPTH 7  // the 3D scene's depth is complete (image effects and a Z clear follow)
#define PORT_GX_MARK_POINTER_BEGIN 8  // the pointer's 2D cursor (inside the HUD markers)
#define PORT_GX_MARK_POINTER_END 9
#define PORT_GX_MARK_ZCLEAR_BEGIN 10  // the full-screen Z clear ending the 3D scene (MR::clearZBuffer)
#define PORT_GX_MARK_ZCLEAR_END 11
#define PORT_GX_MARK_BALLOON_BEGIN 12  // a talk balloon (inside the HUD markers; port_gx_balloon says where)
#define PORT_GX_MARK_BALLOON_END 13
#define PORT_GX_MARK_WIPE 14  // a closed screen wipe drawn here (port_vr_wipe): what was drawn before it is under it
// Mario's shadow outline: drawn into a corner of the EFB and copied from it,
// whatever the scene there (the renderer may draw it apart, before the scene).
#define PORT_GX_MARK_SHADOW_STRIP_BEGIN 15
#define PORT_GX_MARK_SHADOW_STRIP_END 16
// An EFB copy read back where it was taken, pixel for pixel, by the draws
// after it up to the end marker (the renderer may read the framebuffer
// itself instead: GL_EXT_shader_framebuffer_fetch).
#define PORT_GX_MARK_FETCH_BEGIN 17
#define PORT_GX_MARK_FETCH_END 18
// The frame draws 2D meant to be seen over the black of a scene change (the
// lives left after a miss, drawn while the next scene loads): in the
// VR view, once the view is black, the VR layer shows that frame's HUD over
// the black instead of passing the camera-less frame over.
#define PORT_GX_MARK_HUD_OVER_BLACK 19
// A talk balloon about to be drawn (before PORT_GX_MARK_BALLOON_BEGIN):
// words 0-2 the point it speaks from (world space), 3-6 its rectangle on the
// screen (left, top, right, bottom; fractions of the screen from its top
// left corner), 7 what it hangs from (PORT_GX_BALLOON_AT_*, as a float).
// The VR view shows it there, as a panel in the world.
#define PORT_GX_BALLOON_WORDS 8
#define PORT_GX_BALLOON_AT_WORLD 0    // the point in words 0-2
#define PORT_GX_BALLOON_AT_POINTER 1  // the pointing controller (words 0-2 unused)
void port_gx_balloon(const float* balloon);
#define PORT_GX_CAMERA_WORDS 75
// Word 73 of the camera record: more hints (PORT_GX_CAMERA2_*).
// A star's grab (the game's PowerStarGet shots): the VR view on Mario, level
// with his gravity, facing him head on (his front towards the player), so
// he poses at the player; in and out behind a blink.
#define PORT_GX_CAMERA2_FACE_PLAYER 1
// A room the VR view faces as it did on first entering it, whenever it is
// come back to (the Observatory's dome: after a star its return demo left
// the view facing 40 degrees off).
#define PORT_GX_CAMERA2_ENTRY_FACING 2
// Word 74 of the camera record: the stage's key (a hash of its name).  The
// VR view begins afresh in a stage it changes to (the game camera's facing,
// nothing of the last stage's: the dome came back from a galaxy turned by
// the galaxy's facing), and keeps each stage's facing on first entering it
// (the rig's stageFacing).
// Word 25 of the camera record: presentation hints.
#define PORT_GX_CAMERA_VR_VIEW 1     // gameplay: show the scene in the VR view
#define PORT_GX_CAMERA_POINTER_UI 2  // the Wii pointer is used on 2D menus
#define PORT_GX_CAMERA_PLAYER 4      // words 27-29 hold the player's centre, 30-32 its up (against gravity), in world space
#define PORT_GX_CAMERA_OCCLUDED 8    // level geometry lies between the VR eye and the player
#define PORT_GX_CAMERA_GROUNDED 16   // the player stands on the ground (not jumping, falling or swimming)
#define PORT_GX_CAMERA_CENTRE_PLAYER 32  // the VR view centres the player (else the point the camera watches)
// Why the frame is shown on the flat screen instead of the VR view (any
// number of them; none while PORT_GX_CAMERA_VR_VIEW is set).
#define PORT_GX_CAMERA_FLAT_DEMO 64           // a demo runs (only with PETARI_FLAT_DEMO / PETARI_FLAT_TALK)
#define PORT_GX_CAMERA_FLAT_TRANSIT 128       // a launch star, sling star or pipe carries Mario
#define PORT_GX_CAMERA_FLAT_ARRIVING 256      // a galaxy's opening shots or Mario's flight in
#define PORT_GX_CAMERA_FLAT_FIRST_PERSON 512  // the first-person view
#define PORT_GX_CAMERA_FLAT_DOME 1024         // choosing a galaxy in an observatory dome
#define PORT_GX_CAMERA_FLAT_FILE_SELECT 2048
#define PORT_GX_CAMERA_FLIGHT 4096  // a launch star carries Mario (the VR view follows him through the flight)
#define PORT_GX_CAMERA_TELEPORT 8192  // Mario was just moved elsewhere at once (port_vr_teleport)
#define PORT_GX_CAMERA_MENU 16384     // the title, file select and a dome's galaxy choice: a scene composed for the game camera (shown from it)
#define PORT_GX_CAMERA_OVERVIEW 32768 // a galaxy's opening shots: the VR view on each shot's point, scaled to the shot
#define PORT_GX_CAMERA_EVENT 65536    // a demo's (event) camera is on (not a launch star's flight): its facing is followed by blinks
#define PORT_GX_CAMERA_DOME 131072    // a dome's galaxy choice (with MENU): the galaxies are picked with the controller's 3D ray
#define PORT_GX_CAMERA_FLAT_SCENARIO 262144  // a galaxy's scenario select on the virtual screen (PETARI_FLAT_SCENARIO=1)
#define PORT_GX_CAMERA_SCENARIO 524288        // a galaxy's scenario select, shown from its own camera (with MENU)
// The game camera turns round a structure (the CAM_TYPE_*TOWER cameras):
// words 34-36 hold a point on its axis, 37-39 the axis (world).  The camera
// stays on the line from the axis out through Mario, looking in; INWARD:
// from inside, looking out (CAM_TYPE_INWARD_TOWER).
#define PORT_GX_CAMERA_TOWER 1048576
#define PORT_GX_CAMERA_TOWER_INWARD 2097152
// A fixed view in a chosen room (camera areas round Mario): words 34-36
// hold the eye (at the game camera's fixed eye's depth, on the room's
// axis), 37-39 the room's centre, 40-42 the up to hold (the room's, as the
// game camera's: not Mario's gravity).  The VR view puts the player's
// eyes there, level, still but for the head (instead of following Mario).
#define PORT_GX_CAMERA_FIXED_VIEW 4194304
// Level, in a chosen zone: words 40-42 hold the zone's up, which the
// VR view keeps instead of Mario's gravity (as the game camera does there).
#define PORT_GX_CAMERA_LEVEL 8388608
// Carried along a path (port_vr_transit_begin_span), until Mario is on the
// ground after it: words 34-36 its start, 37-39 its end.
#define PORT_GX_CAMERA_SPAN 16777216
// Words 43-45: Mario's facing (world; zero without him).  Word 46: how many
// times the player has asked for the view behind Mario (the C button: the
// left grip), counted as a float, so a press is seen even when the VR layer
// skips the frame it came in.  Words 47-51: the small planet view's
// settings where Mario is (a "planet" camera tweak; 0: the global one): size
// (of Mario's distance), vantage and centre below (degrees), far and near
// radius (game units).  Word 52: the VR view's distance where Mario is, of
// the global one (a "zoom" camera tweak; 0: the global).  Words 53-55: the
// VR view moved there, metres at world size 1 (right, up, towards the
// player; an "offset" tweak), 56: its facing turned, degrees ("turn"), 57:
// tilted, degrees ("tilt"), 58: its world size, of the global one ("world";
// 0: the global).
// Demos as the game camera's shots, each held still (a "demo-shots" camera
// tweak where Mario is), while a demo's camera is on.
#define PORT_GX_CAMERA_SHOTS 33554432
// With PORT_GX_CAMERA_TOWER: the structure is a drum on its side
// (CAM_TYPE_TRUNDLE), its axis level: the game camera looks along Mario's
// way round it (his up crossed with the axis), not at the axis.
#define PORT_GX_CAMERA_TOWER_TRUNDLE 67108864
// A launch star's flight whose path is known (port_vr_transit_flight_path),
// until Mario is on the ground after it: words 34-36 and 37-39 its bounds as
// a line along the flight (start to end).  With PORT_GX_CAMERA_SPAN too
// (short enough to show whole): the VR view frames it, held still, side on;
// without, it follows him facing the flight from the launch.
#define PORT_GX_CAMERA_FLIGHT_PATH 134217728
// A view held exactly as it was set (a "fixed-pose" camera tweak: the camera
// editor's "This view"): words 59-61 the pivot (world), 62-64 the facing,
// 65-67 the up, 68 the scale, 69-71 the anchor (stage metres), 72 the tilt
// (radians).  In and out behind a blink.
#define PORT_GX_CAMERA_POSE 268435456
// With PORT_GX_CAMERA_FLIGHT: Mario's flight into a galaxy (the scenario
// starter), whose view keeps behind his back at a steady angle.
#define PORT_GX_CAMERA_FLY_IN 536870912
// The VR view held exactly where it is, for as long as this is set: no
// following, no cuts, no blinks (the Observatory dome's departure for a
// galaxy, Mario flying off the map: GameScene's held demos).
#define PORT_GX_CAMERA_HOLD 1073741824
// Mario's gravity changing at once (over a box's edge, a gravity switch) or
// the up trailing his far: the world turns to it smoothly, never behind a
// blink (a "gravity-smooth" camera tweak, or everywhere: gravity_smooth).
#define PORT_GX_CAMERA_GRAVITY_SMOOTH 2147483648u

// The headset's view in game world space, for object culling while the VR
// camera is active: a camera-to-world matrix (3x4 rows; columns are the
// left, up and forward axes and the position) and the tangents of the half
// field of view.  Returns 0 when not rendering in VR.
int port_vr_cull_view(float* cameraMtx, float* tanHalfX, float* tanHalfY);
// The VR view's axes in game world space while it is shown: right, up
// (gravity at the camera's focus) and forward (away from the player).
// Mario's movement follows them instead of the game camera's screen axes,
// which differ once the camera turns upside down: the VR view always shows
// the world upright.  Returns 0 when the VR view is not shown.
int port_vr_move_axes(float* right, float* up, float* forward);
// Nonzero while the player aims the pointer into the VR view; the game's
// 2D cursor is hidden then (the VR layer draws a laser and reticle).
int port_vr_pointer_in_world(void);
// The pointing controller's aim ray in game world space (origin[3] and unit
// dir[3]) while it points into the VR view; returns 0 otherwise.  Star
// pointer targets are hit-tested against it instead of the 2D cursor.
int port_vr_pointer_ray(float* origin, float* dir);
// The same ray for hit-testing star pointer targets: also while the 2D
// cursor stays on the HUD panel for the menus' buttons but 3D things are
// picked with the ray (a dome's galaxy choice).
int port_vr_pointer_target_ray(float* origin, float* dir);
// How far along that ray the pointer reaches (game units): its first map
// surface, or open space where star bits aim past the player.  Reported each
// frame; the VR layer draws the laser that long.
void port_vr_pointer_reach(float distance);
// How far in front of the game camera the point under the pointer's 2D
// cursor lies (game units; the first map surface on the camera's ray through
// it, or the far plane).  Reported each frame; the stereoscopic screen draws
// the cursor at that depth, on what it points at.
void port_vr_pointer_depth(float depth);
// The nearest star pointer target the target ray met last frame (game
// units along it; < 0: none), reported each frame: in a dome the laser
// ends on the galaxy it points at.
void port_vr_pointer_target_at(float distance);
// Called each frame a button of a 2D layout is highlighted under the game's
// cursor (ButtonPaneController); in a dome the laser then ends on the HUD
// panel instead of reaching past it to the galaxies.
void port_vr_pointer_on_button(void);
// A dome's galaxy choice in the VR view: 1 while the right grip is held
// (it grabs and turns the view instead of A, wherever the laser points),
// 0 while not, -1 elsewhere (A grabs, as on the Wii).
int port_vr_dome_grab(void);
// Nonzero while the game's 2D cursor is hidden although it stays on the HUD
// panel (a dome's galaxy choice: the laser shows what is pointed at).
int port_vr_pointer_cursor_hidden(void);
// Called each frame the game's pointer touches a target (`id` identifies it);
// the VR layer pulses the reticle and ticks the controller on a new touch.
void port_vr_pointer_touched(unsigned long long id);
// Screen wipes, reported each frame one is drawn: kind 0 = fade to `rgb`,
// 1 = ring closing on the player, 2 = ring closing on the screen centre;
// closed = 0 (open) .. 1 (covered).  While the VR view is shown
// (port_vr_view_shown), the VR layer draws the wipe across the whole view and
// the game skips its 2D version, which would only cover the HUD panel.
void port_vr_wipe(int kind, float closed, unsigned int rgb);
// A scene drawn over what was drawn so far this frame (a galaxy's scenario
// select over the closed fade of the scene beneath it): the wipes reported
// so far this frame are covered; later reports count as usual.
void port_vr_wipe_covered(void);
int port_vr_view_shown(void);
// Whether the game draws its depth of field blur and heat haze: not in the
// VR view unless the screen_effects setting asks for them.  Each copies
// the whole EFB, which on the Quest's tiler stores and reloads both eyes'
// colour and depth: about 4 ms a frame in the Comet Observatory.
int port_vr_screen_effects(void);
// GameScene, each frame: whether this frame is for the VR view (its camera
// hint), so the 2D wipes and filters above skip themselves from that very
// frame on, not only once the VR layer has switched (a frame or more
// later: the title's opening fade showed as a dark box on the HUD panel).
void port_vr_set_frame_vr_view(int vrView);

// Scripted transits: launch and sling stars report themselves from the
// launch until they let go of Mario, pipes from Mario stepping in until he
// jumps out.  The game camera follows those with its own framing (a flight
// across space, or the whole planet a pipe runs through), so while the
// player is still bound to that object the VR layer shows the game camera
// on the virtual screen instead of the VR view.
void port_vr_transit_begin(const void* host);
// A launch star's flight (SpinDriver, SuperSpinDriver): shown in the
// VR view, which follows Mario through it (PORT_GX_CAMERA_FLIGHT); other
// transits (pipes) stay on the flat screen.
void port_vr_transit_begin_flight(const void* host);
void port_vr_transit_end(const void* host);  // only if `host` began it
const void* port_vr_transit_host(void);
int port_vr_transit_is_flight(void);
// A flight that does not hold Mario through the game's rush (a crater's
// JumpHole launching him through its planet): the object ends it itself,
// port_vr_transit_end; the VR view shows it as a launch star's flight.
void port_vr_transit_begin_free_flight(const void* host);
// A transit along a path from `from` to `to` (world points; a vine carrying
// Mario to the next planet): the VR view zooms out to show the whole path,
// held still, then cuts back to Mario once he has landed.  Ends as the
// other transits do; port_vr_transit_span gives the path while it lasts.
void port_vr_transit_begin_span(const void* host, const float* from, const float* to);
// A launch star's flight (after port_vr_transit_begin_flight), framed: its
// path's bounds as a line along the flight (SpinDriverShootPath::
// calcVrFraming).  port_vr_transit_flight_path gives it while that flight
// lasts.
void port_vr_transit_flight_framing(const void* host, const float* from, const float* to);
int port_vr_transit_flight_path(float* from, float* to);
// Launch star flights always followed, never shown whole (the Dev tab's
// dev_flight_follow; a zone's "flight-follow" camera tweak does it there).
int port_vr_flight_follow(void);
// Gravity changes turned smoothly everywhere, never behind a blink (the
// camera editor's "Gravity turns" at Everywhere: gravity_smooth; a place's
// "gravity-smooth" / "gravity-blink" tweak decides there).
int port_vr_gravity_smooth(void);

// The VR camera tweaks (docs/TECHNICAL.md, "Camera tweaks"): the built-in
// table (platform/data/vr_camera.txt) followed by the overlay the Dev tab's
// inspector writes (vr_camera.txt beside petari_vr.ini; PETARI_VRCAMERA: its
// path).  The version changes when the text does (the overlay is looked at
// again every second); the text stays valid until the next call of either,
// both from the game thread.
unsigned int port_vr_tweaks_version(void);
const char* port_vr_tweaks_text(void);
// Where Mario is, for the inspector, marks and the log (GameScene, every
// frame), and the tweaks applied there.
// The camera values the editor shows (PortVrContext::source).
enum {
    PORT_VR_VALUE_DISTANCE,  // zoom
    PORT_VR_VALUE_OFFSET,    // offset
    PORT_VR_VALUE_TURN,      // turn
    PORT_VR_VALUE_TILT,      // tilt
    PORT_VR_VALUE_WORLD,     // world
    PORT_VR_VALUE_HORIZON,   // level-*
    PORT_VR_VALUE_PLANET,    // planet*
    PORT_VR_VALUE_TOWER,     // tower*
    PORT_VR_VALUE_VIEW,      // fixed-view, view-off
    PORT_VR_VALUE_CUTAWAY,   // cutaway*
    PORT_VR_VALUE_DEMO,      // demo-*
    PORT_VR_VALUE_FLIGHT,    // flight-*
    PORT_VR_VALUE_GRAVITY,   // gravity-*
    PORT_VR_VALUE_COUNT
};
// The tweaks of one scope (a zone's, or a camera area's) for the place, as
// the camera editor needs them to change one value and keep the others.
typedef struct PortVrScopeValues {
    signed char has[PORT_VR_VALUE_COUNT];          // a line of the value's group there: 1 built in, 2 the overlay's
    char behaviour[PORT_VR_VALUE_COUNT][16];       // its behaviour ("zoom", "level-faces"...)
    float zoom, offset[3], turn, tilt, world;      // its parameters
    float planet[5];                               // size, vantage, below, far, near
} PortVrScopeValues;
typedef struct PortVrContext {
    int valid;
    unsigned int frame;    // game frames drawn
    char stage[48];
    char zone[48];         // of the camera area at Mario (- : none)
    int area;              // that area's camera number (-1: none)
    char cameraZone[48];   // the game camera's own area: its zone, its chunk's name, its type
    char cameraArea[48];
    char cameraType[40];
    char gravity[16];      // the kind of gravity Mario stands in (none, point, disk...)
    float planetRadius;    // the small planet view's radius (0: none)
    char tower[16], view[16], level[16], planet[16], demo[16], zoom[16], cutaway[16], flight[16], gravityTurns[16];  // the behaviours applied (empty: none)
    // The small planet view's settings of Mario's zone (a "planet" tweak; 0:
    // the global one), as in the camera record's words 47-51.
    float planetSize, planetVantage, planetBelow, planetFar, planetNear;
    // The VR view's distance here, of the global one (a "zoom" tweak; 0:
    // none), as in the camera record's word 52.
    float zoomDistance;
    // As in words 53-58: the VR view's offset (metres), turn and tilt
    // (degrees), world size (of the global; 0: none).
    float offset[3], turnYaw, tiltDeg, worldScale;
    // Where each camera value here comes from (PORT_VR_VALUE_*): 0 the
    // global setting (no tweak), 1 a zone's tweak, 2 a camera area's, 3 an
    // event camera's shot's.
    signed char source[16];
    // The camera tweaks' text version they were taken from.
    unsigned int tweaksVersion;
    // Each scope's own lines: [PORT_VR_SCOPE_ZONE], [_AREA] and [_SHOT] ([0]
    // unused).
    PortVrScopeValues scoped[4];
    // The event camera's shot on now (VrTweaks::shotId of its camera chunk's
    // name; 0: none) and its name, escaped.
    unsigned int shot;
    char shotName[48];
} PortVrContext;

void port_vr_set_context(const PortVrContext* context);
int port_vr_get_context(PortVrContext* out);
void port_vr_context_text(char* out, int size);
// The inspector: `behaviour` (as in the table) for where Mario is, in the
// overlay; a tower for the game camera's own area, a fixed view for
// Mario's camera area, the others for his zone.  Takes effect at the next
// version.
void port_vr_tweak_here(const char* behaviour);
// The camera editor: `behaviour` for this place at a scope (a zone, or a
// camera area: Mario's, or for a tower the game camera's own), replacing
// that place's line of the same group; port_vr_tweak_clear removes it (the
// value then comes from the wider scope).  0 if there is no such place.
enum { PORT_VR_SCOPE_DEFAULT, PORT_VR_SCOPE_ZONE, PORT_VR_SCOPE_AREA, PORT_VR_SCOPE_SHOT };
int port_vr_tweak_at(int scope, const char* behaviour);
// The camera editor is open: the game is held still (GameSystem::frameLoop
// draws but runs nothing), the sound silent (vr_editor.cpp).
int port_vr_editor_frozen(void);
int port_vr_tweak_clear(int scope, const char* group);
int port_vr_transit_span(float* from, float* to);
int port_vr_transit_is_free(void);
// Mario was moved somewhere else at once (a pipe's exit): the VR view goes
// there behind a blink (PORT_GX_CAMERA_TELEPORT on the next camera) instead
// of gliding through whatever lies between.  port_vr_take_teleport: 1 once
// after each.
void port_vr_teleport(void);
int port_vr_take_teleport(void);
// The pause menu reports each frame whether its buttons wait for a choice;
// meanwhile the VR layer shows its settings panel beside it.
void port_vr_pause_menu(int selecting);

// Holding A skips cutscenes (platform/src/port/cutscene_skip.cpp).  The game
// reports each update which kind of cutscene runs; once A has been held long
// enough, port_skip_take() returns true once for that kind (movies, the
// galaxy intro camera and fly-in end through their own skip paths), and an
// in-engine demo or a dialogue is fast-forwarded (port_skip_fast_forwarding)
// until it ends.  port_skip_interrupt(): a choice waits for the player; it
// stops a fast-forward (returns 1 then: this update's A was not the
// player's).
#define PORT_SKIP_NONE 0
#define PORT_SKIP_MOVIE 1    // a THP movie
#define PORT_SKIP_OPENING 2  // the camera tour when a galaxy starts
#define PORT_SKIP_STARTER 3  // Mario flying in to a galaxy
#define PORT_SKIP_DEMO 4     // an in-engine cutscene
#define PORT_SKIP_TALK 5     // a dialogue outside a cutscene (most people's talk)
void port_skip_context(int kind);
int port_skip_take(int kind);
int port_skip_fast_forwarding(void);
int port_skip_interrupt(void);
// A scene change began during a fast-forward (the skipped cutscene ends in
// another stage, or in the star select): the fast-forward stops, and the
// change runs at the normal pace, drawn.
void port_skip_scene_change(void);
// Whether the disc file at `path` has been converted (has a file of its
// own): a conversion without the movies leaves them out, though the disc's
// file table still lists them (platform/src/dvd/dvd.cpp).
int port_dvd_file_present(const char* path);
// The VR controller's menu buttons (X, Menu) ask for the pause menu with a
// single press (wpad.cpp): the game takes the request at the first moment it
// allows the pause, within 1.5 s of the press (port_input_take_pause_request
// returns 1 once), and drops requests made before its pause menu closed.
void port_input_request_pause(void);
int port_input_take_pause_request(void);
void port_input_discard_pause_request(void);
// The invert_camera setting: the D-pad's left and right swapped where they
// turn the game camera round Mario (and nowhere else: pages and menus keep
// theirs), so pushing the right stick right turns the view to the right.
int port_input_camera_inverted(void);
int64_t port_host_time_ns(void);
void port_host_sleep_ns(int64_t ns);
// Delivers pending interrupts (a safe point; only from the thread holding the
// CPU).  Interrupts are otherwise taken when they are re-enabled, in blocking
// OS calls and when the CPU idles, so a loop that spins until an interrupt
// handler changes something must call this (on the console the interrupt
// would simply preempt it).
void port_irq_poll(void);

// Logging / fatal errors from the port layer.
void port_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void port_fatal(const char* fmt, ...) __attribute__((format(printf, 1, 2), noreturn));

#ifdef __cplusplus
}
#endif

// CodeWarrior-only keywords / pragmas that may leak into headers.
#ifndef _WIN32
#define __declspec(x)
#endif
#define __option(x) 0

#ifdef __cplusplus
#include "port/msl_ext.hpp"
#endif

// MSL <cmath> helpers (MSL's M_PI is a float literal).
#define DEG_TO_RAD(degrees) (degrees * (3.14159265358979323846f / 180.0f))
#define RAD_TO_DEG(radians) (radians * (180.0f / 3.14159265358979323846f))
