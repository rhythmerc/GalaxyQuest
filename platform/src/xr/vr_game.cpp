// Presents the game in the headset.
//
// Frames with a 3D camera (gameplay) are rendered per eye through the VR rig
// (vr_rig.h): the game world is placed around the player at a reduced scale, and the
// HUD (the draws between the HUD markers) is rendered once into its own
// target and shown on a panel in front of the player.  Frames without a
// camera (logos, menus, movies) are shown on a virtual screen.
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "../gx/gl_renderer.h"
#include "../gx/gpu.h"
#include "port/port.h"
#include "port/replay.h"
#include "vr_renderer.h"
#include "vr_rig.h"

std::atomic<uint64_t> gPresentedFrames{0};

namespace {

// sRGB-encoded game colors -> linear, so the sRGB swapchain stores them as is.
const char* kCommon = R"(
vec3 toLinear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }
)";

const char* kBlitVs = R"(#version 320 es
out vec2 vUv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vUv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// The composite of the VR view into the eye image.  Its first %s is the
// common code, the second defines sourceColor(): the VR view's colour at the
// pixel (kBlitPlain).
const char* kBlitFs = R"(#version 320 es
precision mediump float;
#ifdef LAYERED
uniform mediump sampler2DArray uTex;  // the multiview eyes, a layer each
uniform int uLayer;
vec4 srcTex(vec2 uv) { return texture(uTex, vec3(uv, float(uLayer))); }
#else
uniform sampler2D uTex;
vec4 srcTex(vec2 uv) { return texture(uTex, uv); }
#endif
uniform float uBrightness;
uniform float uVignette;  // 0 = off .. 1 = strong
uniform vec4 uWipe;       // closed (0..1), kind (0 fade, 1 ring), ring centre uv
uniform vec4 uWipeColor;  // linear colour, w = width / height of the eye
in vec2 vUv;
out vec4 oColor;
%s
%s
void main() {
    vec2 d = vUv * 2.0 - 1.0;
    float edge = smoothstep(0.35, 1.05, length(d));
    float v = 1.0 - uVignette * edge;
    vec3 c = toLinear(sourceColor()) * v;
    if (uWipe.y < 0.5) {
        c = mix(c, uWipeColor.rgb, uWipe.x);
    } else {
        // A ring closing on its centre (radius in units of the eye's height;
        // 1.6 clears the view from any centre on it).
        float r = (1.0 - uWipe.x) * 1.6;
        float inside = 1.0 - smoothstep(r - 0.015, r, length((vUv - uWipe.zw) * vec2(uWipeColor.w, 1.0)));
        c = mix(uWipeColor.rgb, c, inside);
    }
    oColor = vec4(c * uBrightness, 1.0);
}
)";

const char* kBlitPlain = R"(
vec3 sourceColor() { return srcTex(vUv).rgb; }
)";

// Direct rendering's dim over the eye image (the composite's brightness,
// vignette and wipe, kBlitFs, as a blend over the picture already there):
// dst * alpha + rgb, in linear light (the sRGB image decodes and encodes).
const char* kDimFs = R"(#version 320 es
precision mediump float;
uniform float uBrightness;
uniform float uVignette;
uniform vec4 uWipe;       // as kBlitFs
uniform vec4 uWipeColor;
in vec2 vUv;
out vec4 oColor;
%s
void main() {
    vec2 d = vUv * 2.0 - 1.0;
    float v = 1.0 - uVignette * smoothstep(0.35, 1.05, length(d));
    float a = uWipe.x;  // the wipe colour's share
    if (uWipe.y >= 0.5) {
        float r = (1.0 - uWipe.x) * 1.6;
        a = smoothstep(r - 0.015, r, length((vUv - uWipe.zw) * vec2(uWipeColor.w, 1.0)));
    }
    oColor = vec4(uWipeColor.rgb * a * uBrightness, v * (1.0 - a) * uBrightness);
}
)";

const char* kQuadVs = R"(#version 320 es
uniform mat4 uMvp;
out vec2 vUv;
void main() {
    vec2 p = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    vUv = vec2(p.x, p.y);
    gl_Position = uMvp * vec4(p - 0.5, 0.0, 1.0);
}
)";

// Premultiplied texture: color is scaled by coverage, so decode after
// un-premultiplying.
const char* kQuadFs = R"(#version 320 es
precision mediump float;
uniform sampler2D uTex;
uniform float uOpaque;
uniform float uBrightness;
uniform float uAlpha;
in vec2 vUv;
out vec4 oColor;
%s
void main() {
    vec4 c = texture(uTex, vUv);
    float a = mix(c.a, 1.0, uOpaque);
    vec3 straight = a > 0.0 ? c.rgb / max(a, 1e-4) : vec3(0.0);
    a *= uAlpha;
    oColor = vec4(toLinear(clamp(straight, 0.0, 1.0)) * a * uBrightness, a);
}
)";

// A UI layer's image (sRGB texture: sampling gives linear, premultiplied
// colour) composited the way the runtime does, for the headless simulator.
const char* kLayerFs = R"(#version 320 es
precision mediump float;
uniform sampler2D uTex;
uniform vec2 uUvScale;  // the part of the image used
in vec2 vUv;
out vec4 oColor;
%s
void main() { oColor = texture(uTex, vUv * uUvScale); }
)";

const char* kLaserVs = R"(#version 320 es
uniform mat4 uMvp;
uniform vec3 uCorners[4];
out vec2 vUv;
void main() {
    vUv = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    gl_Position = uMvp * vec4(uCorners[gl_VertexID], 1.0);
}
)";

// uShape 0: beam (fades along its length), 1: round reticle, 2: the skip
// indicator (uRing: fill 0..1, spinner head in turns or < 0 for none, flash
// 0..1).
const char* kLaserFs = R"(#version 320 es
precision mediump float;
uniform vec4 uColor;
uniform int uShape;
uniform vec3 uRing;
in vec2 vUv;
out vec4 oColor;
%s
// Right-pointing triangle: back edge at x = -w, apex at x = w, half-height h.
float triangle(vec2 p, float w, float h) {
    vec2 n = vec2(h, 2.0 * w) / length(vec2(h, 2.0 * w));
    return max(-w - p.x, dot(vec2(p.x - w, abs(p.y)), n));
}
void main() {
    if (uShape == 2) {
        // Premultiplied layers: a dark disc, the ring (a dim track, filled
        // clockwise from the top), a fast-forward glyph.
        vec2 q = vUv * 2.0 - 1.0;
        float r = length(q);
        float px = fwidth(r);
        vec4 c = vec4(0.0, 0.0, 0.0, 0.5 * (1.0 - smoothstep(1.0 - px, 1.0, r)));
        float band = smoothstep(0.7 - px, 0.7, r) * (1.0 - smoothstep(0.9 - px, 0.9, r));
        float turn = fract(atan(q.x, q.y) / 6.2831853 + 1.0);
        float lit;
        if (uRing.y < 0.0) {
            lit = uRing.x >= 1.0 ? 1.0 : uRing.x <= 0.0 ? 0.0 : smoothstep(turn - 0.008, turn + 0.008, uRing.x);
        } else {
            lit = max(0.0, 1.0 - fract(uRing.y - turn) / 0.45);  // a head and its fading tail
        }
        vec3 ringColor = mix(mix(vec3(0.85), vec3(1.0, 0.82, 0.25), lit), vec3(1.0), uRing.z);
        float ringA = band * mix(0.3, 1.0, max(lit, uRing.z));
        c = vec4(ringColor * ringA, ringA) + c * (1.0 - ringA);
        float g = min(triangle(q - vec2(-0.16, 0.0), 0.17, 0.32), triangle(q - vec2(0.16, 0.0), 0.17, 0.32));
        float glyphA = 0.95 * (1.0 - smoothstep(-px, px, g));
        c = vec4(vec3(glyphA), glyphA) + c * (1.0 - glyphA);
        c *= uColor.a;
        oColor = vec4(toLinear(c.rgb / max(c.a, 1e-4)) * c.a, c.a);
        return;
    }
    float a;
    if (uShape == 0) {
        a = (1.0 - abs(vUv.x * 2.0 - 1.0)) * mix(0.9, 0.15, vUv.y);
    } else {
        float d = length(vUv * 2.0 - 1.0);
        a = smoothstep(1.0, 0.7, d) * (0.55 + 0.45 * smoothstep(0.5, 0.8, d));
    }
    a *= uColor.a;
    oColor = vec4(toLinear(uColor.rgb) * a, a);
}
)";

// SpaceWarp motion vectors (see renderMotion): this frame's normalized
// device coordinates minus the last frame's, for the point seen at each
// pixel.  Full-screen: the point comes from the scene's depth (or a fixed
// depth); w carries a tag for debug views (0 world, 1 player, 0.5 fixed in
// the room).
const char* kMotionFs = R"(#version 320 es
precision highp float;
uniform highp sampler2D uDepth;
uniform mat4 uCurToPrev;       // this frame's NDC -> the last frame's clip space
uniform float uDepthOverride;  // >= 0: this depth everywhere
uniform float uMaxDepth;
uniform float uTag;
in vec2 vUv;
layout(location = 0) out vec4 oMotion;
void main() {
    float d = uDepthOverride >= 0.0 ? uDepthOverride : texture(uDepth, vUv).r;
    d = min(d, uMaxDepth);
    vec4 cur = vec4(vUv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    vec4 prev = uCurToPrev * cur;
    oMotion = vec4(prev.w > 1e-6 ? cur.xyz - prev.xyz / prev.w : vec3(0.0), uTag);
    gl_FragDepth = d;
}
)";

// A panel's motion vectors (with kQuadVs), where its texture is opaque
// enough (uAlphaMin < 0: everywhere); depth from the panel itself.
const char* kMotionQuadFs = R"(#version 320 es
precision highp float;
uniform sampler2D uTex;
uniform float uAlphaMin;
uniform mat4 uCurToPrev;
uniform vec2 uInvSize;  // 1 / motion image size
uniform float uTag;
in vec2 vUv;
layout(location = 0) out vec4 oMotion;
void main() {
    if (uAlphaMin >= 0.0 && texture(uTex, vUv).a < uAlphaMin) discard;
    vec4 cur = vec4(gl_FragCoord.xy * uInvSize * 2.0 - 1.0, gl_FragCoord.z * 2.0 - 1.0, 1.0);
    vec4 prev = uCurToPrev * cur;
    oMotion = vec4(prev.w > 1e-6 ? cur.xyz - prev.xyz / prev.w : vec3(0.0), uTag);
}
)";

GLuint sQuadProgram, sLaserProgram, sLayerProgram, sVao;
GLint sLayerTex, sLayerMvp, sLayerUvScale;
// The composite program.
struct BlitProgram {
    GLuint program = 0;
    GLint tex, brightness, vignette, wipe, wipeColor, layer;
};
BlitProgram sBlit;
BlitProgram sBlitLayered;  // the same from a layer of the multiview eyes

// Multiview (GL_OVR_multiview2): both eyes of the VR view in one replay,
// into the layers of sEyes (prepareEyes); renderEye then only composites its
// layer.  PETARI_MULTIVIEW=0 turns it off.
bool sMultiview = false;
bool sMultiviewDecided = false;  // on the first frame: the renderer may start after vr::init
BlitProgram linkBlit(const char* source, bool layered);
// Direct rendering (setEyeImage): the multiview pass into the eye image.
bool sDirectOk = false;       // decided with multiview: sRGB write control and decode skipping, PETARI_DIRECT
GLuint sDirectTex = 0;        // this frame's eye image
int sDirectTexW = 0, sDirectTexH = 0;
bool sDirectDone = false;     // prepareEyes drew into it
std::vector<GLuint> sDirectRaw;  // eye images set to read their bytes as they are (no sRGB decode)
int sDirectFrames = 0;        // since the last log
GLuint sDimProgram = 0;
GLint sDimBrightness, sDimVignette, sDimWipe, sDimWipeColor;

void decideMultiview() {
    if (sMultiviewDecided) return;
    sMultiviewDecided = true;
    sMultiview = gpu::renderer().multiviewSupported() && !(getenv("PETARI_MULTIVIEW") && !strcmp(getenv("PETARI_MULTIVIEW"), "0"));
    if (sMultiview) {
        sBlitLayered = linkBlit(kBlitPlain, true);
    }
    port_log("vr: multiview %s", sMultiview ? "on" : "off");
    // Direct rendering writes the game's sRGB-encoded colours into the
    // sRGB eye image as they are (its blending is the console's, on the
    // encoded values), and the EFB copies read them back the same way.
    bool writeControl = false, decodeSkip = false;
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++) {
        const char* e = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (!e) continue;
        writeControl = writeControl || !strcmp(e, "GL_EXT_sRGB_write_control");
        decodeSkip = decodeSkip || !strcmp(e, "GL_EXT_texture_sRGB_decode");
    }
    const char* env = getenv("PETARI_DIRECT");
    sDirectOk = sMultiview && writeControl && decodeSkip && !(env && !strcmp(env, "0"));
    port_log("vr: direct rendering %s (sRGB write control %d, decode skip %d)", sDirectOk ? "on" : "off", writeControl, decodeSkip);
}
bool sStereoDone = false;  // prepareEyes drew this frame's eyes
int sStereoFrames = 0, sStereoFallbacks = 0;  // since the last log
GLint sLaserMvp, sLaserCorners, sLaserColor, sLaserShape, sLaserRing;
GLuint sMotionProgram, sMotionQuadProgram, sMotionFbo;
GLint sMotionDepth, sMotionMatrix, sMotionDepthOverride, sMotionMaxDepth, sMotionTag;
GLint sMotionQuadTex, sMotionQuadMvp, sMotionQuadAlphaMin, sMotionQuadMatrix, sMotionQuadInvSize, sMotionQuadTag;

// Pointer ray from the last input update (stage space).
std::atomic<int> sPointerInWorld{0};
bool sAimValid = false;
bool sAimOnPanel = false;  // the ray is on one of the VR layer's own panels (settings, setup)
xm::Vec3 sAimOrigin{0, 0, 0}, sAimDir{0, 0, -1};
// Screen wipe reported by the game (see port_vr_wipe).
std::mutex sWipeLock;
int sWipeKind = 0;
float sWipeClosed = 0.0f;
unsigned int sWipeRgb = 0;
uint64_t sWipeFrame = 0;  // game frame that drew the wipe
std::atomic<int> sVrViewShown{0};
float sWipeDim = 0.0f;  // how far the current eye's wipe has closed (panel, laser)

// The wipe on the frame being shown: it holds while no newer frame arrives
// (the game draws nothing while it loads behind a closed wipe).
void currentWipe(int* kind, float* closed, unsigned int* rgb) {
    uint64_t shown = gpu::renderer().frameNumber();
    std::lock_guard<std::mutex> lock(sWipeLock);
    bool fresh = shown <= sWipeFrame;
    // A wipe no longer drawn is none at all: the last ring's kind kept the
    // composite's ring on (closed 0, round Mario), black past it once he was
    // well off to the side of the view (the head turned).
    *kind = fresh ? sWipeKind : 0;
    *closed = fresh ? sWipeClosed : 0.0f;
    *rgb = sWipeRgb;
}

// Pointer touches reported by the game (see port_vr_pointer_touched).
std::atomic<int64_t> sTouchPulseAt{0};  // start of the latest pulse
std::atomic<int64_t> sTouchTaken{0};    // pulse last handed to takePointerTouch
std::atomic<uint64_t> sLastTouchId{0};
std::atomic<int64_t> sLastTouchSeen{0};
float sAimLength = 1.0f;
// How far the pointer reaches into the world (game units), reported by the
// game each frame (see port_vr_pointer_reach).
std::atomic<float> sReachWorld{0.0f};
std::atomic<int64_t> sReachAt{0};
GLint sQuadTex, sQuadMvp, sQuadOpaque, sQuadBrightness, sQuadAlpha;

// Fade through black when the presentation changes (virtual screen <->
// VR view) or the rig jumps, so the world never switches under the player.
const float kFadeHalf = 0.2f;  // seconds out, then the same back in
float sFade = 0.0f;            // 0 = fully visible, 1 = black
float sVignette = 0.0f;        // current comfort vignette strength
bool sFadingOut = false;
bool sShownVrMode = false;     // presentation currently on screen

// Hold-A-to-skip indicator (cutscene_skip.cpp): a ring at the lower right of
// the view that fills while A is held, spins while a cutscene is
// fast-forwarded (the view dimmed to black meanwhile), and pops once the
// skip is done.
float sSkipFill = 0.0f;   // shown fill: drains back when A is let go early
float sSkipAlpha = 0.0f;
float sSkipPop = -1.0f;   // 0..1 while popping after a skip, < 0 otherwise
float sSkipSpin = 0.0f;   // spinner head, turns
float sSkipDim = 0.0f;    // view darkened while fast-forwarding
bool sSkipForwarding = false;
unsigned sSkipsSeen = 0;

// Brightness of what is drawn over the view (panels, laser).
// The HUD drew over the frame's closed wipe (the save prompt on returning
// from a galaxy): the panels and the laser stay lit, the world dark.
bool sHudOverWipe = false;
// The black of a scene change with the load's own 2D shown over it on the
// HUD panel (PORT_GX_MARK_HUD_OVER_BLACK: the lives left after a miss): the
// frame has no camera, the eyes stay black, the HUD panel stays lit.
bool sHudOverBlack = false;
// Faded fully to black: the virtual screen is not shown at all (a black
// rectangle in the dark otherwise).
bool fadedOut() { return sFade >= 0.999f; }
float overlayBrightness() {
    if (sHudOverBlack) return 1.0f - sSkipDim;
    return (1.0f - sFade) * (1.0f - (sHudOverWipe ? 0.0f : sWipeDim)) * (1.0f - sSkipDim);
}

