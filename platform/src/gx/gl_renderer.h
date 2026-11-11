// Render-thread half of the renderer: turns recorded frames into GLES 3.2
// draws.  A frame is prepared once (uploads, programs, per-draw state) and
// can then be executed any number of times: per eye, per display refresh,
// or once for a flat view.
#pragma once

#include <GLES3/gl32.h>

#include <memory>

#include "gx_record.h"

namespace gpu {

// An "EFB": color + depth-stencil textures the game's draws render into.
// With two layers (multiview, a layer per eye) the textures are 2D arrays,
// `fbo` renders to both layers at once and layerFbo[n] reads layer n.
// With samples (MSAA), `fbo` renders multisampled and the textures hold the
// resolved picture; layerFbo[0] of a single layer then reads them
// (readFbo()).  Where the GPU renders to a texture multisampled
// (EXT_multisampled_render_to_texture, OVR_multiview_multisampled_render_
// to_texture) the samples live in tile memory and are resolved into the
// textures as each render pass ends.  Otherwise (desktop GPUs without it)
// `fbo` has multisampled renderbuffers of its own, and the renderer
// resolves them into the textures (layerFbo[0]) before anything reads them.
struct EfbTarget {
    GLuint fbo = 0, color = 0, depth = 0;
    int width = 0, height = 0;
    int layers = 1;
    GLuint layerFbo[2] = {0, 0};
    int samples = 0;  // 0: single-sampled
    // Rendering to the textures multisampled: the Quest 3's driver never
    // resolves a pass that resumes such a framebuffer after a break for the
    // GPU's readers (sampling, the compositor), so after a break (an EFB
    // copy, another target bound) the frame goes on through ssFbo, a
    // single-sampled framebuffer of the same textures.  msaaPass: 0 the
    // multisampled pass since the frame's clear is open, 1 broken.  Even so
    // the GPU's readers never saw what was drawn after the break (only a
    // read back through the CPU made them, stalling the frame loop): a
    // frame that draws after a break goes single-sampled from its start.
    GLuint ssFbo = 0;
    int msaaPass = 0;
    bool msaaOff = false;  // this frame single-sampled throughout (it draws after a break)
    GLuint msColor = 0, msDepth = 0;  // the explicit multisampled renderbuffers (0: none)
    bool foveated = false;  // GL_QCOM_texture_foveated enabled on the color texture (once a texture)
    // An external target (createExternalTarget): its color is a texture of
    // someone else's (attachColor), of texW x texH, and the target is its
    // lower left width x height; its depth is its own, of texW x texH.
    bool external = false;
    int texW = 0, texH = 0;
    // A part target: its texture (texW x texH) holds only the part of a
    // width x height picture whose lower left is at (originX, originY).
    int originX = 0, originY = 0;
    int texWidth() const { return texW ? texW : width; }
    int texHeight() const { return texH ? texH : height; }
    // A framebuffer reading the (resolved) textures of layer n.
    GLuint readFbo(int n = 0) const { return layerFbo[n] ? layerFbo[n] : fbo; }
};

// The frame's main 3D camera as recorded by the game (CMD_CAMERA).
struct CameraInfo {
    bool valid = false;
    float view[12];   // world -> view, 3x4 rows
    float pos[3];     // camera position (world)
    float watch[3];   // point the camera looks at (usually the player)
    float up[3];      // camera up vector
    float watchUp[3]; // up (anti-gravity) at the watch point
    float fovy;       // degrees
    uint32_t flags;   // PORT_GX_CAMERA_* hints
    uint32_t flags2 = 0;  // PORT_GX_CAMERA2_* hints (word 73)
    uint32_t stageKey = 0;  // the stage (a hash of its name; word 74)
    float aspect;     // width / height of the game's projection
    float player[3];  // player centre (world), with PORT_GX_CAMERA_PLAYER
    float playerUp[3];  // against the player's gravity (world); zero while it has none
    float groundRadius = 0.0f;  // the gravity field's radius of curvature at the player (game units); 0: flat or none
    float towerPoint[3] = {0, 0, 0};  // with PORT_GX_CAMERA_TOWER: a point on the structure's axis (world); with _FIXED_VIEW: the eye
    float towerAxis[3] = {0, 1, 0};   // and the axis; with PORT_GX_CAMERA_FIXED_VIEW: the point to face
    float playerFront[3] = {0, 0, 0};  // Mario's facing (world), with PORT_GX_CAMERA_PLAYER
    float recentres = 0.0f;           // the player's requests for the view behind Mario so far (C)
    float planet[5] = {0, 0, 0, 0, 0};  // the small planet view's settings here (words 47-51; 0: the global)
    float zoom = 0.0f;                  // the VR view's distance here, of the global one (word 52; 0: the global)
    float offset[3] = {0, 0, 0};        // the VR view moved here, metres (words 53-55)
    float turn = 0.0f, tilt = 0.0f;     // its facing turned and tilted here, degrees (56, 57)
    float world = 0.0f;                 // its world size here, of the global one (58; 0: the global)
    float pose[14] = {};                // with PORT_GX_CAMERA_POSE: the view held (words 59-72)
    float heldUp[3] = {0, 1, 0};      // with PORT_GX_CAMERA_FIXED_VIEW or _LEVEL: the up to hold (the room's or zone's, not Mario's)
};

// A talk balloon of the frame (CMD_BALLOON): the point it speaks from
// (world) and its rectangle on the screen (fractions from the top left:
// left, top, right, bottom).  Its draws go to the balloon target, when set.
struct BalloonInfo {
    float anchor[3];
    float rect[4];
    int at;  // PORT_GX_BALLOON_AT_*: hung from the anchor, or from the pointing controller
};
// Talk balloons the renderer can take out of the HUD at once.
const int kMaxBalloons = 8;

// How draws between the HUD markers are handled.
enum class HudMode {
    Inline,  // drawn into the EFB like everything else
    Target,  // drawn into the separate HUD target (premultiplied alpha)
    Skip,    // not drawn (the HUD was rendered for another eye)
};

// VR camera for perspective 3D draws (row-major 4x4 matrices).
struct EyeView {
    float view[16];  // game view space -> eye space (head tracking, IPD, world scale)
    float proj[16];  // eye space -> GL clip space
    // Cutaway: 3D geometry inside a cone from the eye to `focus` (eye space,
    // metres; w > 0 enables it) and inside a sphere around the eye is
    // dithered out, so walls never hide the player.  cut = radius at the eye,
    // radius at the focus, distance before the focus where the cut ends,
    // radius of the sphere around the eye.
    float focus[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float cut[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    // The eye's position in game view space: lights the game puts on its
    // camera (view space origin) are lit from here instead.
    float eyePos[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    int index = 0;  // 0 = left, 1 = right: each eye keeps its own EFB copies
    // One picture of a stereo pair of the flat view instead (view, proj and
    // the cutaway are not used): the frame is replayed with the game's own
    // camera, viewports and projection, and the 3D draws a VR eye would take
    // are shifted sideways in clip space by
    //   stereo[0] * min(stereo[1] - w, stereo[2] * w)
    // with w the depth in front of the camera (game units).  stereo[0]: the
    // shift of the farthest things, in half screen widths, positive for the
    // left picture and negative for the right one; stereo[1]: the depth
    // that lands where it does without the shift (the screen's own depth to
    // the two eyes); stereo[2]: how many times farther than the farthest
    // things the nearest ones may shift the other way; stereo[3]: the shift
    // of the draws between the HUD markers, in half screen widths (positive
    // for the left picture: the HUD floats before the screen).
    // pointer[0]: the shift of the pointer's 2D cursor (the draws between
    // the pointer markers) while it points into the scene: that of the point
    // under it; pointer[1]: nonzero while it points at menus instead, and
    // goes with the HUD.
    bool flatStereo = false;
    float stereo[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float pointer[2] = {0.0f, 0.0f};
    // SpaceWarp: with a target here, draws between the player markers leave
    // 1 in the stencil buffer where they write depth (other draws 0), and at
    // the scene depth marker the depth and stencil are copied into the
    // target (a depth-stencil target of any size, see createDepthTarget).
    EfbTarget* depthSnapshot = nullptr;
};

// Ways the VR eyes avoid breaking their render pass for an EFB copy (each
// such break stores both eyes' color and depth and loads them back, ~0.7 ms
// at the usual resolution).  On by default; switches on the dev panel.
//  - Mario's shadow outline (PORT_GX_MARK_SHADOW_STRIP_*) is drawn and
//    copied in a small target of its own before the eyes' pass starts.
//  - The alpha copy his shadow's darkening reads back pixel for pixel
//    (PORT_GX_MARK_FETCH_*) is left out: the draw reads the framebuffer
//    (GL_EXT_shader_framebuffer_fetch, where the GPU has it).
void setShadowPrepass(bool on);
// Mario left out of the VR eyes (the first-person view: he is where you stand).
void setHidePlayer(bool on);
void setShadowFetch(bool on);
// VR eyes: the opaque draws' depth first, in a depth-only pass over each
// stretch of the frame between EFB copies, so the eyes' pass shades each
// pixel about once (the same picture: only draws that would have been
// covered fail).  PETARI_PREPASS=0|1 overrides.
void setDepthPrepass(bool on);
// VR eyes: the game's frame-start clear quad (MainLoopFramework::clearEfb,
// depth from a Z texture) becomes a colour clear (the eyes' own clear set
// the depth).  PETARI_CLEARQUAD=0|1 overrides.
void setClearQuadFix(bool on);
bool depthPrepass();
bool clearQuadFix();
// Mario's shadow outline apart (setShadowPrepass) in a target covering the
// whole frame from its lower left corner instead of just what it copies: no
// draw of it then has a negative viewport origin (a headset diagnosis).
void setShadowStripFull(bool on);
// The next VR eye render dumps its EFB copies and Mario's shadow outline
// target (layer 0 of each, colour and alpha apart) as PNGs into `dir`
// (the Dev tab's "Dump the shadow's copies", for a headset diagnosis).
void requestEyeCopyDump(const char* dir);
bool shadowFetchSupported();
// The headset's visibility mask (XR_KHR_visibility_mask): `count` vertices
// (x, y in the eye's clip space, three a triangle) the lenses hide in eye
// `eye`'s view, written at the nearest depth into the VR eyes' EFB so
// nothing is shaded there; setEyeMaskOn switches it (off by default).
// The renderer's thread.
void setEyeMask(int eye, const float* xy, int count);
void setEyeMaskOn(bool on);

class Renderer {
public:
    bool init();
    // layers = 2: a multiview target (see multiviewSupported()).  samples:
    // MSAA (2 or 4; 0 for none), as far as msaaSamples() allows.
    // `foveate`: the color texture gets GL_QCOM_texture_foveated's feature
    // bits as its storage is made, before it is attached anywhere (set
    // later the driver took them but ignored the parameters); setFoveation
    // then sets where and how strongly.
    EfbTarget createTarget(int width, int height, int layers = 1, int samples = 0, bool foveate = false);
    // The samples a target of `layers` gets when `wanted` are asked for: 0
    // (no MSAA) where the GPU can't, else at most its maximum.
    int msaaSamples(int wanted, int layers) const;
    // Depth-stencil only (no color), sampled with nearest filtering.
    EfbTarget createDepthTarget(int width, int height);
    // A target rendering into textures of someone else's (the OpenXR eye
    // images): depth and framebuffers of texW x texH; attachColor then sets
    // the color texture (GL_TEXTURE_2D_ARRAY with `layers` = 2, else
    // GL_TEXTURE_2D) and setting width/height the part of it rendered (its
    // lower left).  destroyTarget leaves the color texture alone.
    EfbTarget createExternalTarget(int texW, int texH, int layers, int samples);
    bool attachColor(EfbTarget& t, GLuint texture);
    void destroyTarget(EfbTarget& t);
    // Fixed foveated rendering for a target (GL_QCOM_texture_foveated):
    // resolution falls off away from the focal point (normalized device
    // coordinates) at the given gain.  Returns false if unsupported.
    bool setFoveation(EfbTarget& t, float focalX, float focalY, float gain, float foveaArea);
    // The same with a focal point for each layer (`focalX`/`focalY` hold
    // t.layers values).  A gain of 0 renders everything at full resolution.
    bool setFoveation(EfbTarget& t, const float* focalX, const float* focalY, float gain, float foveaArea);

    // Makes `frame` the frame to render, preparing it on this thread if it
    // is new.
    void setFrame(std::shared_ptr<const Frame> frame);
    // Asks the preparation thread for the newest recorded frame and switches
    // to the most recently prepared one.  Returns true if the frame changed.
    bool update();
    // While set, update() keeps the current frame when it has a camera and
    // the newest has none (a scene loading): the frame stays on screen to
    // fade out over, and heldForCamera() is true until a frame with a
    // camera arrives (or the hold is lifted).
    void setHoldForCamera(bool hold);
    bool heldForCamera() const;
    // While set, a held frame without a camera is taken after all when it
    // is marked PORT_GX_MARK_HUD_OVER_BLACK (the lives left after a miss,
    // over the black of the scene change).
    void setTakeHudOverBlack(bool take);
    // The current frame is marked PORT_GX_MARK_HUD_OVER_BLACK.
    bool hudOverBlack() const;
    bool hasFrame() const;
    // The current frame is blank: nothing drawn at all.
    bool frameBlank() const;
    uint64_t frameNumber() const;

    // Replays the current frame into `efb`.  With `eye`, the perspective 3D
    // draws after the frame's camera use the VR camera (or, with
    // eye->flatStereo, the game's camera shifted for a stereo pair).
    void render(EfbTarget& efb, const EyeView* eye, EfbTarget* hud, HudMode hudMode = HudMode::Inline);
    // Both VR eyes in one pass (GL_OVR_multiview2) into a two-layer target:
    // layer n is what render() with eyes[n] draws, the HUD goes to `hud` as
    // for the left eye (HudMode::Target), and each eye's depthSnapshot is
    // filled from its layer.  Returns false, rendering nothing, until the
    // frame's multiview programs are compiled (they are queued for the
    // compile thread) or when the frame can't go through multiview (EFB
    // copies in its HUD); the caller then renders the eyes one by one.
    bool renderStereo(EfbTarget& efb, const EyeView eyes[2], EfbTarget* hud);
    bool multiviewSupported() const;
    // Whether the last render() reached the scene depth marker and filled
    // eye->depthSnapshot.
    bool snapshotTaken() const;
    // Draws the last render() sent to the HUD target (0: it stayed clear).
    int hudDrawCount() const;
    // Draws after the frame's last closed wipe (MARK_WIPE) in the last
    // render that drew the HUD (-1: no closed wipe): the save prompt over a
    // fade to black.  In HudMode::Target the HUD drawn before the wipe is
    // erased (it is under it).
    int drawsOverWipe() const;

    // Camera recorded in the current frame (valid = false if none).
    const CameraInfo& camera() const;
    // Talk balloons recorded in the current frame.
    const std::vector<BalloonInfo>& balloons() const;
    // Where the HUD's talk balloons go (HudMode::Target only): the frame's
    // k-th balloon into targets[k], any beyond `count` (at most
    // kMaxBalloons; none: count 0) into the HUD with the rest.  And how many
    // draws the last render() sent to each.
    void setBalloonTargets(EfbTarget* const* targets, int count);
    int balloonDrawCount(int slot) const;

    // Texture holding the last EFB->XFB copy of the most recent render().
    GLuint xfbTexture() const { return mXfbTex; }
    int xfbWidth() const { return mXfbWidth; }
    int xfbHeight() const { return mXfbHeight; }

    struct Impl;

private:
    GLuint mXfbTex = 0;
    int mXfbWidth = 0, mXfbHeight = 0;
};

Renderer& renderer();

// File for linked shader program binaries (set before Renderer::init).
void setShaderCachePath(const char* path);

// Debug: stop replaying after this many draws (-1 = all).  Initialized from
// PETARI_GLSTOP.
extern int gDebugStopAfterDraws;
// Render-pass hygiene for the tiler (lazy binds and HUD clear, depth
// dropped once dead, whole-target clears, the VR eyes' closing Z clear left
// out).  On unless PETARI_NO_PASSOPT; tests compare against it off.
extern bool gPassHygiene;
// Tests (PETARI_MV_AB=shadow): the copies setShadowPrepass and setShadowFetch
// leave out are made where recorded, and the draws sample them.
extern bool gCopiesAsRecorded;
// Tests (PETARI_SNAP_BLIT=1, PETARI_MV_AB=snap): SpaceWarp's depth snapshot by
// a blit, as it was, instead of its two passes.
extern bool gSnapshotBlit;
// MSAA eye targets draw the frame's sky before the first EFB copy when that
// comes before it (see execute()).  On unless PETARI_SKY_FIRST=0;
// PETARI_SKY_FIRST=1 does it without MSAA too (tests: no change).
extern bool gSkyFirst;

}  // namespace gpu
