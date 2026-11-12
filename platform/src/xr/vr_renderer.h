// Interface between the OpenXR frame loop and the game presentation
// (vr_game.cpp).
#pragma once

#include <GLES3/gl32.h>

#include <string>
#include <vector>

#include "xmath.h"

namespace vr {

struct EyeInfo {
    xm::Mat4 proj;       // eye projection (GL clip space)
    xm::Mat4 view;       // eye-from-stage
    xm::Vec3 position;   // eye position in stage space (metres)
    xm::Quat orientation;
    int width, height;   // swapchain image size (swapchainScale())
};

struct FrameInfo {
    EyeInfo eyes[2];
    double time;  // predicted display time, seconds
    float cullTanX, cullTanY;  // widest half-FOV tangents over both eyes
    // GPU time one eye may take, ms: the display refresh when a game frame
    // has two refreshes for its two eyes, half of it when both eyes share
    // one.  0 keeps the render scale fixed.
    float eyeBudgetMs;
    // SpaceWarp: the frame's motion vectors will be rendered (renderMotion),
    // so the eyes keep the scene's depth.
    bool motion;
    // The real floor's height in stage space (metres; the runtime's STAGE
    // space, located each frame), when the runtime knows it.  The stage
    // space's origin is the head's position as the session began, not the
    // floor.
    bool floorKnown;
    float floorY;
};

// Near and far planes of the eye projections, metres (the depth images
// given to the compositor for SpaceWarp use them too).
const float kNearZ = 0.05f, kFarZ = 1000.0f;

void init();

// Optional comfort settings (petari_vr.ini: "key = value" lines, # comments):
//   diorama_scale     size of the world, 1 = default (1/500 of the game's)
//   diorama_height    Mario's height below the eyes, metres at world size 1 (default 0.8)
//   diorama_distance  Mario's distance in front, metres at world size 1 (default 1.5;
//                     both grow with diorama_scale, so Mario keeps his size in view)
//   follow_smoothing  half-life of the world following Mario, s (0.12)
//   turn_smoothing    half-life of the world turning with the camera, s (0.35)
//   vignette          strength of the vignette while turning, 0..1 (1)
//   cutaway           1 to see Mario through walls, 0 to turn it off (1)
//   skip_hold         seconds A is held to skip a cutscene, 0 = never (1)
//   spin_shake_strength  controller speed needed to spin, relative to the
//                     original 2.5 m/s, 0.2 .. 1.6 (1); lower is gentler
//   resolution        largest eye size relative to the headset's recommended
//                     size (1.6); the render scale moves between
//                     min_resolution and this with the GPU load (dynamic
//                     resolution)
//   min_resolution    the lowest render scale (0.8; up to 1.25): higher
//                     stays sharper, but frames come late when the GPU
//                     cannot keep up
//   refresh_rate      display refresh rate, Hz (120: each game frame stays
//                     up for exactly two refreshes)
//   high_clocks       1 to ask for Meta's SustainedHigh CPU/GPU levels (1),
//                     0 to leave the clocks to the system (saves battery)
//   space_warp        1 to show the game's 60 frames a second at 120 Hz with
//                     Meta's Application SpaceWarp (1): the compositor
//                     synthesizes every other frame from motion vectors
//                     instead of showing each frame twice; 0 turns it off
//   screen_effects    1 to keep the game's depth of field blur and heat
//                     haze in the VR view (0, default: off there; each
//                     costs a copy of the whole picture, about 4 ms a
//                     frame in the Comet Observatory)
//   giant_screen      1 (default) to play on a giant virtual screen, from
//                     the game's own camera; 0 for the VR view
//   screen_distance   how far away the giant screen is, metres (4.5; it is
//                     5.33 m wide, so 61 deg across at 4.5 m, 30 at 10 m)
//   screen_tilt, diorama_tilt  how far the view is pitched up on the giant
//                     screen and in the VR view, degrees, -45 .. 90 (0):
//                     the whole scene is lifted round the head, to play
//                     looking straight ahead instead of down, or lying back
//   stereo_screen     1 to show the giant screen's picture in stereoscopic
//                     3D, a picture for each eye from the game's camera
//                     moved a little to either side (0, the default: the
//                     same picture for both eyes)
//   stereo_depth      how deep that 3D is, 0.25 .. 3 (1.75; "3D depth" on
//                     the settings panel): how far before the farthest
//                     things Mario is drawn, in distances between your eyes.
//                     About 0.5 keeps the whole scene behind the screen
//                     (little depth); more brings Mario and the ground
//                     before him out of the screen
//   stereo_far        how far apart the farthest things are drawn, in
//                     distances between your eyes, 0.5 .. 1 (0.95; 1 puts
//                     them at infinity)
//   stereo_resolution size of each of the two pictures relative to the
//                     screen's single one (2048x1152), 0.5 .. 1 (0.8): two
//                     pictures cost the GPU twice one, and at 0.8 they
//                     still have about a texel for each display pixel with
//                     the screen 4.5 m away
//   game_path         the folder of the game's files chosen on the setup
//                     screen (empty: the app's own folder, files/game)
//   turn_with_camera  1 to have the VR view turn with the game camera as it
//                     swings round Mario (0: the world keeps its facing; the
//                     right stick turns it in steps)
//   msaa              1 (default) for 2x MSAA on the VR view's eyes
//                     ("Anti-aliasing" on the settings panel); 0 off.
//                     PETARI_MSAA=0|2|4 overrides it (read at start)
//   controllers       the player's controllers: 1 (default) solid, 2
//                     translucent blue, 0 hidden
//   invert_camera     1 (default) swaps the right stick's left and right
//                     where they turn the camera: pushing it right turns the
//                     view to the right (the camera goes round Mario to the
//                     left); 0 moves the camera the way the stick is pushed,
//                     as the Wii's D-pad did
//   passthrough       1 to see the room around the giant screen (the
//                     headset's passthrough) instead of the dark; 0 (default)
//   language          the game's language by name (english, french, german,
//                     spanish, italian; japanese, korean), among those the
//                     disc has: read when the game starts
// Call before init() and before creating the swapchains; a missing file
// keeps the defaults.
void loadSettings(const char* path);
// A numeric setting of that file: its key, the values it may take, its
// default and how to read and change it.  Changes apply at once, except
// high_clocks (asked for when the headset session begins).  The settings
// panel works through these.
struct Setting {
    const char* key;
    float min, max, def;
    float (*get)();
    void (*set)(float);
};
const Setting* findSetting(const char* key);
// Swapchain image size relative to the recommended eye size: the
// resolution setting when they are made, at most 1.25 (the game renders at
// the dynamic scale and the composite resamples).
float swapchainScale();
// The refresh rate asked for (refresh_rate; the frame loop follows changes),
// and the rates the display has (from the frame loop, for the panel).
float refreshRate();
void setRefreshRates(const float* rates, int count);
int refreshRates(float* rates, int max);
bool highClocks();
// Dev: both eyes render one field of view (dev_symmetric_fov), read when
// the eye images are made.
bool symmetricFov();
// The headset's visibility mask (XR_KHR_visibility_mask, used with the Dev
// switch dev_visibility_mask): view `eye`'s hidden triangles in its tangent
// space (x, y at z = -1; `count` vertices, three a triangle; none: no
// mask); and the eye's own field of view (tangents) while it renders a
// wider one (symmetric projection), outside which is hidden too.
void setVisibilityMask(int eye, const float* tangentXY, int count);
void setEyeOwnFov(int eye, float tanLeft, float tanRight, float tanDown, float tanUp);
// The right stick's camera turns swapped (invert_camera).
bool invertCamera();
// Controller speed needed for a spin gesture, m/s (spin_shake_strength).
float spinShakeSpeed();
// The view tilt for the way the game is shown now, degrees up
// (screen_tilt on the giant screen, diorama_tilt otherwise).
float viewTilt();
// The room around the giant screen (the passthrough setting).  Wanted: the
// setting is on and the giant screen with it, so the headset's passthrough
// should run.  Shown: how far the eye images are see-through around the
// screen just now, 0 .. 1 (it fades): while above 0, the frame loop puts the
// passthrough layer under the eye layer and blends that one by its alpha.
// Available: the headset has passthrough and it started (the frame loop
// says); without it the dark stays.
bool passthroughWanted();
float passthroughShown();
bool passthroughAvailable();
void setPassthroughAvailable(bool available);
// SpaceWarp on (the setting, or the settings panel's switch since).
bool spaceWarp();
// A snap turn of the VR view: its view goes a step (45 deg) round Mario to
// the right (dir > 0) or the left, behind a blink.  Returns false (the
// press is the game's D-pad then) unless the VR view is shown with its own
// yaw (not turn_with_camera).
bool snapTurn(int dir);
// The render scale now (the dynamic resolution moves it between the
// min_resolution and resolution settings), and the scale of the screen's 3D
// pictures (the giant screen's gameplay): 1 is the full picture, and the
// GPU's load moves it down to three quarters of min_resolution.
float renderScale();
float screenPictureScale();
// The HUD panel's distance, metres (hud_distance).
float hudDistance();
// Where the HUD panel (and the settings panel beside it) is placed: its
// own place (hud_distance ahead of the head as the session began) turned
// by `rot` about the vertical and moved by `shift`, stage space.  Identity
// but in the first-person view, where the HUD follows the head lazily.
void hudPose(xm::Quat* rot, xm::Vec3* shift);
// Replays: whether each session is recorded (record_replays), and the
// settings file in use.
bool recordReplays();
const std::string& settingsPath();
// The ground's radius under Mario as the VR view takes it (game units;
// 1e9: flat), and how far the small-planet view is in (0..1).
float groundRadius(float* view);

// Compositor layers for the panels that carry text (xr_app.cpp submits them
// over the eye layer, as Meta recommends for text and UI): the compositor
// samples them once, at full sharpness whatever size the eye images are
// rendered at.  While they are on, the eye images
// leave those panels out.
enum { kBothEyes, kLeftEye, kRightEye };
struct UiLayer {
    bool visible = false;               // goes out this frame
    bool changed = false;               // its image needs drawing (drawUiLayer)
    xm::Vec3 position{0, 0, 0};         // centre, stage space
    xm::Quat orientation{0, 0, 0, 1};   // the image faces +Z of this
    float width = 0.0f, height = 0.0f;  // metres
    int eye = kBothEyes;                // which eyes see it
    // The part of the layer's image that holds the picture, from its lower
    // left corner (0: all of it).
    int imageWidth = 0, imageHeight = 0;
};
// kScreenRightLayer: the right eye's picture of the virtual screen while it
// shows a stereo pair (kScreenLayer is the left eye's then, and both eyes'
// otherwise).
// kBalloonLayer + k: the frame's k-th talk balloon (or talk prompt, or the
// star bit counter) taken out of the HUD, shown at its speaker (or on the
// pointing controller) in the VR view.
const int kBalloonLayerCount = 8;  // talk balloons, the star bit counter, a dome's galaxy plates
enum {
    kHudLayer,
    kSettingsLayer,
    kScreenLayer,
    kSetupLayer,
    kScreenRightLayer,
    kBalloonLayer,
    kEditorLayer = kBalloonLayer + kBalloonLayerCount,  // the camera editor's panels (two)
    kUiLayerCount = kEditorLayer + 2
};
// The UI layers from the bottom one to the top one.
const int kUiLayerOrder[kUiLayerCount] = {kScreenLayer,      kScreenRightLayer, kBalloonLayer,     kBalloonLayer + 1, kBalloonLayer + 2, kBalloonLayer + 3,
                                          kBalloonLayer + 4, kBalloonLayer + 5, kBalloonLayer + 6, kBalloonLayer + 7, kHudLayer,         kSettingsLayer,
                                          kSetupLayer,       kEditorLayer,      kEditorLayer + 1};
void setUiLayers(bool on);
bool uiLayers();
// Image size of a UI layer (its swapchain).
void uiLayerSize(int which, int* width, int* height);
// A UI layer's state after the eyes of a frame or refresh were rendered.
UiLayer uiLayer(int which);
// Draws UI layer `which` into `fbo` (a swapchain image of uiLayerSize;
// premultiplied alpha, sRGB).
void drawUiLayer(int which, GLuint fbo);
// Composites a UI layer's image (`texture`, as drawUiLayer left it) into
// the bound eye image, as the compositor would (the headless simulator).
// depth: kLayerOverAll, kLayerBehindControllers (hidden where the bound
// depth has a controller in front, as the compositor's depth test does) or
// kLayerOnlyBehindControllers (only there).
enum { kLayerOverAll, kLayerBehindControllers, kLayerOnlyBehindControllers };
void compositeUiLayer(int which, GLuint texture, const xm::Mat4& viewProj, int depth = kLayerOverAll);

// The runtime's performance counters (XR_META_performance_metrics), after
// each frame: the GPU time of the app's last frame and of the compositor's
// last refresh (ms, < 0 when unknown), the GPU's utilization (%, < 0 when
// unknown), and how many eyes and display refreshes an app frame spans.
// With them the dynamic resolution judges the eyes by the runtime's measure
// (the timer queries miss the tiler's resolves) and takes the compositor's
// share of each refresh into account.
void notePerformance(float appGpuMs, float compositorGpuMs, float gpuUtilization, int eyesPerFrame, int refreshesPerFrame, float refreshMs);
void beginFrame(const FrameInfo& frame);
// Display refreshes the frame loop just missed (the dynamic resolution
// steps down when they add up).
void noteMissedRefreshes(int count);
// Renders eye `eye` into `fbo` (a swapchain image, sRGB, width x height).
// Returns the part of the image used, from its lower left corner: with
// the VR view at its render size when that fits (the compositor scales it
// to the display in one step); otherwise the whole image.
struct Extent {
    int width, height;
};
// Before rendering both eyes of `frame` with renderEye (not for eyes a
// refresh apart, which see the head at different times): draws the
// VR view's two eyes in one multiview pass where it can, so renderEye only
// composites them.  Otherwise renderEye replays the frame for each eye.
void prepareEyes(const FrameInfo& frame);
// Direct rendering: before prepareEyes, the frame's eye image (both eyes as
// the layers of a GL_TEXTURE_2D_ARRAY of texW x texH, sRGB; 0 for none).
// Where it can, prepareEyes draws the VR view's multiview pass straight into
// the lower left of its layers (at the render scale, so no composite: the
// compositor stretches the part rendered), and renderEye only draws the fade
// and the controllers over it.  PETARI_DIRECT=0 turns it off.
void setEyeImage(GLuint arrayTexture, int texW, int texH);
// Whether prepareEyes drew the current eyes straight into the eye image.
bool eyesDirect();
// The foveation setting (0 off, 1 low, 2 medium, 3 high), for the eye
// swapchains' foveation profile (XR_FB_foveation).
int foveationLevel();
// Debug (the headless simulator's A/B check): multiview on or off, and
// whether prepareEyes drew the current eyes.
void setMultiview(bool on);
bool eyesMultiview();
// Debug (the same): the eye targets' MSAA samples from now on (-1: the
// msaa setting and PETARI_MSAA again); the single-view eyes are remade at
// once.  Returns the samples they had.
int setEyeMsaa(int samples);
Extent renderEye(int eye, const FrameInfo& frame, GLuint fbo, int width, int height);

// SpaceWarp (Meta's XR_FB_space_warp).  setMotionSize: the size of the
// motion vector and depth images, before the first frame with
// FrameInfo::motion.  renderMotion: after renderEye for both eyes of such a
// frame, eye `eye`'s motion vectors (into `motionTex`, RGBA16F) and depth
// (`depthTex`, GL_DEPTH24_STENCIL8).  finishMotion: once both eyes are
// done, the frame's app-space delta pose (the room's pose in the game world
// relative to the last frame's, as XrCompositionLayerSpaceWarpInfoFB wants
// it); returns true when the compositor should not extrapolate from the
// frame (the view changed as a whole: a cut, a fade between the VR view and
// the virtual screen).
void setMotionSize(int width, int height);
void renderMotion(int eye, const FrameInfo& frame, GLuint motionTex, GLuint depthTex);
bool finishMotion(xm::Quat* deltaOrientation, xm::Vec3* deltaPosition);
// Debug view of a motion vector image (motion size, RGBA8, rows bottom up
// as port_headless_write_png takes them):
// red / green = horizontal / vertical motion around grey (1/40 of the view
// per frame saturates), blue = 0 world, 128 fixed in the room, 255 player;
// `summary` gets the average motion of each kind of pixel.
void motionDebugImage(GLuint motionTex, std::vector<unsigned char>* rgba, std::string* summary);
// The player's controllers (vr_controllers.cpp), drawn in the eye images
// over everything else with the runtime's own models.
struct ControllerState {
    bool tracked = false;
    xm::Vec3 position{0.0f, 0.0f, 0.0f};  // grip pose, stage space
    xm::Quat orientation{0.0f, 0.0f, 0.0f, 1.0f};
    float trigger = 0.0f, squeeze = 0.0f;  // 0..1
    bool button1 = false, button2 = false;  // A / X, B / Y
    bool menu = false;                      // the left controller's menu button
    float stickX = 0.0f, stickY = 0.0f;     // -1..1, up is +y
    bool aimValid = false;
    xm::Quat aim{0.0f, 0.0f, 0.0f, 1.0f};   // the aim pose's orientation, stage space (-Z the ray)
};
// Each input update: hand 0 left, 1 right.
void setControllers(const ControllerState states[2]);
const ControllerState& controllerState(int hand);
// The runtime's model (GLB) for a hand; empty: none.  Parsed on the GL
// thread at the next draw.
void setControllerModel(int hand, const std::vector<uint8_t>& glb);
// The controllers in SpaceWarp's motion vectors and depth (the motion
// image bound, its depth tested): their move since the last frame given to
// controllersMotionDone, seen through this frame's and the last frame's view.
void drawControllersMotion(const xm::Mat4& viewProj, const xm::Mat4& prevViewProj, float tag);
void controllersMotionDone();
// The eye images' depth (the controllers', far elsewhere) goes to the
// compositor with them, for the panels' depth test: kept, not dropped.
void setEyeDepthKept(bool kept);
// The controllers hide the panels behind them: the eye layer gives the
// compositor their depth.  Translucent ones draw what they hid of the
// panels into the eye image themselves (setUiLayerImage), under them.
bool controllersHidePanels();
// The image a UI layer shows now (its swapchain's last released image).
void setUiLayerImage(int which, GLuint texture);
// Draws the tracked controllers that have models into the bound framebuffer
// (its depth for their own surfaces).  kControllersSolid: textured.  A
// translucent blue shell (only its nearest surface, brighter at its edges
// seen from `eye`) takes kControllersDepth, then kControllersTranslucent.
enum ControllerPass { kControllersSolid, kControllersDepth, kControllersTranslucent };
void drawControllers(const xm::Mat4& viewProj, xm::Vec3 eye, ControllerPass pass);

// The first-person gear demo (vr_gear.cpp; the Dev tab's dev_gear): the
// collector and the shooter in the hands in place of the controllers'
// models, on hoses to a pack behind the player.  gearDraw: as
// drawControllers, once an eye; the first call of a frame moves it all on.
// The hose route: 1 over the shoulders, 2 under the arms, 3 low on the back.
void gearSetShown(bool shown);
bool gearShown();
void gearSetRoute(int route);
int gearRoute();
const char* gearRouteName(int route);
void gearDraw(const FrameInfo& frame, const xm::Mat4& viewProj, xm::Vec3 eye);

// Maps a controller aim ray (stage space) to the Wii pointer (-1..1); false
// while it is off the screen (in play: also while the grip is not held, see
// setPointerGrip).
bool pointerFromRay(xm::Vec3 origin, xm::Vec3 dir, float* x, float* y);
// The controller's aim is not tracked: no laser until pointerFromRay again.
void pointerLost();

// True once for each new target the game's pointer touched since the last
// call (for a haptic tick).
bool takePointerTouch();
// The ray is on one of the VR layer's own panels (after pointerFromRay for
// the frame): the length of the laser drawn from the controller, metres.
void setAimLength(float metres);

// Draws a premultiplied overlay texture with the model-view-projection
// `mvp` (a unit quad around the origin), faded by `alpha`.
void drawOverlayQuad(GLuint texture, const xm::Mat4& mvp, float alpha);

// The settings panel beside the game's pause menu (vr_settings.cpp).
// settingsInit: after the GL context exists; changes are saved to `iniPath`.
void settingsInit(const char* iniPath);
// Each input update, with the pointer's aim ray (stage space) and whether a
// click button (A or the trigger) is held: returns the distance along the
// ray to the panel while the ray is on it (the game then gets no pointer),
// 0 otherwise.
float settingsPointer(xm::Vec3 origin, xm::Vec3 dir, bool clickDown);
// True while the panel keeps the click buttons from the game (a click made
// on it).
bool settingsOwnsClick();
// Whether the pointer is on the shown panel, and scrolling its tab a row
// (dir 1 down, -1 up; the right stick while pointing at it).
bool settingsPointerOnPanel();
// The camera tweaks' overlay (vr_camera.txt) goes beside this settings file
// (vr_tweaks.cpp).
void setTweaksOverlayDir(const std::string& settingsFile);
void settingsScroll(int dir);
// True once each time the pointer moves onto one of the panel's controls.
bool settingsTakeTick();
// True while the panel is on screen (fading in or out included).
bool settingsShown();
// The panel as a UI layer (vr_game.cpp): its size in pixels, its state, and
// its picture (with the pointer's reticle) drawn to fill the viewport.
void settingsLayerSize(int* width, int* height);
UiLayer settingsLayer();
void settingsDrawLayer();
// Draws a round reticle centred at (x, y) with radii rx, ry in the bound
// viewport's clip space (the settings panel's layer image).
void drawReticle2d(float x, float y, float rx, float ry);
// A hue (degrees), saturation and value (0..1) as red, green and blue (0..1),
// e.g. the pointer's colour (dev_pointer_* settings).
void hsvColor(float hue, float saturation, float value, float* rgb);
void settingsDraw(const xm::Mat4& viewProj);

// The camera editor (vr_editor.cpp; GQ_DEV_TOOLS): open (the game held
// still) or closed; the head each frame (its panels stand round where it
// faced as it opened); the controller's ray each input update (returns the
// distance to the panel it is on, 0 for none; while open the game gets no
// input); its two panels as UI layers (kEditorLayer + 0, 1) or drawn into
// the eye images.
bool editorOpen();
void editorSetOpen(bool open);
void editorHead(xm::Vec3 position, xm::Vec3 forward);
float editorPointer(xm::Vec3 origin, xm::Vec3 dir, bool clickDown);
bool editorPointerOnPanel();
void editorScroll(int dir);
void editorLayerSize(int which, int* width, int* height);
UiLayer editorLayer(int which);
void editorDrawLayer(int which);
void editorDraw(const xm::Mat4& viewProj);
// The right grip each input update (squeezed, its pose in stage space) and
// the left stick's y: squeezed away from the panels it grabs the VR view
// (moving and twisting it; the stick zooms), written to the scope edited
// as it is let go.  While it is held, editorPreview gives the values to
// show (true), not eased.
void editorGrab(bool squeezed, xm::Vec3 position, xm::Quat orientation, float stickY);
bool editorPreview(float offset[3], float* turnDeg, float* zoom);
// The VR view's view now, as a held view's 14 numbers (the editor's "This
// view"; vr_rig.h rigPose).  False when there is none.
bool currentRigPose(float out[14]);

// The game's files: the folder chosen on the setup screen (game_path in
// petari_vr.ini; empty until one is), and saving a new choice.
const std::string& gamePath();
void saveGamePath(const std::string& path);
// Writes one setting to the settings file (outside the panel).
void saveSetting(const char* key, float value);
// The right grip's squeeze (0..1).  While playing (the game's pointer not
// on its menus) the pointer only exists while the grip is held: otherwise
// pointerFromRay reports it off the screen, the game gets no aim ray and no
// laser is drawn.  Held, the laser is as opaque as the squeeze.
void setPointerGrip(float squeeze);
// Whether `dir` holds the game's files (sys/fst.bin and files/), and if so
// whether they are converted for the port (tools/cook/cook.py); *outdated:
// converted by an older converter, without the data it now also takes from
// main.dol (sys/ErrorMessageArchive.arc and two tables); *unknown: converted,
// but the files of no disc the port knows (port_dvd_identify).
bool isGameFolder(const std::string& dir, bool* ready, bool* outdated = nullptr, bool* unknown = nullptr);

// The setup screen (vr_setup.cpp), shown instead of the game while its files
// are missing.  setupStart opens it (after vr::init) and searches the app's
// own folder `appDir` (and, with all files access, the headset's storage);
// `tried` is the folder the app looked in.
void setupStart(const std::string& appDir, const std::string& tried);
bool setupActive();
// Whether the app may read all files (Android's all files access); a change
// starts a new search.
void setupSetStorageAccess(bool granted);
// Pointer input, as settingsPointer: the distance to the panel along the
// ray while it is on it, 0 otherwise.
float setupPointer(xm::Vec3 origin, xm::Vec3 dir, bool clickDown);
bool setupTakeTick();
// The folder the player chose (once): the screen closes, the caller boots
// the game from it.
bool setupTakeChoice(std::string* folder);
// True once after the player asked for all files access on the screen: the
// caller opens Android's settings page for it.
bool setupTakeAccessRequest();
// The screen as a UI layer, and drawn into the eye images without them.
void setupLayerSize(int* width, int* height);
UiLayer setupLayer();
void setupDrawLayer();
void setupDraw(const xm::Mat4& viewProj);

}  // namespace vr