gpu::EfbTarget sEye[2], sHud, sFlat;
// World-space talk balloons (and the talk prompt): the renderer draws the
// frame's first few balloons each into a target of its own instead of the
// HUD, and the VR view shows the part each covers (crop: left, top, right,
// bottom, fractions from the top left) as a panel at its speaker, turned to
// the player (kBalloonLayer + k).
struct BalloonPanel {
    gpu::EfbTarget target;
    float crop[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    bool shown = false;  // the panel has a balloon this frame
    bool fresh = false;  // drawn since the layer last took it
    xm::Vec3 pos{0.0f, 0.0f, 0.0f};
    xm::Quat rot{0.0f, 0.0f, 0.0f, 1.0f};
    float w = 0.0f, h = 0.0f;
};
static_assert(vr::kBalloonLayerCount == gpu::kMaxBalloons, "a layer per balloon target");
BalloonPanel sBalloons[gpu::kMaxBalloons];
gpu::EfbTarget sEyes;  // both eyes as layers (multiview)
gpu::EfbTarget sDirect;  // the eye image's layers (direct rendering; its color is the image's)
bool sVrMode = false;
vr::RigState sRig;
vr::RigParams sRigParams;
// PETARI_CUTTEST: a much wider cutaway, to see it in captures.
bool sCutawayTest = false;
// Comfort settings (see vr::loadSettings).
bool sCutawayOn = true;
bool sEyeDepthKept = false;     // the eye images' depth goes to the compositor (setEyeDepthKept)
int sControllerStyle = 1;      // controllers: the controllers' models, 0 hidden, 1 solid, 2 translucent
// The right grip while playing: the pointer only exists while it is
// squeezed (sGripHeld: past 0.3, until it drops under 0.2), and then the
// laser is as opaque as the squeeze (never fainter than a third).  Menus
// (the game's pointer on its 2D menus) and the VR layer's own panels always
// have the pointer.  sPointerInPlay: the game's pointer is in the world
// (not on menus), from the last pointerFromRay.
std::atomic<float> sGripSqueeze{0.0f};
std::atomic<bool> sGripHeld{false};
std::atomic<bool> sPointerInPlay{false};
// The game may use the pointer: on menus, or in play with the grip held.
bool gamePointerActive() { return !sPointerInPlay.load() || sGripHeld.load(); }
// The pointer's colour (Dev tab): off, the laser's beam is pale blue and its
// reticle pale yellow; on, both take the hue (degrees), saturation and
// brightness chosen, the reticle's default.
bool sPointerTint = false;
// Replays: each session on the headset is recorded (record_replays; see
// port/replay.h and xr_app.cpp's bootGame).
bool sRecordReplays = true;
float sPointerHue = 53.0f, sPointerSat = 0.45f, sPointerValue = 1.0f;
// Writes the beam's colour (beam) or the reticle's to rgb, linear 0..1.
void pointerColor(bool beam, float* rgb) {
    if (!sPointerTint) {
        const float b[3] = {0.75f, 0.9f, 1.0f}, r[3] = {1.0f, 0.95f, 0.55f};
        memcpy(rgb, beam ? b : r, sizeof(b));
        return;
    }
    vr::hsvColor(sPointerHue, sPointerSat, sPointerValue, rgb);
}
float sVignetteStrength = 1.0f;
float sResolution = 1.6f;     // largest eye size, relative to the headset's recommended one
float sRefreshRate = 120.0f;  // requested display refresh rate, Hz
bool sHighClocks = true;      // ask for Meta's SustainedHigh CPU/GPU levels
// Dev: symmetric projection (dev_symmetric_fov): both eyes render the same
// field of view, the union of theirs (xr_app.cpp); from the next start.
bool sSymmetricFov = false;
bool sSpaceWarp = true;       // Application SpaceWarp at 120 Hz
bool sScreenEffects = false;  // the depth of field blur and heat haze in the VR view (port_vr_screen_effects)
// Dev panel switches (see gpu::setShadowPrepass and the others).
// (The shadow outline apart is off by default: with it on, Mario's shadow
// went missing on the Quest, not on the desktop; see docs/CONTROLS.md.)
bool sDevShadowPrepass = true, sDevShadowFetch = true, sDevShadowStripFull = false;
bool sDevDepthPrepass = false, sDevClearQuad = true;  // gpu::setDepthPrepass, gpu::setClearQuadFix
// Dev: the runtime's foveation (XR_FB_foveation) centres on the whole eye
// image, but with dynamic resolution the eye is drawn in its lower left
// corner, so the full-detail area sits up and to the right of the lens
// centre.  On, each frame sets the focal point (and the fovea's size and
// falloff, scaled to the corner) on the eye image itself.
bool sDevFoveaCorner = false;
// Dev: the headset's visibility mask (dev_visibility_mask): what each eye's
// lenses hide, from the runtime in its tangent space (setVisibilityMask),
// plus, with symmetric projection, what lies outside the eye's own field
// of view (setEyeOwnFov), goes to the renderer in the eye's clip space
// (gpu::setEyeMask) so nothing is shaded there.
bool sDevVisibilityMask = false;
bool sGravitySmooth = false;  // gravity changes turned smoothly, never a blink (port_vr_gravity_smooth)
bool sDevFlightFollow = false;  // launch star flights always followed, never shown whole (port_vr_flight_follow)
// A rough first-person view, for fun (the Dev tab's dev_first_person; a
// global switch only, never a place's): life size, Mario's feet on the
// floor under you, the horizon level, the stick going where you look.
bool sDevFirstPerson = false;
bool sFirstPersonShown = false;
xm::Vec3 sFpForward{0, 0, -1};   // the world's direction ahead in the stage (-Z), square to sFpUp
xm::Vec3 sFpUp{0, 1, 0};         // the world's direction up in the stage: against Mario's gravity, eased
xm::Vec3 sFpOrigin{0, 0, 0};     // where Mario's feet are in the stage (the floor under the head as it began)
// v turned by `angle` about the unit `axis`.
xm::Vec3 turnAbout(xm::Vec3 v, xm::Vec3 axis, float angle) {
    float c = cosf(angle), s = sinf(angle);
    return v * c + xm::cross(axis, v) * s + axis * (xm::dot(axis, v) * (1.0f - c));
}
// sFpForward made square to sFpUp again (or any direction square to it).
void squareFpForward() {
    xm::Vec3 f = sFpForward - sFpUp * xm::dot(sFpForward, sFpUp);
    if (xm::length(f) < 1e-3f) f = xm::cross(sFpUp, fabsf(sFpUp.x) < 0.9f ? xm::Vec3{1, 0, 0} : xm::Vec3{0, 0, 1});
    sFpForward = xm::normalize(f);
}
std::vector<float> sMaskTangent[2];  // x, y per vertex, three a triangle
bool sOwnFovKnown[2] = {false, false};
float sOwnFov[2][4];  // tangents: left, right, down, up
// Dev: the vanilla camera (dev_vanilla_camera).  In play the player's head
// is the game camera, as the TV showed it (its turns, scripted shots and
// pitch included), the world at the VR view's world size; the rig is not
// used.  sVanillaShown: this frame was placed so (sWorldFromStage valid).
bool sDevVanilla = false;
bool sVanillaShown = false;
xm::Mat4 sWorldFromStage = xm::Mat4::identity();
float sStageScale = 1.0f / 500.0f;  // metres per game unit this frame
// 2x MSAA on the VR view's eye targets (msaa).  It was off for a while:
// models drawn after an EFB copy vanished on the Quest 3, blamed on the
// multisampled depth not outliving the pass break.  PETARI_MSAA_PROBE shows
// it does, and the current renderer draws correctly with it (2026-11-03).
bool sMsaa = true;
int sMsaaEnv = -1;            // PETARI_MSAA=0|2|4 (read at init): the samples whatever the setting; -1 none
int sMsaaDebug = -1;          // vr::setEyeMsaa (the headless A/B check); -1 none
float sMinScale = 0.8f;       // lowest render scale (min_resolution)
// Fixed foveated rendering on the VR view's eye targets (foveation: 0 off,
// 1 low, 2 medium, 3 high; GL_QCOM_texture_foveated): the GPU renders the
// tiles away from each eye's centre at a fraction of the resolution.
int sFoveation = 2;
bool sGiantScreen = true;     // gameplay on the giant virtual screen (giant_screen; the default at first start)
bool sStereoScreen = false;   // the giant screen's picture as a stereo pair (stereo_screen)
float sStereoDepth = 1.75f;   // how far before the farthest things Mario is drawn, in eye distances (stereo_depth)
float sStereoFar = 0.95f;     // the farthest things' distance apart on the screen, in eye distances (stereo_far)
float sStereoSize = 0.8f;     // each picture's size relative to the screen's single one (stereo_resolution)
float sSkipHold = 1.0f;       // seconds A is held to skip a cutscene (skip_hold)
bool sInvertCamera = true;    // the right stick's turns swapped (invert_camera)
float sSpinShakeStrength = 1.0f;  // controller speed needed to spin, relative to the original 2.5 m/s
// How far the view is pitched up, degrees, on the giant screen and in the
// VR view (screen_tilt, diorama_tilt; xr_app.cpp tilts the app's space).
float sScreenTilt = 0.0f, sVrViewTilt = 0.0f;
// The room around the giant screen instead of the dark (passthrough): the
// eye images are see-through where nothing is drawn, over the headset's
// passthrough layer (xr_app.cpp).
bool sPassthrough = false;       // the setting
bool sPassAvailable = false;     // the headset can show its passthrough
float sPassAmount = 0.0f;        // how far the room is faded in, 0..1
float sSwapchainScale = 0.0f;    // the eye swapchains' size, fixed when they are made
float sRefreshRates[8];          // the display's refresh rates (xr_app.cpp)
int sRefreshRateCount = 0;
bool sFlatFresh = false;      // the virtual screen's picture was drawn since its layer last took it
bool sUiLayers = false;       // the panels with text go out as compositor layers (vr::setUiLayers)
bool sHudFresh = false;       // eye 0 drew the HUD since the HUD layer last took it
int sHudDraws = 0;            // draws in that HUD
float sCutAmount = 0.0f;  // cutaway grown in (1) while the player is hidden
xm::Mat4 sStageFromView = xm::Mat4::identity();
uint64_t sLastFrame = 0;
std::string sSettingsPath;  // petari_vr.ini

// Panels in stage space (the app's space: its origin is the head's position
// when the session started, facing where it faced; see xr_app.cpp).
// The virtual screen (menus, cutscenes): 3.2 m wide 2.6 m away.  The giant
// screen (gameplay from the game's camera): 5.33 m wide (3 m tall),
// screen_distance away; at the default 4.5 m it spans 61 deg, a big TV seen
// from the couch (at 66 deg and 4.6 m the picture filled the view, and
// every swing of the game camera moved most of what the player saw).
float sScreenDistance = 4.5f;
std::string sGamePath;  // game_path
xm::Vec3 screenCenter() { return sGiantScreen ? xm::Vec3{0.0f, 0.0f, -sScreenDistance} : xm::Vec3{0.0f, 0.0f, -2.6f}; }
float screenWidth() { return sGiantScreen ? 5.33f : 3.2f; }
// The HUD panel (menus, pop-ups, the game's HUD): hud_distance metres away,
// as large in the view at any distance, times hud_size (sHudCenter and
// sHudWidth follow both).
const float kHudWidthAt1 = 1.45f;  // metres, 1 m away at hud_size 1
float sHudDistance = 1.0f, sHudSize = 1.0f;
xm::Vec3 sHudCenter{0.0f, -0.08f, -1.0f};
float sHudWidth = kHudWidthAt1;
xm::Mat4 panelModel(xm::Vec3 center, float width, float aspect);
// In the first-person view the HUD follows the head lazily (updateHudFollow):
// turned about the vertical by sHudYaw and moved by sHudShift (stage space).
// Elsewhere both are zero.
float sHudYaw = 0.0f;
xm::Vec3 sHudShift{0, 0, 0};
bool sHudTurning = false, sHudMoving = false;
xm::Quat hudQuat() { return {0.0f, sinf(sHudYaw * 0.5f), 0.0f, cosf(sHudYaw * 0.5f)}; }
xm::Mat4 hudModel(float aspect) {
    return xm::translation(sHudShift) * xm::fromRotation(hudQuat()) * panelModel(sHudCenter, sHudWidth, aspect);
}
// The HUD's lazy follow in the first-person view: once the head has
// turned over kTurnStart from the HUD (about the vertical), the HUD turns
// after it, eased, until it is within kTurnStop; the same for its place
// (kMoveStart, kMoveStop metres), so it stays ahead of you as you turn and
// walk round the room.  Elsewhere it is where it always is.
void updateHudFollow(const vr::FrameInfo& frame, float dt) {
    if (!sFirstPersonShown) {
        sHudYaw = 0.0f;
        sHudShift = {0, 0, 0};
        sHudTurning = sHudMoving = false;
        return;
    }
    const float kTurnStart = 0.52f, kTurnStop = 0.035f;  // rad (30, 2 degrees)
    const float kMoveStart = 0.3f, kMoveStop = 0.03f;    // m
    const float kHalfLife = 0.2f;                        // s
    float k = 1.0f - expf(-dt * 0.6931472f / kHalfLife);
    xm::Vec3 head = (frame.eyes[0].position + frame.eyes[1].position) * 0.5f;
    xm::Vec3 f = xm::rotate(frame.eyes[0].orientation, {0.0f, 0.0f, -1.0f});
    if (f.x * f.x + f.z * f.z > 1e-4f) {  // (not looking straight up or down)
        float d = remainderf(atan2f(-f.x, -f.z) - sHudYaw, 6.2831853f);
        if (fabsf(d) > kTurnStart) sHudTurning = true;
        if (sHudTurning) {
            sHudYaw += d * k;
            if (fabsf(d) < kTurnStop) sHudTurning = false;
        }
    }
    xm::Vec3 to = head - sHudShift;
    if (xm::length(to) > kMoveStart) sHudMoving = true;
    if (sHudMoving) {
        sHudShift = sHudShift + to * k;
        if (xm::length(to) < kMoveStop) sHudMoving = false;
    }
}

// A ray in stage space into the HUD's own space (where the panel is at
// sHudCenter, facing +Z).
void rayToHud(xm::Vec3* o, xm::Vec3* d) {
    xm::Quat c = xm::conj(hudQuat());
    *o = xm::rotate(c, *o - sHudShift);
    *d = xm::rotate(c, *d);
}
void setHudPlace(float distance, float size) {
    sHudDistance = distance;
    sHudSize = size;
    sHudCenter = xm::Vec3{0.0f, -0.08f, -1.0f} * distance;
    sHudWidth = kHudWidthAt1 * distance * size;
}
const float kMenuDepth = 4.0f;  // metres to the point the title / file select camera watches

// ---------------------------------------------------------------------------
// The giant screen in stereoscopic 3D (stereo_screen).  The game frame is
// replayed twice from the game's own camera, once for each eye, with the 3D
// draws shifted sideways by their depth (gpu::EyeView::flatStereo): as from
// two cameras a little apart whose frustums meet at the "convergence" depth.
// What is that far from the camera looks to be on the screen itself, what is
// farther lies behind it as through a window, and what is nearer comes out
// in front.  Each eye is shown its own picture (two layers, or the eye
// images' own panels).
//
// Depth: how far apart the two pictures draw a point, in distances between
// the player's eyes (taken from the two eye poses), is
//     stereo_far - stereo_depth * (Mario's depth / the point's depth)
// positive: behind the screen, negative: before it.  The farthest things
// (the sky) get stereo_far, 0.95: the lines of sight to them are almost
// parallel, as to things at infinity, and more would make the eyes turn
// outwards.  That is as far behind the screen as anything can look, and it
// is little: under a degree between the screen 4.5 m away and infinity.
// With the whole scene behind the screen (stereo_depth about 0.5) the 3D was
// barely there.  So the scene comes out of the screen instead: stereo_depth
// (1.75, the settings panel's "3D depth") is how far before the farthest
// things Mario is drawn.  At 1.75 he stands two metres before the screen and
// the ground before him nearer still: a model of the world reaching out of
// the screen, several times the depth.  The convergence that gives is stereo_depth / stereo_far times
// Mario's depth (or that of what the camera looks at, if nearer); it follows
// the camera smoothly, and jumps when the camera does.  Nothing is drawn more
// than kStereoNear eye distances apart before the screen (2.5: 1.3 m from the
// player with the screen 4.5 m away), whatever comes right up to the camera.
// The HUD (the draws between the HUD markers: counters, text, menus, the
// pointer's cursor) would look wrong on the screen itself, behind the scene
// it covers.  It floats before the screen as a whole, where the ground
// half as far as Mario is drawn (stereo_far - 2 * stereo_depth, when that is
// before the screen).  Everything else drawn flat stays on the screen.
// The pointer's cursor is part of the HUD, but floating there it stopped
// short of the scene it points into (the eyes on what it pointed at saw it
// double).  While it points into the scene it is drawn as far apart as the
// point under it (port_vr_pointer_depth: the game's own ray through the
// cursor against the map), so it lies on what it points at; on menus it
// stays with the HUD.
// Cost: the GPU's time for a frame goes mostly with the pixels drawn, so the
// two pictures are smaller than the single one (stereo_resolution, 0.8:
// 1638x922 for 2048x1152, still about a texel for each display pixel with
// the screen 4.5 m away).  They go into the lower left part of the layers'
// images as they are, and the compositor does the one scaling to the display.
// ---------------------------------------------------------------------------
const float kStereoNear = 2.5f;  // the nearest things' distance apart before the screen, in eye distances
gpu::EfbTarget sFlatPair[2];    // the left and the right eye's picture
bool sFlatRightFresh = false;   // the right one was drawn since its layer last took it
bool sStereoFrame = false;      // the game frame on show is rendered as a stereo pair
bool sStereoShown = false;      // the picture last finished for the screen is a stereo pair
// The screen's 3D pictures (the giant screen's gameplay, a flight on the
// virtual screen) follow the GPU's load as the VR view's eyes do: they are
// drawn smaller while it cannot keep up (the screen's render scale, see
// updateScale).  A smaller single picture goes into sFlatPair[0] and is
// shown through the layer's image rectangle, as a pair's pictures are; menus
// and movies keep the full size (sFlat).
bool sScaledFrame = false;      // the game frame on show is drawn as one smaller picture
bool sScaledShown = false;      // the picture last finished for the screen is one
int sPictureW = 0, sPictureH = 0;  // the size of the pictures last finished in sFlatPair
float sConvergence = 0.0f;      // game units, following the camera
float sStereoShift = 0.0f;      // the farthest things' shift for one eye, in half screen widths
float sStereoHudShift = 0.0f;   // the HUD's, the other way
float sPointerParallax = -1.0f; // the pointer cursor's shift on the scene, in shifts of the farthest things
bool sPointerOnHud = false;     // the pointer is on menus: its cursor goes with the HUD
// The depth of the point under the game's pointer cursor (see
// port_vr_pointer_depth).
std::atomic<float> sPointerDepth{0.0f};
std::atomic<int64_t> sPointerDepthAt{0};

// Once per frame of a stereo pair: the convergence for the frame's camera,
// and the shifts for the distance between the player's eyes.
void updateStereo(const vr::FrameInfo& frame, const gpu::CameraInfo& cam, float dt) {
    auto depth = [&cam](const float* p) { return -(cam.view[8] * p[0] + cam.view[9] * p[1] + cam.view[10] * p[2] + cam.view[11]); };
    float d = depth(cam.watch);
    if (cam.flags & PORT_GX_CAMERA_PLAYER) {
        float player = depth(cam.player);
        if (player > 50.0f) d = d > 50.0f ? fminf(d, player) : player;
    }
    if (!(d > 50.0f)) d = 1500.0f;  // nothing in front of the camera to go by
    float target = fminf(6000.0f, fmaxf(150.0f, d * sStereoDepth / sStereoFar));
    if (!sStereoShown || sConvergence <= 0.0f || target > 2.0f * sConvergence || target < 0.5f * sConvergence) {
        sConvergence = target;  // the first frame, or a cut
    } else {
        sConvergence += (target - sConvergence) * (1.0f - powf(0.5f, dt / 0.4f));
    }
    float ipd = xm::length(frame.eyes[1].position - frame.eyes[0].position);
    ipd = ipd > 0.045f && ipd < 0.08f ? ipd : 0.063f;
    sStereoShift = sStereoFar * ipd / screenWidth();
    sStereoHudShift = fminf(kStereoNear, fmaxf(0.0f, 2.0f * sStereoDepth - sStereoFar)) * ipd / screenWidth();
    // The cursor follows the depth under it quickly, but not in jumps as it
    // crosses an edge.
    float under = port_host_time_ns() - sPointerDepthAt.load() < 250000000 ? sPointerDepth.load() : 0.0f;
    float parallax = under > 1.0f ? fminf(kStereoNear / sStereoFar, fmaxf(-1.0f, sConvergence / under - 1.0f)) : -1.0f;
    sPointerParallax += (parallax - sPointerParallax) * (1.0f - powf(0.5f, dt / 0.05f));
    sPointerOnHud = (cam.flags & PORT_GX_CAMERA_POINTER_UI) != 0;
}

GLuint compile(GLenum type, const char* fmt, bool withCommon) {
    char src[8192];
    if (withCommon) {
        snprintf(src, sizeof(src), fmt, kCommon);
    } else {
        snprintf(src, sizeof(src), "%s", fmt);
    }
    GLuint s = glCreateShader(type);
    const char* p = src;
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        port_fatal("vr shader compile failed: %s", log);
    }
    return s;
}

GLuint link(const char* vs, const char* fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, compile(GL_VERTEX_SHADER, vs, false));
    glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs, true));
    glLinkProgram(p);
    return p;
}

// kBlitFs with `source` as its sourceColor() (the common code goes in when
// compile() formats it).
BlitProgram linkBlit(const char* source, bool layered = false) {
    char fs[8192];
    snprintf(fs, sizeof(fs), kBlitFs, "%s", source);
    std::string text = fs;
    if (layered) text.insert(text.find('\n') + 1, "#define LAYERED\n");
    BlitProgram b;
    b.program = link(kBlitVs, text.c_str());
    b.tex = glGetUniformLocation(b.program, "uTex");
    b.brightness = glGetUniformLocation(b.program, "uBrightness");
    b.vignette = glGetUniformLocation(b.program, "uVignette");
    b.wipe = glGetUniformLocation(b.program, "uWipe");
    b.wipeColor = glGetUniformLocation(b.program, "uWipeColor");
    b.layer = glGetUniformLocation(b.program, "uLayer");
    return b;
}

void ensureTarget(gpu::EfbTarget& t, int w, int h, int layers = 1, int samples = 0, bool foveate = false) {
    samples = gpu::renderer().msaaSamples(samples, layers);
    if (t.width != w || t.height != h || t.layers != layers || t.samples != samples) {
        if (t.fbo) gpu::renderer().destroyTarget(t);
        t = gpu::renderer().createTarget(w, h, layers, samples, foveate);
    }
}

// The VR view's eye targets' MSAA samples (0: none).
int eyeSamples() { return sMsaaDebug >= 0 ? sMsaaDebug : sMsaaEnv >= 0 ? sMsaaEnv : sMsaa ? 2 : 0; }

// Fixed foveation on an eye target (sFoveation): full resolution within an
// ellipse around the centre of each eye's view (its projection's axis, off
// the image's centre on the Quest's canted, asymmetric eyes), falling off
// outside it.  The QCOM density is 1 / max(r^2 gain^2 - area, 1) at a
// distance r (normalized device coordinates) from the focal point: low
// keeps full resolution out to r 0.61, medium 0.47, high 0.35 (the image's
// edge at 1; its corners are outside the lens).  Applied when the target
// is new or the level changed.
bool sFoveationUnsupported = false;
int sFoveationApplied = -1;
void applyFoveation(gpu::EfbTarget& t, const vr::FrameInfo& frame, int firstEye, bool changed) {
    // (Eye targets are made with foveation on, gain 0 at level 0: their
    // parameters are set when new or when the level changes.)
    static gpu::EfbTarget* sDone[3] = {};
    static GLuint sDoneTex[3] = {};
    int slot = &t == &sEyes ? 2 : &t == &sEye[1] ? 1 : 0;
    bool fresh = sDone[slot] != &t || sDoneTex[slot] != t.color;
    if (sFoveationUnsupported || !t.color || (!fresh && !changed) || (!t.foveated && sFoveation == 0)) return;
    sDone[slot] = &t;
    sDoneTex[slot] = t.color;
    static const float kGain[4] = {0.0f, 2.0f, 3.0f, 4.0f};
    static const float kArea[4] = {0.0f, 0.5f, 1.0f, 1.0f};
    float fx[2], fy[2];
    for (int l = 0; l < 2; l++) {
        const xm::Mat4& p = frame.eyes[l < t.layers ? firstEye + l : firstEye].proj;
        fx[l] = fminf(0.5f, fmaxf(-0.5f, -p.m[8]));
        fy[l] = fminf(0.5f, fmaxf(-0.5f, -p.m[9]));
    }
    float gain = kGain[sFoveation], area = kArea[sFoveation];
    // Debug: PETARI_FOVEA="fx,fy,gain,area" for every layer (mapping the
    // GPU's coordinates: where the detail goes).
    if (const char* spec = gpu::debugEnv("PETARI_FOVEA")) {
        float a, b, g, ar;
        if (sscanf(spec, "%f,%f,%f,%f", &a, &b, &g, &ar) == 4) {
            fx[0] = fx[1] = a;
            fy[0] = fy[1] = b;
            gain = g;
            area = ar;
        }
    }
    if (!gpu::renderer().setFoveation(t, fx, fy, gain, area)) {
        sFoveationUnsupported = true;
        port_log("vr: fixed foveation unavailable (GL_QCOM_texture_foveated)");
        return;
    }
    static int sLogged = -1;
    if (sLogged != sFoveation) {
        sLogged = sFoveation;
        port_log("vr: fixed foveation %s (focal %.2f,%.2f / %.2f,%.2f)", sFoveation == 0 ? "off" : sFoveation == 1 ? "low" : sFoveation == 2 ? "medium" : "high",
                 fx[0], fy[0], fx[1], fy[1]);
    }
}

// The talk balloons' panels for this frame (see sBalloons), after eye 0
// drew the HUD.  A balloon's point (the speaker's, where the game hangs the
// balloon) goes through the game camera's view into the stage; the panel's
// bottom edge sits just above it, upright in the room and turned to the
// player.  It looks as big as it did on the HUD panel, whatever the
// speaker's distance, so its text reads the same.  A panel hung from the
// pointing controller (the star bit counter) sits just over it instead,
// a little smaller.
void placeBalloon(BalloonPanel& p, const gpu::BalloonInfo& b, const vr::FrameInfo& frame, const gpu::Renderer& r) {
    float crop[4];
    for (int i = 0; i < 4; i++) crop[i] = fminf(1.0f, fmaxf(0.0f, b.rect[i]));
    if (crop[2] - crop[0] < 0.005f || crop[3] - crop[1] < 0.005f) {
        return;
    }
    xm::Vec3 anchor;
    float panelScale = 0.8f;
    float worldSize = 1.0f;  // diorama_scale for a speaker's balloon (below)
    if (b.at == PORT_GX_BALLOON_AT_POINTER) {
        if (!sAimValid) {
            return;
        }
        static const float sLift = getenv("PETARI_HAND_PANEL_LIFT") ? (float)atof(getenv("PETARI_HAND_PANEL_LIFT")) : 0.04f;
        static const float sScale = getenv("PETARI_HAND_PANEL_SCALE") ? (float)atof(getenv("PETARI_HAND_PANEL_SCALE")) : 0.6f;
        anchor = sAimOrigin + xm::Vec3{0.0f, sLift, 0.0f};
        panelScale = sScale;
    } else {
        xm::Mat4 viewFromWorld = xm::fromRows3x4(r.camera().view);
        anchor = xm::transformPoint(sStageFromView * viewFromWorld, xm::Vec3{b.anchor[0], b.anchor[1], b.anchor[2]});
        if (!(r.camera().flags & PORT_GX_CAMERA_MENU)) worldSize = fmaxf(0.05f, sRigParams.scale * 500.0f);
    }
    memcpy(p.crop, crop, sizeof(crop));
    xm::Vec3 head = (frame.eyes[0].position + frame.eyes[1].position) * 0.5f;
    xm::Vec3 toHead = head - anchor;
    float dist = xm::length(toHead);
    if (dist < 0.05f) {
        return;
    }
    // Its distance as at world size 1.0 limits it, so a larger world (its
    // speakers further away) shows balloons as they look at 1.0, not held
    // at 4 m and smaller.
    float scale = fminf(fmaxf(dist / worldSize, 0.4f), 4.0f) * worldSize / xm::length(sHudCenter) * panelScale;
    p.w = (crop[2] - crop[0]) * kHudWidthAt1 * sHudDistance * scale;  // not with hud_size
    p.h = p.w * ((crop[3] - crop[1]) * p.target.height) / ((crop[2] - crop[0]) * p.target.width);
    xm::Vec3 z = toHead * (1.0f / dist);
    xm::Vec3 x = xm::cross(xm::Vec3{0.0f, 1.0f, 0.0f}, z);
    if (xm::length(x) < 1e-3f) {
        x = xm::Vec3{1.0f, 0.0f, 0.0f};
    }
    x = xm::normalize(x);
    xm::Vec3 y = xm::cross(z, x);
    xm::Mat4 rot = xm::Mat4::identity();
    rot.at(0, 0) = x.x, rot.at(1, 0) = x.y, rot.at(2, 0) = x.z;
    rot.at(0, 1) = y.x, rot.at(1, 1) = y.y, rot.at(2, 1) = y.z;
    rot.at(0, 2) = z.x, rot.at(1, 2) = z.y, rot.at(2, 2) = z.z;
    p.rot = xm::quatFromMatrix(rot);
    p.pos = anchor + y * (0.5f * p.h + 0.01f * scale);
    p.shown = true;
}

void updateBalloon(const vr::FrameInfo& frame, const gpu::Renderer& r) {
    const std::vector<gpu::BalloonInfo>& balloons = r.balloons();
    for (int k = 0; k < gpu::kMaxBalloons; k++) {
        BalloonPanel& p = sBalloons[k];
        p.fresh = true;
        p.shown = false;
        if (k < (int)balloons.size() && r.balloonDrawCount(k) > 0 && r.camera().valid) {
            placeBalloon(p, balloons[k], frame, r);
        }
    }
}

// A panel of the given width (height from the texture aspect) at `center`,
// facing +Z.
xm::Mat4 panelModel(xm::Vec3 center, float width, float aspect) {
    xm::Mat4 m = xm::translation(center);
    xm::Mat4 s = xm::Mat4::identity();
    s.at(0, 0) = width;
    s.at(1, 1) = width / aspect;
    return m * s;
}

