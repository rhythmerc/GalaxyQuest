// Headless stand-in for the OpenXR frame loop: drives vr_game.cpp with two
// simulated eyes and writes what the swapchains would receive, side by side,
// to a PNG.  Used by tools/run_headless.sh (PETARI_XRSIM=1) to check the
// headset presentation without wearing the headset.
#include <GLES3/gl32.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <string>
#include <vector>

#include "port/port.h"
#include "port/replay.h"
#include "port/test_director.h"
#include "../gx/gl_renderer.h"
#include "vr_renderer.h"

extern "C" void port_headless_write_png(const char* path, const unsigned char* rgba, int w, int h);

namespace {

bool sInit = false;
GLuint sTex[2], sFbo[2];
const int kRecW = 1680, kRecH = 1760;  // Quest 3 recommended eye size
int kW = kRecW, kH = kRecH;            // swapchain stand-ins (vr::swapchainScale())
double sTime = 1.0;
// PETARI_XRSIM_MV=1: SpaceWarp's motion vectors and depth too, at a quarter
// of the recommended eye size; the left eye's are saved next to the shot as
// <shot>_mv.png (red/green: horizontal/vertical motion around grey, blue:
// 0 world, 128 fixed in the room, 255 player).
bool sMotion = false;
const int kMvW = kRecW / 4, kMvH = kRecH / 4;
GLuint sMvTex[2], sMvDepth[2];
vr::Extent sUsed{0, 0};  // part of the eye images rendered (the render size)
// PETARI_XRSIM_LAYERS=1: the panels go out as UI layers, as in the headset;
// their images are composited into the eyes here in the compositor's stead.
bool sLayers = false;
bool sDepthLayers = false;  // the layers depth-tested against the controllers
GLuint sLayerTex[vr::kUiLayerCount], sLayerFbo[vr::kUiLayerCount];

xm::Quat axisAngle(xm::Vec3 axis, float deg) {
    float h = deg * 0.5f * 3.14159265f / 180.0f;
    return {axis.x * sinf(h), axis.y * sinf(h), axis.z * sinf(h), cosf(h)};
}

xm::Quat mul(xm::Quat a, xm::Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// PETARI_XRSIM_CONTROLLERS=<dir>: the controllers drawn with models captured
// from a headset (rendermodel_model_fb_controller_left.glb and _right.glb,
// written there with PETARI_DUMP_RENDER_MODELS), the right one at the aim
// point and the left one opposite it, both pointing along the aim.
// PETARI_XRSIM_CTRL="t=1,g=0.5,1,2,m,sx=0.7,sy=0.7" holds their trigger (t),
// grip (g), first and second buttons (1, 2: A / X, B / Y), menu (m) and
// sticks (sx, sy) for the models' poses.
void simControllers(xm::Vec3 aimFrom, xm::Vec3 aimDir) {
    static const char* sDir = getenv("PETARI_XRSIM_CONTROLLERS");
    if (!sDir && !vr::gearShown()) return;  // (the gear demo needs hands, not their models)
    static bool sLoaded = false;
    if (!sLoaded && sDir) {
        sLoaded = true;
        const char* names[2] = {"left", "right"};
        for (int h = 0; h < 2; h++) {
            std::string file = std::string(sDir) + "/rendermodel_model_fb_controller_" + names[h] + ".glb";
            std::vector<uint8_t> glb;
            if (FILE* f = fopen(file.c_str(), "rb")) {
                fseek(f, 0, SEEK_END);
                glb.resize((size_t)ftell(f));
                fseek(f, 0, SEEK_SET);
                if (fread(glb.data(), 1, glb.size(), f) != glb.size()) glb.clear();
                fclose(f);
            }
            port_log("xrsim: controller model %s: %zu bytes", file.c_str(), glb.size());
            vr::setControllerModel(h, glb);
        }
    }
    vr::ControllerState hands[2];
    const char* ctrl = getenv("PETARI_XRSIM_CTRL");
    auto value = [&](const char* key, float dflt) {
        if (!ctrl) return 0.0f;
        for (const char* p = ctrl; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : nullptr) {
            size_t n = strlen(key);
            if (strncmp(p, key, n) == 0 && (p[n] == ',' || p[n] == 0)) return dflt;
            if (strncmp(p, key, n) == 0 && p[n] == '=') return (float)atof(p + n + 1);
        }
        return 0.0f;
    };
    for (int h = 0; h < 2; h++) {
        vr::ControllerState& c = hands[h];
        c.tracked = true;
        xm::Vec3 from = h ? aimFrom : xm::Vec3{-aimFrom.x, aimFrom.y, aimFrom.z};
        xm::Vec3 dir = h ? aimDir : xm::Vec3{-aimDir.x, aimDir.y, aimDir.z};
        xm::Vec3 z = dir * -1.0f;
        xm::Vec3 x = xm::normalize(xm::cross(xm::Vec3{0.0f, 1.0f, 0.0f}, z));
        xm::Vec3 y = xm::cross(z, x);
        xm::Mat4 rot = xm::Mat4::identity();
        rot.at(0, 0) = x.x, rot.at(1, 0) = x.y, rot.at(2, 0) = x.z;
        rot.at(0, 1) = y.x, rot.at(1, 1) = y.y, rot.at(2, 1) = y.z;
        rot.at(0, 2) = z.x, rot.at(1, 2) = z.y, rot.at(2, 2) = z.z;
        c.orientation = xm::quatFromMatrix(rot);
        c.aim = c.orientation;
        c.aimValid = true;
        c.position = from;
        c.trigger = value("t", 1.0f);
        c.squeeze = value("g", 1.0f);
        c.button1 = value("1", 1.0f) > 0.5f;
        c.button2 = value("2", 1.0f) > 0.5f;
        c.menu = h == 0 && value("m", 1.0f) > 0.5f;
        c.stickX = value("sx", 0.0f);
        c.stickY = value("sy", 0.0f);
    }
    vr::setControllers(hands);
}


}  // namespace

// Renders `frames` simulated display frames (72 Hz) and saves the last to
// `path`; without a path (continuous rendering for profiling) each frame is
// finished on the GPU before returning, like the compositor would pace it.
extern "C" void port_headless_xrsim(const char* path, int frames, float yawDeg, float pitchDeg) {
    if (!sInit) {
        sInit = true;
        // PETARI_VRINI=<path>: the settings file the VR app reads (and the
        // settings panel writes); PETARI_VRSET overrides over it (or over the
        // defaults without a file).
        if (const char* ini = getenv("PETARI_VRINI")) {
            vr::loadSettings(ini);
        } else if (getenv("PETARI_VRSET")) {
            vr::loadSettings("");
        }
        // The passthrough setting works here too: the room shows as a flat
        // grey-green in the pictures saved (see below).
        vr::setPassthroughAvailable(true);
        vr::init();
        // PETARI_XRSIM_SWAPSCALE=<s>: swapchain images at that size instead
        // (relative to the recommended one), e.g. larger than the render
        // size so the composite scales.
        float swapScale = getenv("PETARI_XRSIM_SWAPSCALE") ? (float)atof(getenv("PETARI_XRSIM_SWAPSCALE")) : vr::swapchainScale();
        kW = (int)lroundf(kRecW * swapScale);
        kH = (int)lroundf(kRecH * swapScale);
        // Like the swapchain: both eyes as the layers of one sRGB image.
        glGenTextures(1, &sTex[0]);
        glBindTexture(GL_TEXTURE_2D_ARRAY, sTex[0]);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_SRGB8_ALPHA8, kW, kH, 2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glGenFramebuffers(2, sFbo);
        GLuint depth[2];
        glGenRenderbuffers(2, depth);
        for (int e = 0; e < 2; e++) {
            glBindRenderbuffer(GL_RENDERBUFFER, depth[e]);  // like xr_app's, for the controllers
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kW, kH);
            glBindFramebuffer(GL_FRAMEBUFFER, sFbo[e]);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, sTex[0], 0, e);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth[e]);
        }
        sLayers = getenv("PETARI_XRSIM_LAYERS") != nullptr;
        // The layers are depth-tested against the controllers, as with
        // XR_FB_composition_layer_depth_test in the headset.
        sDepthLayers = sLayers && !getenv("PETARI_NO_LAYER_DEPTH");
        vr::setEyeDepthKept(sDepthLayers);
        if (sLayers) {
            glGenTextures(vr::kUiLayerCount, sLayerTex);
            glGenFramebuffers(vr::kUiLayerCount, sLayerFbo);
            for (int k = 0; k < vr::kUiLayerCount; k++) {
                int w, h;
                vr::uiLayerSize(k, &w, &h);
                glBindTexture(GL_TEXTURE_2D, sLayerTex[k]);
                glTexStorage2D(GL_TEXTURE_2D, 1, GL_SRGB8_ALPHA8, w, h);  // like the swapchain
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glBindFramebuffer(GL_FRAMEBUFFER, sLayerFbo[k]);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sLayerTex[k], 0);
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            vr::setUiLayers(true);
        }
        sMotion = getenv("PETARI_XRSIM_MV") != nullptr;
        if (sMotion) {
            glGenTextures(2, sMvTex);
            glGenTextures(2, sMvDepth);
            for (int e = 0; e < 2; e++) {
                glBindTexture(GL_TEXTURE_2D, sMvTex[e]);
                glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA16F, kMvW, kMvH);
                glBindTexture(GL_TEXTURE_2D, sMvDepth[e]);
                glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH24_STENCIL8, kMvW, kMvH);
            }
            vr::setMotionSize(kMvW, kMvH);
        }
    }
    vr::FrameInfo fi{};
    xm::Quat q = mul(axisAngle({0, 1, 0}, yawDeg), axisAngle({1, 0, 0}, pitchDeg));
    // A replay playing back (port/replay.h): the head and the controllers
    // where the recording had them.
    PortReplayPose replayPose;
    bool replayed = port_replay_pose(&replayPose) != 0;
    xm::Vec3 headAt{0, 0, 0};
    if (replayed && replayPose.headRot[3] * replayPose.headRot[3] + replayPose.headRot[0] * replayPose.headRot[0] > 0.0f) {
        q = xm::Quat{replayPose.headRot[0], replayPose.headRot[1], replayPose.headRot[2], replayPose.headRot[3]};
        headAt = {replayPose.head[0], replayPose.head[1], replayPose.head[2]};
    }
    const float halfIpd = 0.032f;
    for (int e = 0; e < 2; e++) {
        vr::EyeInfo& eye = fi.eyes[e];
        xm::Vec3 offset = headAt + xm::rotate(q, {e == 0 ? -halfIpd : halfIpd, 0, 0});
        eye.position = offset;
        eye.orientation = q;
        eye.view = xm::inversePose(q, offset);
        const float r = 48.0f * 3.14159265f / 180.0f;
        eye.proj = xm::projectionFov(-r, r, r, -r, vr::kNearZ, vr::kFarZ);
        eye.width = kW;
        eye.height = kH;
    }
    fi.cullTanX = fi.cullTanY = tanf(48.0f * 3.14159265f / 180.0f);
    fi.motion = sMotion;
    // PETARI_XRSIM_BUDGET=<ms>: GPU time allowed per eye, to exercise the
    // dynamic resolution (none: the render scale stays at 1).
    static const float sBudget = getenv("PETARI_XRSIM_BUDGET") ? (float)atof(getenv("PETARI_XRSIM_BUDGET")) : 0.0f;
    fi.eyeBudgetMs = sBudget;
    // Right controller held low and to the right, aiming just past the
    // VR view's anchor.  PETARI_XRSIM_AIM="<range>:x,y,z[:A];..." aims it at
    // stage point x,y,z instead for a time range (docs/TESTING.md: "10-12",
    // "play+3-4"), holding A with :A, e.g. at the settings panel beside the
    // pause menu.
    xm::Vec3 aimFrom{0.22f, -0.35f, -0.25f};
    xm::Vec3 aimAt{0.15f, -0.8f, -1.55f};
    bool aDown = false;
    if (const char* spec = getenv("PETARI_XRSIM_AIM")) {
        double now = port_test_now_ms();
        for (const char* p = spec; p && *p; p = strchr(p, ';') ? strchr(p, ';') + 1 : nullptr) {
            double t0, t1;
            const char* rest = p;
            if (port_test_range_ms(p, &t0, &t1, &rest) != 1 || *rest != ':') continue;
            float x, y, z;
            char a = 0;
            int n = sscanf(rest + 1, "%f,%f,%f:%c", &x, &y, &z, &a);
            if (n >= 3 && now >= t0 && now < t1) {
                aimAt = {x, y, z};
                aDown = n == 4 && a == 'A';
            }
        }
    }
    // PETARI_XRSIM_TURN="<time>:dir;...": snap turns of the VR view (the
    // right stick in the headset) at a time ("40", "play+2"), dir 1 right,
    // -1 left, in order.
    if (const char* turns = getenv("PETARI_XRSIM_TURN")) {
        static int sTurnsDone = 0;
        double now = port_test_now_ms();
        int index = 0;
        for (const char* p = turns; p && *p; p = strchr(p, ';') ? strchr(p, ';') + 1 : nullptr, index++) {
            const char* rest = p;
            double t = port_test_spec_ms(p, &rest);
            int dir;
            if (t == -2.0 || sscanf(rest, ":%d", &dir) != 1 || index < sTurnsDone) continue;
            if (t < 0.0 || now < t) break;
            vr::snapTurn(dir);
            sTurnsDone = index + 1;
        }
    }
    // PETARI_XRSIM_TWEAK="<time>:<behaviour>;...": the camera inspector's
    // switches (port_vr_tweak_here) at a time, for where Mario is then.
    if (const char* tweaks = getenv("PETARI_XRSIM_TWEAK")) {
        static int sTweaksDone = 0;
        double now = port_test_now_ms();
        int index = 0;
        for (const char* p = tweaks; p && *p; p = strchr(p, ';') ? strchr(p, ';') + 1 : nullptr, index++) {
            const char* rest = p;
            double t = port_test_spec_ms(p, &rest);
            char behaviour[160];
            if (t == -2.0 || sscanf(rest, ":%159[^;]", behaviour) != 1 || index < sTweaksDone) continue;
            if (t < 0.0 || now < t) break;
            port_vr_tweak_here(behaviour);
            sTweaksDone = index + 1;
        }
    }
    // PETARI_XRSIM_EDITOR="<time>:1;<time>:0": the camera editor opened (1)
    // or closed (0) at a time, as the menu button's long press does.
    // (="shot": opened as the first event camera's shot comes on.)
    if (const char* editor = getenv("PETARI_XRSIM_EDITOR"); editor && strcmp(editor, "shot") == 0) {
        static bool sOpened = false;
        PortVrContext c;
        if (!sOpened && port_vr_get_context(&c) && c.shot != 0) {
            sOpened = true;
            vr::editorSetOpen(true);
        }
    } else if (editor) {
        static int sEditorDone = 0;
        double now = port_test_now_ms();
        int index = 0;
        for (const char* p = editor; p && *p; p = strchr(p, ';') ? strchr(p, ';') + 1 : nullptr, index++) {
            const char* rest = p;
            double t = port_test_spec_ms(p, &rest);
            int open;
            if (t == -2.0 || sscanf(rest, ":%d", &open) != 1 || index < sEditorDone) continue;
            if (t < 0.0 || now < t) break;
            vr::editorSetOpen(open != 0);
            sEditorDone = index + 1;
        }
    }
    // The right grip, which the pointer needs in play: held unless
    // PETARI_XRSIM_GRIP="<squeeze>" or "t0-t1:<squeeze>;..." (from t0 to t1 s
    // after boot; 0 outside those).
    float grip = 1.0f;
    if (const char* spec = getenv("PETARI_XRSIM_GRIP")) {
        const char* t0env = getenv("PETARI_T0_MS");
        double now = (port_host_time_ns() / 1000000 - (t0env ? atoll(t0env) : 0)) / 1000.0;
        float t0, t1, v;
        grip = strchr(spec, ':') ? 0.0f : (float)atof(spec);
        for (const char* p = spec; p && *p; p = strchr(p, ';') ? strchr(p, ';') + 1 : nullptr) {
            if (sscanf(p, "%f-%f:%f", &t0, &t1, &v) == 3 && now >= t0 && now < t1) grip = v;
        }
    }
    if (replayed && xm::length(xm::Vec3{replayPose.aimDir[0], replayPose.aimDir[1], replayPose.aimDir[2]}) > 0.5f) {
        aimFrom = {replayPose.aimFrom[0], replayPose.aimFrom[1], replayPose.aimFrom[2]};
        aimAt = aimFrom + xm::Vec3{replayPose.aimDir[0], replayPose.aimDir[1], replayPose.aimDir[2]};
        grip = replayPose.grip;
    }
    vr::setPointerGrip(grip);
    simControllers(aimFrom, xm::normalize(aimAt - aimFrom));
    for (int i = 0; i < frames; i++) {
        // (PETARI_XRSIM_HZ: the headless lockstep's 60, a frame per game frame.)
        const double sStep = 1.0 / (getenv("PETARI_XRSIM_HZ") ? atof(getenv("PETARI_XRSIM_HZ")) : 72.0);
        sTime += sStep;
        fi.time = sTime;
        float px, py;
        xm::Vec3 aimDir = xm::normalize(aimAt - aimFrom);  // unit, like the controller's
        vr::pointerFromRay(aimFrom, aimDir, &px, &py);
        // PETARI_XRSIM_GRAB="<range>:dx,dy,dz[,yaw]": the right grip held
        // through the range, the hand moved by (dx, dy, dz) metres and
        // turned by yaw degrees (counter-clockwise) along it (the camera
        // editor's grab).
        {
            bool squeezed = false;
            xm::Vec3 hand = aimFrom;
            float yaw = 0.0f;
            if (const char* spec = getenv("PETARI_XRSIM_GRAB")) {
                double tNow = port_test_now_ms();
                for (const char* p = spec; p && *p; p = strchr(p, ';') ? strchr(p, ';') + 1 : nullptr) {
                    double t0, t1;
                    const char* rest = p;
                    float dx = 0, dy = 0, dz = 0, dyaw = 0;
                    if (port_test_range_ms(p, &t0, &t1, &rest) != 1 || *rest != ':') continue;
                    if (sscanf(rest + 1, "%f,%f,%f,%f", &dx, &dy, &dz, &dyaw) < 3 || tNow < t0 || tNow >= t1) continue;
                    float k = t1 > t0 ? (float)((tNow - t0) / (t1 - t0)) : 1.0f;
                    squeezed = true;
                    hand = aimFrom + xm::Vec3{dx, dy, dz} * k;
                    yaw = dyaw * k;
                }
            }
            float a = yaw / 57.29578f * 0.5f;
            vr::editorGrab(squeezed, hand, xm::Quat{0.0f, sinf(a), 0.0f, cosf(a)}, 0.0f);
        }
        float onEditor = vr::editorPointer(aimFrom, aimDir, aDown);
        if (onEditor > 0.0f) vr::setAimLength(onEditor);
        float onPanel = vr::settingsPointer(aimFrom, aimDir, aDown && !vr::editorOpen());
        if (onPanel > 0.0f) {
            vr::setAimLength(onPanel);
        }
        vr::beginFrame(fi);
        vr::setEyeImage(sTex[0], kW, kH);
        {
            // PETARI_SHADOW_DUMP_AT=<time spec>: as on the headset (xr_app.cpp),
            // once, into ./shadowdump.
            static const char* sDumpAt = getenv("PETARI_SHADOW_DUMP_AT");
            static bool sDumped = false;
            if (sDumpAt && *sDumpAt && !sDumped && port_test_reached(sDumpAt, nullptr)) {
                sDumped = true;
                mkdir("shadowdump", 0770);
                gpu::requestEyeCopyDump("shadowdump");
                port_log("PETARI_SHADOW_DUMP_AT %s: dumping the shadow's copies to ./shadowdump", sDumpAt);
            }
        }
        vr::prepareEyes(fi);
        for (int e = 0; e < 2; e++) {
            sUsed = vr::renderEye(e, fi, sFbo[e], kW, kH);
        }
        if (sLayers) {
            for (int k : vr::kUiLayerOrder) {
                vr::UiLayer l = vr::uiLayer(k);
                if (!l.visible) continue;
                if (l.changed) vr::drawUiLayer(k, sLayerFbo[k]);
                vr::setUiLayerImage(k, sLayerTex[k]);
                for (int e = 0; e < 2; e++) {
                    if (l.eye != vr::kBothEyes && l.eye != (e == 0 ? vr::kLeftEye : vr::kRightEye)) continue;
                    glBindFramebuffer(GL_FRAMEBUFFER, sFbo[e]);
                    glViewport(0, 0, sUsed.width, sUsed.height);
                    vr::compositeUiLayer(k, sLayerTex[k], fi.eyes[e].proj * fi.eyes[e].view,
                                         sDepthLayers && vr::controllersHidePanels() ? vr::kLayerBehindControllers : vr::kLayerOverAll);
                }
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
        if (sMotion) {
            for (int e = 0; e < 2; e++) {
                vr::renderMotion(e, fi, sMvTex[e], sMvDepth[e]);
            }
            // PETARI_MV_AB=snap (with PETARI_XRSIM_MV): every 60th frame the
            // same frame's eyes and motion vectors again with the depth
            // snapshot blitted as it was; the motion vectors must match.
            static const char* sAbSnap = getenv("PETARI_MV_AB");
            static int sAbFrame = 0;
            if (sAbSnap && !strcmp(sAbSnap, "snap") && sAbFrame++ % 60 == 30) {
                std::vector<float> a[2], b((size_t)kMvW * kMvH * 4);
                GLuint rfbo = 0;
                glGenFramebuffers(1, &rfbo);
                // Each motion vector (r, g), and the depth image's depth and
                // stencil tag (b, a) read by a shader.
                static GLuint dsProg = 0, dsTex = 0;
                if (!dsProg) {
                    const char* vs = "#version 320 es\nvoid main() { vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0); gl_Position = vec4(p, 0.0, 1.0); }\n";
                    const char* fs = "#version 320 es\nprecision highp float;\nuniform highp sampler2D uMv; uniform highp sampler2D uD; uniform highp usampler2D uS;\nout vec4 o;\n"
                                     "void main() { ivec2 p = ivec2(gl_FragCoord.xy); o = vec4(texelFetch(uMv, p, 0).rg, texelFetch(uD, p, 0).r, float(texelFetch(uS, p, 0).r)); }\n";
                    GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER);
                    glShaderSource(v, 1, &vs, nullptr);
                    glCompileShader(v);
                    glShaderSource(f, 1, &fs, nullptr);
                    glCompileShader(f);
                    dsProg = glCreateProgram();
                    glAttachShader(dsProg, v);
                    glAttachShader(dsProg, f);
                    glLinkProgram(dsProg);
                    glGenTextures(1, &dsTex);
                    glBindTexture(GL_TEXTURE_2D, dsTex);
                    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32F, kMvW, kMvH);
                }
                auto readMv = [&](int e, float* out) {
                    glBindFramebuffer(GL_FRAMEBUFFER, rfbo);
                    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dsTex, 0);
                    glViewport(0, 0, kMvW, kMvH);
                    glDisable(GL_DEPTH_TEST);
                    glDisable(GL_STENCIL_TEST);
                    glDisable(GL_BLEND);
                    glDisable(GL_SCISSOR_TEST);
                    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                    glUseProgram(dsProg);
                    GLuint stencilView = 0;
                    glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, sMvTex[e]);
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, sMvDepth[e]);
                    glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_DEPTH_COMPONENT);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                    // (The same texture as stencil indices needs its own
                    // binding mode: sampled in a second draw below.)
                    glUniform1i(glGetUniformLocation(dsProg, "uMv"), 0);
                    glUniform1i(glGetUniformLocation(dsProg, "uD"), 1);
                    glUniform1i(glGetUniformLocation(dsProg, "uS"), 2);
                    glActiveTexture(GL_TEXTURE2);
                    glBindTexture(GL_TEXTURE_2D, stencilView);
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                    glReadPixels(0, 0, kMvW, kMvH, GL_RGBA, GL_FLOAT, out);
                    // The stencil: the depth texture read as stencil indices.
                    std::vector<float> st(b.size());
                    glActiveTexture(GL_TEXTURE1);
                    glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_STENCIL_INDEX);
                    glActiveTexture(GL_TEXTURE2);
                    glBindTexture(GL_TEXTURE_2D, sMvDepth[e]);
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, 0);
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                    glReadPixels(0, 0, kMvW, kMvH, GL_RGBA, GL_FLOAT, st.data());
                    for (size_t i = 3; i < st.size(); i += 4) out[i] = st[i];
                    glActiveTexture(GL_TEXTURE2);
                    glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_DEPTH_COMPONENT);
                    glBindTexture(GL_TEXTURE_2D, 0);
                    glActiveTexture(GL_TEXTURE0);
                    glUseProgram(0);
                };
                for (int e = 0; e < 2; e++) {
                    a[e].resize(b.size());
                    readMv(e, a[e].data());
                }
                gpu::gSnapshotBlit = true;
                vr::setEyeImage(sTex[0], kW, kH);
                vr::prepareEyes(fi);
                for (int e = 0; e < 2; e++) vr::renderEye(e, fi, sFbo[e], kW, kH);
                for (int e = 0; e < 2; e++) vr::renderMotion(e, fi, sMvTex[e], sMvDepth[e]);
                gpu::gSnapshotBlit = false;
                for (int e = 0; e < 2; e++) {
                    readMv(e, b.data());
                    int differ = 0, tagged = 0, tagsDiffer = 0, depthDiffer = 0, near = 0;
                    float maxd = 0.0f;
                    for (size_t i = 0; i < b.size(); i += 4) {
                        float d = std::max(fabsf(a[e][i] - b[i]), fabsf(a[e][i + 1] - b[i + 1]));
                        if (d > 1e-4f) differ++;
                        maxd = std::max(maxd, d);
                        depthDiffer += fabsf(a[e][i + 2] - b[i + 2]) > 1e-6f;
                        near += a[e][i + 2] < 0.999f;
                        tagged += a[e][i + 3] > 0.5f;
                        tagsDiffer += (a[e][i + 3] > 0.5f) != (b[i + 3] > 0.5f);
                    }
                    port_log("xrsim: A/B snapshot %s eye: %d of %d motion vectors differ (max %.5f), depth %d (%d not far), stencil tags %d (%d tagged)",
                             e ? "right" : "left", differ, kMvW * kMvH, maxd, depthDiffer, near, tagsDiffer, tagged);
                }
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glDeleteFramebuffers(1, &rfbo);
            }
            xm::Quat dq;
            xm::Vec3 dp;
            bool cut = vr::finishMotion(&dq, &dp);
            static int sLogged = 0;
            if (cut || sLogged++ % 120 == 0) {
                port_log("xrsim: motion: %s, room moved %.4f %.4f %.4f m, turned %.4f rad", cut ? "not to extrapolate" : "extrapolate", dp.x, dp.y, dp.z,
                         2.0f * acosf(fminf(1.0f, fabsf(dq.w))));
            }
        }
    }
    if (!path) {
        int64_t t0 = port_host_time_ns();
        glFinish();
        port_perf_gpu_wait(port_host_time_ns() - t0);
        return;
    }
    int rw = sUsed.width, rh = sUsed.height;
    std::vector<unsigned char> px((size_t)rw * 2 * rh * 4), eyePx((size_t)rw * rh * 4);
    // PETARI_XRSIM_SMALL: the left eye only, at half size (quick to save,
    // for sequences).
    static const bool sSmall = getenv("PETARI_XRSIM_SMALL") != nullptr;
    for (int e = 0; e < (sSmall ? 1 : 2); e++) {
        glBindFramebuffer(GL_FRAMEBUFFER, sFbo[e]);
        glReadPixels(0, 0, rw, rh, GL_RGBA, GL_UNSIGNED_BYTE, eyePx.data());
        if (sSmall) {
            for (int y = 0; y < rh / 2; y++) {
                for (int x = 0; x < rw / 2; x++) {
                    for (int c = 0; c < 4; c++) {
                        const unsigned char* s = &eyePx[((size_t)(y * 2) * rw + x * 2) * 4 + c];
                        px[((size_t)y * (rw / 2) + x) * 4 + c] = (unsigned char)((s[0] + s[4] + s[rw * 4] + s[rw * 4 + 4] + 2) / 4);
                    }
                }
            }
            continue;
        }
        for (int y = 0; y < rh; y++) {
            memcpy(&px[((size_t)y * rw * 2 + (size_t)e * rw) * 4], &eyePx[(size_t)y * rw * 4], (size_t)rw * 4);
        }
    }
    // Where the eye images are see-through (the passthrough setting) the
    // compositor shows the room: a flat colour stands for it here.
    // Only while the room runs, as the compositor (the eye layer's alpha
    // counts only then; direct rendering leaves the game's alpha in it).
    const unsigned char kRoom[3] = {96, 132, 108};
    bool room = vr::passthroughWanted() || vr::passthroughShown() > 0.0f;
    for (size_t i = 0; i < px.size(); i += 4) {
        unsigned a = room ? px[i + 3] : 255;
        for (int c = 0; c < 3 && a < 255; c++) {
            unsigned v = px[i + c] + (255 - a) * kRoom[c] / 255;
            px[i + c] = (unsigned char)(v > 255 ? 255 : v);
        }
        px[i + 3] = 255;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (sSmall) {
        port_headless_write_png(path, px.data(), rw / 2, rh / 2);
    } else {
        port_headless_write_png(path, px.data(), rw * 2, rh);
    }
    port_log("xrsim: %d frames -> %s (eyes %dx%d of %dx%d)", frames, path, rw, rh, kW, kH);
    // PETARI_MV_AB=1: the same frame rendered eye by eye too (twice, so the
    // per-eye EFB copies are this frame's), compared with what was just
    // captured; the difference, 8x, goes to <shot>_ab.png.  The reference
    // has the eyes' MSAA too.  PETARI_MV_AB=noaa: the reference is eye by
    // eye without MSAA instead (the hygiene kept), to see what the MSAA
    // changes; it goes to <shot>_ref.png as well.  PETARI_MV_AB=sky: see below.
    static const char* sAB = getenv("PETARI_MV_AB");
    if (sAB) {
        bool noAA = !strcmp(sAB, "noaa");
        // PETARI_MV_AB=sky: the reference without the sky drawn first (with
        // PETARI_SKY_FIRST=1 and PETARI_MSAA=0 the two must be identical).
        bool noSkyFirst = !strcmp(sAB, "sky");
        // PETARI_MV_AB=shadow: the reference with multiview, its EFB copies
        // made as recorded (Mario's shadow outline in the eyes' pass, its
        // darkening from a copy): the two should be identical.
        bool shadow = !strcmp(sAB, "shadow");
        // PETARI_MV_AB=prepass: the reference without the depth prepass and
        // with the game's clear quad drawn (the two should be identical).
        bool prepass = !strcmp(sAB, "prepass");
        bool hadPrepass = gpu::depthPrepass(), hadClearQuad = gpu::clearQuadFix();
        bool wasMv = vr::eyesMultiview();
        std::vector<unsigned char> first[2], second((size_t)rw * rh * 4);
        for (int e = 0; e < 2; e++) {
            first[e].resize((size_t)rw * rh * 4);
            glBindFramebuffer(GL_FRAMEBUFFER, sFbo[e]);
            glReadPixels(0, 0, rw, rh, GL_RGBA, GL_UNSIGNED_BYTE, first[e].data());
        }
        // The reference: eye by eye, without the render-pass hygiene.
        if (!shadow && !prepass) vr::setMultiview(false);
        int samples = noAA ? vr::setEyeMsaa(0) : 0;
        if (!noAA && !shadow && !prepass) gpu::gPassHygiene = false;
        if (prepass) {
            gpu::setDepthPrepass(false);
            gpu::setClearQuadFix(false);
        }
        gpu::gCopiesAsRecorded = shadow;
        bool skyFirst = gpu::gSkyFirst;
        if (noSkyFirst) gpu::gSkyFirst = false;
        for (int pass = 0; pass < 2; pass++) {
            for (int e = 0; e < 2; e++) vr::renderEye(e, fi, sFbo[e], kW, kH);
        }
        gpu::gPassHygiene = getenv("PETARI_NO_PASSOPT") == nullptr;
        gpu::gCopiesAsRecorded = false;
        gpu::gSkyFirst = skyFirst;
        gpu::setDepthPrepass(hadPrepass);
        gpu::setClearQuadFix(hadClearQuad);
        if (noAA) vr::setEyeMsaa(-1);
        vr::setMultiview(true);
        std::vector<unsigned char> diff((size_t)rw * 2 * rh * 4), ref(noAA ? diff.size() : 0);
        for (int e = 0; e < 2; e++) {
            glBindFramebuffer(GL_FRAMEBUFFER, sFbo[e]);
            glReadPixels(0, 0, rw, rh, GL_RGBA, GL_UNSIGNED_BYTE, second.data());
            int differ = 0, maxd = 0;
            for (size_t i = 0; i < second.size(); i += 4) {
                int d = 0;
                for (int c = 0; c < 3; c++) d = std::max(d, abs((int)first[e][i + c] - (int)second[i + c]));
                if (d > 2) differ++;
                maxd = std::max(maxd, d);
                size_t y = i / 4 / rw, x = i / 4 % rw;
                unsigned char* o = &diff[(y * rw * 2 + (size_t)e * rw + x) * 4];
                o[0] = o[1] = o[2] = (unsigned char)std::min(255, d * 8);
                o[3] = 255;
                if (noAA) {
                    unsigned char* r = &ref[(y * rw * 2 + (size_t)e * rw + x) * 4];
                    memcpy(r, &second[i], 3);
                    r[3] = 255;
                }
            }
            port_log("xrsim: A/B %s eye: %d of %d pixels differ by more than 2 (max %d); captured %s%s", e ? "right" : "left", differ, rw * rh, maxd,
                     wasMv ? "with multiview" : "eye by eye", noAA ? (samples ? ", the reference without MSAA" : ", neither with MSAA") : "");
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        std::string abPath = path;
        if (abPath.size() > 4) abPath.resize(abPath.size() - 4);
        if (noAA) port_headless_write_png((abPath + "_ref.png").c_str(), ref.data(), rw * 2, rh);
        abPath += "_ab.png";
        port_headless_write_png(abPath.c_str(), diff.data(), rw * 2, rh);
    }
    if (sMotion) {
        std::vector<unsigned char> img;
        std::string summary;
        vr::motionDebugImage(sMvTex[0], &img, &summary);
        std::string mvPath = path;
        if (mvPath.size() > 4 && mvPath.compare(mvPath.size() - 4, 4, ".png") == 0) mvPath.resize(mvPath.size() - 4);
        mvPath += "_mv.png";
        port_headless_write_png(mvPath.c_str(), img.data(), kMvW, kMvH);
        port_log("xrsim: motion vectors -> %s: %s", mvPath.c_str(), summary.c_str());
    }
    // The aim passes 0.15 m right of the anchor: in the world, its ray should
    // miss the watched point by about 0.15 m / scale.
    float o[3], d[3];
    const gpu::CameraInfo& cam = gpu::renderer().camera();
    if (port_vr_pointer_ray(o, d) && cam.valid) {
        xm::Vec3 rel{cam.watch[0] - o[0], cam.watch[1] - o[1], cam.watch[2] - o[2]};
        xm::Vec3 dir{d[0], d[1], d[2]};
        xm::Vec3 off = rel - dir * xm::dot(rel, dir);
        port_log("xrsim: aim ray passes %.0f units from the watched point, %.0f units along", xm::length(off), xm::dot(rel, dir));
    }
}