void drawQuad(GLuint texture, const xm::Mat4& mvp, bool opaque, float alpha) {
    glUseProgram(sQuadProgram);
    glUniformMatrix4fv(sQuadMvp, 1, GL_FALSE, mvp.m);
    glUniform1f(sQuadOpaque, opaque ? 1.0f : 0.0f);
    glUniform1f(sQuadBrightness, overlayBrightness());
    glUniform1f(sQuadAlpha, alpha);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glBindSampler(0, 0);
    glUniform1i(sQuadTex, 0);
    if (opaque) {
        glDisable(GL_BLEND);
    } else {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
    glBindVertexArray(sVao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
}

void drawPanel(const gpu::EfbTarget& tex, const xm::Mat4& mvp, bool opaque) { drawQuad(tex.color, mvp, opaque, 1.0f); }

// Distance along the ray to the plane of a panel facing +Z (1 m if parallel
// or behind).
float panelDistance(xm::Vec3 o, xm::Vec3 d, xm::Vec3 center) {
    if (fabsf(d.z) < 1e-4f) return 1.0f;
    float t = (center.z - o.z) / d.z;
    return t > 0.0f ? t : 1.0f;
}

// Beam from the right controller to where it points, plus a reticle there.
void drawLaser(const vr::EyeInfo& eye, const xm::Mat4& viewProj) {
    if (!sAimValid || overlayBrightness() <= 0.0f) return;
    // On the giant screen the game's own cursor shows where the controller
    // points, as on a TV: no beam from the controller to it.  The VR layer's
    // own panels have no cursor, so the beam stays for those.
    if (sGiantScreen && !sVrMode && !sAimOnPanel && !vr::setupActive()) return;
    // In play it shows only while the right grip is held (the game has no
    // pointer otherwise), as opaque as the squeeze; menus and the VR layer's
    // own panels always have it.
    float opacity = 1.0f;
    if (sPointerInPlay.load() && !sAimOnPanel && !vr::settingsShown() && !vr::setupActive()) {
        if (!sGripHeld.load()) return;
        opacity = fminf(1.0f, fmaxf(0.35f, (sGripSqueeze.load() - 0.05f) / 0.85f));
    }
    xm::Vec3 p0 = sAimOrigin, p1 = sAimOrigin + sAimDir * sAimLength;
    xm::Vec3 toEye = xm::normalize(eye.position - (p0 + p1) * 0.5f);
    xm::Vec3 across = xm::normalize(xm::cross(sAimDir, toEye));
    // A little wider at the far end, so a beam reaching metres into the
    // world stays visible there.
    xm::Vec3 side = across * 0.0012f, side1 = across * (0.0012f + 0.0008f * sAimLength);
    glUseProgram(sLaserProgram);
    glUniformMatrix4fv(sLaserMvp, 1, GL_FALSE, viewProj.m);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    // Behind the controllers' surfaces (their depth, in the eye image): the
    // beam starts inside the controller and comes out of its front.
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_FALSE);
    glBindVertexArray(sVao);
    // Beam: corners ordered for a strip (x across, y along).
    float beam[12] = {p0.x - side.x, p0.y - side.y, p0.z - side.z, p0.x + side.x, p0.y + side.y, p0.z + side.z,
                      p1.x - side1.x, p1.y - side1.y, p1.z - side1.z, p1.x + side1.x, p1.y + side1.y, p1.z + side1.z};
    glUniform3fv(sLaserCorners, 4, beam);
    float c[3];
    pointerColor(true, c);
    glUniform4f(sLaserColor, c[0], c[1], c[2], 0.8f * opacity * overlayBrightness());
    glUniform1i(sLaserShape, 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    // Reticle facing the eye, sized to stay readable with distance; it swells
    // and brightens for a moment when the pointer touches a new target.
    float pulse = 1.0f - (float)(port_host_time_ns() - sTouchPulseAt.load()) / 250000000.0f;
    pulse = pulse > 0.0f ? pulse : 0.0f;
    float r = (0.008f + 0.01f * sAimLength) * (1.0f + 0.6f * pulse);
    xm::Vec3 n = xm::normalize(eye.position - p1);
    xm::Vec3 u = xm::normalize(xm::cross(fabsf(n.y) < 0.9f ? xm::Vec3{0, 1, 0} : xm::Vec3{1, 0, 0}, n));
    xm::Vec3 v = xm::cross(n, u);
    u = u * r;
    v = v * r;
    float ret[12] = {p1.x - u.x - v.x, p1.y - u.y - v.y, p1.z - u.z - v.z, p1.x + u.x - v.x, p1.y + u.y - v.y, p1.z + u.z - v.z,
                     p1.x - u.x + v.x, p1.y - u.y + v.y, p1.z - u.z + v.z, p1.x + u.x + v.x, p1.y + u.y + v.y, p1.z + u.z + v.z};
    glUniform3fv(sLaserCorners, 4, ret);
    pointerColor(false, c);  // towards white with the pulse
    glUniform4f(sLaserColor, c[0] + (1.0f - c[0]) * pulse, c[1] + (1.0f - c[1]) * pulse, c[2] + (1.0f - c[2]) * pulse,
                0.95f * opacity * overlayBrightness());
    glUniform1i(sLaserShape, 1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
}

void updateSkipIndicator(float dt) {
    float progress;
    int forwarding;
    unsigned skips;
    port_skip_indicator(&progress, &forwarding, &skips);
    bool skipped = skips != sSkipsSeen;
    sSkipsSeen = skips;
    if (forwarding) {
        sSkipFill = 1.0f;
        sSkipAlpha = 1.0f;
        sSkipPop = -1.0f;
        sSkipSpin = fmodf(sSkipSpin + dt * 1.2f, 1.0f);
    } else if (sSkipForwarding || skipped) {
        sSkipPop = 0.0f;  // done: the full ring pops away
        sSkipFill = 0.0f;
        sSkipAlpha = 0.0f;
    } else {
        // Shown from a fifth of the hold on, so a tap (advancing a text box)
        // does not flash it; full when the skip happens.
        float fill = fminf(1.0f, fmaxf(0.0f, (progress - 0.2f) / 0.8f));
        sSkipFill = fill >= sSkipFill ? fill : fmaxf(fill, sSkipFill - dt * 2.5f);
        float alpha = progress > 0.2f ? 1.0f : 0.0f;
        sSkipAlpha = alpha > sSkipAlpha ? fminf(alpha, sSkipAlpha + dt / 0.12f) : fmaxf(alpha, sSkipAlpha - dt / 0.25f);
    }
    sSkipForwarding = forwarding;
    if (sSkipPop >= 0.0f) {
        sSkipPop += dt / 0.35f;
        if (sSkipPop >= 1.0f) sSkipPop = -1.0f;
    }
    sSkipDim = forwarding ? fminf(1.0f, sSkipDim + dt / 0.25f) : fmaxf(0.0f, sSkipDim - dt / 0.4f);
}

// Head-locked: 0.9 m ahead, a little right of and below the centre of view.
void drawSkipIndicator(const vr::FrameInfo& frame, const xm::Mat4& viewProj) {
    bool popping = sSkipPop >= 0.0f;
    float alpha = popping ? 1.0f - sSkipPop : sSkipAlpha;
    if (alpha <= 0.0f) return;
    xm::Quat q = frame.eyes[0].orientation;
    xm::Vec3 head = (frame.eyes[0].position + frame.eyes[1].position) * 0.5f;
    xm::Vec3 c = head + xm::rotate(q, xm::Vec3{0.22f, -0.18f, -0.9f});
    float half = 0.5f * 0.085f * (popping ? 1.0f + 0.4f * sSkipPop : 0.8f + 0.2f * sSkipAlpha);
    xm::Vec3 u = xm::rotate(q, xm::Vec3{half, 0.0f, 0.0f});
    xm::Vec3 v = xm::rotate(q, xm::Vec3{0.0f, half, 0.0f});
    float quad[12] = {c.x - u.x - v.x, c.y - u.y - v.y, c.z - u.z - v.z, c.x + u.x - v.x, c.y + u.y - v.y, c.z + u.z - v.z,
                      c.x - u.x + v.x, c.y - u.y + v.y, c.z - u.z + v.z, c.x + u.x + v.x, c.y + u.y + v.y, c.z + u.z + v.z};
    glUseProgram(sLaserProgram);
    glUniformMatrix4fv(sLaserMvp, 1, GL_FALSE, viewProj.m);
    glUniform3fv(sLaserCorners, 4, quad);
    glUniform4f(sLaserColor, 1.0f, 1.0f, 1.0f, alpha);
    glUniform1i(sLaserShape, 2);
    glUniform3f(sLaserRing, popping ? 1.0f : sSkipFill, sSkipForwarding ? sSkipSpin : -1.0f, popping ? 1.0f - sSkipPop : 0.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(sVao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
}

// Ray (stage space) against a panel; returns the Wii pointer position
// (-1..1, x right, y down) if it hits.
bool rayPanel(xm::Vec3 o, xm::Vec3 d, xm::Vec3 center, float width, float aspect, float* px, float* py) {
    if (fabsf(d.z) < 1e-4f) return false;
    float t = (center.z - o.z) / d.z;
    if (t <= 0.0f) return false;
    xm::Vec3 hit = o + d * t;
    float height = width / aspect;
    *px = (hit.x - center.x) / (width * 0.5f);
    *py = -(hit.y - center.y) / (height * 0.5f);
    return *px > -1.3f && *px < 1.3f && *py > -1.3f && *py < 1.3f;
}


// Headset view for the game's object culling (see port_vr_cull_view) and the
// VR view's axes for Mario's movement (port_vr_move_axes), in world space.
std::mutex sCullLock;
bool sCullValid = false;
float sCullMtx[12], sCullTanX = 1.0f, sCullTanY = 1.0f;
xm::Vec3 sMoveRight{1, 0, 0}, sMoveUp{0, 1, 0}, sMoveForward{0, 0, -1};
bool sMoveValid = false;  // the axes above apply (not with the vanilla camera)

// Stage space to the game world for this frame: the rig's, or the vanilla
// camera's (sWorldFromStage).
xm::Vec3 toWorld(xm::Vec3 p) { return sVanillaShown ? xm::transformPoint(sWorldFromStage, p) : vr::stageToWorld(sRig, sRigParams, p); }
xm::Vec3 dirToWorld(xm::Vec3 d) {
    if (!sVanillaShown) return vr::stageDirToWorld(sRig, d);
    return xm::normalize(xm::transformPoint(sWorldFromStage, d) - xm::transformPoint(sWorldFromStage, xm::Vec3{0, 0, 0}));
}

void publishCullView(const vr::FrameInfo& frame, const gpu::CameraInfo& cam) {
    // Centre eye in stage space.
    const vr::EyeInfo& e0 = frame.eyes[0];
    const vr::EyeInfo& e1 = frame.eyes[1];
    xm::Vec3 pos = (e0.position + e1.position) * 0.5f;
    xm::Quat q = e0.orientation;
    xm::Vec3 left = dirToWorld(xm::rotate(q, {-1, 0, 0}));
    xm::Vec3 up = dirToWorld(xm::rotate(q, {0, 1, 0}));
    xm::Vec3 fwd = dirToWorld(xm::rotate(q, {0, 0, -1}));
    xm::Vec3 p = toWorld(pos);
    std::lock_guard<std::mutex> lock(sCullLock);
    float m[12] = {left.x, up.x, fwd.x, p.x, left.y, up.y, fwd.y, p.y, left.z, up.z, fwd.z, p.z};
    memcpy(sCullMtx, m, sizeof(m));
    sMoveRight = dirToWorld({1, 0, 0});
    sMoveUp = dirToWorld({0, 1, 0});
    sMoveForward = dirToWorld({0, 0, -1});
    // In a fixed view the stick follows the view from the room's eye
    // towards Mario (the game camera's screen, had it looked at him from
    // there), not the room's axes.  Mario::calcMoveDir takes his ground's
    // forward from the axes' right crossed with his up: on a side wall his
    // up is nearly that right, so the cross was only the eye's yaw off the
    // walls (Good Egg's walled room: 10 degrees), and its sign mirrored
    // both stick axes on one wall (the left: stick up went down the wall,
    // right towards the player).  Looking at him, the right is well off his
    // up on every face that faces the eye.
    if (!sVanillaShown && sRig.fixedView && (cam.flags & PORT_GX_CAMERA_PLAYER)) {
        xm::Vec3 eye{cam.towerPoint[0], cam.towerPoint[1], cam.towerPoint[2]};
        xm::Vec3 f = xm::Vec3{cam.player[0], cam.player[1], cam.player[2]} - eye;
        xm::Vec3 r = xm::cross(f, sRig.up);
        if (xm::length(r) > 1.0f) {
            f = xm::normalize(f);
            r = xm::normalize(r);
            sMoveRight = r;
            sMoveUp = xm::cross(r, f);
            sMoveForward = f;
        }
    }
    sMoveValid = !sVanillaShown;  // vanilla: the game's own camera-relative moves
    if (sFirstPersonShown) {
        // First person: the stick goes where you look, along the ground
        // (square to the view's up, Mario's eased).
        xm::Vec3 f = fwd - sFpUp * xm::dot(fwd, sFpUp);
        if (xm::length(f) > 1e-3f) {
            sMoveForward = xm::normalize(f);
            sMoveUp = sFpUp;
            sMoveRight = xm::normalize(xm::cross(sMoveForward, sMoveUp));
            sMoveValid = true;
        }
    }
    // Both eyes' field of view plus a margin for head motion before the next
    // game frame is shown.
    sCullTanX = frame.cullTanX * 1.35f;
    sCullTanY = frame.cullTanY * 1.35f;
    sCullValid = true;
}

extern "C" uint64_t port_gx_recording_frame(void);

// Aim ray in game world space (see port_vr_pointer_ray).
std::mutex sRayLock;
bool sRayValid = false;
bool sRayPicks = false;  // the ray picks 3D things while the cursor is on the HUD panel (the dome)
float sRayWorld[6];

}  // namespace

extern "C" int port_vr_pointer_in_world(void) {
    return portReplayValue<int>(PORT_REPLAY_POINTER_IN_WORLD, [] { return (int)sPointerInWorld.load(); });
}

namespace {
// A dome's laser (domeReach): the galaxy the target ray last met (game
// units along it) and when, and when a 2D button was last highlighted.
std::atomic<float> sTargetAtWorld{-1.0f};
std::atomic<int64_t> sTargetAtTime{0}, sOnButtonAt{0};
}  // namespace

extern "C" void port_vr_pointer_target_at(float distance) {
    sTargetAtWorld.store(distance);
    sTargetAtTime.store(port_host_time_ns());
}

extern "C" void port_vr_pointer_on_button(void) { sOnButtonAt.store(port_host_time_ns()); }

extern "C" int port_vr_dome_grab(void) {
    return portReplayValue<int>(PORT_REPLAY_DOME_GRAB, [] {
        std::lock_guard<std::mutex> lock(sRayLock);
        if (!sRayPicks) return -1;
        return sGripHeld.load() ? 1 : 0;
    });
}

extern "C" int port_vr_pointer_cursor_hidden(void) {
    return portReplayValue<int>(PORT_REPLAY_CURSOR_HIDDEN, [] {
        std::lock_guard<std::mutex> lock(sRayLock);
        return (int)(sRayPicks && gamePointerActive());
    });
}

extern "C" void port_vr_wipe(int kind, float closed, unsigned int rgb) {
    std::lock_guard<std::mutex> lock(sWipeLock);
    closed = closed < 0.0f ? 0.0f : closed > 1.0f ? 1.0f : closed;
    uint64_t frame = port_gx_recording_frame();
    // Two in one frame (a fade over the cinema frame's black): the more
    // closed one shows.
    if (frame == sWipeFrame && closed < sWipeClosed) {
        return;
    }
    sWipeKind = kind;
    sWipeClosed = closed;
    // Always black in the headset: a wipe covers the whole view there, and
    // the game's white fade (Mario launching from a dome into a galaxy's
    // star select) was a flash of white filling it.  (On the virtual screen
    // the game draws its own wipes, in their colours.)
    (void)rgb;
    sWipeRgb = 0x000000;
    sWipeFrame = frame;
    // Closed: what is drawn after it this frame (a save prompt over a fade
    // to black) is over it, and stays visible (Renderer::drawsOverWipe).
    if (closed > 0.995f) port_gx_marker(PORT_GX_MARK_WIPE);
}

extern "C" void port_vr_wipe_covered(void) {
    std::lock_guard<std::mutex> lock(sWipeLock);
    sWipeKind = 0;
    sWipeClosed = 0.0f;
    sWipeFrame = port_gx_recording_frame();
}

namespace {
std::atomic<int> sFrameVrView{0};
}  // namespace

extern "C" void port_vr_set_frame_vr_view(int vrView) { sFrameVrView.store(vrView); }

static int vrViewLive() { return sVrViewShown.load() || sFrameVrView.load(); }
extern "C" int port_vr_view_shown(void) { return portReplayValue<int>(PORT_REPLAY_VR_VIEW, [] { return vrViewLive(); }); }
extern "C" int port_vr_screen_effects(void) {
    return portReplayValue<int>(PORT_REPLAY_SCREEN_EFFECTS, [] { return (int)(sScreenEffects || !vrViewLive()); });
}

namespace {
// Nothing to show on the virtual screen: booting (no frame with a camera
// yet: only loading pictures, the strap screen being skipped; unless
// PETARI_SHOW_STRAP), a blank frame, or a fully closed fade (a black
// picture as a floating black rectangle).
bool screenBlank() {
    static bool sSeenCamera = getenv("PETARI_SHOW_STRAP") != nullptr;
    gpu::Renderer& r = gpu::renderer();
    sSeenCamera = sSeenCamera || (r.hasFrame() && r.camera().valid);
    int kind;
    float closed;
    unsigned int rgb;
    currentWipe(&kind, &closed, &rgb);
    // (Not with something drawn over the closed wipe: a save prompt.)
    return !sSeenCamera || r.frameBlank() || (kind == 0 && closed > 0.995f && r.drawsOverWipe() <= 0);
}
}  // namespace

namespace {
std::atomic<const void*> sTransitHost{nullptr};
std::atomic<int> sTransitFlight{0};
}  // namespace

extern "C" void port_vr_transit_begin(const void* host) {
    sTransitFlight.store(0);
    sTransitHost.store(host);
}

extern "C" void port_vr_transit_begin_flight(const void* host) {
    sTransitFlight.store(1);
    sTransitHost.store(host);
}

extern "C" void port_vr_transit_begin_free_flight(const void* host) {
    sTransitFlight.store(2);
    sTransitHost.store(host);
}

namespace {
float sTransitFrom[3], sTransitTo[3];  // the span's path (sTransitFlight 3)
}  // namespace

extern "C" void port_vr_transit_begin_span(const void* host, const float* from, const float* to) {
    memcpy(sTransitFrom, from, sizeof(sTransitFrom));
    memcpy(sTransitTo, to, sizeof(sTransitTo));
    sTransitFlight.store(3);
    sTransitHost.store(host);
}

extern "C" void port_vr_transit_flight_framing(const void* host, const float* from, const float* to) {
    if (sTransitHost.load() != host || sTransitFlight.load() != 1) return;
    memcpy(sTransitFrom, from, sizeof(sTransitFrom));
    memcpy(sTransitTo, to, sizeof(sTransitTo));
    sTransitFlight.store(4);
}

extern "C" int port_vr_transit_flight_path(float* from, float* to) {
    if (sTransitHost.load() == nullptr || sTransitFlight.load() != 4) return 0;
    memcpy(from, sTransitFrom, sizeof(sTransitFrom));
    memcpy(to, sTransitTo, sizeof(sTransitTo));
    return 1;
}

extern "C" int port_vr_flight_follow(void) { return sDevFlightFollow ? 1 : 0; }
extern "C" int port_vr_gravity_smooth(void) { return sGravitySmooth ? 1 : 0; }

extern "C" int port_vr_transit_span(float* from, float* to) {
    if (sTransitHost.load() == nullptr || sTransitFlight.load() != 3) return 0;
    memcpy(from, sTransitFrom, sizeof(sTransitFrom));
    memcpy(to, sTransitTo, sizeof(sTransitTo));
    return 1;
}

extern "C" int port_vr_transit_is_flight(void) {
    int f = sTransitFlight.load();
    return sTransitHost.load() != nullptr && (f == 1 || f == 2 || f == 4);
}

extern "C" int port_vr_transit_is_free(void) { return sTransitHost.load() != nullptr && sTransitFlight.load() == 2; }

namespace {
std::atomic<int> sTeleport{0};
}  // namespace

extern "C" void port_vr_teleport(void) { sTeleport.store(1); }

extern "C" int port_vr_take_teleport(void) { return sTeleport.exchange(0); }

extern "C" void port_vr_transit_end(const void* host) {
    const void* expected = host;
    sTransitHost.compare_exchange_strong(expected, nullptr);
}

extern "C" const void* port_vr_transit_host(void) { return sTransitHost.load(); }

extern "C" void port_vr_pointer_touched(unsigned long long id) {
    int64_t now = port_host_time_ns();
    if (id != sLastTouchId.load() || now - sLastTouchSeen.load() > 200000000) {
        sTouchPulseAt.store(now);  // a new target, or back after a gap
    }
    sLastTouchId.store(id);
    sLastTouchSeen.store(now);
}

extern "C" void port_vr_pointer_depth(float depth) {
    sPointerDepth.store(depth);
    sPointerDepthAt.store(port_host_time_ns());
}

extern "C" void port_vr_pointer_reach(float distance) {
    sReachWorld.store(distance);
    sReachAt.store(port_host_time_ns());
}

// The queries below are taped for replays (port/replay.h): `N` floats out
// and the return value, from the tape while one plays, else worked out by
// `live` and recorded.
template <int N, class F>
int tapedQuery(int id, float* out, F live) {
    float v[N];
    int ret = 0;
    if (!port_replay_get(id, v, (int)sizeof(v), &ret)) {
        memset(v, 0, sizeof(v));
        ret = live(v);
        port_replay_put(id, v, (int)sizeof(v), ret);
    }
    memcpy(out, v, sizeof(v));
    return ret;
}

extern "C" int port_vr_pointer_target_ray(float* origin, float* dir) {
    float v[6];
    int r = tapedQuery<6>(PORT_REPLAY_TARGET_RAY, v, [](float* o) {
        std::lock_guard<std::mutex> lock(sRayLock);
        if (!sRayValid || !(sPointerInWorld.load() || sRayPicks) || !gamePointerActive()) return 0;
        memcpy(o, sRayWorld, 6 * sizeof(float));
        return 1;
    });
    if (r) {
        memcpy(origin, v, 3 * sizeof(float));
        memcpy(dir, v + 3, 3 * sizeof(float));
    }
    return r;
}

extern "C" int port_vr_pointer_ray(float* origin, float* dir) {
    float v[6];
    int r = tapedQuery<6>(PORT_REPLAY_POINTER_RAY, v, [](float* o) {
        std::lock_guard<std::mutex> lock(sRayLock);
        if (!sRayValid || !sPointerInWorld.load() || !gamePointerActive()) return 0;
        memcpy(o, sRayWorld, 6 * sizeof(float));
        return 1;
    });
    if (r) {
        memcpy(origin, v, 3 * sizeof(float));
        memcpy(dir, v + 3, 3 * sizeof(float));
    }
    return r;
}

extern "C" int port_vr_cull_view(float* cameraMtx, float* tanHalfX, float* tanHalfY) {
    float v[14];
    int r = tapedQuery<14>(PORT_REPLAY_CULL_VIEW, v, [](float* o) {
        std::lock_guard<std::mutex> lock(sCullLock);
        if (!sCullValid) return 0;
        memcpy(o, sCullMtx, sizeof(sCullMtx));
        o[12] = sCullTanX;
        o[13] = sCullTanY;
        return 1;
    });
    if (r) {
        memcpy(cameraMtx, v, 12 * sizeof(float));
        *tanHalfX = v[12];
        *tanHalfY = v[13];
    }
    return r;
}

extern "C" int port_vr_move_axes(float* right, float* up, float* forward) {
    float v[9];
    int r = tapedQuery<9>(PORT_REPLAY_MOVE_AXES, v, [](float* o) {
        std::lock_guard<std::mutex> lock(sCullLock);
        if (!sCullValid || !sMoveValid) return 0;
        const xm::Vec3* a[3] = {&sMoveRight, &sMoveUp, &sMoveForward};
        for (int i = 0; i < 3; i++) {
            o[i * 3] = a[i]->x;
            o[i * 3 + 1] = a[i]->y;
            o[i * 3 + 2] = a[i]->z;
        }
        return 1;
    });
    if (r) {
        memcpy(right, v, 3 * sizeof(float));
        memcpy(up, v + 3, 3 * sizeof(float));
        memcpy(forward, v + 6, 3 * sizeof(float));
    }
    return r;
}


namespace {

// Every numeric setting of petari_vr.ini (vr::Setting): the file's loader
// and the settings panel both go through this table.  The defaults are the
// values the variables start with (taken before the file is read).
#define FLAG(v) [] { return v ? 1.0f : 0.0f; }, [](float x) { v = x != 0.0f; }
#define NUMBER(v) [] { return v; }, [](float x) { v = x; }
vr::Setting sSettings[] = {
    {"diorama_scale", 0.05f, 20.0f, 0.0f, [] { return sRigParams.scale * 500.0f; }, [](float x) { sRigParams.scale = x / 500.0f; }},
    {"diorama_height", -3.0f, 3.0f, 0.0f, [] { return -sRigParams.anchor.y; }, [](float x) { sRigParams.anchor.y = -x; }},
    {"diorama_distance", 0.2f, 20.0f, 0.0f, [] { return -sRigParams.anchor.z; }, [](float x) { sRigParams.anchor.z = -x; }},
    {"follow_smoothing", 0.0f, 10.0f, 0.0f, NUMBER(sRigParams.posHalfLife)},
    {"turn_smoothing", 0.0f, 10.0f, 0.0f, NUMBER(sRigParams.rotHalfLife)},
    {"vignette", 0.0f, 1.0f, 0.0f, NUMBER(sVignetteStrength)},
    {"cutaway", 0.0f, 1.0f, 0.0f, FLAG(sCutawayOn)},
    {"controllers", 0.0f, 2.0f, 0.0f, [] { return (float)sControllerStyle; }, [](float x) { sControllerStyle = (int)lroundf(x); }},
    {"turn_with_camera", 0.0f, 1.0f, 0.0f, FLAG(sRigParams.turnWithCamera)},
    {"horizon_lock", 0.0f, 90.0f, 0.0f, [] { return sRigParams.horizonLock * 57.29578f; }, [](float x) { sRigParams.horizonLock = x / 57.29578f; }},
    {"relevel_blink", 0.0f, 1.0f, 0.0f, FLAG(sRigParams.relevelBlink)},
    {"relevel_speed", 5.0f, 180.0f, 0.0f, [] { return sRigParams.relevelRate * 57.29578f; }, [](float x) { sRigParams.relevelRate = x / 57.29578f; }},
    {"recentre_smooth", 0.0f, 180.0f, 0.0f, [] { return sRigParams.recentreSmoothMax * 57.29578f; },
     [](float x) { sRigParams.recentreSmoothMax = x / 57.29578f; }},
    {"snap_turn_blink", 0.0f, 1.0f, 0.0f, FLAG(sRigParams.snapTurnBlink)},
    {"turn_speed", 30.0f, 720.0f, 0.0f, [] { return sRigParams.turnSpeed * 57.29578f; }, [](float x) { sRigParams.turnSpeed = x / 57.29578f; }},
    {"small_planet_view", 0.0f, 1.0f, 0.0f, NUMBER(sRigParams.smallPlanetView)},
    {"diorama_tilt", -45.0f, 90.0f, 0.0f, NUMBER(sVrViewTilt)},
    {"skip_hold", 0.0f, 10.0f, 0.0f, [] { return sSkipHold; },
     [](float x) {
         sSkipHold = x;
         port_skip_set_hold_seconds(x);
     }},
    {"invert_camera", 0.0f, 1.0f, 0.0f, [] { return sInvertCamera ? 1.0f : 0.0f; },
     [](float x) {
         sInvertCamera = x != 0.0f;
         port_input_set_camera_inverted(sInvertCamera);
     }},
    {"spin_shake_strength", 0.2f, 1.6f, 0.0f, NUMBER(sSpinShakeStrength)},
    {"resolution", 0.5f, 2.0f, 0.0f, NUMBER(sResolution)},
    {"min_resolution", 0.5f, 1.25f, 0.0f, NUMBER(sMinScale)},
    {"refresh_rate", 60.0f, 144.0f, 0.0f, NUMBER(sRefreshRate)},
    {"high_clocks", 0.0f, 1.0f, 0.0f, FLAG(sHighClocks)},
    {"dev_symmetric_fov", 0.0f, 1.0f, 0.0f, FLAG(sSymmetricFov)},
    {"space_warp", 0.0f, 1.0f, 0.0f, FLAG(sSpaceWarp)},
    {"screen_effects", 0.0f, 1.0f, 0.0f, FLAG(sScreenEffects)},
    // Dev panel: ways the eyes keep their render pass (gpu::setShadowPrepass,
    // gpu::setShadowFetch).
    {"dev_shadow_prepass", 0.0f, 1.0f, 0.0f, [] { return sDevShadowPrepass ? 1.0f : 0.0f; },
     [](float x) {
         sDevShadowPrepass = x != 0.0f;
         gpu::setShadowPrepass(sDevShadowPrepass);
     }},
    {"dev_shadow_fetch", 0.0f, 1.0f, 0.0f, [] { return sDevShadowFetch ? 1.0f : 0.0f; },
     [](float x) {
         sDevShadowFetch = x != 0.0f;
         gpu::setShadowFetch(sDevShadowFetch);
     }},
    {"dev_depth_prepass", 0.0f, 1.0f, 0.0f, [] { return sDevDepthPrepass ? 1.0f : 0.0f; },
     [](float x) {
         sDevDepthPrepass = x != 0.0f;
         gpu::setDepthPrepass(sDevDepthPrepass);
     }},
    {"dev_clear_quad", 0.0f, 1.0f, 0.0f, [] { return sDevClearQuad ? 1.0f : 0.0f; },
     [](float x) {
         sDevClearQuad = x != 0.0f;
         gpu::setClearQuadFix(sDevClearQuad);
     }},
    // A button: the next frame's copies dumped beside the settings file.
    {"dev_shadow_dump", 0.0f, 1.0f, 0.0f, [] { return 0.0f; },
     [](float x) {
         if (x == 0.0f) return;
         std::string dir = sSettingsPath;
         size_t slash = dir.find_last_of('/');
         dir = slash == std::string::npos ? std::string(".") : dir.substr(0, slash);
         gpu::requestEyeCopyDump(dir.c_str());
     }},
    {"dev_shadow_strip_full", 0.0f, 1.0f, 0.0f, [] { return sDevShadowStripFull ? 1.0f : 0.0f; },
     [](float x) {
         sDevShadowStripFull = x != 0.0f;
         gpu::setShadowStripFull(sDevShadowStripFull);
     }},
    {"dev_fovea_corner", 0.0f, 1.0f, 0.0f, FLAG(sDevFoveaCorner)},
    {"dev_visibility_mask", 0.0f, 1.0f, 0.0f, FLAG(sDevVisibilityMask)},
    {"dev_flight_follow", 0.0f, 1.0f, 0.0f, FLAG(sDevFlightFollow)},
    {"gravity_smooth", 0.0f, 1.0f, 0.0f, FLAG(sGravitySmooth)},
    {"dev_first_person", 0.0f, 1.0f, 0.0f, FLAG(sDevFirstPerson)},
    // The first-person gear demo (vr_gear.cpp) and its hose route.
    {"dev_gear", 0.0f, 1.0f, 0.0f, [] { return vr::gearShown() ? 1.0f : 0.0f; }, [](float x) { vr::gearSetShown(x != 0.0f); }},
    {"dev_gear_hose", 1.0f, 3.0f, 1.0f, [] { return (float)vr::gearRoute(); }, [](float x) { vr::gearSetRoute((int)lroundf(x)); }},
    {"dev_vanilla_camera", 0.0f, 1.0f, 0.0f, FLAG(sDevVanilla)},
    {"hud_distance", 0.5f, 5.0f, 0.0f, [] { return sHudDistance; }, [](float x) { setHudPlace(x, sHudSize); }},
    {"hud_size", 0.5f, 2.0f, 0.0f, [] { return sHudSize; }, [](float x) { setHudPlace(sHudDistance, x); }},
    // Dev panel: the pointer's colour (pointerColor).
    {"dev_pointer_tint", 0.0f, 1.0f, 0.0f, FLAG(sPointerTint)},
    {"record_replays", 0.0f, 1.0f, 1.0f, FLAG(sRecordReplays)},
    {"dev_pointer_hue", 0.0f, 360.0f, 0.0f, NUMBER(sPointerHue)},
    {"dev_pointer_saturation", 0.0f, 1.0f, 0.0f, NUMBER(sPointerSat)},
    {"dev_pointer_brightness", 0.1f, 1.0f, 0.0f, NUMBER(sPointerValue)},
    // Dev panel, Planet tab: the small-planet view's tuning (vr_rig.h).
    {"dev_planet_size", 0.1f, 1.0f, 0.0f, NUMBER(sRigParams.curvePlanetRadius)},
    {"dev_planet_vantage", 0.0f, 80.0f, 0.0f, [] { return sRigParams.curveElevation * 57.29578f; },
     [](float x) { sRigParams.curveElevation = x / 57.29578f; }},
    {"dev_planet_below", -10.0f, 45.0f, 0.0f, [] { return sRigParams.curveCentreBelow * 57.29578f; },
     [](float x) { sRigParams.curveCentreBelow = x / 57.29578f; }},
    {"dev_planet_far", 500.0f, 20000.0f, 0.0f, NUMBER(sRigParams.curveFar)},
    {"dev_planet_near", 0.0f, 20000.0f, 0.0f, NUMBER(sRigParams.curveNear)},
    {"msaa", 0.0f, 1.0f, 0.0f, FLAG(sMsaa)},
    {"foveation", 0.0f, 3.0f, 0.0f, [] { return (float)sFoveation; }, [](float x) { sFoveation = (int)lroundf(fminf(3.0f, fmaxf(0.0f, x))); }},
    {"giant_screen", 0.0f, 1.0f, 0.0f, FLAG(sGiantScreen)},
    {"screen_distance", 1.0f, 20.0f, 0.0f, NUMBER(sScreenDistance)},
    {"screen_tilt", -45.0f, 90.0f, 0.0f, NUMBER(sScreenTilt)},
    {"passthrough", 0.0f, 1.0f, 0.0f, FLAG(sPassthrough)},
    {"stereo_screen", 0.0f, 1.0f, 0.0f, FLAG(sStereoScreen)},
    {"stereo_depth", 0.25f, 3.0f, 0.0f, NUMBER(sStereoDepth)},
    {"stereo_far", 0.5f, 1.0f, 0.0f, NUMBER(sStereoFar)},
    {"stereo_resolution", 0.5f, 1.0f, 0.0f, NUMBER(sStereoSize)},
};
#undef FLAG
#undef NUMBER

void takeDefaults() {
    static bool sTaken = false;
    if (sTaken) return;
    sTaken = true;
    for (vr::Setting& setting : sSettings) {
        setting.def = setting.get();
    }
}

}  // namespace

namespace vr {

const Setting* findSetting(const char* key) {
    takeDefaults();
    for (const Setting& setting : sSettings) {
        if (!strcmp(setting.key, key)) return &setting;
    }
    return nullptr;
}

// PETARI_VRSET="key=value;key=value": settings over the file's, for tests
// (docs/TESTING.md); not written back.
void applySettingOverrides() {
    const char* spec = getenv("PETARI_VRSET");
    if (!spec || !*spec) return;
    for (const char* p = spec; p && *p;) {
        char key[64];
        float value;
        if (sscanf(p, " %63[a-z_0-9] = %f", key, &value) == 2) {
            const Setting* setting = findSetting(key);
            if (setting) {
                setting->set(fminf(setting->max, fmaxf(setting->min, value)));
                port_log("PETARI_VRSET: %s = %g", key, setting->get());
            } else {
                port_log("PETARI_VRSET: unknown setting %s", key);
            }
        }
        p = strchr(p, ';');
        if (p) p++;
    }
}

void loadSettings(const char* path) {
    takeDefaults();
    sSettingsPath = path;
    setTweaksOverlayDir(path);  // the camera tweaks' overlay beside it
    FILE* f = fopen(path, "r");
    if (!f) {
        applySettingOverrides();
        return;
    }
    char line[1280];
    while (fgets(line, sizeof(line), f)) {
        char key[64];
        float value;
        char text[1024];
        if (sscanf(line, " game_path = %1023[^\r\n]", text) == 1) {
            sGamePath = text;
            while (!sGamePath.empty() && sGamePath.back() == ' ') sGamePath.pop_back();
            port_log("%s: game_path = %s", path, sGamePath.c_str());
            continue;
        }
        if (sscanf(line, " language = %31[A-Za-z]", text) == 1) {
            port_language_set(text);
            port_log("%s: language = %s", path, text);
            continue;
        }
        if (line[0] == '#' || sscanf(line, " %63[a-z_] = %f", key, &value) != 2) {
            continue;
        }
        const Setting* setting = findSetting(key);
        if (!setting) {
            port_log("%s: unknown setting %s", path, key);
            continue;
        }
        float taken = fminf(setting->max, fmaxf(setting->min, value));
        setting->set(taken);
        if (taken != value) {
            port_log("%s: %s = %g (%g is outside %g to %g)", path, key, taken, value, setting->min, setting->max);
        } else {
            port_log("%s: %s = %g", path, key, value);
        }
    }
    fclose(f);
    applySettingOverrides();
}

const std::string& gamePath() { return sGamePath; }
void setAimLength(float metres) {
    sAimLength = metres;
    sAimOnPanel = true;
}
void drawOverlayQuad(GLuint texture, const xm::Mat4& mvp, float alpha) { drawQuad(texture, mvp, false, alpha); }
// Fixed once the swapchains are made from it (the resolution setting may
// change in play; the dynamic resolution's range follows it at once).
float swapchainScale() {
    if (sSwapchainScale <= 0.0f) sSwapchainScale = fminf(sResolution, 1.25f);
    return sSwapchainScale;
}
float refreshRate() { return sRefreshRate; }
void setRefreshRates(const float* rates, int count) {
    sRefreshRateCount = count < 8 ? count : 8;
    for (int i = 0; i < sRefreshRateCount; i++) sRefreshRates[i] = rates[i];
}
int refreshRates(float* rates, int max) {
    int n = sRefreshRateCount < max ? sRefreshRateCount : max;
    for (int i = 0; i < n; i++) rates[i] = sRefreshRates[i];
    return n;
}
bool invertCamera() { return sInvertCamera; }
float spinShakeSpeed() { return 2.5f * sSpinShakeStrength; }
float viewTilt() { return sGiantScreen ? sScreenTilt : sVrViewTilt; }
bool passthroughWanted() { return sPassthrough && sGiantScreen; }
float passthroughShown() { return sPassAmount; }
bool passthroughAvailable() { return sPassAvailable; }
void setPassthroughAvailable(bool available) { sPassAvailable = available; }
bool highClocks() { return sHighClocks; }
bool symmetricFov() { return sSymmetricFov; }
bool spaceWarp() { return sSpaceWarp; }
bool snapTurn(int dir) {
    if (sFirstPersonShown && dir != 0) {
        // First person: the world turned round you, 45 degrees, always the
        // way the stick is pushed (invert_camera, on by default, suits the
        // VR view's turns round Mario, not your own).
        int stick = sInvertCamera ? -dir : dir;  // > 0: pushed right
        float a = (stick > 0 ? 1.0f : -1.0f) * 0.78539816f;
        xm::Vec3 f = sFpForward, side = xm::cross(sFpUp, f);  // (to the left)
        sFpForward = xm::normalize(f * cosf(a) - side * sinf(a));
        return true;
    }
    if (!sVrMode || !sRig.valid || sRigParams.turnWithCamera || dir == 0) return false;
    sRig.pendingTurn += (dir > 0 ? 1.0f : -1.0f) * 0.78539816f;
    port_log("vr: snap turn %s", dir > 0 ? "right" : "left");
    return true;
}

// ---------------------------------------------------------------------------
// Dynamic resolution.  The game renders each eye into a target of the
// current scale (reallocated when the scale changes, which is rare), and the
// composite scales it to the swapchain, which has a fixed size (the
// resolution setting, at most 1.25: about the display's own resolution in
// the middle of the view).  A target exactly the size rendered matters on
// this tiled GPU: every render pass loads and stores its whole target.
// The scale goes down as soon as the frame loop misses refreshes in the
// VR view (the ground truth: the runtime holds the loop back when a
// refresh's GPU work, the compositor's included, overruns the refresh), or
// when an eye's GPU time, measured with timer queries, comes close to the
// refresh.  It goes back up a step at a time once the eyes have had
// headroom for a while, but not for 20 s to a scale that missed refreshes.
// The timer misses part of a frame's work (the last resolve), so its limits
// are fractions of the refresh.
// ---------------------------------------------------------------------------
namespace {

const float kScaleStep = 0.05f;
float sScale = 1.0f;  // current scale, relative to the recommended eye size
// The same for the screen's 3D picture, relative to its full size
// (2048x1152; each picture of a stereo pair is stereo_resolution times that).
float sScreenScale = 1.0f;
// Which of the two the frame on show is drawn at, and so which one the
// GPU's load moves: the VR view's eyes, the screen's 3D picture, or neither
// (menus, movies).
enum { kNoScale, kEyeScale, kScreenScale };
int sScaled = kNoScale;
float& activeScale() { return sScaled == kScreenScale ? sScreenScale : sScale; }
// Their limits.  The eyes: min_resolution to resolution.  The screen's
// picture: 1 is all there is to show, and its lowest is three quarters of
// min_resolution (0.6 at the default 0.8: 1229 pixels across, where the
// display has about 1500 for the giant screen 4.5 m away).
float scaleMin() { return sScaled == kScreenScale ? fminf(1.0f, fmaxf(0.5f, 0.75f * sMinScale)) : sMinScale; }
float scaleMax() { return sScaled == kScreenScale ? 1.0f : sResolution; }

const GLenum kTimeElapsed = 0x88BF;  // GL_TIME_ELAPSED_EXT
const GLenum kGpuDisjoint = 0x8FBB;  // GL_GPU_DISJOINT_EXT
struct EyeTimer {
    GLuint query = 0;
    int eyes = 1;  // eyes the query spans (2: a multiview pass), each taken as an equal share
    bool pending = false;
    bool vrView = false;  // timed an eye of the VR view (the scale applies there)
    float scale = 0.0f;
};
EyeTimer sTimers[8];
int sTimerNext = 0;
int sTimerActive = -1;
bool sTimersOk = false;

// Results at the current scale since it was last changed (or last judged
// too slow): how many, and how many went over the limit.
int sTimedEyes = 0, sSlowEyes = 0;
float sSumMs = 0.0f;  // their sum
float sWorstMs = 0.0f, sSecondMs = 0.0f;  // the two slowest
double sChangedAt = 0.0, sLastBusyAt = 0.0, sNow = 0.0;
// The latest readings at the current scale, with when they came: a climb
// is judged on the last few seconds only (since the last change, a heavy
// moment's readings stayed in for good once the scale stopped moving, and
// it never climbed again).
struct Reading {
    float ms;
    double at;
};
Reading sRecent[64];
int sRecentCount = 0, sRecentNext = 0;
void noteReading(float ms) {
    sRecent[sRecentNext] = {ms, sNow};
    sRecentNext = (sRecentNext + 1) % 64;
    if (sRecentCount < 64) sRecentCount++;
}
// Average and slowest of the readings in the last `window` seconds; false
// with none.
bool recentReadings(double window, float* avg, float* worst) {
    float sum = 0.0f, top = 0.0f;
    int n = 0;
    for (int i = 0; i < sRecentCount; i++) {
        if (sNow - sRecent[i].at > window) continue;
        sum += sRecent[i].ms;
        top = fmaxf(top, sRecent[i].ms);
        n++;
    }
    if (n == 0) return false;
    *avg = sum / (float)n;
    *worst = top;
    return true;
}
// The share of an eye's GPU time that does not grow with its pixels, learned
// from the scale's own changes (the cost just before and just after one: two
// points of ms = fixed + k * scale^2).  On the Quest 3 most of it is fixed
// (the game's draws and EFB copies: 9 ms an eye at both 0.8 and 1.0 in a
// headless test); taken as all pixels, the scale fell from 1.2 to 0.55 in
// one heavy moment and climbed back in small bites.
// Kept as the fixed part over the pixel part at scale 1 (1.5: 60% fixed at
// 1.0), which holds across scales: ms = k * (sFixedRatio + scale^2).
float sFixedRatio = 1.5f;
float sBeforeMs = 0.0f, sBeforeScale = 0.0f;  // the cost and scale before the last change (0: none)
// The part of `ms` (measured at `scale`) that does not grow with pixels.
float fixedPart(float ms, float scale) { return ms * sFixedRatio / (sFixedRatio + scale * scale); }
// Learns sFixedRatio from the readings either side of the last change, once
// the new scale has a couple (the scene alike within a few seconds).
void learnFixedRatio(float scale) {
    float after, worst;
    if (sBeforeScale <= 0.0f || sTimedEyes < 2 || sNow - sChangedAt > 8.0 || !recentReadings(3.0, &after, &worst)) return;
    float s1 = sBeforeScale * sBeforeScale, s2 = scale * scale;
    sBeforeScale = 0.0f;
    if (fabsf(s2 - s1) < 0.04f) return;
    float k = (after - sBeforeMs) / (s2 - s1);
    if (k <= 0.0f) return;  // the scene changed more than the scale did
    float ratio = fminf(9.0f, fmaxf(0.25f, (sBeforeMs - k * s1) / k));
    sFixedRatio += (ratio - sFixedRatio) * 0.4f;
    port_log("vr: render cost %.1f ms at %.2f, %.1f ms at %.2f: %.0f%% of it fixed at 1.0 (now taken as %.0f%%)", sBeforeMs, sqrtf(s1), after, scale,
             100.0f * ratio / (ratio + 1.0f), 100.0f * sFixedRatio / (sFixedRatio + 1.0f));
}
// Frames that missed refreshes in the VR view (noteMissedRefreshes), counted
// while they come less than a second apart: one hitch (a shader compile) may
// miss two refreshes at once, an overloaded GPU keeps missing them.
int sMissed = 0;
double sLastMissAt = -1e9;
float sCeiling = 9.0f;  // lowest scale that recently missed refreshes, minus a step
double sCeilingUntil = 0.0;
// For the log.
float sLogWorstMs = 0.0f, sLogSumMs = 0.0f;
int sLogCount = 0, sLogChanges = 0, sLogMissed = 0;
float sLogMinScale = 9.0f, sLogMaxScale = 0.0f;
float sLogScreenMin = 9.0f, sLogScreenMax = 0.0f;
double sLogAt = 0.0;
float sBudgetMs = 0.0f;

void initTimers() {
    const char* ext = (const char*)glGetString(GL_EXTENSIONS);
    sTimersOk = ext && strstr(ext, "GL_EXT_disjoint_timer_query");
    if (sTimersOk) {
        for (EyeTimer& t : sTimers) glGenQueries(1, &t.query);
    }
    port_log("vr: dynamic resolution %.2f-%.2f%s", sMinScale, sResolution, sTimersOk ? "" : " unavailable (no GPU timer queries): fixed 1.0");
}

// Moves to scale `s` (within the limits).  The results so far are judged
// either way, so the minimum scale does not keep deciding to go lower.
void setScale(float s) {
    s = fminf(scaleMax(), fmaxf(scaleMin(), s));
    {
        float avg, worst;
        float& cur = activeScale();
        sBeforeScale = 0.0f;
        if (fabsf(s - cur) > 0.001f && recentReadings(3.0, &avg, &worst)) {
            sBeforeMs = avg;
            sBeforeScale = cur;
        }
    }
    sTimedEyes = 0;
    sSlowEyes = 0;
    sWorstMs = sSecondMs = 0.0f;
    sSumMs = 0.0f;
    sRecentCount = sRecentNext = 0;
    sMissed = 0;
    sChangedAt = sNow;
    float& scale = activeScale();
    if (fabsf(s - scale) < 0.001f) return;
    scale = s;
    sLogChanges++;
}

// Limits, as fractions of an eye's budget: going over `kSlow` (on two eyes
// since the last judgement: a single hitch such as a texture upload does not
// count) lowers the scale towards `kTarget`; staying under `kBusy` for 1.5 s
// raises it a step.  The timer queries miss part of an eye's work, hence
// the low fractions; the runtime's counters (kSlowM...) measure all of it.
const float kSlow = 0.8f, kTarget = 0.68f, kBusy = 0.58f;
const float kSlowM = 0.92f, kTargetM = 0.82f, kBusyM = 0.72f;

// Each scale step's measured eye time, trusted less the longer ago it was
// measured: a step measured in the last few seconds counts with its own time
// when climbing to it.  One table for the eyes and one for the screen's
// pictures; cleared when the source of the readings (runtime counters or
// timer queries) changes.
const int kCostLevels = 31;  // 0.50 to 2.00 in steps of kScaleStep
struct CostEntry {
    float ms = 0.0f;       // running average
    float weight = 0.0f;   // readings behind it
    double at = -1e9;      // when last measured
};
CostEntry sCosts[2][kCostLevels];
bool sCostsFromMetrics = false;
// How fast a step's readings lose trust, s: scenes change within seconds,
// and a heavy moment's readings must not hold the scale down for long.
const float kCostForget = 12.0f;
float levelScale(int i) { return 0.5f + i * 0.05f; }
int scaleLevel(float s) { return std::max(0, std::min(kCostLevels - 1, (int)lroundf((s - 0.5f) / 0.05f))); }
int costTable() { return sScaled == kScreenScale ? 1 : 0; }
float costTrust(const CostEntry& c, float fullWeight) {
    if (c.weight <= 0.0f) return 0.0f;
    return fminf(c.weight / fullWeight, 1.0f) * expf(-(float)(sNow - c.at) / kCostForget);
}
float fullWeight() { return sCostsFromMetrics ? 3.0f : 24.0f; }

void recordCost(float scale, float ms, bool fromMetrics) {
    if (fromMetrics != sCostsFromMetrics) {
        for (auto& t : sCosts)
            for (CostEntry& c : t) c = CostEntry();
        sCostsFromMetrics = fromMetrics;
    }
    CostEntry& c = sCosts[costTable()][scaleLevel(scale)];
    // A visit long after the last one starts afresh (the scene changed).
    float keep = costTrust(c, 1.0f) > 0.0f ? fminf(c.weight, fullWeight()) * expf(-(float)(sNow - c.at) / kCostForget) : 0.0f;
    c.ms = (c.ms * keep + ms) / (keep + 1.0f);
    c.weight = keep + 1.0f;
    c.at = sNow;
}


// The runtime's counters (vr::notePerformance): when the last new sample
// came, the last app GPU time (a repeat is no new sample) and an eye's
// budget with the compositor's share of each refresh taken off.
double sMetricsAt = -1.0;
float sLastAppGpuMs = -1.0f, sMetricBudgetMs = 0.0f;
float sLogAppGpuSum = 0.0f, sLogAppGpuMax = 0.0f, sLogCompGpuSum = 0.0f, sLogUtilSum = 0.0f, sLogUtilMax = 0.0f;
int sLogAppGpuCount = 0, sLogCompGpuCount = 0, sLogUtilCount = 0;

// The runtime refreshes its counters about once a second.
bool metricsActive() { return sMetricsAt >= 0.0 && sNow - sMetricsAt < 2.5; }

void takeEyeTime(float ms, const EyeTimer& t) {
    if (!t.vrView || fabsf(t.scale - sScale) > 0.001f) return;  // other presentation, or rendered before the last change
    if (metricsActive()) {
        // Judged by the runtime's counters instead; the timer only logs.
        sLogWorstMs = fmaxf(sLogWorstMs, ms);
        sLogSumMs += ms;
        sLogCount++;
        return;
    }
    sTimedEyes++;
    sSumMs += ms;
    noteReading(ms);
    recordCost(t.scale, ms, false);
    if (ms > sWorstMs) {
        sSecondMs = sWorstMs;
        sWorstMs = ms;
    } else if (ms > sSecondMs) {
        sSecondMs = ms;
    }
    if (ms > kSlow * sBudgetMs) sSlowEyes++;
    if (ms >= kBusy * sBudgetMs) sLastBusyAt = sNow;
    sLogWorstMs = fmaxf(sLogWorstMs, ms);
    sLogSumMs += ms;
    sLogCount++;
}

void pollTimers() {
    GLint disjoint = 0;
    glGetIntegerv(kGpuDisjoint, &disjoint);  // reading it also clears it
    for (EyeTimer& t : sTimers) {
        if (!t.pending) continue;
        GLuint available = 0;
        glGetQueryObjectuiv(t.query, GL_QUERY_RESULT_AVAILABLE, &available);
        if (!available) continue;
        GLuint ns = 0;
        glGetQueryObjectuiv(t.query, GL_QUERY_RESULT, &ns);
        t.pending = false;
        for (int e = 0; e < t.eyes && !disjoint; e++) takeEyeTime(ns / 1e6f / t.eyes, t);
    }
}

void beginEyeTimer(bool vrView, int eyes = 1) {
    if (!sTimersOk) return;
    EyeTimer& t = sTimers[sTimerNext];
    t.eyes = eyes;
    if (t.pending) {
        t.pending = false;  // never read: 8 eyes old, the GPU is far behind or the result was lost
    }
    glBeginQuery(kTimeElapsed, t.query);
    t.vrView = vrView;
    t.scale = sScale;
    sTimerActive = sTimerNext;
    sTimerNext = (sTimerNext + 1) % 8;
}

void endEyeTimer() {
    if (sTimerActive < 0) return;
    glEndQuery(kTimeElapsed);
    sTimers[sTimerActive].pending = true;
    sTimerActive = -1;
}

// Debug: PETARI_FIXED_SCALE="<t>:<scale>;..." holds the render scale from t
// seconds after boot (PETARI_T0_MS) on, to time the eyes at each scale; 0
// when not set or not yet due.
float fixedScale() {
    static const char* spec = gpu::debugEnv("PETARI_FIXED_SCALE");
    static const char* t0 = gpu::debugEnv("PETARI_T0_MS");
    if (!spec) return 0.0f;
    double now = (port_host_time_ns() / 1000000 - (t0 ? atoll(t0) : 0)) / 1000.0;
    float scale = 0.0f;
    for (const char* p = spec; p && *p; p = strchr(p, ';') ? strchr(p, ';') + 1 : nullptr) {
        float t, v;
        if (sscanf(p, "%f:%f", &t, &v) == 2 && now >= t) scale = fminf(2.0f, fmaxf(0.5f, v));
    }
    return scale;
}

// A scene change (vr::beginFrame): the eyes' scale is judged afresh, and
// with `lower`, at its start, it comes down to 1.0 if it was above (within
// the settings).  What a scene allowed says nothing of the next: the title
// (an eye 2.8 ms at 1.0) let it climb to 1.75, and the Observatory, coming
// up at that, took 16 ms an eye and missed 19 refreshes on its way down.
void sceneChangeScale(bool lower) {
    float start = fminf(sResolution, fmaxf(sMinScale, 1.0f));
    if (lower && sScale > start + 0.001f) {
        port_log("vr: render scale %.2f -> %.2f for the scene change", sScale, start);
        sScale = start;
        sLogChanges++;
    }
    sTimedEyes = sSlowEyes = sMissed = 0;
    sWorstMs = sSecondMs = 0.0f;
    sSumMs = 0.0f;
    sRecentCount = sRecentNext = 0;
    sChangedAt = sNow;
    sBeforeScale = 0.0f;
    sCeiling = 9.0f;
    // The last scene's costs a step.
    for (CostEntry& c : sCosts[0]) c = CostEntry();
}

// Once per game frame, before it is rendered; `scaled` is what the frame is
// drawn at (kEyeScale, kScreenScale or kNoScale).
void updateScale(const vr::FrameInfo& frame, int scaled) {
    sNow = frame.time;
    sBudgetMs = frame.eyeBudgetMs;
    if (scaled != sScaled) {
        // Another presentation: it has its own scale, judged afresh.
        sScaled = scaled;
        sTimedEyes = sSlowEyes = sMissed = 0;
        sWorstMs = sSecondMs = 0.0f;
        sSumMs = 0.0f;
        sRecentCount = sRecentNext = 0;
        sChangedAt = sNow;
        sCeiling = 9.0f;
    }
    float& scale = activeScale();
    scale = fminf(scale, scaleMax());
    float fixed = fminf(fixedScale(), scaleMax());
    if (sScaled == kNoScale) {
        if (sTimersOk) pollTimers();
    } else if (fixed > 0.0f) {
        if (fabsf(fixed - scale) > 0.001f) {
            scale = fixed;
            sChangedAt = sNow;
            sLogChanges++;
            port_log("vr: %s held at %.2f (PETARI_FIXED_SCALE)", sScaled == kScreenScale ? "screen picture scale" : "render scale", scale);
        }
        if (sTimersOk) pollTimers();
    } else if (!metricsActive() && (sScaled == kScreenScale || !sTimersOk || sBudgetMs <= 0.0f)) {
        // Nothing to go by (the screen's picture is judged by the runtime's
        // counters only: the timers time an eye, and one eye draws it all).
        scale = fminf(fmaxf(1.0f, scaleMin()), scaleMax());
    } else {
        if (sTimersOk) pollTimers();
        if (sScaled == kEyeScale) learnFixedRatio(scale);
        float target = metricsActive() ? kTargetM * sMetricBudgetMs : kTarget * sBudgetMs;
        if (scale < scaleMin() - 0.001f) {
            setScale(scaleMin());  // the minimum was raised
        } else if (sMissed >= 2) {
            // The loop fell behind at this scale: down two steps, and leave
            // this scale alone for a while.
            sCeiling = scale - kScaleStep;
            sCeilingUntil = sNow + 4.0;
            setScale(scale - 2.0f * kScaleStep);
        } else if (sSlowEyes >= 2) {
            // Down at once, by about the pixel share the eyes are over (the
            // second slowest: the slowest may be a one-off).
            // (Only the pixel part shrinks with the scale.)
            float fixed = fixedPart(sSecondMs, scale), k = (sSecondMs - fixed) / (scale * scale);
            float fit = target > fixed && k > 0.0f ? sqrtf((target - fixed) / k) : 0.0f;
            float s = floorf(fit / kScaleStep + 0.001f) * kScaleStep;
            setScale(fminf(s, scale - kScaleStep));
        } else if (sTimedEyes >= (metricsActive() ? 1 : 24) && sNow - sChangedAt > (metricsActive() ? 1.2 : 1.5) && sNow - sLastMissAt > 1.5 &&
                   scale + kScaleStep <= scaleMax() + 0.001f) {
            // Up as far as what this scale costs now, scaled by pixels,
            // says fits the target (at most six steps), only the pixel part
            // growing (sFixedRatio).  A step measured in the last few
            // seconds counts with its own time too, and the slowest recent
            // reading scaled to the new size must fit under the limit.  Not
            // for a few seconds past a scale that missed refreshes.
            // The last 3 s of readings (the runtime's counters come once a
            // second), or the last second of timer queries.
            float now = 0.0f, recentWorst = 0.0f;
            if (!recentReadings(metricsActive() ? 3.0 : 1.0, &now, &recentWorst)) now = recentWorst = sSumMs / (float)sTimedEyes;
            float rest = fixedPart(now, scale);
            float slow = metricsActive() ? kSlowM * sMetricBudgetMs : kSlow * sBudgetMs;
            float top = sNow > sCeilingUntil ? scaleMax() : fminf(scaleMax(), sCeiling);
            const CostEntry* table = sCosts[costTable()];
            float next = scale, nextMs = now;
            for (int k = 1; k <= 6; k++) {
                float s2 = scale + k * kScaleStep;
                if (s2 > top + 0.001f) break;
                float grow = (s2 * s2) / (scale * scale);
                float p = rest + (now - rest) * grow;
                const CostEntry& c = table[scaleLevel(s2)];
                if (c.weight > 0.0f && sNow - c.at < 4.0) p = fmaxf(p, c.ms);
                float worst = rest + fmaxf(recentWorst - rest, 0.0f) * grow;
                if (p > target || worst > slow) break;
                next = s2;
                nextMs = p;
            }
            if (next > scale + 0.001f) {
                port_log("vr: %s up %.2f -> %.2f (an eye %.1f ms now, %.1f ms predicted, %.1f allowed)",
                         sScaled == kScreenScale ? "screen picture scale" : "render scale", scale, next, now, nextMs, target);
                setScale(next);
            }
        }
    }
    sLogMinScale = fminf(sLogMinScale, sScale);
    sLogMaxScale = fmaxf(sLogMaxScale, sScale);
    if (sScaled == kScreenScale) {
        sLogScreenMin = fminf(sLogScreenMin, sScreenScale);
        sLogScreenMax = fmaxf(sLogScreenMax, sScreenScale);
    }
    if (sNow - sLogAt >= 10.0) {
        if (sLogAt > 0.0 && sLogCount > 0) {
            port_log("vr: render scale %.2f-%.2f (now %.2f, %d changes); eye GPU %.1f ms avg %.1f max of %.1f; %d refreshes missed", sLogMinScale,
                     sLogMaxScale, sScale, sLogChanges, sLogSumMs / sLogCount, sLogWorstMs, sBudgetMs, sLogMissed);
        }
        if (sLogAt > 0.0 && sLogScreenMax > 0.0f) {
            port_log("vr: screen picture scale %.2f-%.2f (now %.2f, %d changes; lowest %.2f); %d refreshes missed", sLogScreenMin, sLogScreenMax,
                     sScreenScale, sLogChanges, fminf(1.0f, fmaxf(0.5f, 0.75f * sMinScale)), sLogMissed);
        }
        sLogScreenMin = 9.0f;
        sLogScreenMax = 0.0f;
        if (sLogAt > 0.0 && (sLogAppGpuCount > 0 || sLogUtilCount > 0)) {
            port_log("vr: runtime counters: app GPU %.1f ms a frame avg %.1f max (%d samples; %.1f ms an eye allowed), compositor GPU %.1f ms a refresh, "
                     "GPU %.0f%% busy avg %.0f%% max",
                     sLogAppGpuCount ? sLogAppGpuSum / sLogAppGpuCount : -1.0f, sLogAppGpuMax, sLogAppGpuCount, sMetricBudgetMs,
                     sLogCompGpuCount ? sLogCompGpuSum / sLogCompGpuCount : -1.0f, sLogUtilCount ? sLogUtilSum / sLogUtilCount : -1.0f, sLogUtilMax);
        }
        sLogAppGpuSum = sLogAppGpuMax = sLogCompGpuSum = sLogUtilSum = sLogUtilMax = 0.0f;
        sLogAppGpuCount = sLogCompGpuCount = sLogUtilCount = 0;
        sLogAt = sNow;
        sLogWorstMs = sLogSumMs = 0.0f;
        sLogCount = sLogChanges = sLogMissed = 0;
        sLogMinScale = 9.0f;
        sLogMaxScale = 0.0f;
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// SpaceWarp (Meta's Application SpaceWarp).  At 120 Hz the game's 60 frames
// a second go to the compositor with motion vectors and depth, and it
// synthesizes the refresh in between from them, instead of showing each
// frame twice: that doubled the image of everything moving across the view,
// in the VR view the whole world while it follows Mario.  A motion vector
// is how far the point seen at a pixel moved in normalized device
// coordinates since the last frame, the head's motion included.  They are
// worked out from the scene's depth, kept at the scene depth marker at the
// motion vector size: each point is taken to stay where it is in the world
// while the rig and the head move, except where the player's draws tagged
// the stencil buffer, which moves with Mario's centre.  The HUD panel and
// the virtual screen stay where they are in the room.  Objects moving on
// their own (enemies, platforms) still move at 60 frames a second.
// ---------------------------------------------------------------------------
namespace {

struct MotionFrame {
    bool valid = false;
    double time = 0.0;     // display time, seconds
    bool vr = false;       // the VR view (otherwise the virtual screen)
    bool snapped = false;  // the rig jumped
    xm::Mat4 eyeView[2];   // eye-from-stage
    xm::Mat4 stageFromWorld = xm::Mat4::identity();  // the rig
    bool player = false;
    xm::Vec3 playerStage{0, 0, 0};  // Mario's centre in the room
};
MotionFrame sMotionPrev, sMotionCur;
bool sMotionOn = false;  // this frame's motion vectors are rendered
int sMotionW = 0, sMotionH = 0;
gpu::EfbTarget sSnap[2];  // the scene's depth and player tags, per eye
bool sSnapTaken[2] = {false, false};
bool sPlayerJumped = false;  // Mario moved too far since the last frame for motion vectors
// Depth written for the far background (the sky, the virtual screen's
// surroundings): just short of the far plane, so the compositor takes the
// motion vectors given there rather than making up its own for empty pixels.
const float kFarDepth = 0.9999f;
// For the log.
int sLogMotionFrames = 0, sLogMotionCuts = 0, sLogNoSnapshot = 0, sLogJumps = 0;
double sLogMotionAt = 0.0;

// Stage points of the world seen this frame -> where they were in the last
// frame's stage (the rig's motion), and the same for points on Mario.
void motionDeltas(xm::Mat4* world, xm::Mat4* player) {
    *world = xm::Mat4::identity();
    *player = xm::Mat4::identity();
    sPlayerJumped = false;
    const MotionFrame& p = sMotionPrev;
    const MotionFrame& c = sMotionCur;
    if (!p.valid || !p.vr || !c.vr) return;
    *world = p.stageFromWorld * xm::inverse(c.stageFromWorld);
    *player = *world;
    if (p.player && c.player) {
        xm::Mat4 turn = *world;
        turn.at(0, 3) = turn.at(1, 3) = turn.at(2, 3) = 0.0f;
        // How far Mario moved in the world, in the room's metres: a warp
        // or a respawn is no motion to extrapolate.
        float moved = xm::length(p.playerStage - xm::transformPoint(*world, c.playerStage));
        if (moved < 0.3f) {
            *player = xm::translation(p.playerStage) * turn * xm::translation(c.playerStage * -1.0f);
        } else {
            sPlayerJumped = true;
        }
    }
}

void motionPass(const xm::Mat4& curToPrev, float depthOverride, float tag) {
    glUniformMatrix4fv(sMotionMatrix, 1, GL_FALSE, curToPrev.m);
    glUniform1f(sMotionDepthOverride, depthOverride);
    glUniform1f(sMotionTag, tag);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

// A panel's motion vectors (see kMotionQuadFs).
void motionQuad(GLuint texture, const xm::Mat4& mvp, float alphaMin, const xm::Mat4& curToPrev, float tag) {
    glUseProgram(sMotionQuadProgram);
    glUniformMatrix4fv(sMotionQuadMvp, 1, GL_FALSE, mvp.m);
    glUniformMatrix4fv(sMotionQuadMatrix, 1, GL_FALSE, curToPrev.m);
    glUniform1f(sMotionQuadAlphaMin, alphaMin);
    glUniform2f(sMotionQuadInvSize, 1.0f / sMotionW, 1.0f / sMotionH);
    glUniform1f(sMotionQuadTag, tag);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glBindSampler(0, 0);
    glUniform1i(sMotionQuadTex, 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

}  // namespace

void notePerformance(float appGpuMs, float compositorGpuMs, float gpuUtilization, int eyesPerFrame, int refreshesPerFrame, float refreshMs) {
    // Values no frame can have are not samples (the headset's first app GPU
    // time read 1497960 ms).
    float frameMs = refreshMs * (refreshesPerFrame > 0 ? refreshesPerFrame : 1);
    if (appGpuMs > 4.0f * frameMs) appGpuMs = -1.0f;
    if (compositorGpuMs > 2.0f * refreshMs) compositorGpuMs = -1.0f;
    if (gpuUtilization > 100.0f) gpuUtilization = -1.0f;
    if (compositorGpuMs >= 0.0f) {
        sLogCompGpuSum += compositorGpuMs;
        sLogCompGpuCount++;
    }
    if (gpuUtilization >= 0.0f) {
        sLogUtilSum += gpuUtilization;
        sLogUtilMax = fmaxf(sLogUtilMax, gpuUtilization);
        sLogUtilCount++;
        if (gpuUtilization > 95.0f && sScaled != kNoScale) sLastBusyAt = sNow;  // a full GPU (whoever fills it): no step up
    }
    if (appGpuMs <= 0.0f || appGpuMs == sLastAppGpuMs || eyesPerFrame <= 0 || refreshesPerFrame <= 0) return;  // no new sample
    sLastAppGpuMs = appGpuMs;
    sLogAppGpuSum += appGpuMs;
    sLogAppGpuMax = fmaxf(sLogAppGpuMax, appGpuMs);
    sLogAppGpuCount++;
    float compositor = compositorGpuMs > 0.0f ? compositorGpuMs : 0.0f;
    sMetricBudgetMs = (refreshMs - compositor) * refreshesPerFrame / eyesPerFrame;
    sMetricsAt = sNow;
    // Frames drawn at a scale that follows the load only (the VR view, the
    // screen's 3D pictures), at the current scale, and not just after a
    // change (the counter trails a frame or two).
    if (sScaled == kNoScale || sNow - sChangedAt < 0.3) return;
    float ms = appGpuMs / eyesPerFrame;
    sTimedEyes++;
    sSumMs += ms;
    noteReading(ms);
    recordCost(activeScale(), ms, true);
    if (ms > sWorstMs) {
        sSecondMs = sWorstMs;
        sWorstMs = ms;
    } else if (ms > sSecondMs) {
        sSecondMs = ms;
    }
    if (ms > kSlowM * sMetricBudgetMs) sSlowEyes++;
    if (ms >= kBusyM * sMetricBudgetMs) sLastBusyAt = sNow;
}

float renderScale() { return sScale; }
float hudDistance() { return sHudDistance; }
void hudPose(xm::Quat* rot, xm::Vec3* shift) {
    *rot = hudQuat();
    *shift = sHudShift;
}
bool recordReplays() { return sRecordReplays; }
const std::string& settingsPath() { return sSettingsPath; }
bool currentRigPose(float out[14]) {
    if (!sRig.valid) return false;
    rigPose(sRig, out);
    return true;
}

float groundRadius(float* view) {
    if (view) *view = sRig.curveAmount;
    return sRig.groundRadius;
}
float screenPictureScale() { return sScreenScale; }

void noteMissedRefreshes(int count) {
    // Not while the screen shows menus or a loading screen, nor right after
    // a scale change (reallocating the targets).
    if (count <= 0 || sScaled == kNoScale || sNow - sChangedAt < 0.3) return;
    if (sNow - sLastMissAt > 1.0) sMissed = 0;
    sMissed++;
    sLogMissed += count;
    sLastMissAt = sNow;
}

void init() {
    sCutawayTest = gpu::debugEnv("PETARI_CUTTEST") != nullptr;
    // A replay playing back applies the settings changed while it was
    // recorded, as its tape reaches them.
    port_replay_on_setting([](const char* key, float value) {
        if (const Setting* s = findSetting(key)) s->set(fminf(s->max, fmaxf(s->min, value)));
    });
    sBlit = linkBlit(kBlitPlain);

    sQuadProgram = link(kQuadVs, kQuadFs);
    sQuadTex = glGetUniformLocation(sQuadProgram, "uTex");
    sQuadMvp = glGetUniformLocation(sQuadProgram, "uMvp");
    sQuadOpaque = glGetUniformLocation(sQuadProgram, "uOpaque");
    sQuadBrightness = glGetUniformLocation(sQuadProgram, "uBrightness");
    sQuadAlpha = glGetUniformLocation(sQuadProgram, "uAlpha");
    sLayerProgram = link(kQuadVs, kLayerFs);
    sLayerTex = glGetUniformLocation(sLayerProgram, "uTex");
    sLayerMvp = glGetUniformLocation(sLayerProgram, "uMvp");
    sLayerUvScale = glGetUniformLocation(sLayerProgram, "uUvScale");
    sLaserProgram = link(kLaserVs, kLaserFs);
    sLaserMvp = glGetUniformLocation(sLaserProgram, "uMvp");
    sLaserCorners = glGetUniformLocation(sLaserProgram, "uCorners");
    sLaserColor = glGetUniformLocation(sLaserProgram, "uColor");
    sLaserShape = glGetUniformLocation(sLaserProgram, "uShape");
    sLaserRing = glGetUniformLocation(sLaserProgram, "uRing");
    sDimProgram = link(kBlitVs, kDimFs);
    sDimBrightness = glGetUniformLocation(sDimProgram, "uBrightness");
    sDimVignette = glGetUniformLocation(sDimProgram, "uVignette");
    sDimWipe = glGetUniformLocation(sDimProgram, "uWipe");
    sDimWipeColor = glGetUniformLocation(sDimProgram, "uWipeColor");
    sMotionProgram = link(kBlitVs, kMotionFs);
    sMotionDepth = glGetUniformLocation(sMotionProgram, "uDepth");
    sMotionMatrix = glGetUniformLocation(sMotionProgram, "uCurToPrev");
    sMotionDepthOverride = glGetUniformLocation(sMotionProgram, "uDepthOverride");
    sMotionMaxDepth = glGetUniformLocation(sMotionProgram, "uMaxDepth");
    sMotionTag = glGetUniformLocation(sMotionProgram, "uTag");
    sMotionQuadProgram = link(kQuadVs, kMotionQuadFs);
    sMotionQuadTex = glGetUniformLocation(sMotionQuadProgram, "uTex");
    sMotionQuadMvp = glGetUniformLocation(sMotionQuadProgram, "uMvp");
    sMotionQuadAlphaMin = glGetUniformLocation(sMotionQuadProgram, "uAlphaMin");
    sMotionQuadMatrix = glGetUniformLocation(sMotionQuadProgram, "uCurToPrev");
    sMotionQuadInvSize = glGetUniformLocation(sMotionQuadProgram, "uInvSize");
    sMotionQuadTag = glGetUniformLocation(sMotionQuadProgram, "uTag");
    glGenFramebuffers(1, &sMotionFbo);
    glGenVertexArrays(1, &sVao);
    gpu::renderer().init();
    // PETARI_MSAA=0|2|4: the eyes' MSAA samples, whatever the msaa setting
    // (read here: petari_debug.env is applied after static initializers).
    if (const char* m = getenv("PETARI_MSAA")) {
        sMsaaEnv = atoi(m) >= 2 ? atoi(m) : 0;
        port_log("vr: MSAA %dx (PETARI_MSAA)", sMsaaEnv);
    }
    // The game draws a 16:9 picture (its camera's aspect: the console is set
    // to widescreen) squeezed into its 640x456 frame, and the TV stretched it
    // back out.  These targets are 16:9, so the panels showing them keep the
    // picture's proportions (at 640:456 everything was 27% too narrow).
    ensureTarget(sHud, 1600, 900);
    for (BalloonPanel& p : sBalloons) ensureTarget(p.target, 1600, 900);
    ensureTarget(sFlat, 2048, 1152);
    initTimers();
    takeDefaults();
    port_input_set_camera_inverted(sInvertCamera);
    settingsInit(sSettingsPath.c_str());
}

// Render-thread time spent on the game frame being presented, summed over
// beginFrame and both eyes (which may be rendered on separate display
// refreshes), for port_perf_render.
static int64_t sRenderNs = 0, sUploadNs = 0;

// The VR view's event log (always on): each reset of the world (a jump
// behind a blink) with its cause, and every 10 s of VR view how much its
// horizon tilted on its own (the world's up turning between resets)
// against how much Mario's gravity turned.
struct HorizonStats {
    float time = 0.0f, tilt = 0.0f, tiltMax = 0.0f, tiltBusy = 0.0f, gravity = 0.0f;
    int resets = 0;
} sHorizon;

// The VR view's facing round the world's up (degrees, as the tape's
// cull_view yaw: atan2 of its x over its z), for the log.
float facingYaw() { return atan2f(sRig.forward.x, sRig.forward.z) * 57.29578f; }

void logRig(bool wasValid, xm::Vec3 prevUp, float dt) {
    if (sRig.snapped) {
        sHorizon.resets++;
        if (wasValid) {
            const gpu::CameraInfo& cam = gpu::renderer().camera();
            if (!strcmp(sRig.snapCause, "moved") || !strcmp(sRig.snapCause, "teleport") || !strcmp(sRig.snapCause, "away") ||
                !strcmp(sRig.snapCause, "back") || !strcmp(sRig.snapCause, "shot") || !strcmp(sRig.snapCause, "view") ||
                !strcmp(sRig.snapCause, "span")) {
                port_log("vr event: VR view reset (%s %.0f units; %s; facing %.0f deg)", sRig.snapCause, sRig.snapAmount,
                         (cam.flags & PORT_GX_CAMERA_CENTRE_PLAYER) ? "on Mario" : "on the camera's point", facingYaw());
            } else {
                port_log("vr event: VR view reset (%s %.0f deg; facing %.0f deg)", sRig.snapCause, sRig.snapAmount * 57.29578f, facingYaw());
            }
        }
        return;
    }
    if (dt <= 0.0f) return;
    float step = acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(prevUp, sRig.up))));
    float rate = step / dt;
    sHorizon.time += dt;
    sHorizon.tilt += step;
    sHorizon.tiltMax = fmaxf(sHorizon.tiltMax, rate);
    if (rate > 2.0f / 57.29578f) sHorizon.tiltBusy += dt;  // over 2 deg/s
    sHorizon.gravity += sRig.gravityRate * dt;
    if (sHorizon.time >= 10.0f) {
        port_log("vr event: horizon tilted %.0f deg in %.0f s (%.1f deg/s avg, %.0f max; tilting %.0f%% of the time), Mario's gravity %.0f deg; %d resets",
                 sHorizon.tilt * 57.29578f, sHorizon.time, sHorizon.tilt * 57.29578f / sHorizon.time, sHorizon.tiltMax * 57.29578f,
                 100.0f * sHorizon.tiltBusy / sHorizon.time, sHorizon.gravity * 57.29578f, sHorizon.resets);
        sHorizon = HorizonStats();
    }
}

void beginFrame(const FrameInfo& frame) {
    decideMultiview();
    // The head, for the camera editor's panels.
    editorHead((frame.eyes[0].position + frame.eyes[1].position) * 0.5f, xm::rotate(frame.eyes[0].orientation, xm::Vec3{0, 0, -1}));
    int64_t frameStartNs = port_host_time_ns();
    static double lastTime = 0;
    double now = frame.time;
    float dt = lastTime > 0 ? (float)(now - lastTime) : 0.0f;
    lastTime = now;
    if (dt > 0.1f) dt = 0.1f;

    gpu::Renderer& r = gpu::renderer();
    // Frames are prepared on the renderer's worker thread; this picks up the
    // newest finished one.  In the VR view a scene load's frames (no camera)
    // are passed over: the last scene stays to fade out over (below).
    // (Once a scene change from the VR view is black, a load's frame marked
    // to be seen over the black, the lives left after a miss, is taken.)
    static bool sSceneChange = getenv("PETARI_SHOW_STRAP") == nullptr;
    r.setHoldForCamera(sShownVrMode);
    r.setTakeHudOverBlack(sShownVrMode && sSceneChange && fadedOut());
    if (r.update()) {
        sLastFrame = r.frameNumber();
    }
    sUploadNs = port_host_time_ns() - frameStartNs;
    bool cameraOk = r.hasFrame() && r.camera().valid;
    bool wantVr = cameraOk && (r.camera().flags & PORT_GX_CAMERA_VR_VIEW) && !sGiantScreen;
    // Presentation changes happen at the darkest point of a fade, once the
    // wish has held for kSwitchDelay: scene changes (entering a terrace,
    // the title's start) have frames without a camera, or without the
    // VR view's flag, which flashed the virtual screen.  Meanwhile the
    // VR view without a camera stays dark.
    static bool sLastWant = false;
    static bool sLastCameraOk = false;
    static double sWantSince = 0.0;
    const double kSwitchDelay = 0.3;
    if (wantVr != sLastWant || cameraOk != sLastCameraOk) {
        sLastWant = wantVr;
        sLastCameraOk = cameraOk;
        sWantSince = now;
    }
    // A scene change from the VR view (into a dome and out, a galaxy's
    // start): the last scene fades to black, and the view stays black
    // through the load until the new scene has settled (kSwitchDelay), then
    // fades in on it, in whichever presentation it wants; never the virtual
    // screen in between.  (A load shorter than kLoadDelay just holds the
    // last frame.)  The boot is one too: black until the first scene with
    // a camera (the title) has settled, which otherwise came up on the
    // virtual screen until the switch to the VR view (PETARI_SHOW_STRAP:
    // the screen from the start, the strap screen on it).
    const double kLoadDelay = 0.1;
    static double sHeldSince = -1.0;
    if (r.heldForCamera()) {
        if (sHeldSince < 0.0) sHeldSince = now;
        if (now - sHeldSince >= kLoadDelay && !sSceneChange) {
            sSceneChange = true;
            sceneChangeScale(true);
        }
        sWantSince = now;  // the new scene settles from the load's end
    } else {
        sHeldSince = -1.0;
    }
    // (From whatever the fade is at: dark without a camera, the fade held
    // at black, never let a switch start.)
    if (!sSceneChange && wantVr != sShownVrMode && now - sWantSince >= kSwitchDelay && !sFadingOut) {
        sFadingOut = true;
    }
    if (sShownVrMode && !cameraOk && !sFadingOut) {
        sFade = 1.0f;
    }
    if (sSceneChange) {
        sFadingOut = false;
        sFade += dt / kFadeHalf;
        if (sFade > 1.0f) sFade = 1.0f;
        if (sFade >= 1.0f && cameraOk && !r.heldForCamera() && now - sWantSince >= kSwitchDelay) {
            sSceneChange = false;
            sceneChangeScale(false);  // judged on the new scene only
            sShownVrMode = wantVr;
            sRig.valid = false;  // start the new scene framed on the player
        }
    } else if (sFadingOut) {
        sFade += dt / kFadeHalf;
        if (sFade >= 1.0f) {
            sFade = 1.0f;
            sFadingOut = false;
            sShownVrMode = wantVr;
            sRig.valid = false;  // start the VR view framed on the player
        }
    } else if (sFade > 0.0f) {
        sFade -= dt / kFadeHalf;
        if (sFade < 0.0f) sFade = 0.0f;
    }
    updateSkipIndicator(dt);
    sVrMode = sShownVrMode && r.hasFrame() && r.camera().valid;
    sHudOverBlack = sShownVrMode && sSceneChange && r.hasFrame() && !r.camera().valid && r.hudOverBlack();
    sVrViewShown.store(sVrMode ? 1 : 0);
    // Talk balloons at their speakers: in the VR view, with the HUD on a
    // layer of its own (PETARI_HUD_BALLOONS=1: on the HUD, as before).
    static const bool sHudBalloons = getenv("PETARI_HUD_BALLOONS") != nullptr;
    gpu::EfbTarget* balloonTargets[gpu::kMaxBalloons];
    for (int k = 0; k < gpu::kMaxBalloons; k++) balloonTargets[k] = &sBalloons[k].target;
    // (Not on the title and file select; in a dome's galaxy choice, its
    // galaxies' name plates.)
    bool worldBalloons = sVrMode && sUiLayers && !sHudBalloons && (!(r.camera().flags & PORT_GX_CAMERA_MENU) || (r.camera().flags & PORT_GX_CAMERA_DOME));
    r.setBalloonTargets(balloonTargets, worldBalloons ? gpu::kMaxBalloons : 0);
    // The room around the giant screen (passthrough) fades in and out with
    // the setting; the VR view fills the view itself.
    float room = sPassthrough && sPassAvailable && sGiantScreen && !sShownVrMode ? 1.0f : 0.0f;
    sPassAmount = room > sPassAmount ? fminf(room, sPassAmount + dt / 0.3f) : fmaxf(room, sPassAmount - dt / 0.3f);
    sVanillaShown = false;
    bool fpWas = sFirstPersonShown;
    sFirstPersonShown = false;
    gpu::setHidePlayer(false);  // (the first-person view sets it again below)
    if (sVrMode && (r.camera().flags & PORT_GX_CAMERA_MENU)) {
        // The title and file select are composed for the game camera, with
        // things close in front of it: shown from it, as a 3D scene round
        // the player rather than a world round Mario.  The camera sits where
        // its view exactly fills the HUD panel (so the menus' 2D cursor and
        // buttons lie over the 3D things they belong to), the world scaled
        // so the point it watches is kMenuDepth away.  A larger panel
        // (hud_size) keeps the camera where it fills the panel at size 1
        // and widens the world across the view by as much, not in depth:
        // moving the camera back instead put the 3D things behind the
        // player's eyes' viewpoint and drew them smaller than the 2D ones.
        const gpu::CameraInfo& cam = r.camera();
        float fovy = cam.fovy > 1.0f ? cam.fovy : 45.0f;
        float halfHeight = 0.5f * (sHudWidth / sHudSize) * (float)sHud.height / (float)sHud.width;
        float behind = halfHeight / tanf(fovy * 0.5f * 3.14159265f / 180.0f);
        xm::Vec3 eye = sHudCenter + xm::Vec3{0.0f, 0.0f, behind};
        float watched = xm::length(xm::Vec3{cam.watch[0] - cam.pos[0], cam.watch[1] - cam.pos[1], cam.watch[2] - cam.pos[2]});
        float scale = watched > 1.0f ? kMenuDepth / watched : 1.0f / 500.0f;
        xm::Mat4 widen = xm::scale(scale);
        widen.at(0, 0) *= sHudSize;
        widen.at(1, 1) *= sHudSize;
        sStageFromView = xm::translation(eye) * widen;
        sRig.valid = false;  // gameplay starts afresh after it
        sRig.turnRate = 0.0f;
        sVignette = 0.0f;
        sCutAmount = 0.0f;
        std::lock_guard<std::mutex> lock(sCullLock);
        sCullValid = false;  // the game culls with its own camera, which this is
    } else if (sVrMode && sDevFirstPerson && (r.camera().flags & PORT_GX_CAMERA_PLAYER)) {
        // First person (rough, for fun): life size (a game unit a
        // centimetre), Mario's feet on the real floor where you stood as it
        // began, so your eyes are your own height above them (the floor from
        // the runtime's STAGE space: the stage space's y = 0 is the head's
        // height as the session began, and feet there put the eyes at
        // Mario's feet; without one, kEyeHeight below that); the world's up
        // Mario's (against his gravity: the ground under you stays the
        // floor on a planet, a wall or a ceiling), its facing carried along
        // as that up turns and otherwise turned only by snap turns; Mario
        // left out of the eyes.  Jumps carry you with him.  His up eases
        // in (kUpHalfLife, at most kUpRate) with the turn vignette; a jump
        // of over kUpSnap at once is a blink.
        const gpu::CameraInfo& cam = r.camera();
        const float kUnit = 0.01f;           // metres a game unit
        const float kCentreToFeet = 70.0f;   // Mario's centre above his feet, game units
        const float kEyeHeight = 1.6f;       // the head over the floor when the runtime has no floor, metres
        xm::Vec3 head = (frame.eyes[0].position + frame.eyes[1].position) * 0.5f;
        const float kUpHalfLife = 0.08f;     // s
        const float kUpRate = 3.14159265f;   // rad/s (180 degrees a second)
        const float kUpSnap = 1.0472f;       // rad (60 degrees)
        xm::Vec3 marioUp{cam.playerUp[0], cam.playerUp[1], cam.playerUp[2]};
        bool hasUp = xm::length(marioUp) > 0.5f;
        marioUp = hasUp ? xm::normalize(marioUp) : sFpUp;
        float floorY = frame.floorKnown ? frame.floorY : -kEyeHeight;
        float upTurned = 0.0f;  // rad this update
        if (!fpWas) {
            sFpUp = hasUp ? marioUp : xm::Vec3{0, 1, 0};
            sFpForward = {cam.playerFront[0], cam.playerFront[1], cam.playerFront[2]};
            squareFpForward();
            sFpOrigin = {head.x, floorY, head.z};
            port_log("vr: first person on: the head %.2f m over the %s floor", head.y - floorY, frame.floorKnown ? "real" : "assumed");
        } else {
            float angle = acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(sFpUp, marioUp))));
            if (angle > 1e-4f) {
                // About the axis between the two ups; for a half turn, about
                // the view's own right.
                xm::Vec3 axis = xm::cross(sFpUp, marioUp);
                axis = xm::length(axis) > 1e-4f ? xm::normalize(axis) : xm::normalize(xm::cross(sFpForward, sFpUp));
                float step = angle;
                if (angle > kUpSnap) {
                    if (sFade <= 0.0f) sFade = 1.0f;  // cut to black and fade back in
                    port_log("vr: first person: gravity turned %.0f deg at once (a blink)", angle * 57.29578f);
                } else {
                    step = fminf(angle * (1.0f - expf(-dt * 0.6931472f / kUpHalfLife)), kUpRate * dt);
                }
                sFpUp = xm::normalize(turnAbout(sFpUp, axis, step));
                sFpForward = turnAbout(sFpForward, axis, step);
                squareFpForward();
                upTurned = angle > kUpSnap ? 0.0f : step;
            }
        }
        xm::Vec3 up = sFpUp;
        sFpOrigin.y = floorY;  // (a recentre moves the stage space)
        sFirstPersonShown = true;
        gpu::setHidePlayer(true);
        xm::Vec3 feet = xm::Vec3{cam.player[0], cam.player[1], cam.player[2]} - marioUp * kCentreToFeet;
        xm::Vec3 rgt = xm::normalize(xm::cross(sFpForward, up)), back = sFpForward * -1.0f;
        xm::Mat4 rot = xm::Mat4::identity();
        rot.at(0, 0) = rgt.x, rot.at(0, 1) = rgt.y, rot.at(0, 2) = rgt.z;
        rot.at(1, 0) = up.x, rot.at(1, 1) = up.y, rot.at(1, 2) = up.z;
        rot.at(2, 0) = back.x, rot.at(2, 1) = back.y, rot.at(2, 2) = back.z;
        xm::Mat4 stageFromWorld = xm::translation(sFpOrigin) * xm::scale(kUnit) * rot * xm::translation(feet * -1.0f);
        sStageFromView = stageFromWorld * xm::inverse(xm::fromRows3x4(cam.view));
        sStageScale = kUnit;
        sWorldFromStage = xm::inverse(stageFromWorld);
        sVanillaShown = true;  // (rays and culling through sWorldFromStage)
        sRig.valid = false;    // the VR view starts afresh when switched back
        sRig.turnRate = 0.0f;
        // The turn vignette, as the VR view's for its turns.
        float rate = dt > 1e-4f ? upTurned / dt : 0.0f;
        float vignette = fminf(1.0f, fmaxf(0.0f, (rate - 0.35f) / 1.15f)) * 0.85f * sVignetteStrength;
        sVignette += (vignette - sVignette) * fminf(1.0f, dt * (vignette > sVignette ? 12.0f : 4.0f));
        sCutAmount = 0.0f;
        publishCullView(frame, cam);
    } else if (sVrMode && sDevVanilla) {
        // The vanilla camera: the game camera at the head (the stage's
        // origin), looking ahead; nothing smoothed, levelled or held.
        sStageScale = fmaxf(sRigParams.scale, 1e-5f);
        sStageFromView = xm::scale(sStageScale);
        sWorldFromStage = xm::inverse(sStageFromView * xm::fromRows3x4(r.camera().view));
        sVanillaShown = true;
        sRig.valid = false;  // the VR view starts afresh when switched back
        sRig.turnRate = 0.0f;
        sVignette = 0.0f;
        sCutAmount = 0.0f;
        publishCullView(frame, r.camera());
    } else if (sVrMode) {
        bool wasValid = sRig.valid;
        xm::Vec3 prevPivot = sRig.pivot;
        xm::Vec3 prevUp = sRig.up;
        // The small planet view's own settings where Mario is (a "planet"
        // camera tweak, the record's words 47-51; 0: the global one).
        vr::RigParams rigParams = sRigParams;
        const float* planet = r.camera().planet;
        if (planet[0] > 0.0f) rigParams.curvePlanetRadius = planet[0];
        if (planet[1] > 0.0f) rigParams.curveElevation = planet[1] / 57.29578f;
        if (planet[2] != 0.0f) rigParams.curveCentreBelow = planet[2] / 57.29578f;
        if (planet[3] > 0.0f) rigParams.curveFar = planet[3];
        if (planet[4] > 0.0f) rigParams.curveNear = planet[4];
        // The VR view's distance here (a "zoom" tweak, word 52: of the
        // global one), its height with it so the view keeps its angle.
        float zoom = r.camera().zoom > 0.0f ? r.camera().zoom : 1.0f;
        // Its own offset (metres), turn and tilt (degrees) and world size
        // there (words 53-58: "offset", "turn", "tilt", "world" tweaks; the
        // camera editor).
        float offX = r.camera().offset[0], offY = r.camera().offset[1], offZ = r.camera().offset[2];
        float turnDeg = r.camera().turn, tiltDeg = r.camera().tilt;
        float world = r.camera().world > 0.0f ? r.camera().world : 1.0f;
        // The camera editor's grab: its values, shown as they are.
        float previewOffset[3], previewTurn, previewZoom;
        bool preview = editorPreview(previewOffset, &previewTurn, &previewZoom);
        if (preview) {
            offX = previewOffset[0], offY = previewOffset[1], offZ = previewOffset[2];
            turnDeg = previewTurn;
            zoom = previewZoom;
        }
        // Eased, not taken at once: one planet can lie across two zones
        // (Good Egg's planetoid between StarEggRoadZone and
        // ReverseGravityTowerZone, only one with its own vantage), and each
        // crossing swung the eye round Mario in a frame.  Taken at once when
        // the VR view starts afresh.
        {
            static float sEased[12];
            float* goal[12] = {&rigParams.curvePlanetRadius, &rigParams.curveElevation, &rigParams.curveCentreBelow, &rigParams.curveFar,
                               &rigParams.curveNear, &zoom, &offX, &offY, &offZ, &turnDeg, &tiltDeg, &world};
            float k = wasValid && !preview ? 1.0f - expf(-dt / 0.35f) : 1.0f;
            for (int i = 0; i < 12; i++) {
                sEased[i] += (*goal[i] - sEased[i]) * k;
                *goal[i] = sEased[i];
            }
        }
        // (The anchor and the offset are metres at world size 1: the rig
        // scales both with the world size; the offset goes on last, in every
        // mode.)
        rigParams.anchor = rigParams.anchor * zoom;
        rigParams.viewOffset = xm::Vec3{offX, offY, offZ};
        rigParams.scale *= world;
        rigParams.viewTurn = turnDeg / 57.29578f;
        rigParams.viewTilt = tiltDeg / 57.29578f;
        sStageFromView = updateRig(sRig, rigParams, r.camera(), dt);
        if (sRig.recentred) {
            port_log("vr event: behind Mario (%.0f deg, %s)", sRig.recentreAmount * 57.29578f, sRig.recentreBlink ? "a blink" : "smoothly");
        }
        sStageScale = sRig.scale;
        logRig(wasValid, prevUp, dt);
        static const bool sRigLog = getenv("PETARI_RIGLOG") != nullptr;
        if (sRigLog && wasValid && (sRig.snapped || sRig.turnRate > 1.0f)) {
            const float* w = r.camera().watch;
            port_log("vr: rig %s: watch moved %.0f from the pivot, turn %.2f rad/s, up %.2f %.2f %.2f", sRig.snapped ? "snapped" : "turning",
                     xm::length(xm::Vec3{w[0], w[1], w[2]} - prevPivot), sRig.turnRate, sRig.up.x, sRig.up.y, sRig.up.z);
        }
        // Comfort vignette while the world turns (0.35 rad/s .. 1.5 rad/s),
        // easing in and out.
        float target = fminf(1.0f, fmaxf(0.0f, (sRig.turnRate - 0.35f) / 1.15f)) * 0.85f * sVignetteStrength;
        sVignette += (target - sVignette) * fminf(1.0f, dt * (target > sVignette ? 12.0f : 4.0f));
        // Grow the cutaway in over ~0.15 s while level geometry hides the
        // player, and out over ~0.3 s once it no longer does.
        bool hidden = sCutawayOn && (sCutawayTest || (r.camera().flags & PORT_GX_CAMERA_OCCLUDED));
        sCutAmount = hidden ? fminf(1.0f, sCutAmount + dt / 0.15f) : fmaxf(0.0f, sCutAmount - dt / 0.3f);
        if (sRig.snapped && sFade <= 0.0f) {
            sFade = 1.0f;  // cut to black and fade back in
        }
        publishCullView(frame, r.camera());
    } else {
        std::lock_guard<std::mutex> lock(sCullLock);
        sCullValid = false;
    }
    updateHudFollow(frame, dt);
    // The render scale of what the frame is: the VR view's eyes, or a 3D
    // picture on the screen.
    bool screen3d = !sVrMode && r.hasFrame() && r.camera().valid;
    updateScale(frame, sVrMode ? kEyeScale : screen3d ? kScreenScale : kNoScale);
    // The giant screen's gameplay (any frame of it with a 3D camera) as a
    // stereo pair; the screen's 3D pictures at the screen's render scale.
    sStereoFrame = sStereoScreen && sGiantScreen && screen3d;
    float picture = (sStereoFrame ? sStereoSize : 1.0f) * (screen3d ? sScreenScale : 1.0f);
    int pictureW = (int)lroundf(sFlat.width * picture), pictureH = (int)lroundf(sFlat.height * picture);
    sScaledFrame = screen3d && !sStereoFrame && pictureW < sFlat.width;
    if (sStereoFrame) {
        for (gpu::EfbTarget& t : sFlatPair) {
            ensureTarget(t, pictureW, pictureH);
        }
        updateStereo(frame, r.camera(), dt);
    } else if (sScaledFrame) {
        ensureTarget(sFlatPair[0], pictureW, pictureH);
    }
    // The eye targets at the current render scale (the swapchain images are
    // at swapchainScale()).
    for (int e = 0; e < 2; e++) {
        float f = sScale / swapchainScale();
        ensureTarget(sEye[e], (int)lroundf(frame.eyes[e].width * f), (int)lroundf(frame.eyes[e].height * f), 1, eyeSamples(), true);
    }
    if (sMultiview && sEye[0].width == sEye[1].width && sEye[0].height == sEye[1].height) {
        ensureTarget(sEyes, sEye[0].width, sEye[0].height, 2, eyeSamples(), true);
    }
    {
        bool changed = sFoveation != sFoveationApplied;
        sFoveationApplied = sFoveation;
        for (int e = 0; e < 2; e++) applyFoveation(sEye[e], frame, e, changed);
        applyFoveation(sEyes, frame, 0, changed);
    }
    sStereoDone = false;
    // SpaceWarp: this frame's view of the world, for its motion vectors.
    sMotionOn = frame.motion && sMotionW > 0;
    if (sMotionOn) {
        // After a gap (frames without motion vectors, a pause) the last
        // frame with them is no base for motion.
        if (sMotionPrev.valid && frame.time - sMotionPrev.time > 0.05) {
            sMotionPrev.valid = false;
        }
        MotionFrame m;
        m.valid = true;
        m.time = frame.time;
        m.vr = sVrMode;
        for (int e = 0; e < 2; e++) {
            m.eyeView[e] = frame.eyes[e].view;
        }
        if (sVrMode) {
            const gpu::CameraInfo& cam = r.camera();
            m.snapped = sRig.snapped;
            m.stageFromWorld = sStageFromView * xm::fromRows3x4(cam.view);
            if (cam.flags & PORT_GX_CAMERA_PLAYER) {
                m.player = true;
                m.playerStage = xm::transformPoint(m.stageFromWorld, {cam.player[0], cam.player[1], cam.player[2]});
            }
        }
        sMotionCur = m;
        for (int e = 0; e < 2; e++) {
            if (sSnap[e].width != sMotionW || sSnap[e].height != sMotionH) {
                if (sSnap[e].fbo) r.destroyTarget(sSnap[e]);
                sSnap[e] = r.createDepthTarget(sMotionW, sMotionH);
            }
            sSnapTaken[e] = false;
        }
    }
    sRenderNs = port_host_time_ns() - frameStartNs;
}

// The VR view's camera for one eye.
gpu::EyeView makeEyeView(int eye, const FrameInfo& frame) {
    gpu::Renderer& r = gpu::renderer();
    const EyeInfo& ei = frame.eyes[eye];
    gpu::EyeView ev;
    ev.index = eye;
    xm::Mat4 eyeFromView = ei.view * sStageFromView;
    toRowMajor(eyeFromView, ev.view);
    toRowMajor(ei.proj, ev.proj);
    setCutaway(ev, eyeFromView, r.camera(), sCutAmount, sCutawayTest ? 3.0f : 1.0f);
    // The eye in game view space (game units): lights on the game's
    // camera are lit from it.
    xm::Mat4 viewFromEye = xm::inverse(eyeFromView);
    ev.eyePos[0] = viewFromEye.at(0, 3);
    ev.eyePos[1] = viewFromEye.at(1, 3);
    ev.eyePos[2] = viewFromEye.at(2, 3);
    ev.depthSnapshot = sMotionOn ? &sSnap[eye] : nullptr;
    return ev;
}

void setEyeImage(GLuint arrayTexture, int texW, int texH) {
    sDirectTex = arrayTexture;
    sDirectTexW = texW;
    sDirectTexH = texH;
}

bool eyesDirect() { return sDirectDone; }
int foveationLevel() { return sFoveation; }

// sDevFoveaCorner: the foveation of the eye image `tex` (both layers) set
// for its lower left w x h, where the eye is drawn: the focal point at the
// lens centre there, the fovea and the falloff scaled with the corner, as
// the foveation setting has them for a whole image.
void foveateCorner(const FrameInfo& frame, GLuint tex, int w, int h, int texW, int texH) {
    typedef void (*FoveationParams)(GLuint, GLuint, GLuint, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat);
    static FoveationParams params = (FoveationParams)eglGetProcAddress("glTextureFoveationParametersQCOM");
    if (!params || texW <= 0 || texH <= 0) return;
    static const float kGain[4] = {0.0f, 2.0f, 3.0f, 4.0f};
    static const float kArea[4] = {0.0f, 0.5f, 1.0f, 1.0f};
    float sx = (float)w / texW, sy = (float)h / texH;
    // Density falls with the square of the distance from the focal point
    // in the image's coordinates: in a corner s of the image, gain / s^2
    // falls off as gain does over the whole.
    float s = 0.5f * (sx + sy);
    float gainX = kGain[sFoveation] / (sx * sx), gainY = kGain[sFoveation] / (sy * sy), area = kArea[sFoveation] * s;
    while (glGetError() != GL_NO_ERROR) {
    }
    for (int l = 0; l < 2; l++) {
        const xm::Mat4& p = frame.eyes[l].proj;
        float fx = fminf(0.5f, fmaxf(-0.5f, -p.m[8])), fy = fminf(0.5f, fmaxf(-0.5f, -p.m[9]));
        params(tex, (GLuint)l, 0, -1.0f + (fx + 1.0f) * sx, -1.0f + (fy + 1.0f) * sy, gainX, gainY, area);
    }
    static bool sLogged = false;
    GLenum err = glGetError();
    if (!sLogged) {
        sLogged = true;
        port_log("vr: foveation on the eye image's corner %dx%d of %dx%d (gain %.1f,%.1f area %.2f)%s", w, h, texW, texH, gainX, gainY, area,
                 err != GL_NO_ERROR ? ": refused by the driver" : "");
    }
}

// The multiview pass straight into the eye image, when it can: false to
// go through sEyes and the composite.
bool renderDirect(const FrameInfo& frame) {
    gpu::Renderer& r = gpu::renderer();
    // Not with the room showing (the composite makes the picture opaque),
    // or a picture larger than the image (supersampled: the composite
    // scales it down).
    if (!sDirectOk || !sDirectTex || sPassAmount > 0.0f || sEye[0].width > sDirectTexW || sEye[0].height > sDirectTexH ||
        sEyes.samples != sEye[0].samples) {
        return false;
    }
    int samples = sEye[0].samples;
    if (sDirect.texW != sDirectTexW || sDirect.texH != sDirectTexH || sDirect.samples != r.msaaSamples(samples, 2)) {
        if (sDirect.fbo) r.destroyTarget(sDirect);
        sDirect = r.createExternalTarget(sDirectTexW, sDirectTexH, 2, samples);
        port_log("vr: direct target %dx%d, %dx MSAA", sDirectTexW, sDirectTexH, sDirect.samples);
    }
    if (std::find(sDirectRaw.begin(), sDirectRaw.end(), sDirectTex) == sDirectRaw.end()) {
        glBindTexture(GL_TEXTURE_2D_ARRAY, sDirectTex);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, 0x8A48 /* GL_TEXTURE_SRGB_DECODE_EXT */, 0x8A4A /* GL_SKIP_DECODE_EXT */);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        sDirectRaw.push_back(sDirectTex);
    }
    if (!r.attachColor(sDirect, sDirectTex)) {
        return false;
    }
    sDirect.width = sEye[0].width;
    sDirect.height = sEye[0].height;
    if (sDevFoveaCorner && sFoveation > 0) foveateCorner(frame, sDirectTex, sDirect.width, sDirect.height, sDirectTexW, sDirectTexH);
    gpu::EyeView ev[2] = {makeEyeView(0, frame), makeEyeView(1, frame)};
    beginEyeTimer(true, 2);
    glDisable(0x8DB9 /* GL_FRAMEBUFFER_SRGB_EXT */);
    bool done = r.renderStereo(sDirect, ev, &sHud);
    glEnable(0x8DB9);
    endEyeTimer();
    return done;
}

// The visibility mask in each eye's clip space for this frame (see
// sDevVisibilityMask).
void updateEyeMask(const FrameInfo& frame) {
    gpu::setEyeMaskOn(sDevVisibilityMask);
    if (!sDevVisibilityMask) return;
    for (int e = 0; e < 2; e++) {
        std::vector<float> t = sMaskTangent[e];
        if (sOwnFovKnown[e]) {
            // Outside the eye's own field of view (symmetric projection):
            // four bands round it, out past any view.
            const float* f = sOwnFov[e];
            const float big = 20.0f;
            auto rect = [&t](float x0, float y0, float x1, float y1) {
                const float q[12] = {x0, y0, x1, y0, x1, y1, x0, y0, x1, y1, x0, y1};
                t.insert(t.end(), q, q + 12);
            };
            rect(-big, -big, f[0], big);
            rect(f[1], -big, big, big);
            rect(f[0], -big, f[1], f[2]);
            rect(f[0], f[3], f[1], big);
        }
        const xm::Mat4& p = frame.eyes[e].proj;
        std::vector<float> clip(t.size());
        for (size_t i = 0; i + 1 < t.size(); i += 2) {
            float x = t[i], y = t[i + 1];
            float cx = p.at(0, 0) * x + p.at(0, 1) * y - p.at(0, 2) + p.at(0, 3);
            float cy = p.at(1, 0) * x + p.at(1, 1) * y - p.at(1, 2) + p.at(1, 3);
            float cw = p.at(3, 0) * x + p.at(3, 1) * y - p.at(3, 2) + p.at(3, 3);
            clip[i] = cx / cw;
            clip[i + 1] = cy / cw;
        }
        gpu::setEyeMask(e, clip.data(), (int)(clip.size() / 2));
    }
}

void setVisibilityMask(int eye, const float* tangentXY, int count) {
    if (eye < 0 || eye > 1) return;
    sMaskTangent[eye].assign(tangentXY, tangentXY + (tangentXY ? count * 2 : 0));
}

void setEyeOwnFov(int eye, float tanLeft, float tanRight, float tanDown, float tanUp) {
    if (eye < 0 || eye > 1) return;
    sOwnFov[eye][0] = tanLeft;
    sOwnFov[eye][1] = tanRight;
    sOwnFov[eye][2] = tanDown;
    sOwnFov[eye][3] = tanUp;
    sOwnFovKnown[eye] = true;
}

void prepareEyes(const FrameInfo& frame) {
    sStereoDone = false;
    sDirectDone = false;
    updateEyeMask(frame);
    gpu::Renderer& r = gpu::renderer();
    if (!sMultiview || !r.hasFrame() || !sVrMode || sEyes.width != sEye[0].width || sEyes.height != sEye[0].height) {
        return;
    }
    if (renderDirect(frame)) {
        sDirectDone = sStereoDone = true;
        sDirectFrames++;
        sHudFresh = true;
        sHudDraws = r.hudDrawCount();
        sHudOverWipe = r.drawsOverWipe() > 0 && sHudDraws > 0;
        updateBalloon(frame, r);
        sSnapTaken[0] = sSnapTaken[1] = sMotionOn && r.snapshotTaken();
        sStereoFrames++;
        if (sStereoFrames + sStereoFallbacks >= 600) {
            port_log("vr: multiview %d of %d frames (%d direct; the rest eye by eye)", sStereoFrames, sStereoFrames + sStereoFallbacks, sDirectFrames);
            sStereoFrames = sStereoFallbacks = sDirectFrames = 0;
        }
        return;
    }
    if (sEyes.samples != sEye[0].samples) {
        // MSAA the multiview target can't have: the eyes go one by one with it.
        static bool sLogged = false;
        if (!sLogged) {
            sLogged = true;
            port_log("vr: multiview without the eyes' %dx MSAA here: eye by eye instead", sEye[0].samples);
        }
        return;
    }
    gpu::EyeView ev[2] = {makeEyeView(0, frame), makeEyeView(1, frame)};
    beginEyeTimer(true, 2);
    sStereoDone = r.renderStereo(sEyes, ev, &sHud);
    endEyeTimer();
    if (sStereoDone) {
        sHudFresh = true;
        sHudDraws = r.hudDrawCount();
        sHudOverWipe = r.drawsOverWipe() > 0 && sHudDraws > 0;
        updateBalloon(frame, r);
        sSnapTaken[0] = sSnapTaken[1] = sMotionOn && r.snapshotTaken();
        sStereoFrames++;
    } else {
        sStereoFallbacks++;  // its programs are still compiling (or EFB copies in its HUD)
    }
    if (sStereoFrames + sStereoFallbacks >= 600) {
        port_log("vr: multiview %d of %d frames (%d direct; the rest eye by eye)", sStereoFrames, sStereoFrames + sStereoFallbacks, sDirectFrames);
        sStereoFrames = sStereoFallbacks = sDirectFrames = 0;
    }
}

void setMultiview(bool on) {
    decideMultiview();
    sMultiview = on && gpu::renderer().multiviewSupported() && sBlitLayered.program;
    sStereoDone = sDirectDone = false;
}

bool eyesMultiview() { return sStereoDone; }

int setEyeMsaa(int samples) {
    int had = sEye[0].samples;
    sMsaaDebug = samples;
    for (gpu::EfbTarget& t : sEye) {
        if (t.fbo) ensureTarget(t, t.width, t.height, 1, eyeSamples());
    }
    return had;
}

void drawPanelsBehindControllers(int eye, const xm::Mat4& viewProj);

// The eye image's depth (the controllers') cleared to far, over the whole
// image: the game's renderer leaves its own clear depth (the EFB's clear Z)
// and scissor set, which left parts of it at other depths.
void clearEyeDepth() {
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClearDepthf(1.0f);
    // The stencil too (nothing here uses it): clearing only the depth of a
    // depth-stencil image made the tiler load both (0.11 ms an eye).
    glStencilMask(0xFF);
    glClearStencil(0);
    glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}

Extent renderEye(int eye, const FrameInfo& frame, GLuint fbo, int width, int height) {
    int64_t eyeStartNs = port_host_time_ns();
    sWipeDim = 0.0f;
    gpu::Renderer& r = gpu::renderer();
    // A multiview pass (prepareEyes) was timed on its own.
    bool stereo = sStereoDone && r.hasFrame() && sVrMode;
    if (!stereo) beginEyeTimer(r.hasFrame() && sVrMode);
    const EyeInfo& ei = frame.eyes[eye];
    xm::Mat4 viewProj = ei.proj * ei.view;
    Extent used{width, height};

    if (r.hasFrame() && sVrMode) {
        // The VR view goes out at its render size (the lower left part of
        // the image) and the compositor does the one scaling to the
        // display; bilinear here first only blurred it.  Not
        // while the settings panel is up: it and the pause menu are drawn
        // into the same image, and their text lost a third of its pixels.
        bool direct = sDirectDone && stereo;
        if (direct) {
            used = {sDirect.width, sDirect.height};  // drawn there already
        } else if ((sUiLayers || !settingsShown()) && sEye[eye].width <= width && sEye[eye].height <= height) {
            used = {sEye[eye].width, sEye[eye].height};
        }
        xm::Mat4 eyeFromView = ei.view * sStageFromView;
        if (!stereo) {
            gpu::EyeView ev = makeEyeView(eye, frame);
            r.render(sEye[eye], &ev, &sHud, eye == 0 ? gpu::HudMode::Target : gpu::HudMode::Skip);
            if (eye == 0) {
                sHudFresh = true;
                sHudDraws = r.hudDrawCount();
                sHudOverWipe = r.drawsOverWipe() > 0 && sHudDraws > 0;
                updateBalloon(frame, r);
            }
            sSnapTaken[eye] = sMotionOn && r.snapshotTaken();
        }
        // The VR view's picture: this eye's target, or its layer of sEyes.
        const gpu::EfbTarget& src = stereo ? sEyes : sEye[eye];

        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        // The composite covers the whole image: no need to load its old
        // contents into the tiles (direct: the picture is the contents).
        // The depth (for the controllers) starts cleared.
        const GLenum attachments[3] = {GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT, GL_COLOR_ATTACHMENT0};
        glInvalidateFramebuffer(GL_FRAMEBUFFER, direct ? 2 : 3, attachments);
        clearEyeDepth();
        glViewport(0, 0, used.width, used.height);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        // The game's screen wipe, across the whole view.
        int wipeKind;
        float wipeClosed;
        unsigned int wipeRgb;
        currentWipe(&wipeKind, &wipeClosed, &wipeRgb);
        sWipeDim = wipeClosed;
        float cx = 0.5f, cy = 0.5f;
        if (wipeKind == 1 && (r.camera().flags & PORT_GX_CAMERA_PLAYER)) {
            const float* v = r.camera().view;
            const float* p = r.camera().player;
            xm::Vec3 inView = {v[0] * p[0] + v[1] * p[1] + v[2] * p[2] + v[3], v[4] * p[0] + v[5] * p[1] + v[6] * p[2] + v[7],
                               v[8] * p[0] + v[9] * p[1] + v[10] * p[2] + v[11]};
            xm::Vec3 e = xm::transformPoint(eyeFromView, inView);
            const xm::Mat4& pr = ei.proj;
            float clipX = pr.m[0] * e.x + pr.m[4] * e.y + pr.m[8] * e.z + pr.m[12];
            float clipY = pr.m[1] * e.x + pr.m[5] * e.y + pr.m[9] * e.z + pr.m[13];
            float clipW = pr.m[3] * e.x + pr.m[7] * e.y + pr.m[11] * e.z + pr.m[15];
            if (clipW > 1e-4f) {
                cx = clipX / clipW * 0.5f + 0.5f;
                cy = clipY / clipW * 0.5f + 0.5f;
            }
        }
        auto lin = [](unsigned int c) { float f = c / 255.0f; return f * f; };  // near enough for black / white
        float brightness = (1.0f - sFade) * (1.0f - sSkipDim);
        // A ring's radius (the shaders': (1 - closed) * 1.6 eye heights) from
        // the view's farthest corner, so open it clears the whole view and it
        // closes on its centre even when that is well off to the side.
        float aspect = (float)used.width / (float)used.height;
        float reach = 0.0f;
        for (int k = 0; k < 4; k++) {
            float dx = ((k & 1) - cx) * aspect, dy = (float)(k >> 1) - cy;
            reach = fmaxf(reach, sqrtf(dx * dx + dy * dy));
        }
        float ringClosed = 1.0f - (1.0f - wipeClosed) * (reach + 0.02f) / 1.6f;
        float wipeU[4] = {wipeKind == 0 ? wipeClosed : ringClosed, wipeKind == 0 ? 0.0f : 1.0f, cx, cy};
        float wipeColorU[4] = {lin((wipeRgb >> 16) & 255), lin((wipeRgb >> 8) & 255), lin(wipeRgb & 255), (float)used.width / (float)used.height};
        if (direct) {
            // The picture is in place: only its dimming goes over it.
            if (brightness < 1.0f || sVignette > 0.0f || wipeClosed > 0.0f) {
                glUseProgram(sDimProgram);
                glUniform1f(sDimBrightness, brightness);
                glUniform1f(sDimVignette, sVignette);
                glUniform4fv(sDimWipe, 1, wipeU);
                glUniform4fv(sDimWipeColor, 1, wipeColorU);
                glEnable(GL_BLEND);
                glBlendEquation(GL_FUNC_ADD);
                glBlendFuncSeparate(GL_ONE, GL_SRC_ALPHA, GL_ZERO, GL_ONE);
                glBindVertexArray(sVao);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                glDisable(GL_BLEND);
            }
        } else {
            const BlitProgram& blit = stereo ? sBlitLayered : sBlit;
            glUseProgram(blit.program);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(stereo ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, src.color);
            glBindSampler(0, 0);
            glUniform1i(blit.tex, 0);
            if (stereo) glUniform1i(blit.layer, eye);
            glUniform1f(blit.vignette, sVignette);
            glUniform1f(blit.brightness, brightness);
            glUniform4fv(blit.wipe, 1, wipeU);
            glUniform4fv(blit.wipeColor, 1, wipeColorU);
            glBindVertexArray(sVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        if (!sUiLayers) {
            drawPanel(sHud, viewProj * hudModel((float)sHud.width / sHud.height), false);
        }
    } else {
        if (sHudOverBlack) {
            // Only its 2D is seen: on the HUD panel, over the black.
            if (eye == 0) {
                r.render(sFlat, nullptr, &sHud, gpu::HudMode::Target);
                sHudFresh = true;
                sHudDraws = r.hudDrawCount();
            }
        } else if (r.hasFrame() && sStereoFrame) {
            // The eye's picture of the stereo pair.  The pair goes to the
            // screen's layers once both are drawn (the two eyes may be
            // rendered a display refresh apart), so they never show
            // different game frames.
            gpu::EyeView ev;
            ev.index = eye;
            ev.flatStereo = true;
            ev.stereo[0] = eye == 0 ? sStereoShift : -sStereoShift;
            ev.stereo[1] = sConvergence;
            ev.stereo[2] = kStereoNear / sStereoFar;
            ev.stereo[3] = eye == 0 ? sStereoHudShift : -sStereoHudShift;
            ev.pointer[0] = ev.stereo[0] * sPointerParallax;
            ev.pointer[1] = sPointerOnHud ? 1.0f : 0.0f;
            r.render(sFlatPair[eye], &ev, nullptr, gpu::HudMode::Inline);
            if (eye == 1) {
                sFlatFresh = sFlatRightFresh = true;
                sStereoShown = true;
                sScaledShown = false;
                sPictureW = sFlatPair[0].width;
                sPictureH = sFlatPair[0].height;
            }
        } else if (eye == 0 && r.hasFrame()) {
            r.render(sScaledFrame ? sFlatPair[0] : sFlat, nullptr, nullptr, gpu::HudMode::Inline);
            sFlatFresh = true;
            sStereoShown = false;
            sScaledShown = sScaledFrame;
            sPictureW = sFlatPair[0].width;
            sPictureH = sFlatPair[0].height;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, width, height);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        // The dark around the screen; with the passthrough setting the image
        // is see-through there instead (premultiplied alpha), and the
        // compositor shows the room behind it.  It goes dark with the fade
        // (the boot's black).
        float dark = 1.0f - sPassAmount;
        float lit = dark * (1.0f - sFade);
        glClearColor(0.004f * lit, 0.004f * lit, 0.012f * lit, dark);
        glClear(GL_COLOR_BUFFER_BIT);
        clearEyeDepth();
        if (r.hasFrame() && !sUiLayers && !screenBlank() && !fadedOut()) {
            drawPanel(sStereoFrame ? sFlatPair[eye] : sScaledShown ? sFlatPair[0] : sFlat,
                      viewProj * panelModel(screenCenter(), screenWidth(), (float)sFlat.width / sFlat.height),
                      true);
        }
        if (sHudOverBlack && !sUiLayers) {
            drawPanel(sHud, viewProj * hudModel((float)sHud.width / sHud.height), false);
        }
    }
    if (!sUiLayers) {
        settingsDraw(viewProj);
        setupDraw(viewProj);
        editorDraw(viewProj);
    }
    if (gearShown()) {
        // The gear demo: the collector and the shooter in the hands, in
        // place of the controllers.
        gearDraw(frame, viewProj, ei.position);
    } else if (sControllerStyle == 1) {
        drawControllers(viewProj, ei.position, kControllersSolid);
    } else if (sControllerStyle == 2) {
        drawControllers(viewProj, ei.position, kControllersDepth);
        drawPanelsBehindControllers(eye, viewProj);
        drawControllers(viewProj, ei.position, kControllersTranslucent);
    }
    drawLaser(ei, viewProj);
    drawSkipIndicator(frame, viewProj);
    glBindVertexArray(0);
    // The depth is the controllers': not written back unless the eye layer
    // carries it (setEyeDepthKept).
    if (!sEyeDepthKept) {
        const GLenum depthAttachment[1] = {GL_DEPTH_ATTACHMENT};
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, depthAttachment);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    endEyeTimer();
    sRenderNs += port_host_time_ns() - eyeStartNs;
    if (eye == 1) {
        port_perf_render(sRenderNs, sUploadNs);
    }
    return used;
}

void setMotionSize(int width, int height) {
    sMotionW = width;
    sMotionH = height;
}

void renderMotion(int eye, const FrameInfo& frame, GLuint motionTex, GLuint depthTex) {
    gpu::Renderer& r = gpu::renderer();
    const EyeInfo& ei = frame.eyes[eye];
    glBindFramebuffer(GL_FRAMEBUFFER, sMotionFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, motionTex, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depthTex, 0);
    glViewport(0, 0, sMotionW, sMotionH);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glStencilMask(0xFF);
    glBindVertexArray(sVao);

    // This frame's normalized device coordinates -> the room, and the room
    // -> the last frame's clip space (the head moved in between).
    xm::Mat4 viewProj = ei.proj * ei.view;
    xm::Mat4 ndcToStage = xm::inverse(viewProj);
    const MotionFrame& prev = sMotionOn && sMotionPrev.valid ? sMotionPrev : sMotionCur;
    xm::Mat4 prevViewProj = ei.proj * (sMotionOn ? prev.eyeView[eye] : ei.view);
    xm::Mat4 still = prevViewProj * ndcToStage;  // points fixed in the room
    xm::Mat4 worldDelta, playerDelta;
    motionDeltas(&worldDelta, &playerDelta);

    glUseProgram(sMotionProgram);
    glUniform1f(sMotionMaxDepth, kFarDepth);
    glUniform1i(sMotionDepth, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    if (sMotionOn && sMotionCur.vr && sSnapTaken[eye]) {
        // The scene's depth and player tags (the same size: an exact copy).
        glBindFramebuffer(GL_READ_FRAMEBUFFER, sSnap[eye].fbo);
        glBlitFramebuffer(0, 0, sMotionW, sMotionH, 0, 0, sMotionW, sMotionH, GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, sMotionFbo);
        glBindTexture(GL_TEXTURE_2D, sSnap[eye].depth);
        glEnable(GL_STENCIL_TEST);
        glStencilMask(0);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        glStencilFunc(GL_EQUAL, 0, 0xFF);
        motionPass(prevViewProj * worldDelta * ndcToStage, -1.0f, 0.0f);
        glStencilFunc(GL_EQUAL, 1, 0xFF);
        motionPass(prevViewProj * playerDelta * ndcToStage, -1.0f, 1.0f);
        glDisable(GL_STENCIL_TEST);
        glStencilFunc(GL_ALWAYS, 0, 0xFF);  // (not left for the next frame's eyes)
        glStencilMask(0xFF);
        // The HUD panel, where it covers the view, stays in the room (unless
        // it is a compositor layer of its own).
        if (!sUiLayers) {
            motionQuad(sHud.color, viewProj * hudModel((float)sHud.width / sHud.height), 0.3f, still, 0.5f);
        }
    } else {
        // No scene depth: the virtual screen in the room, or (a frame the
        // game drew no scene into) the far background.
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClearDepthf(1.0f);
        glClearStencil(0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glBindTexture(GL_TEXTURE_2D, 0);
        bool vr = sMotionOn && sMotionCur.vr;
        motionPass(prevViewProj * (vr ? worldDelta : xm::Mat4::identity()) * ndcToStage, kFarDepth, vr ? 0.0f : 0.5f);
        if (!vr && r.hasFrame() && !sUiLayers) {
            motionQuad(sFlat.color, viewProj * panelModel(screenCenter(), screenWidth(), (float)sFlat.width / sFlat.height), -1.0f, still, 0.5f);
        }
    }
    // The controllers, drawn over everything in the eye image: in front of
    // the scene's depth here too (it is well away from the hands), moving
    // with the hands (tagged as fixed in the room).
    if (sControllerStyle > 0 && !gearShown()) {
        drawControllersMotion(viewProj, prevViewProj, 0.5f);
    }
    glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool finishMotion(xm::Quat* deltaOrientation, xm::Vec3* deltaPosition) {
    *deltaOrientation = {0.0f, 0.0f, 0.0f, 1.0f};
    *deltaPosition = {0.0f, 0.0f, 0.0f};
    if (!sMotionOn) {
        return true;
    }
    bool noSnapshot = sMotionCur.vr && !(sSnapTaken[0] && sSnapTaken[1]);
    bool cut = !sMotionPrev.valid || sMotionPrev.vr != sMotionCur.vr || sMotionCur.snapped || noSnapshot || sPlayerJumped;
    if (sMotionPrev.valid && sMotionPrev.vr && sMotionCur.vr) {
        // The room's pose in the world relative to the last frame's: the
        // last frame's stage from this one's (a rigid motion: the VR view's
        // scale cancels out).
        xm::Mat4 d = sMotionPrev.stageFromWorld * xm::inverse(sMotionCur.stageFromWorld);
        *deltaOrientation = xm::quatFromMatrix(d);
        *deltaPosition = {d.at(0, 3), d.at(1, 3), d.at(2, 3)};
    }
    sMotionPrev = sMotionCur;
    controllersMotionDone();
    sLogMotionFrames++;
    sLogMotionCuts += cut;
    sLogNoSnapshot += noSnapshot;
    sLogJumps += sPlayerJumped;
    if (sNow - sLogMotionAt >= 10.0) {
        if (sLogMotionAt > 0.0) {
            port_log("vr: SpaceWarp: %d frames with motion vectors in the last 10 s, %d not to extrapolate (%d without the scene's depth, %d Mario jumps)",
                     sLogMotionFrames, sLogMotionCuts, sLogNoSnapshot, sLogJumps);
        }
        sLogMotionAt = sNow;
        sLogMotionFrames = sLogMotionCuts = sLogNoSnapshot = sLogJumps = 0;
    }
    return cut;
}

void motionDebugImage(GLuint motionTex, std::vector<unsigned char>* rgba, std::string* summary) {
    int w = sMotionW, h = sMotionH;
    GLuint fbo;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, motionTex, 0);
    std::vector<float> mv((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_FLOAT, mv.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    rgba->assign((size_t)w * h * 4, 0);
    double sum[3] = {0, 0, 0};
    int count[3] = {0, 0, 0};
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const float* m = &mv[((size_t)y * w + x) * 4];
            unsigned char* o = &(*rgba)[((size_t)y * w + x) * 4];
            for (int c = 0; c < 2; c++) {
                float v = 0.5f + m[c] * 20.0f;
                o[c] = (unsigned char)(v < 0.0f ? 0 : v > 1.0f ? 255 : v * 255.0f + 0.5f);
            }
            o[2] = (unsigned char)(fminf(1.0f, fmaxf(0.0f, m[3])) * 255.0f + 0.5f);
            o[3] = 255;
            int kind = m[3] > 0.75f ? 2 : m[3] > 0.25f ? 1 : 0;
            sum[kind] += sqrt((double)m[0] * m[0] + (double)m[1] * m[1]);
            count[kind]++;
        }
    }
    char buf[256];
    snprintf(buf, sizeof(buf), "world %d px avg %.5f, room %d px avg %.5f, player %d px avg %.5f (NDC per frame)", count[0],
             count[0] ? sum[0] / count[0] : 0.0, count[1], count[1] ? sum[1] / count[1] : 0.0, count[2], count[2] ? sum[2] / count[2] : 0.0);
    *summary = buf;
}

bool pointerFromRayImpl(xm::Vec3 origin, xm::Vec3 dir, float* x, float* y);

bool takePointerTouch() {
    int64_t at = sTouchPulseAt.load();
    if (at == 0 || at == sTouchTaken.load()) {
        return false;
    }
    sTouchTaken.store(at);
    return true;
}

void setEyeDepthKept(bool kept) { sEyeDepthKept = kept; }

bool controllersHidePanels() { return sControllerStyle > 0; }

GLuint sUiLayerImage[kUiLayerCount] = {};
void setUiLayerImage(int which, GLuint texture) {
    if (which >= 0 && which < kUiLayerCount) sUiLayerImage[which] = texture;
}

// What the translucent controllers hide of the panels (their depth drawn):
// those parts in the eye image, to show through them.
void drawPanelsBehindControllers(int eye, const xm::Mat4& viewProj) {
    if (!sUiLayers) return;
    for (int k : kUiLayerOrder) {
        UiLayer l = uiLayer(k);
        if (!l.visible || !sUiLayerImage[k]) continue;
        if (l.eye != kBothEyes && l.eye != (eye == 0 ? kLeftEye : kRightEye)) continue;
        compositeUiLayer(k, sUiLayerImage[k], viewProj, kLayerOnlyBehindControllers);
    }
}

void setPointerGrip(float squeeze) {
    sGripSqueeze.store(squeeze);
    bool held = sGripHeld.load();
    if (held ? squeeze < 0.2f : squeeze > 0.3f) sGripHeld.store(!held);
}

void pointerLost() {
    sAimValid = false;
    std::lock_guard<std::mutex> lock(sRayLock);
    sRayValid = false;
}

bool pointerFromRay(xm::Vec3 origin, xm::Vec3 dir, float* x, float* y) {
    bool hit = pointerFromRayImpl(origin, dir, x, y);
    // In play the pointer is off the screen while the grip is not held.
    const gpu::CameraInfo& shown = gpu::renderer().camera();
    sPointerInPlay = shown.valid && !(shown.flags & PORT_GX_CAMERA_POINTER_UI);
    if (!gamePointerActive()) hit = false;
    sAimValid = true;
    sAimOnPanel = false;  // until setAimLength says so
    sAimOrigin = origin;
    sAimDir = xm::normalize(dir);
    {
        std::lock_guard<std::mutex> lock(sRayLock);
        const gpu::CameraInfo& cam = gpu::renderer().camera();
        // A dome's galaxy choice and a galaxy's scenario select: their 3D
        // things (galaxies, stars) are picked with the ray.
        bool dome = sVrMode && (cam.flags & PORT_GX_CAMERA_MENU) && (cam.flags & (PORT_GX_CAMERA_DOME | PORT_GX_CAMERA_SCENARIO));
        sRayPicks = dome;
        sRayValid = sVrMode && (sRig.valid || sVanillaShown || dome);
        if (dome) {
            // Shown from the game camera (the MENU view): the room's ray
            // back through sStageFromView and the camera's view.
            xm::Mat4 worldFromStage = xm::inverse(sStageFromView * xm::fromRows3x4(cam.view));
            xm::Vec3 o = xm::transformPoint(worldFromStage, origin);
            xm::Vec3 d = xm::normalize(xm::transformPoint(worldFromStage, origin + sAimDir) - o);
            float w[6] = {o.x, o.y, o.z, d.x, d.y, d.z};
            memcpy(sRayWorld, w, sizeof(w));
        } else if (sRayValid) {
            xm::Vec3 o = toWorld(origin);
            xm::Vec3 d = dirToWorld(sAimDir);
            float w[6] = {o.x, o.y, o.z, d.x, d.y, d.z};
            memcpy(sRayWorld, w, sizeof(w));
        }
    }
    (void)hit;
    return hit;
}

// How far the laser reaches in a dome (stage metres): to the galaxy the
// target ray met last frame, else open space as in play (calcVrPointerAimEnd:
// 3000 game units past the point the camera watches, Mario's place there).
float domeReach(xm::Vec3 origin, xm::Vec3 dir, const gpu::CameraInfo& cam) {
    xm::Mat4 stageFromWorld = sStageFromView * xm::fromRows3x4(cam.view);
    xm::Mat4 worldFromStage = xm::inverse(stageFromWorld);
    xm::Vec3 o = xm::transformPoint(worldFromStage, origin);
    xm::Vec3 d = xm::normalize(xm::transformPoint(worldFromStage, origin + xm::normalize(dir)) - o);
    float reach = 3000.0f + xm::length(xm::Vec3{cam.watch[0], cam.watch[1], cam.watch[2]} - o);
    float target = sTargetAtWorld.load();
    if (target >= 0.0f && port_host_time_ns() - sTargetAtTime.load() < 250000000) reach = target;
    return fmaxf(0.05f, xm::length(xm::transformPoint(stageFromWorld, o + d * reach) - origin));
}

bool pointerFromRayImpl(xm::Vec3 origin, xm::Vec3 dir, float* x, float* y) {
    const gpu::CameraInfo& cam = gpu::renderer().camera();
    sPointerInWorld = sVrMode && !(cam.flags & PORT_GX_CAMERA_POINTER_UI);
    if (sVrMode && !(cam.flags & PORT_GX_CAMERA_POINTER_UI)) {
        // Aiming into the VR view: take the point of the ray nearest the
        // watched point (Mario) and project it with the game camera, so the
        // game's pointer ray passes through what the player aims at.
        xm::Vec3 d = xm::normalize(dir);
        xm::Vec3 pivot = vr::pivotInStage(sRig);
        if (sVanillaShown) {
            const float* w0 = cam.watch;
            pivot = xm::transformPoint(sStageFromView * xm::fromRows3x4(cam.view), xm::Vec3{w0[0], w0[1], w0[2]});
        }
        float t = xm::dot(pivot - origin, d);
        if (t < 0.05f) t = 0.05f;
        // The laser runs on to where the game found the first surface in its
        // way, or to where star bits aim in open space.
        bool reachKnown = port_host_time_ns() - sReachAt.load() < 250000000;
        sAimLength = reachKnown ? fmaxf(0.05f, sReachWorld.load() * sStageScale) : t;
        xm::Vec3 w = toWorld(origin + d * t);
        const float* v = cam.view;
        float vx = v[0] * w.x + v[1] * w.y + v[2] * w.z + v[3];
        float vy = v[4] * w.x + v[5] * w.y + v[6] * w.z + v[7];
        float vz = v[8] * w.x + v[9] * w.y + v[10] * w.z + v[11];
        if (vz > -1.0f) return false;  // behind the game camera
        float ty = tanf(cam.fovy * 0.5f * 3.14159265f / 180.0f);
        float aspect = cam.aspect > 0.1f ? cam.aspect : 16.0f / 9.0f;
        // Kept on screen: the game only tests its pointer targets while the
        // cursor is on screen, and those tests use the 3D aim ray here (see
        // port_vr_pointer_ray), so aiming far to the side still works.
        *x = fminf(0.98f, fmaxf(-0.98f, (vx / -vz) / (ty * aspect)));
        *y = fminf(0.98f, fmaxf(-0.98f, -(vy / -vz) / ty));
        return true;
    }
    if (sVrMode) {
        rayToHud(&origin, &dir);
        sAimLength = panelDistance(origin, dir, sHudCenter);
        bool hit = rayPanel(origin, dir, sHudCenter, sHudWidth, (float)sHud.width / sHud.height, x, y);
        bool dome = (cam.flags & PORT_GX_CAMERA_MENU) && (cam.flags & (PORT_GX_CAMERA_DOME | PORT_GX_CAMERA_SCENARIO));
        if (dome && !(hit && port_host_time_ns() - sOnButtonAt.load() < 150000000)) {
            // The game's cursor is hidden here (port_vr_pointer_cursor_hidden):
            // the laser goes past the panel to the galaxy it points at, else
            // as far as in play when it points at nothing; it ends on the
            // panel only on a highlighted button (back, the yes/no prompt).
            sAimLength = domeReach(origin, dir, cam);
        }
        if (dome && fabsf(dir.z) > 1e-4f && (origin.z - sHudCenter.z) * dir.z < 0.0f) {
            // The dome: galaxies are picked with the 3D ray (see
            // port_vr_pointer_target_ray), and the game tests them only while
            // its cursor is on screen: kept there at the panel's edge.
            *x = fminf(0.98f, fmaxf(-0.98f, *x));
            *y = fminf(0.98f, fmaxf(-0.98f, *y));
            return true;
        }
        return hit;
    }
    sAimLength = panelDistance(origin, dir, screenCenter());
    return rayPanel(origin, dir, screenCenter(), screenWidth(), (float)sFlat.width / sFlat.height, x, y);
}

// ---------------------------------------------------------------------------
// UI layers (see vr_renderer.h)
// ---------------------------------------------------------------------------
void setUiLayers(bool on) {
    sUiLayers = on;
    port_log("vr: the HUD, settings panel and virtual screen %s", on ? "go out as compositor layers" : "are drawn into the eye images");
}

bool uiLayers() { return sUiLayers; }

void uiLayerSize(int which, int* width, int* height) {
    if (which == kHudLayer) {
        *width = sHud.width;
        *height = sHud.height;
    } else if (which >= kBalloonLayer && which < kBalloonLayer + kBalloonLayerCount) {
        *width = sBalloons[which - kBalloonLayer].target.width;
        *height = sBalloons[which - kBalloonLayer].target.height;
    } else if (which == kScreenLayer || which == kScreenRightLayer) {
        *width = sFlat.width;
        *height = sFlat.height;
    } else if (which == kSetupLayer) {
        setupLayerSize(width, height);
    } else if (which >= kEditorLayer && which < kEditorLayer + 2) {
        editorLayerSize(which - kEditorLayer, width, height);
    } else {
        settingsLayerSize(width, height);
    }
}

UiLayer uiLayer(int which) {
    UiLayer l;
    if (which == kHudLayer) {
        // Only while it holds something: a layer costs the compositor its
        // area on every refresh, drawn or not.
        l.visible = sUiLayers && (sVrMode || sHudOverBlack) && sHudDraws > 0 && overlayBrightness() > 0.001f;
        l.changed = sHudFresh;
        l.position = sHudShift + xm::rotate(hudQuat(), sHudCenter);
        l.orientation = hudQuat();
        l.width = sHudWidth;
        l.height = sHudWidth * (float)sHud.height / (float)sHud.width;
        return l;
    }
    if (which >= kBalloonLayer && which < kBalloonLayer + kBalloonLayerCount) {
        // The balloon's part of its target, texel for texel, from the
        // image's lower left corner.
        const BalloonPanel& p = sBalloons[which - kBalloonLayer];
        l.visible = sUiLayers && sVrMode && p.shown && overlayBrightness() > 0.001f;
        l.changed = p.fresh;
        l.imageWidth = std::max(1, (int)lroundf((p.crop[2] - p.crop[0]) * p.target.width));
        l.imageHeight = std::max(1, (int)lroundf((p.crop[3] - p.crop[1]) * p.target.height));
        l.position = p.pos;
        l.orientation = p.rot;
        l.width = p.w;
        l.height = p.h;
        return l;
    }
    if (which == kScreenLayer || which == kScreenRightLayer) {
        // The virtual screen (menus, cutscenes, the giant screen's gameplay):
        // sampled once by the compositor, and steady at the display's rate.
        // A stereo pair goes out as a layer for each eye.
        bool right = which == kScreenRightLayer;
        l.visible = sUiLayers && !sVrMode && gpu::renderer().hasFrame() && (!right || sStereoShown) && !screenBlank() && !fadedOut();
        l.changed = right ? sFlatRightFresh : sFlatFresh;
        l.eye = !sStereoShown ? kBothEyes : right ? kRightEye : kLeftEye;
        if (sStereoShown || sScaledShown) {
            l.imageWidth = sPictureW;
            l.imageHeight = sPictureH;
        }
        l.position = screenCenter();
        l.width = screenWidth();
        l.height = screenWidth() * (float)sFlat.height / (float)sFlat.width;
        return l;
    }
    if (which >= kEditorLayer && which < kEditorLayer + 2) {
        l = editorLayer(which - kEditorLayer);
    } else {
        l = which == kSetupLayer ? setupLayer() : settingsLayer();
    }
    l.visible = l.visible && sUiLayers;
    return l;
}

void drawUiLayer(int which, GLuint fbo) {
    int w, h;
    uiLayerSize(which, &w, &h);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    // The picture fills the part of the image the layer shows.
    UiLayer part = uiLayer(which);
    glViewport(0, 0, part.imageWidth ? part.imageWidth : w, part.imageHeight ? part.imageHeight : h);
    if (which == kHudLayer) {
        drawQuad(sHud.color, xm::scale(2.0f), false, 1.0f);  // the unit quad over the whole image
        sHudFresh = false;
    } else if (which >= kBalloonLayer && which < kBalloonLayer + kBalloonLayerCount) {
        // The whole of the balloon's target, placed so its crop fills the
        // viewport (the texture's v runs up: the top of the picture is v = 1).
        BalloonPanel& p = sBalloons[which - kBalloonLayer];
        float u0 = p.crop[0], u1 = p.crop[2], v0 = 1.0f - p.crop[3], v1 = 1.0f - p.crop[1];
        xm::Mat4 m = xm::Mat4::identity();
        m.at(0, 0) = 2.0f / (u1 - u0);
        m.at(0, 3) = (1.0f - u0 - u1) / (u1 - u0);
        m.at(1, 1) = 2.0f / (v1 - v0);
        m.at(1, 3) = (1.0f - v0 - v1) / (v1 - v0);
        drawQuad(p.target.color, m, false, 1.0f);
        p.fresh = false;
    } else if (which == kScreenLayer) {
        drawQuad(sStereoShown || sScaledShown ? sFlatPair[0].color : sFlat.color, xm::scale(2.0f), true, 1.0f);
        sFlatFresh = false;
    } else if (which == kScreenRightLayer) {
        drawQuad(sFlatPair[1].color, xm::scale(2.0f), true, 1.0f);
        sFlatRightFresh = false;
    } else if (which == kSetupLayer) {
        setupDrawLayer();
    } else if (which >= kEditorLayer && which < kEditorLayer + 2) {
        editorDrawLayer(which - kEditorLayer);
    } else {
        settingsDrawLayer();
    }
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void compositeUiLayer(int which, GLuint texture, const xm::Mat4& viewProj, int depth) {
    UiLayer l = uiLayer(which);
    xm::Mat4 size = xm::Mat4::identity();
    size.at(0, 0) = l.width;
    size.at(1, 1) = l.height;
    xm::Mat4 mvp = viewProj * xm::poseMatrix(l.orientation, l.position) * size;
    glUseProgram(sLayerProgram);
    glUniformMatrix4fv(sLayerMvp, 1, GL_FALSE, mvp.m);
    int w, h;
    uiLayerSize(which, &w, &h);
    glUniform2f(sLayerUvScale, l.imageWidth ? (float)l.imageWidth / w : 1.0f, l.imageHeight ? (float)l.imageHeight / h : 1.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glBindSampler(0, 0);
    glUniform1i(sLayerTex, 0);
    // Like XR_FB_composition_layer_depth_test: behind the controllers (the
    // eye image's depth) where they are in front; or only there.
    if (depth != kLayerOverAll) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(depth == kLayerBehindControllers ? GL_LESS : GL_GREATER);
        glDepthMask(GL_FALSE);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(sVao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
}

void hsvColor(float hue, float saturation, float value, float* rgb) {
    float h = fmodf(fmaxf(0.0f, hue), 360.0f) / 60.0f;
    float c = value * saturation, x = c * (1.0f - fabsf(fmodf(h, 2.0f) - 1.0f)), m = value - c;
    int sector = (int)h;
    float r = sector == 0 || sector == 5 ? c : sector == 1 || sector == 4 ? x : 0.0f;
    float g = sector == 1 || sector == 2 ? c : sector == 0 || sector == 3 ? x : 0.0f;
    float b = sector == 3 || sector == 4 ? c : sector == 2 || sector == 5 ? x : 0.0f;
    rgb[0] = r + m;
    rgb[1] = g + m;
    rgb[2] = b + m;
}

void drawReticle2d(float x, float y, float rx, float ry) {
    glUseProgram(sLaserProgram);
    xm::Mat4 id = xm::Mat4::identity();
    glUniformMatrix4fv(sLaserMvp, 1, GL_FALSE, id.m);
    float corners[12] = {x - rx, y - ry, 0.0f, x + rx, y - ry, 0.0f, x - rx, y + ry, 0.0f, x + rx, y + ry, 0.0f};
    glUniform3fv(sLaserCorners, 4, corners);
    float c[3];
    pointerColor(false, c);
    glUniform4f(sLaserColor, c[0], c[1], c[2], 0.95f * overlayBrightness());
    glUniform1i(sLaserShape, 1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(sVao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
}

}  // namespace vr
