// GLES 3.2 replay of recorded GX frames.
#include "gl_renderer.h"

#include <EGL/egl.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "gl_shadergen.h"
#include "gpu.h"
#include "port/heap_routing.h"
#include "port/port.h"

extern "C" void port_headless_write_png(const char* path, const unsigned char* rgba, int w, int h);

namespace gpu {

int gDebugStopAfterDraws = debugEnv("PETARI_GLSTOP") ? atoi(debugEnv("PETARI_GLSTOP")) : -1;
bool gPassHygiene = true;  // set at init (petari_debug.env is read before)
bool gSkyFirst = true;
// setDepthPrepass, setClearQuadFix (and their PETARI_ overrides, -1: none).
std::atomic<bool> gDepthPrepass{false}, gClearQuadFix{true};
int gPrepassEnv = -1, gClearQuadEnv = -1;     // the same (PETARI_SKY_FIRST=0 turns it off)
// See setShadowPrepass and setShadowFetch (gl_renderer.h).
std::atomic<bool> gShadowPrepass{true}, gShadowFetch{true}, gShadowStripFull{false};
std::atomic<bool> gHidePlayer{false};  // setHidePlayer: the first-person view leaves Mario out of the VR eyes
// requestEyeCopyDump: the next VR render dumps its copies into this folder.
std::atomic<bool> gEyeDumpRequested{false};
std::mutex gEyeDumpLock;
std::string gEyeDumpDir;
std::atomic<bool> gEyeMask{false};  // setEyeMaskOn
bool gHasFetch = false;  // GL_EXT_shader_framebuffer_fetch (set at init)
bool gCopiesAsRecorded = false;
bool gSnapshotBlit = debugEnv("PETARI_SNAP_BLIT") != nullptr;

// ---------------------------------------------------------------------------
// Deferred GL deletes (texture images die on whichever thread drops them)
// ---------------------------------------------------------------------------
static std::mutex sDeleteLock;
static std::vector<GLuint> sDeleteTextures;

void queueGlTextureDelete(uint32_t tex) {
    if (tex) {
        std::lock_guard<std::mutex> lock(sDeleteLock);
        sDeleteTextures.push_back(tex);
    }
}

TexImage::~TexImage() {
    queueGlTextureDelete(glTex);
}

static void flushDeletes() {
    std::vector<GLuint> list;
    {
        std::lock_guard<std::mutex> lock(sDeleteLock);
        list.swap(sDeleteTextures);
    }
    if (!list.empty()) {
        glDeleteTextures((GLsizei)list.size(), list.data());
    }
}

namespace {

inline float bitsToFloat(u32 v) {
    float f;
    memcpy(&f, &v, 4);
    return f;
}

void rgba8ToVec(u32 c, float* out) {  // R in the high byte
    out[0] = ((c >> 24) & 255) / 255.0f;
    out[1] = ((c >> 16) & 255) / 255.0f;
    out[2] = ((c >> 8) & 255) / 255.0f;
    out[3] = (c & 255) / 255.0f;
}

inline float s11(u32 v) {
    int x = (int)(v & 0x7FF);
    if (x & 0x400) x -= 0x800;
    return x / 255.0f;
}

GLuint compileShader(GLenum type, const std::string& src) {
    GLuint s = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        port_log("gl: %s shader compile failed: %s", type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        // Dump the source in chunks (logcat lines are limited).
        for (size_t i = 0; i < src.size(); i += 900) {
            port_log("gl: src: %s", src.substr(i, 900).c_str());
        }
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint linkProgram(GLuint vs, GLuint fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glProgramParameteri(p, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        port_log("gl: program link failed: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

// Uniform/vertex data uploaded once per prepared frame.
struct ByteBuffer {
    std::vector<u8> data;
    size_t push(const void* p, size_t n, size_t align) {
        size_t off = (data.size() + align - 1) & ~(align - 1);
        data.resize(off + n);
        memcpy(data.data() + off, p, n);
        return off;
    }
};

enum ItemType : u8 { IT_DRAW, IT_COPY, IT_MARKER };

// IT_DRAW is a batch: consecutive GX draws with identical GL state, drawn
// with one glDrawElements.  Per-draw transforms and constants are reached
// through each vertex's draw record.
struct Item {
    ItemType type;
    // Batch
    u32 uid;           // index into Prepared::uids
    GLuint program;    // resolved by the render thread
    GLenum prim;       // GL_TRIANGLES, GL_LINES or GL_POINTS
    u8 useVr, hud;
    u8 player;         // between the player markers (SpaceWarp stencil tag)
    u32 flags;
    u32 firstWord;     // first vertex, as a word offset into the frame's vertex data
    u32 endWord;       // end of the last merged draw's vertices
    u32 firstOrdinal;  // first vertex ordinal (record index stream)
    u32 idxOffset, idxCount;
    u32 draws;         // GX draws in the batch
    u32 texMask;       // texture units the program samples
    // GL state
    u8 blend, colorMask, depthTest, depthWrite, cull, dstAlpha;
    GLenum srcRGB, dstRGB, eq, depthFunc, cullFace;
    float dstAlphaValue;
    float vp[4];  // x, y, w, h in native EFB coordinates (top-left origin)
    int sc[4];    // scissor left, top, right, bottom (native EFB)
    u32 tex[8];   // TexImage index, or 0x80000000 | EFB copy address >> 5; ~0u unused
    u32 texMode0[8], texMode1[8];
    // Copy: BP 0x49..0x52 values plus PE state at that point.
    u32 copy[10];
    u32 copyPixFmt, copyCmode, copyZmode;
    u8 copyFetched;   // read back by draws that fetch the framebuffer instead: left out
    u32 marker;
};

bool sameBatchState(const Item& a, const Item& b) {
    if (a.uid != b.uid || a.prim != b.prim || a.useVr != b.useVr || a.hud != b.hud || a.player != b.player || a.flags != b.flags) return false;
    if (a.blend != b.blend || a.colorMask != b.colorMask || a.depthTest != b.depthTest || a.depthWrite != b.depthWrite || a.cull != b.cull ||
        a.dstAlpha != b.dstAlpha)
        return false;
    if ((a.blend || a.dstAlpha) && (a.srcRGB != b.srcRGB || a.dstRGB != b.dstRGB || a.eq != b.eq)) return false;
    if (a.dstAlpha && a.dstAlphaValue != b.dstAlphaValue) return false;
    if (a.depthTest && a.depthFunc != b.depthFunc) return false;
    if (a.cull && a.cullFace != b.cullFace) return false;
    if (memcmp(a.vp, b.vp, sizeof(a.vp)) != 0 || memcmp(a.sc, b.sc, sizeof(a.sc)) != 0) return false;
    if (a.texMask != b.texMask) return false;
    for (int t = 0; t < 8; t++) {
        if ((a.texMask & (1u << t)) && (a.tex[t] != b.tex[t] || a.texMode0[t] != b.texMode0[t] || a.texMode1[t] != b.texMode1[t])) return false;
    }
    return true;
}

// Texture units read by the TEV stages and indirect stages.
u32 usedTexUnits(const u32* bp) {
    u32 gen = bp[0x00];
    u32 stages = ((gen >> 10) & 15) + 1, ind = (gen >> 16) & 7;
    u32 mask = 0;
    for (u32 st = 0; st < stages; st++) {
        u32 order = (bp[0x28 + st / 2] >> ((st & 1) * 12)) & 0xFFF;
        if ((order >> 6) & 1) mask |= 1u << (order & 7);
    }
    for (u32 st = 0; st < ind; st++) mask |= 1u << ((bp[0x27] >> (st * 6)) & 7);
    return mask;
}

u64 hashWords(const u32* w, size_t n) {
    u64 h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) h = (h ^ w[i]) * 1099511628211ull;
    return h;
}

struct CopyTex {
    GLuint tex = 0, fbo = 0;
    int w = 0, h = 0;
    int layers = 1;  // 2: a multiview copy (2D array, a layer per eye)
    u64 frame = 0;  // frame whose replay last wrote it
};

// EFB copies land in textures keyed like texture memory: by destination
// address, one set per render slot (flat view, left eye, right eye), so a
// texture read before this frame's copy to its address still holds the
// previous frame's copy of the same view, as on the console.  Multiview
// renders copy both eyes at once into slot 3 (arrays).  The EFB->XFB copy
// (flat view only) has a key of its own.
inline u64 copyKey(u32 slot, u32 addr) { return ((u64)slot << 32) | (addr >> 5); }
const u64 kXfbCopyKey = ~0ull;
const u32 kMultiviewCopySlot = 3;

}  // namespace

// A frame turned into batches and shader data (gl_shadergen.h).  Built from
// a recording on any thread; uploaded and replayed by the render thread.
struct Prepared {
    std::shared_ptr<const Frame> frame;
    u64 number = 0;
    std::vector<Item> items;
    std::vector<ShaderUid> uids;
    std::vector<GLuint> cutProgs;  // cutaway variants of uids' programs, 0 until resolved
    // Multiview variants by item (plain and cutaway), 0 until resolved;
    // mvOk: -1 not yet checked, 0 the frame can't go through multiview.
    std::vector<GLuint> mvProgs, mvCutProgs;
    int mvOk = -1;
    // The depth prepass's programs by item (single view, multiview), 0 until
    // compiled (the draw stays out of the prepass until then).
    std::vector<GLuint> depthProgs, mvDepthProgs;
    // Where the EFB's depth is last touched (render-pass hygiene on the
    // tiler; analyzeDepth): the last item outside the HUD reading or writing
    // it, counting the closing Z clear (lastDepthUse) or not
    // (lastDepthUseNoZClear), and whether nothing outside the HUD uses depth
    // after that Z clear, so VR eyes with the HUD on a target of its own can
    // leave it out (zclearSkippable).
    int lastDepthUse = -1, lastDepthUseNoZClear = -1;
    bool zclearSkippable = false;
    std::vector<float> rows;    // vec4 matrix rows
    std::vector<u32> recs;      // kRecWords per draw record
    std::vector<float> states;  // vec4 light / projection / pixel states
    std::vector<u32> vtxRec;    // draw record per vertex ordinal
    std::vector<u32> indices;
    CameraInfo cam;
    bool hudOverBlack = false;  // marked PORT_GX_MARK_HUD_OVER_BLACK
    std::vector<BalloonInfo> balloons;
    u32 clearAR = 0, clearGB = 0, clearZ = 0xFFFFFF;
    u32 nativeW = 640, nativeH = 456;
};

void logItems(const Prepared& p);

// The framebuffer that draws into t now: after a break, its single-sampled
// one (see EfbTarget::ssFbo).
static GLuint drawFbo(const EfbTarget& t) { return (t.msaaPass || t.msaaOff) && t.ssFbo ? t.ssFbo : t.fbo; }

// t's single-sampled framebuffer (EfbTarget::ssFbo) on its current colour
// and depth textures; for targets rendered to multisampled.
static void attachSsFbo(EfbTarget& t, void (*mv)(GLenum, GLenum, GLuint, GLint, GLint, GLsizei)) {
    if (!t.samples || t.msColor || !t.color) return;
    if (!t.ssFbo) glGenFramebuffers(1, &t.ssFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.ssFbo);
    if (t.layers > 1) {
        mv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t.color, 0, 0, t.layers);
        mv(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, t.depth, 0, 0, t.layers);
    } else {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.color, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0);
    }
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) port_log("gl: single-sampled framebuffer of a %dx%d target incomplete (0x%x)", t.width, t.height, st);
}


// Replays a recording's register writes to build a Prepared.
struct Builder {
    std::vector<Item> items;
    std::vector<ShaderUid> uids;
    std::vector<float> rows, states;
    std::vector<u32> recs, vtxRec, indices;
    CameraInfo cam;
    bool hudOverBlack = false;  // marked PORT_GX_MARK_HUD_OVER_BLACK
    std::vector<BalloonInfo> balloons;
    u32 clearAR = 0, clearGB = 0, clearZ = 0xFFFFFF;
    u32 nativeW = 640, nativeH = 456;

    // Shadows of the GPU registers.
    u32 bp[256];
    u32 tevReg[8], tevKonst[8];
    u32 xfRegs[256];
    float xfMem[0x1000];
    u32 boundTex[8];
    bool inHud = false;
    bool inSky = false;     // between sky markers: drawn around the game camera
    bool inPlayer = false;  // between player markers
    bool inPointer = false; // between pointer markers: the pointer's 2D cursor
    // Between the fetch markers, with framebuffer fetch on: the address
    // (>> 5) of the copy left out (~0u: none yet), sampled by fetching.
    bool inFetch = false, fetchOn = false;
    u32 fetchAddr = ~0u;
    // PETARI_BATCHSTATS=n: why batches end (every nth frame, logged).
    enum { kBrVerts, kBrAfterOther, kBrUid, kBrFlags, kBrTex, kBrTexMode, kBrBlend, kBrDepth, kBrCull, kBrViewport, kBrScissor, kBrVr, kBrPrim, kBrCount };
    u32 breaks[kBrCount];
    void noteBreak(const Item* prev, const Item& it, bool vertsOnly);
    // The shader key of the last draw, reused while nothing it depends on
    // changed (hashing a key for each of ~40,000 draws was most of the
    // preparation time).
    bool uidDirty = true;
    u32 lastUid = 0, lastUidFlags = ~0u;
    bool lastUidHud = false;
    // Draws in a row with no command in between (the strips of a model's
    // display list) share all state: a draw after one of the same format
    // joins its batch without the state being worked out again.
    bool drawStateDirty = true;
    bool lastDrawReusable = false;  // not with a shader key per draw
    u32 lastDrawFlags = 0, lastDrawRec = 0;
    GLenum lastDrawPrim = 0;

    std::unordered_map<u64, std::vector<u32>> stateIndex;  // content hash -> bases
    std::unordered_map<ShaderUid, u32, ShaderUidHash> uidIndex;
    // Snapshot bases in rows[] of each 3-row matrix slot (~0u: changed since).
    u32 posSlot[22], nrmSlot[11], postSlot[64];
    u32 lightBase = ~0u, projBase = ~0u, pixBase = ~0u;

    void build(std::shared_ptr<const Frame> frame, Prepared& out);
    u32 screenTexGens(const Frame& f, const Item& it, u32 first, const ShaderUid& uid);
    u32 envTexGens(const Frame& f, const Item& it, u32 first, const ShaderUid& uid);
    u32 uidFor(const ShaderUid& uid);
    u32 appendRows(const float* src, int n, int stride);
    u32 addState(const float* data, size_t vec4s);
    void invalidateXf(u32 a0, u32 a1);
    u32 drawRecord(bool useVr, bool sky, bool pointer, bool dualTex, u32 numTexGens);
    void appendIndices(u32 kind, u32 base, u32 count);
    void fillLights(LightState& b);
    void fillProj(ProjState& b);
    void fillPix(PixelState& b);
};

static std::string sShaderCachePath;

struct Renderer::Impl {
    bool ready = false;
    // Programs by shader key (0: failed to build), shared with the compile
    // thread; guarded by progLock.
    std::mutex progLock;
    std::unordered_map<ShaderUid, GLuint, ShaderUidHash> programs;
    std::unordered_set<ShaderUid, ShaderUidHash> pendingPrograms;
    std::deque<ShaderUid> compileQueue;
    std::condition_variable compileCv;
    std::thread compiler;
    FILE* cacheOut = nullptr;
    // Cached programs whose code the generator now writes differently: the
    // compile thread rebuilds them as soon as it starts (during the title
    // screen) rather than when a scene first needs them.
    std::vector<ShaderUid> staleUids;
    std::unordered_map<u32, GLuint> vaos;
    std::unordered_map<u64, GLuint> samplers;
    std::unordered_map<u64, CopyTex> copies;  // by copyKey()
    u32 copySlot = 0;                          // of the render in progress
    // Buffers of the current frame (one of frameBufs).
    GLuint vbo = 0, recVbo = 0, ibo = 0, eyeUbo = 0;
    // The per-render camera block rotates through a few buffers, so writing
    // it never waits for the GPU to finish the renders before.
    GLuint eyeUbos[8] = {};
    int eyeUboNext = 0;
    GLuint rowBuf = 0, recBuf = 0, stateBuf = 0;
    // Each frame's data goes into the next of three buffer sets, which the
    // GPU finished drawing from frames ago: refilling buffers still in use
    // made the driver wait for the GPU (up to 15 ms per frame at 120 Hz).
    struct FrameBuffers {
        GLuint buf[6] = {};    // vbo, recVbo, ibo, rowBuf, recBuf, stateBuf
        size_t cap[6] = {};    // bytes allocated
    };
    FrameBuffers frameBufs[3];
    int frameBufNext = 0;
    GLuint copyProgram = 0, copyVao = 0;
    GLint copyRectLoc = -1, copyModeLoc = -1, copyDepthLoc = -1;
    // Multiview (GL_OVR_multiview2): the copy program for layered EFBs.
    typedef void (*FramebufferTextureMultiview)(GLenum, GLenum, GLuint, GLint, GLint, GLsizei);
    FramebufferTextureMultiview framebufferTextureMultiview = nullptr;
    GLuint copyProgramMv = 0;
    GLint copyRectLocMv = -1, copyModeLocMv = -1;
    // The headset's visibility mask (Renderer::setEyeMask): the triangles
    // each eye's lenses hide, in its clip space, written at the nearest
    // depth into a VR eye's EFB before its first draw through the eye's
    // camera after each clear (maskPending in the replay), so nothing is
    // shaded there.  Not at the clear itself: the game's off-screen passes
    // (Mario's shadow, captures) draw into corners of the EFB first.
    GLuint maskProg = 0, maskProgMv = 0, maskVao = 0, maskVbo = 0;
    std::vector<float> maskXY[2];
    int maskFirst[2] = {0, 0}, maskCount[2] = {0, 0};
    bool maskDirty = false;
    void drawEyeMask(EfbTarget& t, bool multiview, int eyeIndex);
    // MSAA on the eye targets.  Rendering to textures multisampled: EXT_
    // multisampled_render_to_texture2 (depth textures too) for a single
    // layer, OVR_multiview_multisampled_render_to_texture for multiview.
    // Without the first (desktop GPUs), msaaExplicit: multisampled
    // renderbuffers resolved by blits (never on Android, where a resolve to
    // memory at every EFB copy would cost a tiler its bandwidth).
    typedef void (*FramebufferTexture2DMultisample)(GLenum, GLenum, GLenum, GLuint, GLint, GLsizei);
    typedef void (*FramebufferTextureMultisampleMultiview)(GLenum, GLenum, GLuint, GLint, GLsizei, GLint, GLsizei);
    FramebufferTexture2DMultisample framebufferTexture2DMultisample = nullptr;
    FramebufferTextureMultisampleMultiview framebufferTextureMultisampleMultiview = nullptr;
    bool msaaExplicit = false;
    int maxSamples = 0;  // of rendering to textures multisampled (GL_MAX_SAMPLES_EXT), or of renderbuffers
    // Makes t's textures hold what was rendered, before they are read: the
    // explicit kind blits its renderbuffers into them; rendering to them
    // multisampled ends the pass (EfbTarget::ssFbo from then on).
    void resolveMsaa(EfbTarget& t);
    std::vector<int> itemOrder;  // execute(): the items in the order replayed (empty: as recorded)
    // Mario's shadow outline drawn apart (setShadowPrepass): its part target,
    // and the outline's items (first, last) in the current frame.
    EfbTarget stripTarget;
    EfbTarget* prepareStrip(EfbTarget& efb, bool multiview, int* first, int* last, Renderer& r);

    // The frame being replayed.
    std::unique_ptr<Prepared> cur;
    Builder syncBuilder;  // setFrame()

    // Background preparation (update()).
    std::thread worker;
    std::mutex workLock;
    std::condition_variable workCv;
    std::shared_ptr<const Frame> wanted;  // newest frame to build
    std::unique_ptr<Prepared> built;      // finished, not yet uploaded
    std::unique_ptr<Prepared> spare;      // recycled storage
    bool holdForCamera = false;           // setHoldForCamera
    bool heldForCamera = false;           // a newer frame without a camera was passed over
    bool takeHudOverBlack = false;        // setTakeHudOverBlack
    u64 lastRequested = 0;
    Builder workerBuilder;

    void init();
    // The program for `uid`: built now if `sync`, otherwise queued for the
    // compile thread (returns 0 until it is ready).
    GLuint program(const ShaderUid& uid, bool sync);
    GLuint buildProgram(const ShaderUid& uid);
    static void generateSources(const ShaderUid& uid, std::string* vs, std::string* fs);
    static u64 sourceHash(const ShaderUid& uid);
    void loadShaderCache();
    void storeBinary(const ShaderUid& uid, GLuint prog);
    void startCompiler();
    std::unordered_map<GLuint, GLint> ordinalLocs;
    GLint firstOrdinalLoc(GLuint prog) {
        auto it = ordinalLocs.find(prog);
        if (it != ordinalLocs.end()) return it->second;
        GLint loc = glGetUniformLocation(prog, "u_firstOrdinal");
        ordinalLocs[prog] = loc;
        return loc;
    }
    GLuint vao(u32 flags);
    GLuint sampler(u32 mode0, u32 mode1, u32 levels);
    void msaaDepthProbe();
    // The SpaceWarp depth snapshot drawn by shaders (see takeSnapshot):
    // [array][0 depth, 1 stencil tags].
    GLuint snapProgram[2][2] = {};
    GLint snapScaleLoc[2][2] = {}, snapLayerLoc[2][2] = {};
    void takeSnapshot(EfbTarget& efb, int layer, EfbTarget& snap);
    void upload(Prepared& p, bool syncPrograms);
    void workerMain();
    void requestLatest();
    // `views` eyes (2: multiview into a two-layer efb) or none (eyes null).
    void execute(EfbTarget& efb, const EyeView* eyes, int views, EfbTarget* hud, HudMode hudMode, Renderer& r);
    void doCopy(const Item& it, EfbTarget& src, Renderer& r, bool vr);
    CopyTex& copyTex(u64 key, int w, int h, int layers = 1);
    void analyzeDepth(Prepared& p);
    // Resolves the current frame's multiview programs (queuing the missing
    // ones); true when the frame can be rendered with them now.
    bool resolveMultiview(bool cut);
    void evictCopies();
    bool snapshotTaken = false;    // the last execute() filled eye->depthSnapshot
    int hudDraws = 0;              // draws the last execute() sent to the HUD target
    int drawsOverWipe = -1;        // draws after the last closed wipe (see Renderer::drawsOverWipe)
    EfbTarget* balloonTargets[kMaxBalloons] = {};  // talk balloons' own targets (setBalloonTargets)
    int balloonTargetCount = 0;
    int balloonDraws[kMaxBalloons] = {};  // draws the last execute() sent to each
    bool dumpingCopies = false;    // PETARI_COPYDUMP, this replay
    bool eyeDumping = false;       // requestEyeCopyDump: this VR render
    int eyeDumpCount = 0;
    void dumpLayer(GLuint tex, bool layered, int w, int h, const char* what);
    u64 copyDumpFrame = ~0ull;     // last frame dumped
};

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------
static const char* kCopyVs = R"(#version 320 es
precision highp float;
uniform vec4 u_rect;  // src rect in target UV: x0, y0, x1, y1
out vec2 v_uv;
void main() {
    vec2 p = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    // Texture rows run top-down like texture memory (row 0 = top of the
    // copied rectangle); the EFB is stored bottom-up.
    v_uv = mix(u_rect.xy, u_rect.zw, vec2(p.x, 1.0 - p.y));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

static const char* kCopyFs = R"(#version 320 es
precision highp float;
layout(binding = 0) uniform sampler2D s_color;
layout(binding = 1) uniform sampler2D s_depth;
uniform int u_mode;
in vec2 v_uv;
out vec4 o;
void main() {
    vec4 c = texture(s_color, v_uv);
    float y = dot(c.rgb, vec3(0.257, 0.504, 0.098)) + 16.0 / 255.0;
    if (u_mode == 0) o = c;                              // RGBA8 / RGB5A3
    else if (u_mode == 1) o = vec4(c.rgb, 1.0);          // RGB565
    else if (u_mode == 2) o = vec4(y);                   // I4/I8
    else if (u_mode == 3) o = vec4(y, y, y, c.a);        // IA4/IA8
    else if (u_mode == 4) o = vec4(c.r);                 // R4/R8
    else if (u_mode == 5) o = vec4(c.r, c.r, c.r, c.a);  // RA4/RA8
    else if (u_mode == 6) o = vec4(c.a);                 // A8
    else if (u_mode == 7) o = vec4(c.g);                 // G8
    else if (u_mode == 8) o = vec4(c.b);                 // B8
    else if (u_mode == 9) o = vec4(c.g, c.g, c.g, c.r);  // RG8
    else if (u_mode == 10) o = vec4(c.b, c.b, c.b, c.g); // GB8
    else {                                               // Z copies
        float z = texture(s_depth, v_uv).r;
        o = vec4(z, fract(z * 256.0), fract(z * 65536.0), z);
    }
}
)";

void Renderer::Impl::init() {
    gPassHygiene = getenv("PETARI_NO_PASSOPT") == nullptr;
    gSkyFirst = !(getenv("PETARI_SKY_FIRST") && !strcmp(getenv("PETARI_SKY_FIRST"), "0"));
    if (const char* v = debugEnv("PETARI_PREPASS")) gPrepassEnv = atoi(v) != 0;
    if (const char* v = debugEnv("PETARI_CLEARQUAD")) gClearQuadEnv = atoi(v) != 0;
    for (FrameBuffers& fb : frameBufs) {
        glGenBuffers(6, fb.buf);
    }
    glGenBuffers(8, eyeUbos);
    for (GLuint b : eyeUbos) {
        glBindBuffer(GL_UNIFORM_BUFFER, b);
        glBufferData(GL_UNIFORM_BUFFER, sizeof(EyeBlock), nullptr, GL_DYNAMIC_DRAW);
    }

    GLint attribs = 0, vsBlocks = 0, fsBlocks = 0, blockSize = 0;
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &attribs);
    glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &vsBlocks);
    glGetIntegerv(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS, &fsBlocks);
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &blockSize);
    port_log("gl: %d vertex attribs, %d/%d storage blocks (vs/fs), %d MB max block", attribs, vsBlocks, fsBlocks, blockSize >> 20);
    GLint numExt = 0, numBinFmt = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &numExt);
    glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &numBinFmt);
    std::string exts;
    for (GLint i = 0; i < numExt; i++) {
        const char* e = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (strstr(e, "parallel") || strstr(e, "binary") || strstr(e, "multiview") || strstr(e, "multisample") || strstr(e, "buffer_storage") ||
            strstr(e, "QCOM") || strstr(e, "foveat")) {
            exts += e;
            exts += ' ';
        }
    }
    port_log("gl: %d program binary formats; extensions: %s", numBinFmt, exts.c_str());
    if (vsBlocks < 4 || fsBlocks < 1) {
        port_log("gl: this GPU lacks the vertex attributes or storage blocks the renderer needs");
    }

    GLuint vs = compileShader(GL_VERTEX_SHADER, kCopyVs), fs = compileShader(GL_FRAGMENT_SHADER, kCopyFs);
    copyProgram = linkProgram(vs, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    copyRectLoc = glGetUniformLocation(copyProgram, "u_rect");
    copyModeLoc = glGetUniformLocation(copyProgram, "u_mode");
    glGenVertexArrays(1, &copyVao);
    {
        GLuint mvs = compileShader(GL_VERTEX_SHADER,
                                   "#version 320 es\nlayout(location = 0) in vec3 a_pos;\nvoid main() { gl_Position = vec4(a_pos.xy, -1.0, 1.0); }\n");
        GLuint mfs = compileShader(GL_FRAGMENT_SHADER, "#version 320 es\nvoid main() {}\n");
        maskProg = linkProgram(mvs, mfs);
        glDeleteShader(mvs);
        glDeleteShader(mfs);
        glGenVertexArrays(1, &maskVao);
        glGenBuffers(1, &maskVbo);
        glBindVertexArray(maskVao);
        glBindBuffer(GL_ARRAY_BUFFER, maskVbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    // Multiview: the extension, and the copy program reading the layer of
    // the view it draws.
    bool mv2 = false;
    for (GLint i = 0; i < numExt; i++) {
        if (!strcmp((const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i), "GL_OVR_multiview2")) mv2 = true;
    }
    if (mv2 && !debugEnv("PETARI_NO_MULTIVIEW")) {
        framebufferTextureMultiview = (FramebufferTextureMultiview)eglGetProcAddress("glFramebufferTextureMultiviewOVR");
    }
    if (framebufferTextureMultiview) {
        auto replaced = [](std::string t, const char* from, const char* to) {
            for (size_t at = t.find(from); at != std::string::npos; at = t.find(from, at + strlen(to))) t.replace(at, strlen(from), to);
            return t;
        };
        std::string mvVs = replaced(kCopyVs, "#version 320 es\n", "#version 320 es\n#extension GL_OVR_multiview2 : require\nlayout(num_views = 2) in;\nflat out uint v_view;\n");
        mvVs = replaced(mvVs, "void main() {\n", "void main() {\n    v_view = gl_ViewID_OVR;\n");
        std::string mvFs = replaced(kCopyFs, "uniform sampler2D", "uniform highp sampler2DArray");
        mvFs = replaced(mvFs, "in vec2 v_uv;\n", "in vec2 v_uv;\nflat in uint v_view;\n");
        mvFs = replaced(mvFs, ", v_uv)", ", vec3(v_uv, float(v_view)))");
        GLuint mvs = compileShader(GL_VERTEX_SHADER, mvVs.c_str()), mfs = compileShader(GL_FRAGMENT_SHADER, mvFs.c_str());
        copyProgramMv = linkProgram(mvs, mfs);
        glDeleteShader(mvs);
        glDeleteShader(mfs);
        copyRectLocMv = glGetUniformLocation(copyProgramMv, "u_rect");
        copyModeLocMv = glGetUniformLocation(copyProgramMv, "u_mode");
        GLuint mmvs = compileShader(GL_VERTEX_SHADER,
                                    "#version 320 es\n#extension GL_OVR_multiview2 : require\nlayout(num_views = 2) in;\n"
                                    "layout(location = 0) in vec3 a_pos;\n"
                                    "void main() {\n"
                                    "    gl_Position = uint(a_pos.z) == gl_ViewID_OVR ? vec4(a_pos.xy, -1.0, 1.0) : vec4(2.0, 2.0, 2.0, 0.0);\n"
                                    "}\n");
        GLuint mmfs = compileShader(GL_FRAGMENT_SHADER, "#version 320 es\nvoid main() {}\n");
        maskProgMv = linkProgram(mmvs, mmfs);
        glDeleteShader(mmvs);
        glDeleteShader(mmfs);
        if (!copyProgramMv) framebufferTextureMultiview = nullptr;
    }
    port_log("gl: multiview %s", framebufferTextureMultiview ? "available" : mv2 ? "off (PETARI_NO_MULTIVIEW)" : "not supported");
    // Framebuffer fetch (Mario's shadow darkening reads the framebuffer
    // instead of a copy of it; PETARI_NO_FETCH=1 keeps the copy).
    for (GLint i = 0; i < numExt; i++) {
        if (!strcmp((const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i), "GL_EXT_shader_framebuffer_fetch")) gHasFetch = true;
    }
    if (debugEnv("PETARI_NO_FETCH")) gHasFetch = false;
    port_log("gl: framebuffer fetch %s", gHasFetch ? "available" : "not used");

    // MSAA for the eye targets (Renderer::createTarget's samples).
    bool msrtt2 = false, mvMsrtt = false;
    for (GLint i = 0; i < numExt; i++) {
        const char* e = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (!strcmp(e, "GL_EXT_multisampled_render_to_texture2")) msrtt2 = true;
        if (!strcmp(e, "GL_OVR_multiview_multisampled_render_to_texture")) mvMsrtt = true;
    }
    if (msrtt2) {
        framebufferTexture2DMultisample = (FramebufferTexture2DMultisample)eglGetProcAddress("glFramebufferTexture2DMultisampleEXT");
    }
    if (mvMsrtt && framebufferTextureMultiview) {
        framebufferTextureMultisampleMultiview =
            (FramebufferTextureMultisampleMultiview)eglGetProcAddress("glFramebufferTextureMultisampleMultiviewOVR");
    }
    if (framebufferTexture2DMultisample || framebufferTextureMultisampleMultiview) {
        glGetIntegerv(0x8D57, &maxSamples);  // GL_MAX_SAMPLES_EXT
    }
#ifndef __ANDROID__
    // PETARI_MSAA_BLIT=1: the explicit kind even where the extension is
    // (desktop tests of it).
    if (debugEnv("PETARI_MSAA_BLIT")) framebufferTexture2DMultisample = nullptr;
    if (!framebufferTexture2DMultisample) {
        msaaExplicit = true;
        GLint rb = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &rb);
        if (!maxSamples) maxSamples = rb;
    }
#endif
    port_log("gl: MSAA up to %dx: %s; multiview %s", maxSamples,
             framebufferTexture2DMultisample ? "rendering to textures multisampled" : msaaExplicit ? "renderbuffers resolved by blits" : "none",
             framebufferTextureMultisampleMultiview ? "rendering to textures multisampled" : "without MSAA");
    if (debugEnv("PETARI_MSAA_PROBE")) msaaDepthProbe();
    loadShaderCache();
    ready = true;
}

// ---------------------------------------------------------------------------
// Programs: disk cache of linked binaries + background compilation
// ---------------------------------------------------------------------------
static const u32 kCacheMagic = 0x32434750;  // "PGC2"

// PETARI_MSAA_PROBE=1 (tests): does a multisampled target's depth outlive a
// render pass break?  Depth 0.5 is drawn, another framebuffer is drawn to,
// then two quads test against it (LESS, depth 0.3 left and 0.7 right): kept,
// the left one is drawn and the right one not.  For each way of attaching
// the target, logged.
void Renderer::Impl::msaaDepthProbe() {
    const int N = 64;
    std::string body =
        "uniform vec4 u_rect; uniform float u_z;\n"
        "void main() { vec2 c[4] = vec2[4](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(1, 1));\n"
        "  gl_Position = vec4(mix(u_rect.xy, u_rect.zw, c[gl_VertexID]), u_z, 1.0); }\n";
    std::string fsSrc = "#version 320 es\nprecision highp float;\nuniform vec4 u_color;\nout vec4 o;\nvoid main() { o = u_color; }\n";
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
    GLuint progs[2] = {linkProgram(compileShader(GL_VERTEX_SHADER, "#version 320 es\n" + body), fs),
                       linkProgram(compileShader(GL_VERTEX_SHADER, "#version 320 es\n#extension GL_OVR_multiview2 : require\nlayout(num_views = 2) in;\n" + body), fs)};
    typedef void (*StartTiling)(GLuint, GLuint, GLuint, GLuint, GLbitfield);
    typedef void (*EndTiling)(GLbitfield);
    StartTiling startTiling = (StartTiling)eglGetProcAddress("glStartTilingQCOM");
    EndTiling endTiling = (EndTiling)eglGetProcAddress("glEndTilingQCOM");
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    // Something else drawn in between: the break.
    GLuint otherTex = 0, other = 0;
    glGenTextures(1, &otherTex);
    glBindTexture(GL_TEXTURE_2D, otherTex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, N, N);
    glGenFramebuffers(1, &other);
    glBindFramebuffer(GL_FRAMEBUFFER, other);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, otherTex, 0);
    struct Variant {
        const char* name;
        int samples;
        bool multiview;
        GLenum depthFmt;
        int qcom;  // 0 none, 1 tiling with depth preserved, 2 with the multisample bits too
    };
    const Variant variants[] = {
        {"plain D24S8", 0, false, GL_DEPTH24_STENCIL8, 0},
        {"msrtt D24S8", 2, false, GL_DEPTH24_STENCIL8, 0},
        {"msrtt D24", 2, false, GL_DEPTH_COMPONENT24, 0},
        {"msrtt D32F", 2, false, GL_DEPTH_COMPONENT32F, 0},
        {"msrtt D24S8 qcom", 2, false, GL_DEPTH24_STENCIL8, 1},
        {"msrtt D24S8 qcom+ms", 2, false, GL_DEPTH24_STENCIL8, 2},
        {"multiview plain D24S8", 0, true, GL_DEPTH24_STENCIL8, 0},
        {"multiview msrtt D24S8", 2, true, GL_DEPTH24_STENCIL8, 0},
        {"multiview msrtt D24", 2, true, GL_DEPTH_COMPONENT24, 0},
        {"multiview msrtt D24S8 qcom", 2, true, GL_DEPTH24_STENCIL8, 1},
        {"multiview msrtt D24S8 qcom+ms", 2, true, GL_DEPTH24_STENCIL8, 2},
    };
    for (const Variant& v : variants) {
        if (v.samples && !(v.multiview ? framebufferTextureMultisampleMultiview != nullptr : framebufferTexture2DMultisample != nullptr)) continue;
        if (v.multiview && !framebufferTextureMultiview) continue;
        if (v.qcom && !(startTiling && endTiling)) continue;
        GLenum target = v.multiview ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
        GLuint tex[2] = {0, 0};
        glGenTextures(2, tex);
        glBindTexture(target, tex[0]);
        v.multiview ? glTexStorage3D(target, 1, GL_RGBA8, N, N, 2) : glTexStorage2D(target, 1, GL_RGBA8, N, N);
        glBindTexture(target, tex[1]);
        v.multiview ? glTexStorage3D(target, 1, v.depthFmt, N, N, 2) : glTexStorage2D(target, 1, v.depthFmt, N, N);
        GLenum depthAtt = v.depthFmt == GL_DEPTH24_STENCIL8 ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT;
        GLuint fbo = 0, readFbo = 0;
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        if (v.multiview && v.samples) {
            framebufferTextureMultisampleMultiview(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex[0], 0, v.samples, 0, 2);
            framebufferTextureMultisampleMultiview(GL_FRAMEBUFFER, depthAtt, tex[1], 0, v.samples, 0, 2);
        } else if (v.multiview) {
            framebufferTextureMultiview(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex[0], 0, 0, 2);
            framebufferTextureMultiview(GL_FRAMEBUFFER, depthAtt, tex[1], 0, 0, 2);
        } else if (v.samples) {
            framebufferTexture2DMultisample(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0, v.samples);
            framebufferTexture2DMultisample(GL_FRAMEBUFFER, depthAtt, GL_TEXTURE_2D, tex[1], 0, v.samples);
        } else {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0);
            glFramebufferTexture2D(GL_FRAMEBUFFER, depthAtt, GL_TEXTURE_2D, tex[1], 0);
        }
        GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (st != GL_FRAMEBUFFER_COMPLETE) {
            port_log("gl: MSAA probe %s: incomplete (0x%x)", v.name, st);
            glDeleteFramebuffers(1, &fbo);
            glDeleteTextures(2, tex);
            continue;
        }
        GLuint prog = progs[v.multiview ? 1 : 0];
        glUseProgram(prog);
        GLint rectLoc = glGetUniformLocation(prog, "u_rect"), zLoc = glGetUniformLocation(prog, "u_z"), colorLoc = glGetUniformLocation(prog, "u_color");
        auto quad = [&](float x0, float x1, float depth, float r, float g) {
            glUniform4f(rectLoc, x0, -1.0f, x1, 1.0f);
            glUniform1f(zLoc, depth * 2.0f - 1.0f);
            glUniform4f(colorLoc, r, g, 0.0f, 1.0f);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        };
        const GLbitfield keep = 0x1 | 0x100 | (v.qcom == 2 ? 0x01000000u : 0u);  // COLOR0, DEPTH0 (, MULTISAMPLE0)
        glViewport(0, 0, N, N);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        if (v.qcom) startTiling(0, 0, N, N, 0);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_TRUE);
        glClearColor(0, 0, 0, 1);
        glClearDepthf(1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_ALWAYS);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        quad(-1.0f, 1.0f, 0.5f, 0, 0);  // depth 0.5 everywhere
        if (v.qcom) endTiling(keep);
        // The break.
        glBindFramebuffer(GL_FRAMEBUFFER, other);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0, 0, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(progs[0]);
        glDisable(GL_DEPTH_TEST);
        glUniform4f(glGetUniformLocation(progs[0], "u_rect"), -1, -1, 0, 0);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        // Back: the left quad nearer than 0.5, the right one further.
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glUseProgram(prog);
        if (v.qcom) startTiling(0, 0, N, N, keep);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_FALSE);
        quad(-1.0f, 0.0f, 0.3f, 0, 1);
        quad(0.0f, 1.0f, 0.7f, 1, 0);
        if (v.qcom) endTiling(0x1);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glGenFramebuffers(1, &readFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, readFbo);
        if (v.multiview) {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex[0], 0, 1);
        } else {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0);
        }
        u8 px[2][4] = {};
        glReadPixels(N / 4, N / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px[0]);
        glReadPixels(3 * N / 4, N / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px[1]);
        bool nearDrawn = px[0][1] > 128, farDrawn = px[1][0] > 128;
        port_log("gl: MSAA probe %s: near quad %s, far quad %s: depth %s", v.name, nearDrawn ? "drawn" : "hidden", farDrawn ? "drawn" : "hidden",
                 nearDrawn && !farDrawn ? "kept" : nearDrawn && farDrawn ? "lost (far)" : !nearDrawn && !farDrawn ? "lost (near)" : "odd");
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &readFbo);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(2, tex);
    }
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    glDeleteFramebuffers(1, &other);
    glDeleteTextures(1, &otherTex);
    glDeleteProgram(progs[0]);
    glDeleteProgram(progs[1]);
    glUseProgram(0);
}

// SpaceWarp's depth snapshot: efb's depth and player tags (stencil 1) at
// the snapshot's size, each pixel the efb texel under its centre (as a
// nearest blit), drawn by two small passes instead of a blit: the blit of
// the eyes' depth-stencil to it took 0.2 or 1.4 ms on alternate frames on
// the Quest 3 (ovrgpuprofiler), the passes cost next to nothing.  The
// first copies depth (gl_FragDepth), the second marks the tagged pixels'
// stencil (texels read as stencil indices, the rest discarded).
void Renderer::Impl::takeSnapshot(EfbTarget& efb, int layer, EfbTarget& snap) {
    int array = efb.layers > 1 ? 1 : 0;
    if (!snapProgram[array][0]) {
        static const char* kVs =
            "#version 320 es\n"
            "void main() { vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0); gl_Position = vec4(p, 0.0, 1.0); }\n";
        for (int a = 0; a < 2; a++) {
            for (int k = 0; k < 2; k++) {
                std::string fs = "#version 320 es\nprecision highp float;\nprecision highp int;\n";
                const char* type = k == 0 ? (a ? "highp sampler2DArray" : "highp sampler2D") : (a ? "highp usampler2DArray" : "highp usampler2D");
                fs += std::string("uniform ") + type + " uTex;\nuniform vec2 uScale;\nuniform int uLayer;\n";
                fs += "void main() {\n  ivec2 p = ivec2(floor(gl_FragCoord.xy * uScale));\n";
                const char* at = a ? "ivec3(p, uLayer)" : "p";
                if (k == 0) {
                    fs += std::string("  gl_FragDepth = texelFetch(uTex, ") + at + ", 0).r;\n}\n";
                } else {
                    fs += std::string("  if (texelFetch(uTex, ") + at + ", 0).r == 0u) discard;\n}\n";
                }
                GLuint p = linkProgram(compileShader(GL_VERTEX_SHADER, kVs), compileShader(GL_FRAGMENT_SHADER, fs));
                snapProgram[a][k] = p;
                snapScaleLoc[a][k] = glGetUniformLocation(p, "uScale");
                snapLayerLoc[a][k] = glGetUniformLocation(p, "uLayer");
            }
        }
    }
    GLenum target = array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
    glBindFramebuffer(GL_FRAMEBUFFER, snap.fbo);
    glViewport(0, 0, snap.width, snap.height);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_TRUE);
    glStencilMask(0xFF);
    glClearStencil(0);
    glClear(GL_STENCIL_BUFFER_BIT);  // (depth: every pixel written below)
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDisable(GL_STENCIL_TEST);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    glBindTexture(target, efb.depth);
    glTexParameteri(target, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_DEPTH_COMPONENT);
    glBindVertexArray(copyVao);
    float sx = (float)efb.width / (float)snap.width, sy = (float)efb.height / (float)snap.height;
    glUseProgram(snapProgram[array][0]);
    glUniform2f(snapScaleLoc[array][0], sx, sy);
    glUniform1i(snapLayerLoc[array][0], layer);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    // The tags: stencil 1 where the efb's is.
    glDepthMask(GL_FALSE);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_ALWAYS, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glTexParameteri(target, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_STENCIL_INDEX);
    glUseProgram(snapProgram[array][1]);
    glUniform2f(snapScaleLoc[array][1], sx, sy);
    glUniform1i(snapLayerLoc[array][1], layer);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glTexParameteri(target, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_DEPTH_COMPONENT);
    glBindTexture(target, 0);
    glDisable(GL_STENCIL_TEST);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // Only the snapshot's depth and stencil are wanted: nothing to load.
}

void Renderer::Impl::loadShaderCache() {
    if (sShaderCachePath.empty()) {
        return;
    }
    FILE* in = fopen(sShaderCachePath.c_str(), "rb");
    size_t loaded = 0, stale = 0;
    if (in) {
        u32 magic = 0;
        if (fread(&magic, 4, 1, in) == 1 && magic == kCacheMagic) {
            for (;;) {
                u32 hdr[3];  // key size, binary format, binary length
                u64 srcHash = 0;
                if (fread(hdr, 4, 3, in) != 3 || hdr[0] != sizeof(ShaderUid) || hdr[2] > (64u << 20)) break;
                ShaderUid uid;
                std::vector<u8> bin(hdr[2]);
                if (fread(&srcHash, 8, 1, in) != 1 || fread(&uid, sizeof(uid), 1, in) != 1 || fread(bin.data(), 1, bin.size(), in) != bin.size()) break;
                if (srcHash != sourceHash(uid)) {
                    stale++;
                    staleUids.push_back(uid);
                    continue;
                }
                GLuint prog = glCreateProgram();
                glProgramBinary(prog, hdr[1], bin.data(), (GLsizei)bin.size());
                GLint ok = 0;
                glGetProgramiv(prog, GL_LINK_STATUS, &ok);
                if (ok) {
                    programs[uid] = prog;
                    loaded++;
                } else {
                    glDeleteProgram(prog);
                    stale++;
                    staleUids.push_back(uid);
                }
            }
        }
        fclose(in);
    }
    // Rewrite the cache with the entries that loaded; new programs are
    // appended as they are built.  One run at a time: two desktop runs at
    // once appended into each other's entries, and the driver crashed on
    // the broken program the next run loaded (a double free in
    // glProgramBinary).  The others only read it.
    static int sCacheLock = -1;
    if (sCacheLock < 0) {
        sCacheLock = open((sShaderCachePath + ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (sCacheLock >= 0 && flock(sCacheLock, LOCK_EX | LOCK_NB) != 0) {
            close(sCacheLock);
            sCacheLock = -1;
            port_log("gl: shader cache %s is being written by another run: only read", sShaderCachePath.c_str());
            return;
        }
    }
    cacheOut = fopen(sShaderCachePath.c_str(), "wb");
    if (cacheOut) {
        fwrite(&kCacheMagic, 4, 1, cacheOut);
        for (auto& kv : programs) {
            storeBinary(kv.first, kv.second);
        }
    }
    port_log("gl: shader cache %s: %zu programs loaded, %zu stale", sShaderCachePath.c_str(), loaded, stale);
}

void Renderer::Impl::storeBinary(const ShaderUid& uid, GLuint prog) {
    if (!cacheOut || !prog) {
        return;
    }
    GLint len = 0;
    glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &len);
    if (len <= 0) {
        return;
    }
    std::vector<u8> bin((size_t)len);
    GLenum format = 0;
    GLsizei got = 0;
    glGetProgramBinary(prog, len, &got, &format, bin.data());
    u32 hdr[3] = {(u32)sizeof(ShaderUid), (u32)format, (u32)got};
    u64 srcHash = sourceHash(uid);
    fwrite(hdr, 4, 3, cacheOut);
    fwrite(&srcHash, 8, 1, cacheOut);
    fwrite(&uid, sizeof(uid), 1, cacheOut);
    fwrite(bin.data(), 1, (size_t)got, cacheOut);
    fflush(cacheOut);
}

void Renderer::Impl::startCompiler() {
    EGLDisplay dpy = eglGetCurrentDisplay();
    EGLContext share = eglGetCurrentContext();
    EGLint cfgId = 0, n = 0;
    eglQueryContext(dpy, share, EGL_CONFIG_ID, &cfgId);
    const EGLint cfgAttr[] = {EGL_CONFIG_ID, cfgId, EGL_NONE};
    EGLConfig cfg = nullptr;
    eglChooseConfig(dpy, cfgAttr, &cfg, 1, &n);
    const EGLint ctxAttr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, cfg, share, ctxAttr);
    const EGLint pb[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    EGLSurface surf = eglCreatePbufferSurface(dpy, cfg, pb);
    if (ctx == EGL_NO_CONTEXT || surf == EGL_NO_SURFACE) {
        port_log("gl: no shared context for background compiles (0x%x); compiling inline", eglGetError());
        return;
    }
    PortHostAllocScope hostAlloc;
    compiler = std::thread([this, dpy, ctx, surf] {
        PortHostAllocScope scope;
        eglMakeCurrent(dpy, surf, surf, ctx);
        for (;;) {
            ShaderUid uid;
            {
                std::unique_lock<std::mutex> lock(progLock);
                compileCv.wait(lock, [&] { return !compileQueue.empty(); });
                uid = compileQueue.front();
                compileQueue.pop_front();
            }
            GLuint prog = buildProgram(uid);
            glFinish();  // complete before the render context uses it
            std::lock_guard<std::mutex> lock(progLock);
            programs[uid] = prog;
            pendingPrograms.erase(uid);
            storeBinary(uid, prog);
        }
    });
    std::lock_guard<std::mutex> lock(progLock);
    for (const ShaderUid& uid : staleUids) {
        if (!programs.count(uid) && pendingPrograms.insert(uid).second) {
            compileQueue.push_back(uid);
        }
    }
    if (!staleUids.empty()) {
        port_log("gl: rebuilding %zu cached programs in the background", staleUids.size());
        compileCv.notify_one();
    }
    staleUids.clear();
}

GLuint Renderer::Impl::program(const ShaderUid& uid, bool sync) {
    {
        std::lock_guard<std::mutex> lock(progLock);
        auto it = programs.find(uid);
        if (it != programs.end()) {
            return it->second;
        }
        // Queued for the compile thread; without one it is built right here.
        if (!sync && compiler.joinable()) {
            if (pendingPrograms.insert(uid).second) {
                compileQueue.push_front(uid);  // ahead of any background rebuilds
                compileCv.notify_one();
            }
            return 0;
        }
    }
    GLuint prog = buildProgram(uid);
    std::lock_guard<std::mutex> lock(progLock);
    programs[uid] = prog;
    pendingPrograms.erase(uid);
    storeBinary(uid, prog);
    return prog;
}

void Renderer::Impl::generateSources(const ShaderUid& uid, std::string* vs, std::string* fs) {
    static std::mutex genLock;  // the generator keeps scratch buffers
    std::lock_guard<std::mutex> lock(genLock);
    *vs = genVertexShader(uid);
    *fs = genFragmentShader(uid);
}

// Identifies the generated code, so cached binaries from an older generator
// are not reused.
u64 Renderer::Impl::sourceHash(const ShaderUid& uid) {
    std::string vs, fs;
    generateSources(uid, &vs, &fs);
    u64 h = 1469598103934665603ull;
    for (char ch : vs) h = (h ^ (u8)ch) * 1099511628211ull;
    for (char ch : fs) h = (h ^ (u8)ch) * 1099511628211ull;
    return h;
}

GLuint Renderer::Impl::buildProgram(const ShaderUid& uid) {
    GLuint prog = 0;
    std::string vsrc, fsrc;
    generateSources(uid, &vsrc, &fsrc);
    if (debugEnv("PETARI_GLSRC")) {
        std::string vbody = vsrc.substr(vsrc.find("layout(location"));
        for (char& ch : vbody) {
            if (ch == 10) ch = 124;
        }
        for (size_t i = 0; i < vbody.size(); i += 900) {
            port_log("glvs: %s", vbody.substr(i, 900).c_str());
        }
        size_t start = fsrc.find("void main()");
        std::string body = fsrc.substr(start == std::string::npos ? 0 : start);
        for (char& ch : body) {
            if (ch == 10) ch = 124;
        }
        for (size_t i = 0; i < body.size(); i += 900) {
            port_log("glsrc: %s", body.substr(i, 900).c_str());
        }
    }
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsrc);
    if (vs && fs) {
        prog = linkProgram(vs, fs);
    }
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    static std::atomic<int> built{0};
    if ((++built % 50) == 0) {
        port_log("gl: %d shader programs built", built.load());
    }
    return prog;
}

GLuint Renderer::Impl::vao(u32 flags) {
    auto it = vaos.find(flags);
    if (it != vaos.end()) {
        return it->second;
    }
    GLuint v;
    glGenVertexArrays(1, &v);
    glBindVertexArray(v);
    u32 off = 0;
    auto attr = [&](GLuint loc, GLint size, GLenum type, bool normalized, bool integer, u32 bytes) {
        glEnableVertexAttribArray(loc);
        if (integer) {
            glVertexAttribIFormat(loc, size, type, off);
        } else {
            glVertexAttribFormat(loc, size, type, normalized, off);
        }
        glVertexAttribBinding(loc, 0);
        off += bytes;
    };
    attr(0, 3, GL_FLOAT, false, false, 12);
    if (flags & VF_POSMTX) attr(1, 1, GL_UNSIGNED_INT, false, true, 4);
    if (flags & VF_NRM) attr(2, 3, GL_FLOAT, false, false, 12);
    if (flags & VF_NBT) {
        attr(3, 3, GL_FLOAT, false, false, 12);
        attr(4, 3, GL_FLOAT, false, false, 12);
    }
    if (flags & VF_CLR0) attr(5, 4, GL_UNSIGNED_BYTE, true, false, 4);
    if (flags & VF_CLR1) attr(6, 4, GL_UNSIGNED_BYTE, true, false, 4);
    for (int i = 0; i < 8; i++) {
        if (flags & (VF_TEX0 << i)) attr(7 + i, 2, GL_FLOAT, false, false, 8);
    }
    if (flags & VF_TEXMTX) attr(15, 2, GL_UNSIGNED_INT, false, true, 8);
    glBindVertexArray(0);
    vaos[flags] = v;
    return v;
}

GLuint Renderer::Impl::sampler(u32 mode0, u32 mode1, u32 levels) {
    u64 key = ((u64)(mode0 & 0xFFFFFF) << 32) | ((mode1 & 0xFFFF) << 8) | (levels > 1 ? 1 : 0);
    auto it = samplers.find(key);
    if (it != samplers.end()) {
        return it->second;
    }
    GLuint s;
    glGenSamplers(1, &s);
    static const GLenum wrap[4] = {GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT, GL_REPEAT};
    glSamplerParameteri(s, GL_TEXTURE_WRAP_S, wrap[mode0 & 3]);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_T, wrap[(mode0 >> 2) & 3]);
    glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, ((mode0 >> 4) & 1) ? GL_LINEAR : GL_NEAREST);
    u32 minf = (mode0 >> 5) & 7;
    GLenum min;
    bool mips = levels > 1;
    switch (minf) {
    case 0:
        min = GL_NEAREST;
        break;
    case 1:
        min = mips ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST;
        break;
    case 2:
        min = mips ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST;
        break;
    case 5:
        min = mips ? GL_LINEAR_MIPMAP_NEAREST : GL_LINEAR;
        break;
    case 6:
        min = mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
        break;
    default:
        min = GL_LINEAR;
        break;
    }
    glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, min);
    glSamplerParameterf(s, GL_TEXTURE_MIN_LOD, (mode1 & 0xFF) / 16.0f);
    glSamplerParameterf(s, GL_TEXTURE_MAX_LOD, ((mode1 >> 8) & 0xFF) / 16.0f);
    samplers[key] = s;
    return s;
}

CopyTex& Renderer::Impl::copyTex(u64 key, int w, int h, int layers) {
    CopyTex& c = copies[key];
    if (c.tex && (c.w != w || c.h != h || c.layers != layers)) {
        glDeleteTextures(1, &c.tex);
        glDeleteFramebuffers(1, &c.fbo);
        c.tex = c.fbo = 0;
    }
    if (!c.tex) {
        glGenTextures(1, &c.tex);
        glGenFramebuffers(1, &c.fbo);
        if (layers > 1) {
            glBindTexture(GL_TEXTURE_2D_ARRAY, c.tex);
            glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, w, h, layers);
            glBindFramebuffer(GL_FRAMEBUFFER, c.fbo);
            framebufferTextureMultiview(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, c.tex, 0, 0, layers);
        } else {
            glBindTexture(GL_TEXTURE_2D, c.tex);
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
            glBindFramebuffer(GL_FRAMEBUFFER, c.fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, c.tex, 0);
        }
        c.w = w;
        c.h = h;
        c.layers = layers;
    }
    c.frame = cur->number;
    return c;
}

// Copy targets of addresses (or views) no longer copied to: the recorder
// forgets a copy after 8 frames, and a scene's buffers are copied to every
// frame.
void Renderer::Impl::evictCopies() {
    const u64 kKeepFrames = 120;
    for (auto it = copies.begin(); it != copies.end();) {
        if (it->first != kXfbCopyKey && it->second.frame + kKeepFrames < cur->number) {
            glDeleteTextures(1, &it->second.tex);
            glDeleteFramebuffers(1, &it->second.fbo);
            it = copies.erase(it);
        } else {
            ++it;
        }
    }
}

// ---------------------------------------------------------------------------
// Uniform blocks from the register shadows
// ---------------------------------------------------------------------------
void Builder::fillLights(LightState& b) {
    for (int l = 0; l < 8; l++) {
        const float* m = xfMem + 0x600 + l * 16;
        u32 col;
        memcpy(&col, &m[3], 4);
        rgba8ToVec(col, b.lights[l][0]);
        for (int k = 0; k < 3; k++) {
            b.lights[l][1][k] = m[4 + k];
            b.lights[l][2][k] = m[7 + k];
            b.lights[l][3][k] = m[10 + k];
            b.lights[l][4][k] = m[13 + k];
        }
        b.lights[l][1][3] = b.lights[l][2][3] = b.lights[l][3][3] = b.lights[l][4][3] = 0.0f;
    }
    rgba8ToVec(xfRegs[0x0C], b.matColor[0]);
    rgba8ToVec(xfRegs[0x0D], b.matColor[1]);
    rgba8ToVec(xfRegs[0x0A], b.ambColor[0]);
    rgba8ToVec(xfRegs[0x0B], b.ambColor[1]);
}

void Builder::fillProj(ProjState& b) {
    float p[6];
    for (int i = 0; i < 6; i++) p[i] = bitsToFloat(xfRegs[0x20 + i]);
    memset(b.proj, 0, sizeof(b.proj));
    if (xfRegs[0x26] & 1) {  // orthographic
        b.proj[0][0] = p[0];
        b.proj[0][3] = p[1];
        b.proj[1][1] = p[2];
        b.proj[1][3] = p[3];
        b.proj[2][2] = p[4];
        b.proj[2][3] = p[5];
        b.proj[3][3] = 1.0f;
    } else {
        b.proj[0][0] = p[0];
        b.proj[0][2] = p[1];
        b.proj[1][1] = p[2];
        b.proj[1][2] = p[3];
        b.proj[2][2] = p[4];
        b.proj[2][3] = p[5];
        b.proj[3][2] = -1.0f;
    }
    b.depthParams[0] = bitsToFloat(xfRegs[0x1C]);
    b.depthParams[1] = bitsToFloat(xfRegs[0x1F]);
    b.depthParams[2] = b.depthParams[3] = 0.0f;
}

void Builder::fillPix(PixelState& b) {
    for (int i = 0; i < 4; i++) {
        u32 lo = tevReg[i * 2], hi = tevReg[i * 2 + 1];
        b.tevReg[i][0] = s11(lo);
        b.tevReg[i][3] = s11(lo >> 12);
        b.tevReg[i][2] = s11(hi);
        b.tevReg[i][1] = s11(hi >> 12);
        u32 klo = tevKonst[i * 2], khi = tevKonst[i * 2 + 1];
        b.konst[i][0] = (klo & 0xFF) / 255.0f;
        b.konst[i][3] = ((klo >> 12) & 0xFF) / 255.0f;
        b.konst[i][2] = (khi & 0xFF) / 255.0f;
        b.konst[i][1] = ((khi >> 12) & 0xFF) / 255.0f;
    }
    b.alphaRef[0] = (float)(bp[0xF3] & 0xFF);
    b.alphaRef[1] = (float)((bp[0xF3] >> 8) & 0xFF);
    b.alphaRef[2] = (float)(bp[0xF4] & 0xFFFFFF);
    b.alphaRef[3] = 0.0f;
    u32 fc = bp[0xF2];
    b.fogColor[0] = ((fc >> 16) & 255) / 255.0f;
    b.fogColor[1] = ((fc >> 8) & 255) / 255.0f;
    b.fogColor[2] = (fc & 255) / 255.0f;
    b.fogColor[3] = 1.0f;
    // Fog A and C are stored as the top 20 bits of a float; B as a 24-bit
    // magnitude and a shift.
    auto fogFloat = [](u32 reg) {
        u32 bits = (reg & 0xFFFFF) << 12;
        float f;
        memcpy(&f, &bits, 4);
        return f;
    };
    b.fogParams[0] = fogFloat(bp[0xEE]);
    b.fogParams[1] = fogFloat(bp[0xF1]);
    b.fogParams[2] = (float)(bp[0xEF] & 0xFFFFFF);
    b.fogParams[3] = (float)(bp[0xF0] & 0x1F);
    memset(b.fogRange, 0, sizeof(b.fogRange));
    static const u8 base[8] = {0x88, 0x89, 0x8A, 0x8B, 0xA8, 0xA9, 0xAA, 0xAB};
    static const u8 mode0[8] = {0x80, 0x81, 0x82, 0x83, 0xA0, 0xA1, 0xA2, 0xA3};
    for (int i = 0; i < 8; i++) {
        u32 img = bp[base[i]];
        float w = (float)((img & 0x3FF) + 1), h = (float)(((img >> 10) & 0x3FF) + 1);
        // The texture's LOD bias (TX_SETMODE0 bits 9-16, signed, 1/32 steps):
        // GLES samplers have none, so the shader passes it to texture().
        // Many textures sharpen (grass, floor tiles) or soften (water) their
        // mip choice with it.
        int bias = (int)((bp[mode0[i]] >> 9) & 0xFF);
        b.texSize[i][0] = (float)(bias >= 0x80 ? bias - 0x100 : bias) / 32.0f;
        b.texSize[i][1] = h;
        b.texSize[i][2] = 1.0f / w;
        b.texSize[i][3] = 1.0f / h;
    }
    for (int m = 0; m < 3; m++) {
        u32 ra = bp[0x06 + m * 3], rb = bp[0x07 + m * 3], rc = bp[0x08 + m * 3];
        int scale = (int)(((ra >> 22) & 3) | (((rb >> 22) & 3) << 2) | (((rc >> 22) & 1) << 4)) - 17;
        float sc = ldexpf(1.0f, scale) / 1024.0f;
        auto sv = [](u32 v) {
            int x = (int)(v & 0x7FF);
            if (x & 0x400) x -= 0x800;
            return (float)x;
        };
        b.indMtx[m][0][0] = sv(ra) * sc;
        b.indMtx[m][0][1] = sv(rb) * sc;
        b.indMtx[m][0][2] = sv(rc) * sc;
        b.indMtx[m][0][3] = 0.0f;
        b.indMtx[m][1][0] = sv(ra >> 11) * sc;
        b.indMtx[m][1][1] = sv(rb >> 11) * sc;
        b.indMtx[m][1][2] = sv(rc >> 11) * sc;
        b.indMtx[m][1][3] = 0.0f;
    }
    b.efbSize[0] = (float)nativeW;
    b.efbSize[1] = (float)nativeH;
    b.efbSize[2] = b.efbSize[3] = 0.0f;
}

// Appends n rows (stride floats each, padded to vec4) to rows[]; returns the
// index of the first.
u32 Builder::appendRows(const float* src, int n, int stride) {
    u32 base = (u32)(rows.size() / 4);
    for (int r = 0; r < n; r++) {
        for (int k = 0; k < 4; k++) rows.push_back(k < stride ? src[r * stride + k] : 0.0f);
    }
    return base;
}

// Adds a state block (vec4s) to states[] unless an identical one exists;
// returns its vec4 index.
u32 Builder::addState(const float* data, size_t vec4s) {
    const u32* w = (const u32*)data;
    u64 h = hashWords(w, vec4s * 4) ^ vec4s;
    std::vector<u32>& bases = stateIndex[h];
    for (u32 b : bases) {
        if (memcmp(&states[(size_t)b * 4], data, vec4s * 16) == 0) return b;
    }
    u32 base = (u32)(states.size() / 4);
    states.insert(states.end(), data, data + vec4s * 4);
    bases.push_back(base);
    return base;
}

// Marks the snapshots covering XF addresses [a0, a1) stale.
void Builder::invalidateXf(u32 a0, u32 a1) {
    if (a0 < 0x100) {
        u32 r0 = a0 / 4, r1 = ((a1 < 0x100 ? a1 : 0x100) - 1) / 4;
        for (u32 slot = r0 / 3; slot <= r1 / 3 && slot < 22; slot++) posSlot[slot] = ~0u;
    }
    if (a1 > 0x400 && a0 < 0x460) {
        u32 r0 = ((a0 > 0x400 ? a0 : 0x400) - 0x400) / 3, r1 = ((a1 < 0x460 ? a1 : 0x460) - 0x400 - 1) / 3;
        for (u32 slot = r0 / 3; slot <= r1 / 3 && slot < 11; slot++) nrmSlot[slot] = ~0u;
    }
    if (a1 > 0x500 && a0 < 0x600) {
        int r0 = (int)((a0 > 0x500 ? a0 : 0x500) - 0x500) / 4, r1 = (int)((a1 < 0x600 ? a1 : 0x600) - 0x500 - 1) / 4;
        for (int start = r0 - 2; start <= r1; start++) {
            if (start >= 0 && start < 64) postSlot[start] = ~0u;
        }
    }
    if (a1 > 0x600 && a0 < 0x680) lightBase = ~0u;
    if (a1 > 0x100A && a0 < 0x100E) lightBase = ~0u;
    if (a1 > 0x101C && a0 < 0x1027) projBase = ~0u;
}

// The draw record for the current register state.
u32 Builder::drawRecord(bool useVr, bool sky, bool pointer, bool dualTex, u32 numTexGens) {
    u32 rec[kRecWords];
    memset(rec, 0, sizeof(rec));
    for (int i = 0; i < 22; i++) {
        if (posSlot[i] == ~0u) posSlot[i] = appendRows(xfMem + i * 12, 3, 4);
        rec[kRecPosSlots + i] = posSlot[i];
    }
    for (int i = 0; i < 11; i++) {
        if (nrmSlot[i] == ~0u) nrmSlot[i] = appendRows(xfMem + 0x400 + i * 9, 3, 3);
        rec[kRecNrmSlots + i] = nrmSlot[i];
    }
    if (dualTex) {
        for (u32 i = 0; i < numTexGens && i < 8; i++) {
            u32 p = xfRegs[0x50 + i] & 63;
            if (postSlot[p] == ~0u) postSlot[p] = appendRows(xfMem + 0x500 + p * 4, 3, 4);
            rec[kRecPost + i] = postSlot[p];
        }
    }
    if (lightBase == ~0u) {
        LightState ls;
        fillLights(ls);
        lightBase = addState(&ls.lights[0][0][0], sizeof(ls) / 16);
    }
    if (projBase == ~0u) {
        ProjState ps;
        fillProj(ps);
        projBase = addState(&ps.proj[0][0], sizeof(ps) / 16);
    }
    if (pixBase == ~0u) {
        PixelState px;
        fillPix(px);
        pixBase = addState(&px.tevReg[0][0], sizeof(px) / 16);
    }
    rec[kRecLights] = lightBase;
    rec[kRecProj] = projBase;
    rec[kRecPixel] = pixBase;
    rec[kRecMtxIdxA] = xfRegs[0x18];
    rec[kRecMtxIdxB] = xfRegs[0x19];
    rec[kRecFlags] = (useVr ? 1u : 0u) | (useVr && sky ? 2u : 0u) | (pointer ? 4u : 0u);
    size_t n = recs.size();
    if (n >= kRecWords && memcmp(&recs[n - kRecWords], rec, sizeof(rec)) == 0) {
        return (u32)(n / kRecWords) - 1;
    }
    recs.insert(recs.end(), rec, rec + kRecWords);
    return (u32)(n / kRecWords);
}

// Texgens of a 3D draw that map each position to the spot where it lands on
// the screen: how water and heat haze sample a capture of the screen.  In VR
// that capture holds the eye's view, so the shader swaps these coordinates
// for the eye's screen position.  Tested with points in front of the camera
// rather than the draw's own vertices, because a planar mirror's texgen
// (which samples a capture made from the mirrored camera) also matches on
// the mirror plane itself.
u32 Builder::screenTexGens(const Frame& f, const Item& it, u32 first, const ShaderUid& uid) {
    u32 candidates = 0;
    for (u32 i = 0; i < uid.numTexGens && i < 8; i++) {
        u32 info = uid.texMtxInfo[i];
        bool stq = (info >> 1) & 1, regular = ((info >> 4) & 7) == 0, fromPos = ((info >> 7) & 31) == 0;
        if (stq && regular && fromPos) candidates |= 1u << i;
    }
    if (!candidates) return 0;

    // Matrix indices of the draw's first vertex.
    const u32* vx = f.verts.data() + first;
    u32 mA = xfRegs[0x18], mB = xfRegs[0x19];
    u32 off = 3, pidx = mA & 63;
    if (it.flags & VF_POSMTX) pidx = vx[off++];
    if (it.flags & VF_NRM) off += 3;
    if (it.flags & VF_NBT) off += 6;
    if (it.flags & VF_CLR0) off++;
    if (it.flags & VF_CLR1) off++;
    for (int t = 0; t < 8; t++) {
        if (it.flags & (VF_TEX0 << t)) off += 2;
    }
    const u32* texmtxIdx = (it.flags & VF_TEXMTX) ? vx + off : nullptr;
    if (pidx > 61) return 0;

    // Model space <- view space: invert the position matrix.
    const float* m = xfMem + pidx * 4;
    float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], g = m[6], h = m[8], k = m[9], l = m[10];
    float det = a * (e * l - g * k) - b * (d * l - g * h) + c * (d * k - e * h);
    if (!(fabsf(det) > 1e-20f)) return 0;
    float inv[9] = {(e * l - g * k) / det, (c * k - b * l) / det, (b * g - c * e) / det, (g * h - d * l) / det, (a * l - c * h) / det,
                    (c * d - a * g) / det, (d * k - e * h) / det, (b * h - a * k) / det, (a * e - b * d) / det};
    ProjState ps;
    fillProj(ps);

    static const float kView[3][3] = {{0.0f, 0.0f, -500.0f}, {120.0f, -80.0f, -1500.0f}, {-900.0f, 500.0f, -6000.0f}};
    u32 mask = candidates;
    for (int p = 0; p < 3 && mask; p++) {
        const float* v = kView[p];
        float rel[3] = {v[0] - m[3], v[1] - m[7], v[2] - m[11]};
        float mp[4] = {inv[0] * rel[0] + inv[1] * rel[1] + inv[2] * rel[2], inv[3] * rel[0] + inv[4] * rel[1] + inv[5] * rel[2],
                       inv[6] * rel[0] + inv[7] * rel[1] + inv[8] * rel[2], 1.0f};
        float clip[4];
        for (int r = 0; r < 4; r++) clip[r] = ps.proj[r][0] * v[0] + ps.proj[r][1] * v[1] + ps.proj[r][2] * v[2] + ps.proj[r][3];
        if (!(clip[3] > 0.0f)) return 0;
        float sx = (it.vp[0] + (clip[0] / clip[3] * 0.5f + 0.5f) * it.vp[2]) / nativeW;
        float sy = (it.vp[1] + (0.5f - clip[1] / clip[3] * 0.5f) * it.vp[3]) / nativeH;
        for (u32 i = 0; i < 8; i++) {
            if (!((mask >> i) & 1)) continue;
            u32 info = uid.texMtxInfo[i];
            u32 midx = texmtxIdx ? (texmtxIdx[i / 4] >> ((i % 4) * 8)) & 255 : i < 4 ? (mA >> (6 * (i + 1))) & 63 : (mB >> (6 * (i - 4))) & 63;
            float src[4] = {mp[0], mp[1], ((info >> 2) & 1) ? mp[2] : 1.0f, 1.0f};
            float tc[3];
            bool ok = midx <= 61;
            for (int r = 0; ok && r < 3; r++) {
                const float* row = xfMem + (midx + r) * 4;
                tc[r] = row[0] * src[0] + row[1] * src[1] + row[2] * src[2] + row[3] * src[3];
            }
            if (ok && uid.dualTex) {
                u32 post = xfRegs[0x50 + i];
                if ((post >> 8) & 1) {
                    float len = sqrtf(tc[0] * tc[0] + tc[1] * tc[1] + tc[2] * tc[2]);
                    if (len > 0.0f) tc[0] /= len, tc[1] /= len, tc[2] /= len;
                }
                const float* pm = xfMem + 0x500 + (post & 63) * 4;
                float t2[3];
                for (int r = 0; r < 3; r++) t2[r] = pm[r * 4] * tc[0] + pm[r * 4 + 1] * tc[1] + pm[r * 4 + 2] * tc[2] + pm[r * 4 + 3];
                memcpy(tc, t2, sizeof(tc));
            }
            ok = ok && fabsf(tc[2]) > 1e-6f && fabsf(tc[0] / tc[2] - sx) < 0.01f && fabsf(tc[1] / tc[2] - sy) < 0.01f;
            if (!ok) mask &= ~(1u << i);
        }
    }
    return mask;
}

// Texgens of a 3D draw that look up an environment map by the normal as
// the game camera sees it: J3D's Envmap modes (J3DTexGenBlockPatched::calc)
// load an SRT times the model-view rotation, a 2x4 matrix of the raw normal.
// Told apart by that structure: with the position matrix's rotation undone,
// what is left keeps to the view's xy (no z in its two rows), which a
// matrix of the world's normals (Projmap) only does for rare camera
// directions.  In VR the shader looks these up for the eye.
u32 Builder::envTexGens(const Frame& f, const Item& it, u32 first, const ShaderUid& uid) {
    if (!(it.flags & VF_NRM)) return 0;
    u32 candidates = 0;
    for (u32 i = 0; i < uid.numTexGens && i < 8; i++) {
        u32 info = uid.texMtxInfo[i];
        bool st = !((info >> 1) & 1), abc1 = (info >> 2) & 1, regular = ((info >> 4) & 7) == 0, fromNrm = ((info >> 7) & 31) == 1;
        if (st && abc1 && regular && fromNrm) candidates |= 1u << i;
    }
    if (!candidates) return 0;

    const u32* vx = f.verts.data() + first;
    u32 mA = xfRegs[0x18], mB = xfRegs[0x19];
    u32 off = 3, pidx = mA & 63;
    if (it.flags & VF_POSMTX) pidx = vx[off++];
    if (it.flags & VF_NRM) off += 3;
    if (it.flags & VF_NBT) off += 6;
    if (it.flags & VF_CLR0) off++;
    if (it.flags & VF_CLR1) off++;
    for (int t = 0; t < 8; t++) {
        if (it.flags & (VF_TEX0 << t)) off += 2;
    }
    const u32* texmtxIdx = (it.flags & VF_TEXMTX) ? vx + off : nullptr;
    if (pidx > 61) return 0;

    const float* m = xfMem + pidx * 4;
    float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], g = m[6], h = m[8], k = m[9], l = m[10];
    float det = a * (e * l - g * k) - b * (d * l - g * h) + c * (d * k - e * h);
    if (!(fabsf(det) > 1e-20f)) return 0;
    float inv[9] = {(e * l - g * k) / det, (c * k - b * l) / det, (b * g - c * e) / det, (g * h - d * l) / det, (a * l - c * h) / det,
                    (c * d - a * g) / det, (d * k - e * h) / det, (b * h - a * k) / det, (a * e - b * d) / det};
    u32 mask = 0;
    for (u32 i = 0; i < 8; i++) {
        if (!((candidates >> i) & 1)) continue;
        u32 midx = texmtxIdx ? (texmtxIdx[i / 4] >> ((i % 4) * 8)) & 255 : i < 4 ? (mA >> (6 * (i + 1))) & 63 : (mB >> (6 * (i - 4))) & 63;
        if (midx > 62) continue;
        bool ok = true;
        for (int r = 0; ok && r < 2; r++) {
            const float* row = xfMem + (midx + r) * 4;
            float s[3];
            for (int col = 0; col < 3; col++) s[col] = row[0] * inv[col] + row[1] * inv[3 + col] + row[2] * inv[6 + col];
            float xy = fabsf(s[0]) + fabsf(s[1]);
            ok = xy > 1e-6f && fabsf(s[2]) <= 1e-3f * xy;
        }
        if (ok) mask |= 1u << i;
    }
    return mask;
}

// ---------------------------------------------------------------------------
// Prepare: frame recording -> item list + GPU buffers
// ---------------------------------------------------------------------------
static bool isTevColorReg(u32 reg) { return reg >= 0xE0 && reg <= 0xE7; }

void Builder::noteBreak(const Item* b, const Item& a, bool vertsOnly) {
    if (!b) {
        breaks[kBrAfterOther]++;
    } else if (vertsOnly) {
        breaks[kBrVerts]++;
    } else if (a.uid != b->uid) {
        breaks[kBrUid]++;
    } else if (a.flags != b->flags) {
        breaks[kBrFlags]++;
    } else if (a.texMask != b->texMask || [&] {
                   for (int t = 0; t < 8; t++)
                       if ((a.texMask & (1u << t)) && a.tex[t] != b->tex[t]) return true;
                   return false;
               }()) {
        breaks[kBrTex]++;
    } else if ([&] {
                   for (int t = 0; t < 8; t++)
                       if ((a.texMask & (1u << t)) && (a.texMode0[t] != b->texMode0[t] || a.texMode1[t] != b->texMode1[t])) return true;
                   return false;
               }()) {
        breaks[kBrTexMode]++;
    } else if (a.blend != b->blend || a.colorMask != b->colorMask || a.dstAlpha != b->dstAlpha || a.srcRGB != b->srcRGB || a.dstRGB != b->dstRGB ||
               a.eq != b->eq || a.dstAlphaValue != b->dstAlphaValue) {
        breaks[kBrBlend]++;
    } else if (a.depthTest != b->depthTest || a.depthWrite != b->depthWrite || a.depthFunc != b->depthFunc) {
        breaks[kBrDepth]++;
    } else if (a.cull != b->cull || a.cullFace != b->cullFace) {
        breaks[kBrCull]++;
    } else if (memcmp(a.vp, b->vp, sizeof(a.vp)) != 0) {
        breaks[kBrViewport]++;
    } else if (memcmp(a.sc, b->sc, sizeof(a.sc)) != 0) {
        breaks[kBrScissor]++;
    } else if (a.useVr != b->useVr || a.hud != b->hud || a.player != b->player) {
        breaks[kBrVr]++;
    } else {
        breaks[kBrPrim]++;
    }
}

u32 Builder::uidFor(const ShaderUid& uid) {
    auto it = uidIndex.find(uid);
    if (it != uidIndex.end()) return it->second;
    u32 i = (u32)uids.size();
    uids.push_back(uid);
    uidIndex.emplace(uid, i);
    return i;
}

// Index list of a GX primitive of `count` vertices from `base`.
void Builder::appendIndices(u32 kind, u32 base, u32 count) {
    u32 n;
    switch (kind) {
    case 0x80:
    case 0x88:  // quads
        n = count / 4 * 6;
        break;
    case 0x90:  // triangles
        n = count / 3 * 3;
        break;
    case 0x98:  // strip
    case 0xA0:  // fan
        n = count >= 3 ? (count - 2) * 3 : 0;
        break;
    case 0xA8:  // lines
        n = count / 2 * 2;
        break;
    case 0xB0:  // line strip
        n = count >= 2 ? (count - 1) * 2 : 0;
        break;
    default:  // points
        n = count;
        break;
    }
    size_t at = indices.size();
    indices.resize(at + n);
    u32* o = indices.data() + at;
    switch (kind) {
    case 0x80:
    case 0x88:
        for (u32 v = base; v + 4 <= base + count; v += 4, o += 6) {
            o[0] = v, o[1] = v + 1, o[2] = v + 2, o[3] = v, o[4] = v + 2, o[5] = v + 3;
        }
        break;
    case 0x98:  // GL winding order: odd triangles swap their first two
        for (u32 i = 0; i + 2 < count; i++, o += 3) {
            o[0] = base + i + (i & 1), o[1] = base + i + 1 - (i & 1), o[2] = base + i + 2;
        }
        break;
    case 0xA0:
        for (u32 i = 1; i + 1 < count; i++, o += 3) {
            o[0] = base, o[1] = base + i, o[2] = base + i + 1;
        }
        break;
    case 0xB0:
        for (u32 i = 0; i + 1 < count; i++, o += 2) {
            o[0] = base + i, o[1] = base + i + 1;
        }
        break;
    default:  // triangles, lines, points: the vertices in order
        for (u32 i = 0; i < n; i++) {
            o[i] = base + i;
        }
        break;
    }
}

void Builder::build(std::shared_ptr<const Frame> frame, Prepared& out) {
    const Frame& f = *frame;
    items.clear();
    uids.clear();
    uidIndex.clear();
    rows.clear();
    recs.clear();
    states.clear();
    vtxRec.clear();
    indices.clear();
    stateIndex.clear();
    memcpy(bp, f.startBp, sizeof(bp));
    memcpy(tevReg, f.startTevReg, sizeof(tevReg));
    memcpy(tevKonst, f.startTevKonst, sizeof(tevKonst));
    memcpy(xfRegs, f.startXfRegs, sizeof(xfRegs));
    memcpy(xfMem, f.startXfMem, sizeof(xfMem));
    for (u32& v : posSlot) v = ~0u;
    for (u32& v : nrmSlot) v = ~0u;
    for (u32& v : postSlot) v = ~0u;
    lightBase = projBase = pixBase = ~0u;
    inHud = false;
    inSky = false;
    inPlayer = false;
    inPointer = false;
    memset(breaks, 0, sizeof(breaks));
    inFetch = false;
    fetchOn = gHasFetch && gShadowFetch.load();
    fetchAddr = ~0u;
    uidDirty = true;
    lastUidFlags = ~0u;
    drawStateDirty = true;
    cam = CameraInfo();
    hudOverBlack = false;
    balloons.clear();
    for (u32& t : boundTex) t = ~0u;
    clearAR = f.startBp[0x4F];
    clearGB = f.startBp[0x50];
    clearZ = f.startBp[0x51] & 0xFFFFFF;
    u32 ordinal = 0;

    const u32* c = f.cmds.data();
    const u32* end = c + f.cmds.size();
    u32 xfbSeen = 0;  // display copies so far (see CMD_EFB_COPY)
    while (c < end) {
        u32 op = *c++;
        if (op != CMD_DRAW) {
            drawStateDirty = true;
        }
        switch (op) {
        case CMD_XF: {
            u32 addr = c[0], count = c[1];
            c += 2;
            for (u32 i = 0; i < count; i++) {
                u32 a = addr + i;
                if (a < 0x1000) {
                    xfMem[a] = bitsToFloat(c[i]);
                } else if (a < 0x1100) {
                    xfRegs[a - 0x1000] = c[i];
                }
            }
            invalidateXf(addr, addr + count);
            // Registers in the shader key: channel counts and controls, dual
            // texture, texgen count and texgens.
            auto touches = [&](u32 lo, u32 hi) { return addr < hi && addr + count > lo; };
            if (touches(0x1009, 0x100A) || touches(0x100E, 0x1013) || touches(0x103F, 0x1048) || touches(0x1050, 0x1058)) {
                uidDirty = true;
            }
            c += count;
            break;
        }
        case CMD_BP: {
            u32 v = *c++;
            u32 reg = v >> 24;
            bp[reg] = v & 0xFFFFFF;
            if (isTevColorReg(reg)) {
                trackTevColorWrite(tevReg, tevKonst, reg, v & 0xFFFFFF);
            }
            // Registers that feed the pixel state.
            if ((reg >= 0x06 && reg <= 0x0E) || (reg >= 0x88 && reg <= 0x8B) || (reg >= 0xA8 && reg <= 0xAB) || (reg >= 0xE0 && reg <= 0xE7) ||
                (reg >= 0xEE && reg <= 0xF4)) {
                pixBase = ~0u;
            }
            // Registers in the shader key (makeShaderUid).
            if (reg == 0x00 || (reg >= 0x10 && reg <= 0x1F) || (reg >= 0x25 && reg <= 0x2F) || reg == 0x43 || (reg >= 0xC0 && reg <= 0xDF) ||
                reg == 0xF1 || reg == 0xF3 || (reg >= 0xF5 && reg <= 0xFD)) {
                uidDirty = true;
            }
            break;
        }
        case CMD_TEX:
            boundTex[c[0] & 7] = c[1];
            c += 2;
            break;
        case CMD_TEX_EFB:
            boundTex[c[0] & 7] = 0x80000000u | (c[4] >> 5);  // the copy's address
            c += 5;
            break;
        case CMD_MARKER: {
            Item it{};
            it.type = IT_MARKER;
            it.marker = *c++;
            if (it.marker == MARK_HUD_OVER_BLACK) hudOverBlack = true;
            if (it.marker == MARK_HUD_BEGIN) inHud = true;
            if (it.marker == MARK_HUD_END) inHud = false;
            if (it.marker == MARK_SKY_BEGIN) inSky = true;
            if (it.marker == MARK_SKY_END) inSky = false;
            if (it.marker == MARK_PLAYER_BEGIN || it.marker == MARK_PLAYER_END) {
                inPlayer = it.marker == MARK_PLAYER_BEGIN;
                drawStateDirty = true;  // no batch spans the marker
            }
            if (it.marker == MARK_POINTER_BEGIN || it.marker == MARK_POINTER_END) {
                inPointer = it.marker == MARK_POINTER_BEGIN;
                drawStateDirty = true;  // the draw record changes
            }
            if (it.marker == MARK_FETCH_BEGIN || it.marker == MARK_FETCH_END) {
                inFetch = it.marker == MARK_FETCH_BEGIN && fetchOn;
                fetchAddr = ~0u;
                uidDirty = true;  // the keys of the draws in it differ
            }
            items.push_back(it);
            break;
        }
        case CMD_CAMERA: {
            if (!cam.valid) {
                cam.valid = true;
                memcpy(cam.view, c, 12 * 4);
                memcpy(cam.pos, c + 12, 3 * 4);
                memcpy(cam.watch, c + 15, 3 * 4);
                memcpy(cam.up, c + 18, 3 * 4);
                memcpy(cam.watchUp, c + 21, 3 * 4);
                memcpy(&cam.fovy, c + 24, 4);
                cam.flags = c[25];
                memcpy(&cam.aspect, c + 26, 4);
                memcpy(cam.player, c + 27, 3 * 4);
                memcpy(cam.playerUp, c + 30, 3 * 4);
                memcpy(&cam.groundRadius, c + 33, 4);
                memcpy(cam.towerPoint, c + 34, 3 * 4);
                memcpy(cam.towerAxis, c + 37, 3 * 4);
                memcpy(cam.heldUp, c + 40, 3 * 4);
                memcpy(cam.playerFront, c + 43, 3 * 4);
                memcpy(&cam.recentres, c + 46, 4);
                memcpy(cam.planet, c + 47, 5 * 4);
                memcpy(&cam.zoom, c + 52, 4);
                memcpy(cam.offset, c + 53, 3 * 4);
                memcpy(&cam.turn, c + 56, 4);
                memcpy(&cam.tilt, c + 57, 4);
                memcpy(&cam.world, c + 58, 4);
                memcpy(cam.pose, c + 59, 14 * 4);
                cam.flags2 = c[73];
                cam.stageKey = c[74];
            }
            c += kCameraWords;
            break;
        }
        case CMD_BALLOON: {
            BalloonInfo b;
            memcpy(b.anchor, c, 3 * 4);
            memcpy(b.rect, c + 3, 4 * 4);
            float at;
            memcpy(&at, c + 7, 4);
            b.at = (int)at;
            balloons.push_back(b);
            c += kBalloonWords;
            break;
        }
        case CMD_EFB_COPY: {
            Item it{};
            it.type = IT_COPY;
            memcpy(it.copy, c, sizeof(it.copy));
            it.copyPixFmt = bp[0x43];
            it.copyCmode = bp[0x41];
            it.copyZmode = bp[0x40];
            c += 10;
            if (inFetch && !((it.copy[9] >> 14) & 1)) {
                it.copyFetched = 1;
                fetchAddr = it.copy[3] & 0xFFFFFF;
            }
            items.push_back(it);
            // The XFB copy's source rectangle tells us the native EFB size.
            if ((it.copy[9] >> 14) & 1) {
                nativeW = (it.copy[2] & 0x3FF) + 1;
                nativeH = ((it.copy[2] >> 10) & 0x3FF) + 1;
                // Two of the game's frames within one retrace are recorded
                // as one (the frame ends at the flip): only the last is
                // what gets shown.  Replayed whole, the second's clear quad
                // painted the clear colour over the first, and its scene,
                // drawn against the first one's depth (the closing Z clear
                // is left out in the VR eyes), left whatever it drew a
                // little further back that colour: the VR view's flashes of
                // bright blue in the Observatory.
                // (PETARI_ALL_FRAMES=1: all of them, as before: A/B.)
                static const bool sAll = debugEnv("PETARI_ALL_FRAMES") != nullptr;
                if (++xfbSeen < f.xfbCopies && !sAll) {
                    items.clear();
                    balloons.clear();
                    hudOverBlack = false;
                    inHud = inSky = inPlayer = inPointer = inFetch = false;
                    fetchAddr = ~0u;
                    drawStateDirty = true;
                    static int sLogged = 0;
                    if (sLogged++ < 5) port_log("gl: a recorded frame holds %u of the game's frames: only the last is drawn", f.xfbCopies);
                }
            }
            break;
        }
        case CMD_DRAW: {
            u32 prim = c[0], flags = c[1], first = c[2], count = c[3];
            c += 4;
            if (!count) break;
            u32 kind = prim & 0xF8;
            GLenum glPrim = kind <= 0xA0 ? GL_TRIANGLES : kind <= 0xB0 ? GL_LINES : GL_POINTS;
            if (!drawStateDirty && lastDrawReusable && flags == lastDrawFlags && glPrim == lastDrawPrim && !items.empty() &&
                items.back().type == IT_DRAW) {
                Item* b = &items.back();
                if (b->endWord != first) {
                    // Same state, vertices elsewhere: a new batch like the last.
                    breaks[kBrVerts]++;
                    Item it = *b;
                    it.firstWord = first;
                    it.firstOrdinal = ordinal;
                    it.idxOffset = (u32)indices.size();
                    it.idxCount = 0;
                    it.draws = 0;
                    items.push_back(it);
                    b = &items.back();
                }
                vtxRec.insert(vtxRec.end(), count, lastDrawRec);
                appendIndices(kind, ordinal - b->firstOrdinal, count);
                ordinal += count;
                b->idxCount = (u32)indices.size() - b->idxOffset;
                b->endWord = first + count * vtxWords(flags);
                b->draws++;
                break;
            }
            Item it{};
            it.type = IT_DRAW;
            it.flags = flags;
            it.hud = inHud;
            it.player = inPlayer;
            it.prim = glPrim;
            // Viewport (native EFB coordinates, top-left origin).
            float sx = bitsToFloat(xfRegs[0x1A]), sy = bitsToFloat(xfRegs[0x1B]);
            float ox = bitsToFloat(xfRegs[0x1D]), oy = bitsToFloat(xfRegs[0x1E]);
            float xoff = (float)((bp[0x59] & 0x3FF) * 2), yoff = (float)(((bp[0x59] >> 10) & 0x3FF) * 2);
            it.vp[0] = ox - fabsf(sx) - xoff;
            it.vp[1] = oy - fabsf(sy) - yoff;
            it.vp[2] = 2.0f * fabsf(sx);
            it.vp[3] = 2.0f * fabsf(sy);
            int soffX = (int)xoff, soffY = (int)yoff;
            it.sc[0] = (int)((bp[0x20] >> 12) & 0x7FF) - soffX;
            it.sc[1] = (int)(bp[0x20] & 0x7FF) - soffY;
            it.sc[2] = (int)((bp[0x21] >> 12) & 0x7FF) - soffX + 1;
            it.sc[3] = (int)(bp[0x21] & 0x7FF) - soffY + 1;

            bool perspective = !(xfRegs[0x26] & 1);
            bool fullscreen = it.vp[0] <= 1.0f && it.vp[1] <= 1.0f && it.vp[2] >= (float)nativeW - 2.0f && it.vp[3] >= (float)nativeH - 2.0f;
            // The VR camera applies to the main 3D scene: perspective,
            // full-screen draws after the frame's camera.
            it.useVr = perspective && fullscreen && !inHud && cam.valid;

            if (uidDirty || inFetch || flags != lastUidFlags || inHud != lastUidHud) {
                ShaderUid uid = makeShaderUid(bp, xfRegs, flags, inHud);
                if (inFetch && fetchAddr != ~0u) {
                    u32 used = usedTexUnits(bp);
                    for (int t = 0; t < 8; t++) {
                        if (((used >> t) & 1) && boundTex[t] == (0x80000000u | fetchAddr)) uid.fetchTex |= 1u << t;
                    }
                }
                // Screen and environment texgens depend on each draw's
                // matrices: such keys are never reused.
                bool perDraw = false;
                for (u32 i = 0; i < uid.numTexGens && i < 8; i++) {
                    u32 info = uid.texMtxInfo[i];
                    perDraw |= ((info >> 4) & 7) == 0 && ((info >> 7) & 31) == (((info >> 1) & 1) ? 0u : 1u);
                }
                if (it.useVr && perDraw) {
                    uid.screenTexGens = screenTexGens(f, it, first, uid);
                    uid.envTexGens = envTexGens(f, it, first, uid);
                }
                it.uid = uidFor(uid);
                uidDirty = perDraw;
                lastUid = it.uid;
                lastUidFlags = flags;
                lastUidHud = inHud;
            } else {
                it.uid = lastUid;
            }
            const ShaderUid& uid = uids[it.uid];

            // GL state.
            u32 cm = bp[0x41];
            it.colorMask = (((cm >> 3) & 1) ? 7 : 0) | (((cm >> 4) & 1) ? 8 : 0);
            if ((bp[0x43] & 7) != 1) {  // no alpha channel in the EFB
                it.colorMask &= 7;
            }
            it.blend = cm & 1;
            static const GLenum srcF[8] = {GL_ZERO, GL_ONE, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA,
                                           GL_ONE_MINUS_DST_ALPHA};
            static const GLenum dstF[8] = {GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA,
                                           GL_ONE_MINUS_DST_ALPHA};
            if ((cm >> 11) & 1) {  // subtract: dst - src
                it.blend = 1;
                it.srcRGB = GL_ONE;
                it.dstRGB = GL_ONE;
                it.eq = GL_FUNC_REVERSE_SUBTRACT;
            } else {
                it.srcRGB = srcF[(cm >> 8) & 7];
                it.dstRGB = dstF[(cm >> 5) & 7];
                it.eq = GL_FUNC_ADD;
            }
            it.dstAlpha = (bp[0x42] >> 8) & 1;
            it.dstAlphaValue = (bp[0x42] & 0xFF) / 255.0f;
            u32 zm = bp[0x40];
            it.depthTest = zm & 1;
            it.depthWrite = (zm >> 4) & 1;
            static const GLenum zf[8] = {GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS};
            it.depthFunc = zf[(zm >> 1) & 7];
            u32 cull = (bp[0x00] >> 14) & 3;
            it.cull = cull != 0;
            it.cullFace = cull == 1 ? GL_FRONT : cull == 2 ? GL_BACK : GL_FRONT_AND_BACK;

            it.texMask = usedTexUnits(bp);
            static const u8 m0[8] = {0x80, 0x81, 0x82, 0x83, 0xA0, 0xA1, 0xA2, 0xA3};
            for (int t = 0; t < 8; t++) {
                bool used = (it.texMask >> t) & 1;
                it.tex[t] = used ? boundTex[t] : ~0u;
                it.texMode0[t] = used ? bp[m0[t]] : 0;
                it.texMode1[t] = used ? bp[m0[t] + 4] : 0;
            }

            u32 rec = drawRecord(it.useVr, inSky, inPointer, uid.dualTex != 0, uid.numTexGens);
            u32 firstOrdinal = ordinal;
            ordinal += count;
            vtxRec.insert(vtxRec.end(), count, rec);
            drawStateDirty = false;
            lastDrawReusable = !uidDirty;  // uidDirty stays set after a key with screen texgens
            lastDrawFlags = flags;
            lastDrawPrim = it.prim;
            lastDrawRec = rec;

            // Extend the previous batch when the state matches and the
            // vertices follow on; otherwise start a new one.
            Item* b = (!items.empty() && items.back().type == IT_DRAW) ? &items.back() : nullptr;
            if (!b || b->endWord != first || !sameBatchState(*b, it)) {
                noteBreak(b, it, b && sameBatchState(*b, it));
                it.firstWord = first;
                it.firstOrdinal = firstOrdinal;
                it.idxOffset = (u32)indices.size();
                items.push_back(it);
                b = &items.back();
            }
            appendIndices(kind, firstOrdinal - b->firstOrdinal, count);
            b->idxCount = (u32)indices.size() - b->idxOffset;
            b->endWord = first + count * vtxWords(flags);
            b->draws++;
            break;
        }
        default:
            port_log("gl: bad recording opcode %u", op);
            c = end;
            break;
        }
    }

    // Storage buffers must not be empty.
    if (rows.empty()) rows.resize(4, 0.0f);
    if (recs.empty()) recs.resize(kRecWords, 0);
    if (states.empty()) states.resize(4, 0.0f);
    if (vtxRec.empty()) vtxRec.push_back(0);

    // Hand the results over; out's old storage comes back for the next build.
    out.frame = std::move(frame);
    out.number = f.number;
    std::swap(out.items, items);
    std::swap(out.uids, uids);
    std::swap(out.rows, rows);
    std::swap(out.recs, recs);
    std::swap(out.states, states);
    std::swap(out.vtxRec, vtxRec);
    std::swap(out.indices, indices);
    out.cam = cam;
    out.hudOverBlack = hudOverBlack;
    out.balloons = balloons;
    out.clearAR = clearAR;
    out.clearGB = clearGB;
    out.clearZ = clearZ;
    out.nativeW = nativeW;
    out.nativeH = nativeH;

    if (const char* every = debugEnv("PETARI_BATCHSTATS")) {
        int n = atoi(every) > 0 ? atoi(every) : 1;
        if (out.number % (u64)n == 0) {
            u32 gx = 0, batches = 0;
            std::unordered_set<u32> progs;
            for (const Item& it : out.items) {
                if (it.type != IT_DRAW) continue;
                gx += it.draws;
                batches++;
                progs.insert(it.uid);
            }
            const u32* k = breaks;
            port_log("batches: frame %llu: %zu vertices, %zu indices", (unsigned long long)out.number, out.vtxRec.size(), out.indices.size());
            port_log("batches: frame %llu: %u GX draws in %u batches (%u shader keys); new batch after: verts elsewhere %u, marker/copy %u, "
                     "shader %u, vertex format %u, texture %u, sampler %u, blend %u, depth %u, cull %u, viewport %u, scissor %u, vr/hud/player %u, "
                     "primitive %u",
                     (unsigned long long)out.number, gx, batches, (u32)progs.size(), k[kBrVerts], k[kBrAfterOther], k[kBrUid], k[kBrFlags], k[kBrTex],
                     k[kBrTexMode], k[kBrBlend], k[kBrDepth], k[kBrCull], k[kBrViewport], k[kBrScissor], k[kBrVr], k[kBrPrim]);
        }
    }
    // PETARI_GLITEMS=n: one line per batch / copy / marker, of every nth
    // frame (1: all).
    // PETARI_GLITEMS_MULTI=1: the items of frames holding more than one
    // display copy (two of the game's frames in one).
    static const bool sMulti = debugEnv("PETARI_GLITEMS_MULTI") != nullptr;
    if (sMulti && out.frame && out.frame->xfbCopies > 1) {
        static int sDumped = 0;
        if (sDumped++ < 3) logItems(out);
    }
    if (const char* every = debugEnv("PETARI_GLITEMS")) {
        int n = atoi(every) > 0 ? atoi(every) : 1;
        // PETARI_GLITEMS_FROM / _TO: only frames numbered within.
        static const u64 from = debugEnv("PETARI_GLITEMS_FROM") ? strtoull(debugEnv("PETARI_GLITEMS_FROM"), nullptr, 10) : 0;
        static const u64 to = debugEnv("PETARI_GLITEMS_TO") ? strtoull(debugEnv("PETARI_GLITEMS_TO"), nullptr, 10) : ~0ull;
        if (out.number % (u64)n == 0 && out.number >= from && out.number <= to) logItems(out);
    }
}

// Render thread: uploads a built frame and resolves its programs.
void Renderer::Impl::upload(Prepared& p, bool syncPrograms) {
    const Frame& f = *p.frame;
    FrameBuffers& fb = frameBufs[frameBufNext];
    frameBufNext = (frameBufNext + 1) % 3;
    glBindVertexArray(0);  // the element buffer binding belongs to the bound VAO
    auto put = [&fb](int i, GLenum target, const void* data, size_t bytes) {
        glBindBuffer(target, fb.buf[i]);
        if (bytes > fb.cap[i]) {
            fb.cap[i] = bytes + bytes / 4 + 4096;
            glBufferData(target, (GLsizeiptr)fb.cap[i], nullptr, GL_DYNAMIC_DRAW);
        }
        if (bytes) {
            glBufferSubData(target, 0, (GLsizeiptr)bytes, data);
        }
    };
    put(0, GL_ARRAY_BUFFER, f.verts.data(), f.verts.size() * 4);
    put(1, GL_SHADER_STORAGE_BUFFER, p.vtxRec.data(), p.vtxRec.size() * 4);
    put(2, GL_ELEMENT_ARRAY_BUFFER, p.indices.data(), p.indices.size() * 4);
    put(3, GL_SHADER_STORAGE_BUFFER, p.rows.data(), p.rows.size() * 4);
    put(4, GL_SHADER_STORAGE_BUFFER, p.recs.data(), p.recs.size() * 4);
    put(5, GL_SHADER_STORAGE_BUFFER, p.states.data(), p.states.size() * 4);
    vbo = fb.buf[0];
    recVbo = fb.buf[1];
    ibo = fb.buf[2];
    rowBuf = fb.buf[3];
    recBuf = fb.buf[4];
    stateBuf = fb.buf[5];

    // New textures.
    for (auto& img : f.textures) {
        if (img->glTex && img->glVersion == img->version) {
            continue;
        }
        if (!img->glTex) {
            glGenTextures(1, &img->glTex);
        }
        glBindTexture(GL_TEXTURE_2D, img->glTex);
        const u32* px = img->rgba.data();
        u32 w = img->width, h = img->height;
        for (u32 l = 0; l < img->levels; l++) {
            glTexImage2D(GL_TEXTURE_2D, (GLint)l, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            px += (size_t)w * h;
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, (GLint)img->levels - 1);
        img->glVersion = img->version;
        // Images never change once recorded, so the pixels are not needed
        // again (except by the PETARI_DUMP texture dump).
        static const bool keepPixels = debugEnv("PETARI_DUMP") != nullptr;
        if (!keepPixels) {
            std::vector<uint32_t>().swap(img->rgba);
        }
    }

    std::vector<GLuint> progs(p.uids.size());
    for (size_t i = 0; i < p.uids.size(); i++) {
        progs[i] = program(p.uids[i], syncPrograms);
    }
    for (Item& it : p.items) {
        if (it.type == IT_DRAW) {
            it.program = progs[it.uid];
        }
    }
    p.cutProgs.assign(p.uids.size(), 0);
    p.mvProgs.clear();
    p.mvCutProgs.clear();
    p.depthProgs.clear();
    p.mvDepthProgs.clear();
    p.mvOk = -1;
    analyzeDepth(p);
}

void Renderer::Impl::analyzeDepth(Prepared& p) {
    p.lastDepthUse = p.lastDepthUseNoZClear = -1;
    p.zclearSkippable = false;
    bool inHud = false, inZClear = false, sawZClear = false, usedAfterZClear = false;
    for (size_t i = 0; i < p.items.size(); i++) {
        const Item& it = p.items[i];
        bool use = false;
        if (it.type == IT_MARKER) {
            if (it.marker == MARK_HUD_BEGIN || it.marker == MARK_HUD_END) inHud = it.marker == MARK_HUD_BEGIN;
            if (it.marker == MARK_ZCLEAR_BEGIN) inZClear = sawZClear = true;
            if (it.marker == MARK_ZCLEAR_END) inZClear = false;
            use = it.marker == MARK_SCENE_DEPTH;  // SpaceWarp's snapshot reads depth and stencil
        } else if (inHud) {
            continue;
        } else if (it.type == IT_DRAW) {
            use = it.depthTest || it.depthWrite;
        } else if (it.type == IT_COPY) {
            bool zcopy = (it.copyPixFmt & 7) == 3;
            bool zclear = ((it.copy[9] >> 11) & 1) && ((it.copyZmode >> 4) & 1);
            use = zcopy || zclear;
        }
        if (!use) continue;
        p.lastDepthUse = (int)i;
        if (!inZClear) p.lastDepthUseNoZClear = (int)i;
        if (sawZClear && !inZClear) usedAfterZClear = true;
    }
    p.zclearSkippable = sawZClear && !usedAfterZClear;
}

// Worker thread: builds the newest requested frame.
void Renderer::Impl::workerMain() {
    for (;;) {
        std::shared_ptr<const Frame> frame;
        std::unique_ptr<Prepared> out;
        {
            std::unique_lock<std::mutex> lock(workLock);
            workCv.wait(lock, [&] { return wanted != nullptr; });
            frame = std::move(wanted);
            wanted.reset();
            out = spare ? std::move(spare) : std::unique_ptr<Prepared>(new Prepared());
        }
        int64_t t0 = port_host_time_ns();
        workerBuilder.build(std::move(frame), *out);
        port_perf_prepare(port_host_time_ns() - t0);
        static const bool perfLog = debugEnv("PETARI_PERFLOG") != nullptr;
        if (perfLog && out->number % 600 == 0) {
            size_t batches = 0, copies = 0;
            for (const Item& it : out->items) {
                batches += it.type == IT_DRAW;
                copies += it.type == IT_COPY;
            }
            port_log("perf: prepared frame %llu: %zu batches, %zu EFB copies, %zu shader keys, %zu indices", (unsigned long long)out->number, batches,
                     copies, out->uids.size(), out->indices.size());
        }
        std::lock_guard<std::mutex> lock(workLock);
        if (built) {
            spare = std::move(built);  // superseded before the render thread took it
        }
        built = std::move(out);
    }
}

void logItems(const Prepared& p) {
    const std::vector<Item>& items = p.items;
    const std::vector<float>& rows = p.rows;
    const std::vector<u32>& recs = p.recs;
    const std::vector<float>& states = p.states;
    const std::vector<u32>& indices = p.indices;
    u64 preparedNumber = p.number;
    u32 nativeW = p.nativeW, nativeH = p.nativeH;
    port_log("items: frame %llu, %zu items, native %ux%u, %zu rows, %zu records, %zu state vec4s, %zu indices", (unsigned long long)preparedNumber,
             items.size(), nativeW, nativeH, rows.size() / 4, recs.size() / kRecWords, states.size() / 4, indices.size());
    for (const Item& it : items) {
        if (it.type == IT_MARKER) {
            port_log("items: marker %u", it.marker);
        } else if (it.type == IT_COPY) {
            const u32* cp = it.copy;
            u32 ctrl = cp[9];
            port_log("items: COPY src %u,%u %ux%u dst %06x %s fmt %u clear %u (color %06x %06x z %06x) cmode %06x zmode %06x", cp[1] & 0x3FF,
                     (cp[1] >> 10) & 0x3FF, (cp[2] & 0x3FF) + 1, ((cp[2] >> 10) & 0x3FF) + 1, cp[3], (ctrl >> 14) & 1 ? "XFB" : "TEX",
                     ((ctrl >> 4) & 7) | ((ctrl >> 0) & 8), (ctrl >> 11) & 1, cp[6], cp[7], cp[8], it.copyCmode, it.copyZmode);
        } else {
            port_log("items: batch %u draws prog %u prim %x flags %05x idx %u vr %u hud %u player %u blend %u(%x,%x,%x) cmask %x z %u/%u/%x cull %u vp %.0f,%.0f "
                     "%.0fx%.0f tex0 %08x tex1 %08x screen texgens %x",
                     it.draws, it.program, it.prim, it.flags, it.idxCount, it.useVr, it.hud, it.player, it.blend, it.srcRGB, it.dstRGB, it.eq, it.colorMask,
                     it.depthTest, it.depthWrite, it.depthFunc, it.cull, it.vp[0], it.vp[1], it.vp[2], it.vp[3], it.tex[0], it.tex[1],
                     p.uids[it.uid].screenTexGens);
            // PETARI_GLITEMS_STATE=1: the batch's first draw record's
            // colours: material / ambient (channels 0, 1), light 0, the TEV
            // registers and konst 0 (as 8-bit values).
            static const bool sState = debugEnv("PETARI_GLITEMS_STATE") != nullptr;
            if (sState && it.firstOrdinal < p.vtxRec.size()) {
                u32 rec = p.vtxRec[it.firstOrdinal];
                const u32* r = &recs[(size_t)rec * kRecWords];
                auto c8 = [&](u32 base, int i, char* out) {
                    size_t o = ((size_t)base + i) * 4;
                    if (base == ~0u || o + 3 >= states.size()) {
                        snprintf(out, 24, "-");
                        return;
                    }
                    snprintf(out, 24, "%d,%d,%d,%d", (int)lroundf(states[o] * 255), (int)lroundf(states[o + 1] * 255), (int)lroundf(states[o + 2] * 255),
                             (int)lroundf(states[o + 3] * 255));
                };
                char m0[24], m1[24], a0[24], a1[24], l0[24], t0[24], t1[24], t2[24], t3[24], k0[24];
                u32 lb = r[kRecLights], pb = r[kRecPixel];
                c8(lb, 40, m0), c8(lb, 41, m1), c8(lb, 42, a0), c8(lb, 43, a1), c8(lb, 0, l0);
                c8(pb, 0, t0), c8(pb, 1, t1), c8(pb, 2, t2), c8(pb, 3, t3), c8(pb, 4, k0);
                port_log("items:   state rec %u: mat %s %s amb %s %s light0 %s; tev %s | %s | %s | %s; k0 %s", rec, m0, m1, a0, a1, l0, t0, t1, t2, t3, k0);
            }
            if (it.player) {
                // The player's shading (lighting channels, texgens, TEV).
                const ShaderUid& u = p.uids[it.uid];
                port_log("items:   player: chans %u cc %06x %06x ac %06x %06x; texgens %u: %05x %05x %05x %05x post %03x %03x; tev %u ind %u; "
                         "tex %08x %08x %08x %08x",
                         u.numChans, u.colorCtrl[0], u.colorCtrl[1], u.alphaCtrl[0], u.alphaCtrl[1], u.numTexGens, u.texMtxInfo[0],
                         u.texMtxInfo[1], u.texMtxInfo[2], u.texMtxInfo[3], u.postMtxInfo[0], u.postMtxInfo[1], u.numTevStages, u.numIndStages,
                         it.tex[0], it.tex[1], it.tex[2], it.tex[3]);
                port_log("items:   player tev: order %06x %06x; color %06x %06x %06x %06x; alpha %06x %06x %06x %06x; ksel %06x %06x %06x %06x",
                         u.tevOrder[0], u.tevOrder[1], u.tevColor[0], u.tevColor[1], u.tevColor[2], u.tevColor[3], u.tevAlpha[0], u.tevAlpha[1],
                         u.tevAlpha[2], u.tevAlpha[3], u.ksel[0], u.ksel[1], u.ksel[2], u.ksel[3]);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Execute
// ---------------------------------------------------------------------------
// requestEyeCopyDump: layer 0 of a texture as two PNGs, its colour and its
// alpha (as grey), named <n>-<what>-<w>x<h>-{rgb,alpha}.png.  Leaves the
// draw framebuffer unbound (the caller binds its own next).
void Renderer::Impl::dumpLayer(GLuint tex, bool layered, int w, int h, const char* what) {
    PortHostAllocScope host;
    std::string dir;
    {
        std::lock_guard<std::mutex> lock(gEyeDumpLock);
        dir = gEyeDumpDir;
    }
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    if (layered) {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0, 0);
    } else {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    }
    std::vector<u8> px((size_t)w * h * 4), alpha((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    int lit = 0;
    for (size_t i = 0; i < px.size(); i += 4) {
        alpha[i] = alpha[i + 1] = alpha[i + 2] = px[i + 3];
        alpha[i + 3] = 255;
        if (px[i + 3]) lit++;
        px[i + 3] = 255;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    int n = eyeDumpCount++;
    char path[512];
    snprintf(path, sizeof(path), "%s/shadowdump-%02d-%s-%dx%d-rgb.png", dir.c_str(), n, what, w, h);
    port_headless_write_png(path, px.data(), w, h);
    snprintf(path, sizeof(path), "%s/shadowdump-%02d-%s-%dx%d-alpha.png", dir.c_str(), n, what, w, h);
    port_headless_write_png(path, alpha.data(), w, h);
    port_log("gl: dumped %s (%dx%d, %d pixels with alpha) to %s (rows bottom up)", what, w, h, lit, dir.c_str());
}

void Renderer::Impl::doCopy(const Item& it, EfbTarget& src, Renderer& r, bool vr) {
    u32 nativeW = cur->nativeW, nativeH = cur->nativeH;
    const u32* cp = it.copy;
    u32 id = cp[0], tl = cp[1], wh = cp[2], ctrl = cp[9];
    int x = (int)(tl & 0x3FF), y = (int)((tl >> 10) & 0x3FF);
    int w = (int)(wh & 0x3FF) + 1, h = (int)((wh >> 10) & 0x3FF) + 1;
    bool toXfb = (ctrl >> 14) & 1;
    bool clear = (ctrl >> 11) & 1;
    float fx = (float)src.width / (float)nativeW, fy = (float)src.height / (float)nativeH;

    // Source rectangle in target pixels (GL origin bottom-left; a part
    // target's own pixels, from its origin).
    int sx0 = (int)lroundf(x * fx), sx1 = (int)lroundf((x + w) * fx);
    int sy1 = src.height - (int)lroundf(y * fy), sy0 = src.height - (int)lroundf((y + h) * fy);
    sx0 -= src.originX, sx1 -= src.originX;
    sy0 -= src.originY, sy1 -= src.originY;
    // MSAA: the copy reads the resolved textures (rendering to them
    // multisampled resolves as the pass ends, at the next bind).
    resolveMsaa(src);

    if (toXfb) {
        if (!vr) {
            int dw = sx1 - sx0, dh = sy1 - sy0;
            CopyTex& xfb = copyTex(kXfbCopyKey, dw, dh);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, src.readFbo());
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, xfb.fbo);
            glDisable(GL_SCISSOR_TEST);
            glBlitFramebuffer(sx0, sy0, sx1, sy1, 0, 0, dw, dh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            r.mXfbTex = xfb.tex;
            r.mXfbWidth = dw;
            r.mXfbHeight = dh;
        }
    } else {
        bool half = (ctrl >> 9) & 1;
        int dw = sx1 - sx0, dh = sy1 - sy0;
        if (half) {
            dw = (dw + 1) / 2;
            dh = (dh + 1) / 2;
        }
        // PETARI_COPYSCALE=f (perf experiments): the eyes' copies at f of
        // their size.
        static const float copyScale = debugEnv("PETARI_COPYSCALE") ? (float)atof(debugEnv("PETARI_COPYSCALE")) : 1.0f;
        if (vr && copyScale > 0.0f && copyScale < 1.0f) {
            dw = (int)lroundf(dw * copyScale);
            dh = (int)lroundf(dh * copyScale);
        }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        // From a multiview EFB, both eyes' copies at once (layer per eye).
        bool layered = src.layers > 1;
        CopyTex& dst = copyTex(copyKey(copySlot, (cp[3] & 0xFFFFFF) << 5), dw, dh, src.layers);
        u32 fmt = ((ctrl >> 4) & 7) | (((ctrl >> 3) & 1) << 3);
        bool intensity = (ctrl >> 15) & 1;
        bool zcopy = (it.copyPixFmt & 7) == 3;
        int mode;
        if (zcopy) {
            mode = 11;
        } else {
            switch (fmt) {
            case 0x0:  // R4 / I4
            case 0x1:  // R8 (I8)
            case 0x8:
                mode = intensity ? 2 : 4;
                break;
            case 0x2:
            case 0x3:
                mode = intensity ? 3 : 5;
                break;
            case 0x4:
                mode = 1;
                break;
            case 0x7:
                mode = 6;
                break;
            case 0x9:
                mode = 7;
                break;
            case 0xA:
                mode = 8;
                break;
            case 0xB:
                mode = 9;
                break;
            case 0xC:
                mode = 10;
                break;
            default:
                mode = 0;
                break;
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
        const GLenum color[1] = {GL_COLOR_ATTACHMENT0};
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, color);  // the copy covers it
        glViewport(0, 0, dw, dh);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        GLenum srcTarget = layered ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
        glUseProgram(layered ? copyProgramMv : copyProgram);
        float tw = (float)src.texWidth(), th = (float)src.texHeight();
        glUniform4f(layered ? copyRectLocMv : copyRectLoc, sx0 / tw, sy0 / th, sx1 / tw, sy1 / th);
        glUniform1i(layered ? copyModeLocMv : copyModeLoc, mode);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(srcTarget, src.color);
        glBindSampler(0, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(srcTarget, src.depth);
        glBindSampler(1, 0);
        glBindVertexArray(copyVao);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (eyeDumping) {
            char what[96];
            snprintf(what, sizeof(what), "copy-%x-fmt%x%s", id, fmt, &src == &stripTarget ? "-from-outline" : "");
            dumpLayer(dst.tex, layered, dw, dh, what);
        }
        if (dumpingCopies) {
            // PETARI_COPYDUMP=<dir>: the copies of each frame's first flat
            // replay as <dir>/copy_<frame>_<id>_fmt<f>_<w>x<h>.png (rows
            // bottom-up, so the image appears upside down).
            std::vector<u8> px((size_t)dw * dh * 4);
            glReadPixels(0, 0, dw, dh, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
            char path[512];
            snprintf(path, sizeof(path), "%s/copy_%llu_%x_fmt%x_%dx%d.png", debugEnv("PETARI_COPYDUMP"), (unsigned long long)cur->number, id, fmt, dw, dh);
            port_headless_write_png(path, px.data(), dw, dh);
        }
    }

    if (clear) {
        glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(src));
        u32 cm = it.copyCmode;
        bool colorUpd = (cm >> 3) & 1, alphaUpd = (cm >> 4) & 1, zUpd = (it.copyZmode >> 4) & 1;
        // A clear of the whole target goes without the scissor, after
        // dropping what it replaces, so the tiler starts the next pass from
        // the clear instead of loading the old contents.  Depth is cleared
        // with its stencil (one D24S8 buffer; the stencil only holds
        // SpaceWarp's player tags): clearing half of it means loading it.
        int partW = std::min(src.width - src.originX, src.texWidth()), partH = std::min(src.height - src.originY, src.texHeight());
        bool whole = gPassHygiene && sx0 <= 0 && sy0 <= 0 && sx1 >= partW && sy1 >= partH;
        if (whole) {
            GLenum drop[3];
            GLsizei n = 0;
            if (colorUpd && alphaUpd) drop[n++] = GL_COLOR_ATTACHMENT0;
            if (zUpd) {
                drop[n++] = GL_DEPTH_ATTACHMENT;
                drop[n++] = GL_STENCIL_ATTACHMENT;
            }
            if (n) glInvalidateFramebuffer(GL_FRAMEBUFFER, n, drop);
            glDisable(GL_SCISSOR_TEST);  // (an external target's whole texture, as clearTarget)
        } else {
            glEnable(GL_SCISSOR_TEST);
            glScissor(sx0, sy0, sx1 - sx0, sy1 - sy0);
        }
        GLbitfield mask = 0;
        if (colorUpd || alphaUpd) {
            glColorMask(colorUpd, colorUpd, colorUpd, alphaUpd);
            float cc[4];
            u32 ar = cp[6], gb = cp[7];
            cc[0] = (ar & 0xFF) / 255.0f;
            cc[3] = ((ar >> 8) & 0xFF) / 255.0f;
            cc[1] = ((gb >> 8) & 0xFF) / 255.0f;
            cc[2] = (gb & 0xFF) / 255.0f;
            glClearColor(cc[0], cc[1], cc[2], cc[3]);
            mask |= GL_COLOR_BUFFER_BIT;
        }
        if (zUpd) {
            glDepthMask(GL_TRUE);
            glClearDepthf((cp[8] & 0xFFFFFF) / 16777215.0f);
            mask |= GL_DEPTH_BUFFER_BIT;
            if (gPassHygiene) {
                glStencilMask(0xFF);
                glClearStencil(0);
                mask |= GL_STENCIL_BUFFER_BIT;
            }
        }
        if (mask) {
            glClear(mask);
            // A partial clear goes on from the textures' contents.
        }
    }
}

// Mario's shadow outline (PORT_GX_MARK_SHADOW_STRIP_*), drawn apart from
// the eyes: its items (one section outside the HUD, with an EFB copy and
// no draw sampling one) and a part target of efb's scale covering what they
// copy.  Null if the frame has no such section.  It starts from the
// frame's clear instead of whatever the scene left in that corner.
// The visibility mask into the VR eye's EFB `t` (see maskProg): both eyes'
// layers in a multiview pass, else eye `eyeIndex`'s.  Leaves GL state the
// replay has to forget.
void Renderer::Impl::drawEyeMask(EfbTarget& t, bool multiview, int eyeIndex) {
    if (maskDirty) {
        std::vector<float> v;
        for (int e = 0; e < 2; e++) {
            maskFirst[e] = (int)(v.size() / 3);
            maskCount[e] = (int)(maskXY[e].size() / 2);
            for (size_t i = 0; i + 1 < maskXY[e].size(); i += 2) {
                v.push_back(maskXY[e][i]);
                v.push_back(maskXY[e][i + 1]);
                v.push_back((float)e);
            }
        }
        glBindBuffer(GL_ARRAY_BUFFER, maskVbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(v.size() * sizeof(float)), v.empty() ? nullptr : v.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        maskDirty = false;
    }
    GLuint prog = multiview ? maskProgMv : maskProg;
    int first = multiview ? 0 : maskFirst[eyeIndex & 1];
    int count = multiview ? maskCount[0] + maskCount[1] : maskCount[eyeIndex & 1];
    if (!prog || count == 0) return;
    glViewport(-t.originX, -t.originY, t.width, t.height);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDepthMask(GL_TRUE);
    glUseProgram(prog);
    glBindVertexArray(maskVao);
    glDrawArrays(GL_TRIANGLES, first, count);
    glBindVertexArray(0);
}

EfbTarget* Renderer::Impl::prepareStrip(EfbTarget& efb, bool multiview, int* first, int* last, Renderer& r) {
    const std::vector<Item>& items = cur->items;
    // (Why not, in a dump's log: see requestEyeCopyDump.)
    auto why = [&](const char* reason) -> EfbTarget* {
        if (eyeDumping) port_log("gl: Mario's shadow outline not drawn apart this frame: %s", reason);
        return nullptr;
    };
    int b = -1, e = -1;
    bool inHud = false;
    for (int i = 0; i < (int)items.size(); i++) {
        const Item& it = items[i];
        if (it.type != IT_MARKER) continue;
        if (it.marker == MARK_HUD_BEGIN || it.marker == MARK_HUD_END) inHud = it.marker == MARK_HUD_BEGIN;
        if (it.marker == MARK_SHADOW_STRIP_BEGIN) {
            if (b >= 0 || inHud) return why("a second section, or one in the HUD");  // one section, in the scene
            b = i;
        } else if (it.marker == MARK_SHADOW_STRIP_END && b >= 0 && e < 0) {
            e = i;
        }
    }
    if (b < 0 || e < 0) return why("no outline section this frame");
    // What the section copies, in native EFB pixels (top-left origin): what
    // its draws leave elsewhere is not kept (its circle mask is drawn with
    // a full-screen viewport, inside the outline's square).
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
    bool copies = false;
    for (int i = b + 1; i < e; i++) {
        const Item& it = items[i];
        if (it.type == IT_MARKER) return why("a marker inside the section");
        if (it.type == IT_COPY) {
            if ((it.copy[9] >> 14) & 1) return why("a display copy in the section");  // a display copy
            int cx = (int)(it.copy[1] & 0x3FF), cy = (int)((it.copy[1] >> 10) & 0x3FF);
            int cw = (int)(it.copy[2] & 0x3FF) + 1, ch = (int)((it.copy[2] >> 10) & 0x3FF) + 1;
            x0 = std::min(x0, cx), y0 = std::min(y0, cy), x1 = std::max(x1, cx + cw), y1 = std::max(y1, cy + ch);
            copies = true;
        } else if (it.type == IT_DRAW) {
            if (it.useVr || it.hud) return why("a VR or HUD draw in the section");
            for (int u = 0; u < 8; u++) {
                if ((it.texMask & (1u << u)) && it.tex[u] != ~0u && (it.tex[u] & 0x80000000u)) return why("a draw in the section samples a copy");
            }
        }
    }
    int nw = (int)cur->nativeW, nh = (int)cur->nativeH;
    x0 = std::max(x0, 0), y0 = std::max(y0, 0), x1 = std::min(x1, nw), y1 = std::min(y1, nh);
    if (!copies || x1 <= x0 || y1 <= y0 || (x1 - x0) * (y1 - y0) > nw * nh / 4) return why("no copy, or one larger than a quarter of the EFB");
    // In efb's pixels (GL origin bottom-left), a pixel to spare each side.
    float fx = (float)efb.width / (float)nw, fy = (float)efb.height / (float)nh;
    int px0 = std::max(0, (int)floorf(x0 * fx) - 1), px1 = std::min(efb.width, (int)ceilf(x1 * fx) + 1);
    int py0 = std::max(0, efb.height - (int)ceilf(y1 * fy) - 1), py1 = std::min(efb.height, efb.height - (int)floorf(y0 * fy) + 1);
    if (gShadowStripFull.load()) {
        // From the frame's lower left corner (setShadowStripFull): the
        // circle mask's full-screen viewport, the silhouette's 32-pixel
        // margins, start at or past the target's origin.
        px0 = 0;
        py0 = 0;
    }
    int w = px1 - px0, h = py1 - py0;
    if (w <= 0 || h <= 0) return why("an empty part");
    int layers = multiview ? 2 : 1;
    EfbTarget& s = stripTarget;
    if (!s.fbo || s.layers != layers || s.samples != efb.samples || s.texW < w || s.texH < h) {
        int tw = (std::max(w, s.fbo && s.layers == layers ? s.texW : 0) + 63) & ~63;
        int th = (std::max(h, s.fbo && s.layers == layers ? s.texH : 0) + 63) & ~63;
        if (s.fbo) r.destroyTarget(s);
        s = r.createTarget(tw, th, layers, efb.samples);
        if (!s.fbo) return nullptr;
        s.texW = tw, s.texH = th;
        port_log("gl: Mario's shadow outline drawn apart, in a %dx%d target (%d layers)", tw, th, layers);
    }
    s.width = efb.width, s.height = efb.height;
    s.originX = px0, s.originY = py0;
    *first = b, *last = e;
    return &s;
}

void Renderer::Impl::execute(EfbTarget& efb, const EyeView* eyes, int views, EfbTarget* hud, HudMode hudMode, Renderer& r) {
    const EyeView* eye = eyes;  // the (first) eye
    bool multiview = views == 2;
    const std::vector<Item>& items = cur->items;
    const std::vector<std::shared_ptr<TexImage>>& textures = cur->frame->textures;
    u32 nativeW = cur->nativeW, nativeH = cur->nativeH;
    u32 clearAR = cur->clearAR, clearGB = cur->clearGB, clearZ = cur->clearZ;
    if (hudMode == HudMode::Target && !hud) {
        hudMode = HudMode::Inline;
    }
    // Per-eye block.
    EyeBlock eb;
    memset(&eb, 0, sizeof(eb));
    // A VR eye, as opposed to a flat replay or one of its stereo pair.
    bool vrEye = eye && !eye->flatStereo;
    for (int v = 0; eye && v < (multiview ? 2 : 1); v++) {
        const EyeView& ev = eyes[v];
        EyeData& ed = eb.eyes[v];
        if (vrEye) {
            for (int i = 0; i < 16; i++) {
                ed.vrView[i / 4][i % 4] = ev.view[i];
                ed.vrProj[i / 4][i % 4] = ev.proj[i];
            }
            ed.vrFlags[0] = 1;
            memcpy(ed.vrFocus, ev.focus, sizeof(ed.vrFocus));
            memcpy(ed.vrCut, ev.cut, sizeof(ed.vrCut));
            memcpy(ed.vrEyePos, ev.eyePos, sizeof(ed.vrEyePos));
        } else {
            ed.vrFlags[0] = 2;
            memcpy(ed.vrStereo, ev.stereo, sizeof(ed.vrStereo));
            ed.vrStereo2[0] = ev.pointer[0];
            ed.vrStereo2[1] = ev.pointer[1];
        }
    }
    eyeUbo = eyeUbos[eyeUboNext];
    eyeUboNext = (eyeUboNext + 1) % 8;
    glBindBuffer(GL_UNIFORM_BUFFER, eyeUbo);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(eb), &eb);
    glBindBufferBase(GL_UNIFORM_BUFFER, 2, eyeUbo);
    // With the cutaway on, 3D draws use their cutaway variants, compiled in
    // the background on first use (a draw keeps its plain program until
    // then).  The variants are only used while needed: their discard costs
    // the GPU its early depth rejection.
    bool cutActive = vrEye && (eye->focus[3] > 0.0f || (multiview && eyes[1].focus[3] > 0.0f));
    std::vector<GLuint>& cutProgs = this->cur->cutProgs;
    copySlot = multiview ? kMultiviewCopySlot : eye ? 1 + (eye->index & 1) : 0;
    // PETARI_COPYDUMP_EYE=1: the left eye's copies instead of the flat replay's.
    static const bool sDumpEye = debugEnv("PETARI_COPYDUMP_EYE") != nullptr;
    dumpingCopies = !multiview && (sDumpEye ? (eye && eye->index == 0) : !eye) && debugEnv("PETARI_COPYDUMP") && copyDumpFrame != this->cur->number;
    eyeDumping = vrEye && gEyeDumpRequested.exchange(false);
    eyeDumpCount = 0;
    if (dumpingCopies) {
        copyDumpFrame = this->cur->number;
    }
    if (cutActive && !multiview) {
        const std::vector<ShaderUid>& frameUids = this->cur->uids;
        for (size_t i = 0; i < frameUids.size() && i < cutProgs.size(); i++) {
            if (!cutProgs[i] && !frameUids[i].hud) {
                ShaderUid u = frameUids[i];
                u.cutaway = 1;
                cutProgs[i] = program(u, false);
            }
        }
    }

    // Start of frame: the EFB is cleared (the previous frame's display copy
    // cleared it on the console).
    auto clearTarget = [&](EfbTarget& t, bool transparent) {
        t.msaaPass = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(t));
        // (An external target too is cleared whole, past the part rendered:
        // on the Quest that measured 1 ms cheaper than clearing only the
        // part, and Mesa's llvmpipe corrupted its heap on a scissored clear
        // of a multiview framebuffer.)
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_TRUE);
        if (transparent) {
            glClearColor(0, 0, 0, 0);
        } else {
            glClearColor((clearAR & 255) / 255.0f, ((clearGB >> 8) & 255) / 255.0f, (clearGB & 255) / 255.0f, ((clearAR >> 8) & 255) / 255.0f);
        }
        glClearDepthf(clearZ / 16777215.0f);
        glStencilMask(0xFF);
        glClearStencil(0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        t.msaaPass = 0;  // a fresh pass
    };
    // Mario's shadow outline (setShadowPrepass): in the VR eyes it is drawn
    // and copied in a small target of its own before the eyes' pass (which
    // then starts with its clear when the outline is done).
    int stripFirst = -1, stripLast = -1;
    EfbTarget* strip = vrEye && gShadowPrepass.load() && !gCopiesAsRecorded ? prepareStrip(efb, multiview, &stripFirst, &stripLast, r) : nullptr;
    // (The first clear waits for the replay order: see msaaOff below.)
    bool maskPending = vrEye && gEyeMask.load();  // the visibility mask before the next draw through the eye camera
    // The HUD target is cleared when its first draw comes (or at the end),
    // so the EFB's pass is not broken by it before the scene is drawn.
    bool hudCleared = hudMode != HudMode::Target;
    if (!hudCleared && !gPassHygiene) {
        clearTarget(*hud, true);
        hudCleared = true;
    }
    bool inHudSection = false;
    // SpaceWarp: the player's draws tag the stencil buffer (see
    // EyeView::depthSnapshot); the stencil test itself always passes.
    bool tagPlayer = eye && eye->depthSnapshot;
    snapshotTaken = false;
    hudDraws = 0;
    int overWipe = -1;
    // Talk balloons go to their own targets (the frame's first balloon to
    // the first, and so on; any beyond them stay in the HUD), each cleared
    // at its first draw.
    int balloonCount = hudMode == HudMode::Target ? balloonTargetCount : 0;
    bool balloonCleared[kMaxBalloons] = {};
    int balloonSections = 0;
    int curBalloon = -1;  // the balloon being drawn into its target
    for (int k = 0; k < kMaxBalloons; k++) balloonDraws[k] = 0;
    if (tagPlayer) {
        // The test always passes: draws only write the tags.  Set here, not
        // left to the first draw that writes them: SpaceWarp's motion pass
        // ends with GL_EQUAL, and what comes before that draw (Mario's shadow
        // outline drawn apart, a sky drawn first) failed it on the cleared
        // stencil and was never drawn (only on the headset: the desktop has
        // no motion pass).
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_ALWAYS, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    }

    EfbTarget* cur = strip ? strip : &efb;
    // Framebuffers are bound only when something is drawn, copied or cleared
    // in them: a bind with nothing after it ends the pass before (on the
    // tiler, a store) for nothing.
    glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(*cur));
    EfbTarget* bound = cur;
    // The VR eyes' closing Z clear, when nothing reads the depth after it.
    bool skipZClear = gPassHygiene && eye && !eye->flatStereo && hudMode == HudMode::Target && this->cur->zclearSkippable;
    int lastDepthUse = skipZClear ? this->cur->lastDepthUseNoZClear : this->cur->lastDepthUse;
    bool efbDepthDropped = false, inZClear = false;
    GLuint lastProgram = ~0u, lastVao = ~0u;
    GLint ordinalLoc = -1;
    // GL state the batches so far left: only changes go to the driver (a
    // frame has thousands of batches, most with the state of the one
    // before).  All bits set = not known.
    struct {
        int vp[4];
        int scissorOn;
        int sc[4];
        int colorMask;
        int blendOn;
        GLenum blend[6];  // source / destination RGB and alpha, equations
        float blendAlpha;
        int depthOn, depthMask;
        GLenum depthFunc;
        int cullOn;
        GLenum cullFace;
        int stencilMask, stencilRef;
        GLuint tex[8], samp[8];
        GLuint texArray[8];  // GL_TEXTURE_2D_ARRAY bindings (multiview EFB copies)
        int unit;
        void forget() { memset(this, 0xFF, sizeof(*this)); }
    } gs;
    gs.forget();
    auto setViewport = [&gs](int x, int y, int w, int h) {
        if (gs.vp[0] != x || gs.vp[1] != y || gs.vp[2] != w || gs.vp[3] != h) {
            glViewport(x, y, w, h);
            gs.vp[0] = x, gs.vp[1] = y, gs.vp[2] = w, gs.vp[3] = h;
        }
    };
    auto setScissor = [&gs](bool on, int x, int y, int w, int h) {
        if (gs.scissorOn != (int)on) {
            on ? glEnable(GL_SCISSOR_TEST) : glDisable(GL_SCISSOR_TEST);
            gs.scissorOn = on;
        }
        if (on && (gs.sc[0] != x || gs.sc[1] != y || gs.sc[2] != w || gs.sc[3] != h)) {
            glScissor(x, y, w, h);
            gs.sc[0] = x, gs.sc[1] = y, gs.sc[2] = w, gs.sc[3] = h;
        }
    };
    auto setColorMask = [&gs](int m) {
        if (gs.colorMask != m) {
            glColorMask(m & 1, (m >> 1) & 1, (m >> 2) & 1, (m >> 3) & 1);
            gs.colorMask = m;
        }
    };
    auto setBlend = [&gs](bool on, GLenum srcRGB, GLenum dstRGB, GLenum srcA, GLenum dstA, GLenum eqRGB, GLenum eqA, float constAlpha) {
        if (gs.blendOn != (int)on) {
            on ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
            gs.blendOn = on;
        }
        if (!on) {
            return;
        }
        if (gs.blend[0] != srcRGB || gs.blend[1] != dstRGB || gs.blend[2] != srcA || gs.blend[3] != dstA) {
            glBlendFuncSeparate(srcRGB, dstRGB, srcA, dstA);
            gs.blend[0] = srcRGB, gs.blend[1] = dstRGB, gs.blend[2] = srcA, gs.blend[3] = dstA;
        }
        if (gs.blend[4] != eqRGB || gs.blend[5] != eqA) {
            glBlendEquationSeparate(eqRGB, eqA);
            gs.blend[4] = eqRGB, gs.blend[5] = eqA;
        }
        bool usesConst = srcA == GL_CONSTANT_ALPHA || dstA == GL_CONSTANT_ALPHA;
        if (usesConst && !(gs.blendAlpha == constAlpha)) {
            glBlendColor(0, 0, 0, constAlpha);
            gs.blendAlpha = constAlpha;
        }
    };
    auto setDepth = [&gs](bool on, GLenum func, bool write) {
        if (gs.depthOn != (int)on) {
            on ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
            gs.depthOn = on;
        }
        if (on && gs.depthFunc != func) {
            glDepthFunc(func);
            gs.depthFunc = func;
        }
        if (gs.depthMask != (int)write) {
            glDepthMask(write);
            gs.depthMask = write;
        }
    };
    auto setCull = [&gs](bool on, GLenum face) {
        if (gs.cullOn != (int)on) {
            on ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
            gs.cullOn = on;
        }
        if (on && gs.cullFace != face) {
            glCullFace(face);
            gs.cullFace = face;
        }
    };
    auto bindTexture = [&gs](int u, GLuint tex, GLuint samp, bool array = false) {
        GLuint& bound = array ? gs.texArray[u] : gs.tex[u];
        if (bound != tex) {
            if (gs.unit != u) {
                glActiveTexture(GL_TEXTURE0 + u);
                gs.unit = u;
            }
            glBindTexture(array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, tex);
            bound = tex;
        }
        if (gs.samp[u] != samp) {
            glBindSampler(u, samp);
            gs.samp[u] = samp;
        }
    };
    // Where a draw writes depth, the stencil gets `ref` (1 for the player's
    // draws); elsewhere it keeps what is there.
    auto setStencil = [&gs](bool write, int ref) {
        int mask = write ? 0xFF : 0;
        if (gs.stencilMask != mask) {
            glStencilMask(mask);
            gs.stencilMask = mask;
        }
        if (write && gs.stencilRef != ref) {
            glStencilFunc(GL_ALWAYS, ref, 0xFF);
            gs.stencilRef = ref;
        }
    };
    auto bindCur = [&]() {
        if (cur == hud && !hudCleared) {
            clearTarget(*hud, true);
            hudCleared = true;
            bound = hud;
            gs.forget();
        }
        if (curBalloon >= 0 && !balloonCleared[curBalloon]) {
            clearTarget(*cur, true);
            balloonCleared[curBalloon] = true;
            bound = cur;
            gs.forget();
        }
        // Bound again after anything else (a copy, the HUD's or a balloon's
        // target, the snapshot): its multisampled pass is over.
        if (bound != cur) {
            if (cur->samples && !cur->msColor) cur->msaaPass = 1;
            glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(*cur));
            bound = cur;
        }
    };
    glBindBufferBase(GL_UNIFORM_BUFFER, 2, eyeUbo);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, rowBuf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, recBuf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, stateBuf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, recVbo);

    int stopAfter = gDebugStopAfterDraws;
    // PETARI_GLSWEEP="t0,period,steps[,from,to]" (perf bisection): from t0
    // s after the first frame rendered, every `period` s the frame stops
    // after a share of its draws going from `from` to `to` (0 to 1 by
    // default) in `steps` steps, then draws all again.  Each step is
    // logged; the GPU's time per window says where the cost is.
    static const char* sweep = debugEnv("PETARI_GLSWEEP");
    if (sweep) {
        static float t0 = 0, period = 0, from = 0, to = 1;
        static int steps = 0, lastK = -1;
        static int64_t startNs = 0;
        if (!startNs) {
            startNs = port_host_time_ns();
            if (sscanf(sweep, "%f,%f,%d,%f,%f", &t0, &period, &steps, &from, &to) < 3 || steps <= 0 || period <= 0) steps = 0;
        }
        double t = (port_host_time_ns() - startNs) / 1e9 - t0;
        int k = t < 0 || steps == 0 ? 0 : (int)(t / period) + 1;
        if (k > steps) k = 0;
        int total = 0;
        for (const Item& it : items) {
            if (it.type == IT_DRAW) total += (int)it.draws;
        }
        if (k > 0) stopAfter = (int)(total * (from + (to - from) * k / steps));
        if (k != lastK) {
            lastK = k;
            port_log("gl: sweep step %d/%d: %d of %d draws (frame %llu)", k, steps, k > 0 ? stopAfter : total, total,
                     (unsigned long long)this->cur->number);
        }
    }
    // MSAA: the sky before the first EFB copy.  A copy ends the render pass
    // and its resolve leaves each pixel one sample's depth (rendering to a
    // texture multisampled keeps no samples across passes); a sky drawn at
    // the far plane after it then fails or passes on a whole edge pixel, so
    // the scene's edges came out blended with the clear colour (a fringe)
    // or as aliased as without MSAA.  The frame's sky sections (in their
    // order) go just before the first copy instead, while the samples still
    // hold the scene drawn so far; the rest follows as recorded.  Only when
    // a copy comes before the sky, and the sky neither copies nor samples
    // copies (outside the HUD).  (Right after the clear does not do: Good
    // Egg covers the whole EFB before its first copy.)  Without MSAA the
    // picture is the same (PETARI_SKY_FIRST=1 PETARI_MV_AB=sky: identical).
    std::vector<int>& order = itemOrder;
    order.clear();
    if (vrEye && gSkyFirst && (efb.samples > 0 || debugEnv("PETARI_SKY_FIRST"))) {
        int firstCopy = -1, firstSky = -1;
        bool ok = true, inSky = false, inHud = false;
        for (size_t i = 0; i < items.size() && ok; i++) {
            const Item& it = items[i];
            if (it.type == IT_MARKER) {
                if (it.marker == MARK_HUD_BEGIN || it.marker == MARK_HUD_END) inHud = it.marker == MARK_HUD_BEGIN;
                if (it.marker == MARK_SKY_BEGIN || it.marker == MARK_SKY_END) inSky = it.marker == MARK_SKY_BEGIN;
                if (it.marker == MARK_SKY_BEGIN) {
                    ok = !inHud;
                    if (firstSky < 0) firstSky = (int)i;
                }
            } else if (it.type == IT_COPY) {
                ok = !inSky;
                if (firstCopy < 0) firstCopy = (int)i;
            } else if (inSky) {
                for (int u = 0; u < 8; u++) {
                    if ((it.texMask & (1u << u)) && it.tex[u] != ~0u && (it.tex[u] & 0x80000000u)) ok = false;
                }
            }
        }
        if (ok && firstSky >= 0 && firstCopy >= 0 && firstCopy < firstSky) {
            for (int i = 0; i < firstCopy; i++) order.push_back(i);
            for (int pass = 0; pass < 2; pass++) {
                inSky = false;
                for (size_t i = firstCopy; i < items.size(); i++) {
                    const Item& it = items[i];
                    bool begin = it.type == IT_MARKER && it.marker == MARK_SKY_BEGIN;
                    bool end = it.type == IT_MARKER && it.marker == MARK_SKY_END;
                    if (begin) inSky = true;
                    if ((inSky || end) == (pass == 0)) order.push_back((int)i);
                    if (end) inSky = false;
                }
            }
            static bool sLogged = false;
            if (!sLogged) {
                sLogged = true;
                port_log("gl: MSAA eyes draw the sky (item %d) before the first EFB copy (item %d)", firstSky, firstCopy);
            }
        }
    }
    if (strip) {
        // The outline first, then (-1) the eyes' clear and the rest.
        std::vector<int> base;
        if (order.empty()) {
            for (int i = 0; i < (int)items.size(); i++) base.push_back(i);
        } else {
            base.swap(order);
        }
        order.clear();
        for (int i = stripFirst; i <= stripLast; i++) order.push_back(i);
        order.push_back(-1);
        for (int i : base) {
            if (i < stripFirst || i > stripLast) order.push_back(i);
        }
    }
    size_t itemCount = order.empty() ? items.size() : order.size();

    // MSAA eyes (rendered to the textures multisampled): a frame that draws
    // into them after a break (an EFB copy, the HUD's target, SpaceWarp's
    // snapshot) goes single-sampled from its start (EfbTarget::msaaOff):
    // after a multisampled pass the Quest's driver kept whatever followed
    // from the GPU's readers (the compositor among them) unless read back
    // through the CPU, which stalled the frame loop.
    efb.msaaOff = false;
    // (Worked out with the explicit kind too, for the log: desktop replays.)
    if (vrEye && efb.samples) {
        bool broke = false, inHud = false, inZ = false;
        int firstAfter = -1;
        for (size_t oj = 0; oj < itemCount && firstAfter < 0; oj++) {
            int j = order.empty() ? (int)oj : order[oj];
            if (j < 0 || (strip && j >= stripFirst && j <= stripLast)) continue;
            const Item& q = items[j];
            if (q.type == IT_MARKER) {
                if (q.marker == MARK_HUD_BEGIN) {
                    inHud = true;
                    if (hudMode == HudMode::Target) broke = true;
                } else if (q.marker == MARK_HUD_END) {
                    inHud = false;
                } else if (q.marker == MARK_SCENE_DEPTH && tagPlayer) {
                    broke = true;
                } else if (q.marker == MARK_ZCLEAR_BEGIN || q.marker == MARK_ZCLEAR_END) {
                    inZ = q.marker == MARK_ZCLEAR_BEGIN;
                }
                continue;
            }
            if (q.type == IT_COPY) {
                if (!(q.copyFetched && !gCopiesAsRecorded)) broke = true;
                continue;
            }
            if ((inHud && (hudMode == HudMode::Target || hudMode == HudMode::Skip)) || (inZ && skipZClear)) continue;
            if (q.type != IT_DRAW || !q.program || !q.idxCount || (q.player && gHidePlayer.load())) continue;
            if (broke) firstAfter = j;
        }
        efb.msaaOff = firstAfter >= 0 && !efb.msColor && efb.ssFbo;
        static int sFrames = 0, sOff = 0, sFirst = -1;
        static int64_t sLogAt = 0;
        sFrames++;
        if (firstAfter >= 0) {
            sOff++;
            sFirst = firstAfter;
        }
        int64_t now = port_host_time_ns();
        if (now - sLogAt > 10000000000ll) {
            if (sOff) port_log("gl: %d of %d MSAA eye renders single-sampled in the last 10 s (they draw after a break; last: item %d)", sOff, sFrames, sFirst);
            sFrames = sOff = 0;
            sLogAt = now;
        }
    }
    clearTarget(strip ? *strip : efb, false);
    bound = strip ? strip : &efb;
    gs.forget();

    // The depth prepass (setDepthPrepass).  At the first draw into the eyes
    // of each stretch between breaks (an EFB copy, SpaceWarp's snapshot, a
    // Z clear: all see the EFB part way), that stretch's opaque draws go
    // first with their depth only; the eyes' pass then shades only what
    // ends up in front (early depth rejection).  A draw qualifies when
    // whatever it covers is overwritten by it whole: depth LEQUAL with
    // writes, no blending, every channel written, no discard and no depth
    // of its own.  Then any fragment the prepass makes fail would have
    // been painted over by such a draw anyway, so the picture is the same.
    bool prepassOn = vrEye && (gPrepassEnv >= 0 ? gPrepassEnv != 0 : gDepthPrepass.load()) && !cutActive && !gEyeMask.load() && stopAfter < 0 &&
                     !eyeDumping && !gCopiesAsRecorded;
    bool prepassDue = prepassOn;
    int prepassDraws = 0, prepassPending = 0;
    const std::vector<ShaderUid>& frameUidsP = this->cur->uids;
    auto qualifies = [&](const Item& q) {
        if (q.type != IT_DRAW || !q.program || !q.idxCount || !q.useVr) return false;
        if (q.player && gHidePlayer.load()) return false;
        if (!q.depthTest || !q.depthWrite || q.depthFunc != GL_LEQUAL || q.blend) return false;
        const ShaderUid& u = frameUidsP[q.uid];
        if ((q.colorMask & 7) != 7 || (q.colorMask != 15 && u.efbHasAlpha)) return false;
        if (!((u.alphaFunc & 7) == 7 && ((u.alphaFunc >> 3) & 7) == 7)) return false;  // (its discard)
        return !u.zTex && !u.fetchTex && !u.cutaway;
    };
    auto runPrepass = [&](size_t from) {
        std::vector<GLuint>& dp = multiview ? this->cur->mvDepthProgs : this->cur->depthProgs;
        if (dp.size() != items.size()) dp.assign(items.size(), 0);
        bool inHud = inHudSection, inZ = inZClear, started = false;
        for (size_t oj = from; oj < itemCount; oj++) {
            int j = order.empty() ? (int)oj : order[oj];
            if (j < 0) break;
            const Item& q = items[j];
            if (q.type == IT_MARKER) {
                if (q.marker == MARK_HUD_BEGIN || q.marker == MARK_HUD_END) inHud = q.marker == MARK_HUD_BEGIN;
                if (q.marker == MARK_SCENE_DEPTH && tagPlayer) break;
                if (q.marker == MARK_ZCLEAR_BEGIN && !skipZClear) break;
                if (q.marker == MARK_ZCLEAR_BEGIN || q.marker == MARK_ZCLEAR_END) inZ = q.marker == MARK_ZCLEAR_BEGIN;
                continue;
            }
            if (q.type == IT_COPY) {
                if (q.copyFetched) continue;  // its draws fetch the framebuffer: no break
                break;
            }
            if (inHud || (inZ && skipZClear) || !qualifies(q)) continue;
            if (!dp[j]) {
                ShaderUid u = frameUidsP[q.uid];
                u.depthOnly = 1;
                u.multiview = multiview ? 1 : 0;
                dp[j] = program(u, false);
                if (!dp[j]) {
                    prepassPending++;
                    continue;
                }
            }
            if (!started) {
                started = true;
                bindCur();
                setViewport(-efb.originX, -efb.originY, efb.width, efb.height);
                setScissor(false, 0, 0, 0, 0);
                setColorMask(0);
                setBlend(false, 0, 0, 0, 0, 0, 0, 0.0f);
                setDepth(true, GL_LEQUAL, true);
                if (tagPlayer) setStencil(false, 0);
            }
            setCull(q.cull, q.cullFace);
            if (dp[j] != lastProgram) {
                glUseProgram(dp[j]);
                lastProgram = dp[j];
                ordinalLoc = firstOrdinalLoc(dp[j]);
            }
            glUniform1ui(ordinalLoc, q.firstOrdinal);
            GLuint v = vao(q.flags);
            if (v != lastVao) {
                glBindVertexArray(v);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
                lastVao = v;
            }
            glBindVertexBuffer(0, vbo, (GLintptr)q.firstWord * 4, (GLsizei)(vtxWords(q.flags) * 4));
            glDrawElements(q.prim, (GLsizei)q.idxCount, GL_UNSIGNED_INT, (const void*)((uintptr_t)q.idxOffset * 4));
            prepassDraws++;
        }
    };
    // The game's clear quad (setClearQuadFix): drawn in screen space with
    // the depth test ALWAYS writing the depth of a Z texture, one TEV stage
    // giving C0.  Its colour as a clear; its depth means nothing to the VR
    // view's geometry, and the eyes' own clear already set it.
    bool clearQuadOn = vrEye && (gClearQuadEnv >= 0 ? gClearQuadEnv != 0 : gClearQuadFix.load());
    auto isClearQuad = [&](const Item& q) {
        if (q.type != IT_DRAW || q.useVr || !q.depthTest || !q.depthWrite || q.depthFunc != GL_ALWAYS || q.blend) return false;
        const ShaderUid& u = frameUidsP[q.uid];
        if (!u.zTex || u.numTevStages != 1 || u.numIndStages) return false;
        uint32_t cc = u.tevColor[0], ac = u.tevAlpha[0];
        // a, b, c zero and d = C0, a plain add (bias 0, no subtract, scale 1)
        if ((cc & 0xFFFF) != 0xFFF2 || ((cc >> 16) & 7) != 0 || ((cc >> 20) & 3) != 0) return false;
        if (((ac >> 4) & 0xFFF) != 0xFF9 || ((ac >> 16) & 7) != 0 || ((ac >> 20) & 3) != 0) return false;
        return q.vp[0] <= 0.0f && q.vp[1] <= 0.0f && q.vp[2] >= (float)nativeW && q.vp[3] >= (float)nativeH;
    };

    for (size_t oi = 0; oi < itemCount; oi++) {
        int index = order.empty() ? (int)oi : order[oi];
        if (index < 0) {
            // The outline is done: on to the eyes.
            if (eyeDumping && strip) dumpLayer(strip->color, strip->layers > 1, strip->texWidth(), strip->texHeight(), "outline-target");
            clearTarget(efb, false);
            maskPending = vrEye && gEyeMask.load();
            cur = &efb;
            bound = &efb;
            gs.forget();
            prepassDue = prepassOn;
            continue;
        }
        const Item& it = items[index];
        if (it.type == IT_MARKER && (it.marker == MARK_ZCLEAR_BEGIN || it.marker == MARK_ZCLEAR_END)) {
            inZClear = it.marker == MARK_ZCLEAR_BEGIN;
            if (!inZClear && !skipZClear) maskPending = vrEye && gEyeMask.load();  // its quad wrote the depth
            if (!inZClear && !skipZClear) prepassDue = prepassOn;
            continue;
        }
        if (inZClear && skipZClear) {
            static bool sLogged = false;
            if (!sLogged) {
                sLogged = true;
                port_log("gl: the VR eyes leave out the closing Z clear (nothing reads their depth after it)");
            }
            continue;
        }
        if (stopAfter >= 0 && it.type == IT_DRAW) {
            if (stopAfter < (int)it.draws) {
                break;
            }
            stopAfter -= (int)it.draws;
        }
        if (it.type == IT_MARKER) {
            if (it.marker == MARK_SCENE_DEPTH && tagPlayer && cur == &efb) {
                // The scene's depth and the player tags, at the snapshot's
                // size (nearest sample); under multiview each eye's from its
                // layer.  With MSAA, from the textures: the samples resolved
                // into them as the pass ends (one sample's depth and stencil
                // for each pixel).
                resolveMsaa(efb);
                glDisable(GL_SCISSOR_TEST);
                for (int v = 0; v < (multiview ? 2 : 1); v++) {
                    EfbTarget& snap = *eyes[v].depthSnapshot;
                    if (gSnapshotBlit) {
                        glBindFramebuffer(GL_READ_FRAMEBUFFER, efb.readFbo(v));
                        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, snap.fbo);
                        glBlitFramebuffer(0, 0, efb.width, efb.height, 0, 0, snap.width, snap.height, GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT,
                                          GL_NEAREST);
                    } else {
                        takeSnapshot(efb, v, snap);
                    }
                }
                // The player's draws go on tagging the stencil.
                glEnable(GL_STENCIL_TEST);
                glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
                lastProgram = ~0u;
                lastVao = ~0u;
                bound = nullptr;
                gs.forget();
                snapshotTaken = true;
                prepassDue = prepassOn;
                continue;
            }
            if (it.marker == MARK_WIPE) {
                // A closed wipe: the HUD so far is under it.
                if (inHudSection && hudMode == HudMode::Target && hud) {
                    clearTarget(*hud, true);
                    hudDraws = 0;
                    bound = nullptr;
                    gs.forget();
                }
                overWipe = 0;
                continue;
            }
            if (it.marker == MARK_BALLOON_BEGIN || it.marker == MARK_BALLOON_END) {
                if (balloonCount > 0 && inHudSection) {
                    if (it.marker == MARK_BALLOON_BEGIN) {
                        int k = balloonSections++;
                        if (k < balloonCount && balloonTargets[k]) {
                            cur = balloonTargets[k];
                            curBalloon = k;
                        }
                    } else if (curBalloon >= 0) {
                        cur = hud;
                        curBalloon = -1;
                    }
                }
                continue;
            }
            if (it.marker != MARK_HUD_BEGIN && it.marker != MARK_HUD_END) {
                continue;
            }
            inHudSection = it.marker == MARK_HUD_BEGIN;
            if (hudMode == HudMode::Target) {
                // Leaving the EFB with its depth no longer needed: dropped
                // while its pass is open, so the tiler never stores it.
                if (gPassHygiene && inHudSection && cur == &efb && bound == &efb && !efbDepthDropped && index > lastDepthUse) {
                    const GLenum depthOnly[2] = {GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT};
                    glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, depthOnly);
                    efbDepthDropped = true;
                    static bool sLogged = false;
                    if (!sLogged) {
                        sLogged = true;
                        port_log("gl: EFB depth dropped at the HUD (item %d, last depth use %d)", index, lastDepthUse);
                    }
                }
                cur = inHudSection ? hud : &efb;
            }
            continue;
        }
        if (inHudSection && hudMode == HudMode::Skip) {
            continue;
        }
        bool toHudTarget = inHudSection && hudMode == HudMode::Target;
        if (it.type == IT_COPY && it.copyFetched && !gCopiesAsRecorded) {
            continue;  // its draws fetch the framebuffer
        }
        if (it.type == IT_COPY) {
            // Perf experiments: PETARI_NOCOPY=1 skips the frame's EFB copies
            // (not the display copy); =f<n> only those of copy format n
            // (4 RGB565, 7 A8, ...).
            static const char* noCopies = debugEnv("PETARI_NOCOPY");
            if (noCopies && !((it.copy[9] >> 14) & 1)) {
                u32 ctrl = it.copy[9];
                int fmt = (int)(((ctrl >> 4) & 7) | (((ctrl >> 3) & 1) << 3));
                if (noCopies[0] != 'f' || atoi(noCopies + 1) == fmt) continue;
            }
            bindCur();
            doCopy(it, *cur, r, eye != nullptr);
            maskPending = vrEye && gEyeMask.load();  // (a copy may clear the depth)
            prepassDue = prepassOn;
            bound = nullptr;  // doCopy bound others
            lastProgram = ~0u;
            lastVao = ~0u;
            gs.forget();
            continue;
        }
        if (!it.program || !it.idxCount || (it.player && vrEye && gHidePlayer.load())) {
            continue;
        }
        if (clearQuadOn && cur == &efb && !toHudTarget && isClearQuad(it)) {
            if (it.colorMask) {
                // C0 of its draw record's pixel state (s11 / 255 each).
                const Prepared& pp = *this->cur;
                u32 rec = it.firstOrdinal < pp.vtxRec.size() ? pp.vtxRec[it.firstOrdinal] : 0;
                u32 pix = pp.recs[(size_t)rec * kRecWords + kRecPixel];
                const float* c0 = &pp.states[((size_t)pix + 1) * 4];
                float cc[4];
                for (int k = 0; k < 4; k++) cc[k] = (float)(((int)lroundf(c0[k] * 255.0f)) & 255) / 255.0f;
                bindCur();
                setScissor(false, 0, 0, 0, 0);
                setColorMask(it.colorMask);
                glClearColor(cc[0], cc[1], cc[2], cc[3]);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            static bool sLogged = false;
            if (!sLogged) {
                sLogged = true;
                port_log("gl: the VR eyes clear for the game's clear quad (item %d) instead of drawing it", index);
            }
            continue;
        }
        if (prepassDue && cur == &efb && !toHudTarget) {
            prepassDue = false;
            runPrepass(oi);
        }
        bindCur();
        EfbTarget& t = *cur;
        float fx = (float)t.width / (float)nativeW, fy = (float)t.height / (float)nativeH;
        if (maskPending && it.useVr && vrEye && cur == &efb) {
            drawEyeMask(t, multiview, eye->index);
            maskPending = false;
            lastProgram = ~0u;
            lastVao = ~0u;
            gs.forget();
        }
        if (it.useVr && vrEye) {
            setViewport(-t.originX, -t.originY, t.width, t.height);
            setScissor(false, 0, 0, 0, 0);
        } else {
            int vx = (int)lroundf(it.vp[0] * fx), vw = (int)lroundf(it.vp[2] * fx);
            int vh = (int)lroundf(it.vp[3] * fy);
            int vy = t.height - (int)lroundf(it.vp[1] * fy) - vh;
            setViewport(vx - t.originX, vy - t.originY, vw, vh);
            int sx = (int)lroundf(it.sc[0] * fx), sr = (int)lroundf(it.sc[2] * fx);
            int st = (int)lroundf(it.sc[1] * fy), sb = (int)lroundf(it.sc[3] * fy);
            if (it.hud && eye && eye->flatStereo && eye->stereo[3] != 0.0f) {
                // A stereo pair's HUD is shifted and widened (see the vertex
                // shader): its scissor boxes go with it.
                float shift = eye->stereo[3];
                auto moved = [&](int x) {
                    float n = (x * 2.0f / t.width - 1.0f) * (1.0f + fabsf(shift)) + shift;
                    return (int)lroundf((n + 1.0f) * 0.5f * t.width);
                };
                sx = moved(sx);
                sr = moved(sr);
            }
            setScissor(true, sx - t.originX, t.height - sb - t.originY, sr - sx > 0 ? sr - sx : 0, sb - st > 0 ? sb - st : 0);
        }

        if (overWipe >= 0) overWipe++;
        if (toHudTarget) {
            if (curBalloon >= 0) {
                balloonDraws[curBalloon]++;
            } else {
                hudDraws++;
            }
            // The HUD target keeps premultiplied coverage in alpha for the
            // compositor: opaque draws write 1, blended ones accumulate.
            // Additive ones (glows: destination factor one) add light and
            // cover nothing, so they leave the coverage alone: counted as
            // coverage, the title logo's full-screen glow made the whole
            // panel a white box.
            setColorMask((it.colorMask & 1) ? 15 : 0);
            bool additive = it.blend && it.dstRGB == GL_ONE;
            setBlend(true, it.blend ? it.srcRGB : GL_ONE, it.blend ? it.dstRGB : GL_ZERO, additive ? GL_ZERO : it.blend ? GL_ONE : GL_CONSTANT_ALPHA,
                     additive ? GL_ONE : it.blend ? GL_ONE_MINUS_SRC_ALPHA : GL_ZERO, it.blend ? it.eq : GL_FUNC_ADD, GL_FUNC_ADD, 1.0f);
        } else {
            setColorMask(it.colorMask);
            if (it.blend || it.dstAlpha) {
                GLenum srcA = it.srcRGB, dstA = it.dstRGB;
                if (it.dstAlpha) {
                    srcA = GL_CONSTANT_ALPHA;
                    dstA = GL_ZERO;
                }
                setBlend(true, it.blend ? it.srcRGB : GL_ONE, it.blend ? it.dstRGB : GL_ZERO, srcA, dstA, it.blend ? it.eq : GL_FUNC_ADD,
                         it.dstAlpha ? GL_FUNC_ADD : it.eq, it.dstAlphaValue);
            } else {
                setBlend(false, 0, 0, 0, 0, 0, 0, 0.0f);
            }
        }
        setDepth(it.depthTest, it.depthFunc, it.depthTest && it.depthWrite);
        setCull(it.cull, it.cullFace);
        if (tagPlayer) {
            setStencil(!toHudTarget && it.depthTest && it.depthWrite, it.player ? 1 : 0);
        }

        GLuint prog = it.program;
        bool mvDraw = multiview && !toHudTarget;  // into the layered EFB
        if (mvDraw) {
            size_t i = (size_t)(&it - items.data());
            prog = cutActive && it.useVr && this->cur->mvCutProgs[i] ? this->cur->mvCutProgs[i] : this->cur->mvProgs[i];
        } else if (cutActive && it.useVr && it.uid < cutProgs.size() && cutProgs[it.uid]) {
            prog = cutProgs[it.uid];
        }
        if (gCopiesAsRecorded && this->cur->uids[it.uid].fetchTex) {
            // The draw sampling the copy instead of fetching (compiled now).
            ShaderUid u = this->cur->uids[it.uid];
            u.fetchTex = 0;
            if (mvDraw) {
                u.multiview = 1;
                for (int t = 0; t < 8; t++) {
                    if ((it.texMask & (1u << t)) && it.tex[t] != ~0u && (it.tex[t] & 0x80000000u)) u.arrayTex |= 1u << t;
                }
            }
            prog = program(u, true);
        }
        if (prog != lastProgram) {
            glUseProgram(prog);
            lastProgram = prog;
            ordinalLoc = firstOrdinalLoc(prog);
        }
        glUniform1ui(ordinalLoc, it.firstOrdinal);
        if (eyeDumping && strip && cur == strip) {
            // (A dump: each outline draw's state, to compare the headset's.)
            GLint vp[4], sc[4], fbo = 0, depthFunc = 0;
            GLboolean cm[4], depthMask = 0;
            glGetIntegerv(GL_VIEWPORT, vp);
            glGetIntegerv(GL_SCISSOR_BOX, sc);
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
            glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
            glGetBooleanv(GL_COLOR_WRITEMASK, cm);
            glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
            port_log("gl: outline draw item %d: fbo %d (strip %u) vp %d,%d %dx%d scissor %s %d,%d %dx%d mask %d%d%d%d depth %s func 0x%x write %d "
                     "cull %s blend %s prog %u idx %u prim 0x%x fetch %d player %d",
                     index, fbo, strip->fbo, vp[0], vp[1], vp[2], vp[3], glIsEnabled(GL_SCISSOR_TEST) ? "on" : "off", sc[0], sc[1], sc[2], sc[3], cm[0],
                     cm[1], cm[2], cm[3], glIsEnabled(GL_DEPTH_TEST) ? "on" : "off", depthFunc, depthMask, glIsEnabled(GL_CULL_FACE) ? "on" : "off",
                     glIsEnabled(GL_BLEND) ? "on" : "off", prog, it.idxCount, it.prim, (int)this->cur->uids[it.uid].fetchTex, (int)it.player);
        }
        for (int u = 0; u < 8; u++) {
            u32 tr = it.tex[u];
            if (!(it.texMask & (1u << u)) || tr == ~0u) {
                continue;
            }
            if (tr & 0x80000000u) {
                auto cit = copies.find(copyKey(copySlot, (tr & 0x7FFFFFFF) << 5));
                bindTexture(u, cit != copies.end() ? cit->second.tex : 0, sampler(it.texMode0[u], it.texMode1[u], 1), mvDraw);
            } else if (tr < textures.size()) {
                bindTexture(u, textures[tr]->glTex, sampler(it.texMode0[u], it.texMode1[u], textures[tr]->levels));
            }
        }

        GLuint v = vao(it.flags);
        if (v != lastVao) {
            glBindVertexArray(v);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
            lastVao = v;
        }
        glBindVertexBuffer(0, vbo, (GLintptr)it.firstWord * 4, (GLsizei)(vtxWords(it.flags) * 4));
        glDrawElements(it.prim, (GLsizei)it.idxCount, GL_UNSIGNED_INT, (const void*)((uintptr_t)it.idxOffset * 4));
        if (eyeDumping && strip && cur == strip) {
            // (A dump: what each outline draw left in layer 0, alpha and colour.)
            int w = strip->texWidth(), h = strip->texHeight();
            std::vector<u8> px((size_t)w * h * 4);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, strip->readFbo(0));
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glBindFramebuffer(GL_FRAMEBUFFER, strip->fbo);
            int alpha = 0, changed = 0;
            for (size_t i = 0; i < px.size(); i += 4) {
                if (px[i + 3]) alpha++;
                if (px[i] != px[0] || px[i + 1] != px[1] || px[i + 2] != px[2]) changed++;
            }
            port_log("gl: after outline draw item %d: %d pixels with alpha, %d of another colour than the first", index, alpha, changed);
        }
    }
    glBindVertexArray(0);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    if (tagPlayer) {
        glDisable(GL_STENCIL_TEST);
    }
    glStencilMask(0xFF);
    // Nothing reads the depth buffers after the frame (the next frame starts
    // by clearing them; SpaceWarp's snapshot was taken on the way): the
    // tiler need not write them back to memory.
    // Whichever target is still bound first (binding another would end its
    // pass and store it); the EFB again only if it is the one bound.
    const GLenum depthOnly[2] = {GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT};
    if (bound) {
        glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(*bound));  // the same: a no-op
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, depthOnly);
    }
    if (!hudCleared) {
        // No HUD draws this frame: the target is still shown cleared.
        clearTarget(*hud, true);
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, depthOnly);
    }
    // The picture for the composite (explicit MSAA renderbuffers; rendering
    // to the textures multisampled resolves them itself).
    resolveMsaa(efb);
    if (hudMode != HudMode::Skip) drawsOverWipe = overWipe;
}

// ---------------------------------------------------------------------------
// Public interface
// ---------------------------------------------------------------------------
static Renderer::Impl* sImpl;

void setShadowPrepass(bool on) { gShadowPrepass.store(on); }
void setHidePlayer(bool on) { gHidePlayer.store(on); }
void setShadowFetch(bool on) { gShadowFetch.store(on); }
void setDepthPrepass(bool on) { gDepthPrepass.store(on); }
void setClearQuadFix(bool on) { gClearQuadFix.store(on); }
bool depthPrepass() { return gDepthPrepass.load(); }
bool clearQuadFix() { return gClearQuadFix.load(); }
void setShadowStripFull(bool on) { gShadowStripFull.store(on); }

void requestEyeCopyDump(const char* dir) {
    PortHostAllocScope host;
    {
        std::lock_guard<std::mutex> lock(gEyeDumpLock);
        gEyeDumpDir = dir ? dir : ".";
    }
    gEyeDumpRequested.store(true);
}
bool shadowFetchSupported() { return gHasFetch; }
void setEyeMaskOn(bool on) { gEyeMask.store(on); }
void setEyeMask(int eye, const float* xy, int count) {
    if (!sImpl || eye < 0 || eye > 1) return;
    std::vector<float>& m = sImpl->maskXY[eye];
    if ((int)m.size() == count * 2 && (count == 0 || memcmp(m.data(), xy, count * 2 * sizeof(float)) == 0)) return;
    m.assign(xy, xy + count * 2);
    sImpl->maskDirty = true;
}

bool Renderer::init() {
    if (!sImpl) {
        sImpl = new Impl();
        sImpl->init();
    }
    return sImpl->ready;
}

int Renderer::msaaSamples(int wanted, int layers) const {
    if (!sImpl || wanted < 2 || sImpl->maxSamples < 2) return 0;
    bool can = layers > 1 ? sImpl->framebufferTextureMultisampleMultiview != nullptr
                          : sImpl->framebufferTexture2DMultisample != nullptr || sImpl->msaaExplicit;
    return can ? (wanted < sImpl->maxSamples ? wanted : sImpl->maxSamples) : 0;
}

namespace {
bool foveationSupported() {
    static int sSupported = -1;
    if (sSupported < 0) {
        sSupported = 0;
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n; i++) {
            const char* e = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i);
            if (e && !strcmp(e, "GL_QCOM_texture_foveated")) sSupported = 1;
        }
    }
    return sSupported == 1;
}
// GL_TEXTURE_FOVEATED_FEATURE_BITS_QCOM: FOVEATION_ENABLE | FOVEATION_SCALED_BIN_METHOD.
void enableFoveation(GLenum target, EfbTarget& t) {
    glTexParameteri(target, 0x8BFB, 0x1 | 0x2);
    t.foveated = glGetError() == GL_NO_ERROR;
}
}  // namespace

EfbTarget Renderer::createTarget(int width, int height, int layers, int samples, bool foveate) {
    foveate = foveate && foveationSupported();
    samples = msaaSamples(samples, layers);
    auto complete = [&](const char* what) {
        GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (st != GL_FRAMEBUFFER_COMPLETE) {
            port_log("gl: %s target %dx%d incomplete (0x%x)", what, width, height, st);
        }
        return st == GL_FRAMEBUFFER_COMPLETE;
    };
    if (layers > 1) {
        // Multiview: 2D arrays, rendered to as a whole (fbo) and read layer
        // by layer (layerFbo).
        EfbTarget t;
        t.width = width;
        t.height = height;
        t.layers = layers;
        glGenTextures(1, &t.color);
        glBindTexture(GL_TEXTURE_2D_ARRAY, t.color);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, width, height, layers);
        if (foveate) enableFoveation(GL_TEXTURE_2D_ARRAY, t);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glGenTextures(1, &t.depth);
        glBindTexture(GL_TEXTURE_2D_ARRAY, t.depth);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH24_STENCIL8, width, height, layers);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glGenFramebuffers(1, &t.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        bool ok = false;
        if (samples) {
            // The samples stay in tile memory: each pass's end resolves them
            // into the layers.
            sImpl->framebufferTextureMultisampleMultiview(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t.color, 0, samples, 0, layers);
            sImpl->framebufferTextureMultisampleMultiview(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, t.depth, 0, samples, 0, layers);
            ok = complete("multiview MSAA");
        }
        if (!ok) {
            samples = 0;
            sImpl->framebufferTextureMultiview(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t.color, 0, 0, layers);
            sImpl->framebufferTextureMultiview(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, t.depth, 0, 0, layers);
            complete("multiview");
        }
        t.samples = samples;
        for (int l = 0; l < layers && l < 2; l++) {
            glGenFramebuffers(1, &t.layerFbo[l]);
            glBindFramebuffer(GL_FRAMEBUFFER, t.layerFbo[l]);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t.color, 0, l);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, t.depth, 0, l);
        }
        if (samples) port_log("gl: multiview target %dx%d, %dx MSAA (rendered to the textures multisampled)", width, height, samples);
        attachSsFbo(t, sImpl->framebufferTextureMultiview);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return t;
    }
    EfbTarget t;
    t.width = width;
    t.height = height;
    glGenTextures(1, &t.color);
    glBindTexture(GL_TEXTURE_2D, t.color);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
    if (foveate) enableFoveation(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // Depth with stencil: the stencil tags the player's pixels for SpaceWarp.
    glGenTextures(1, &t.depth);
    glBindTexture(GL_TEXTURE_2D, t.depth);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH24_STENCIL8, width, height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    bool ok = false;
    if (samples && sImpl->framebufferTexture2DMultisample) {
        // The samples stay in tile memory: each pass's end resolves them
        // into the textures.
        sImpl->framebufferTexture2DMultisample(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.color, 0, samples);
        sImpl->framebufferTexture2DMultisample(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0, samples);
        ok = complete("EFB MSAA");
    } else if (samples) {
        // Multisampled renderbuffers of its own, resolved into the textures
        // by Impl::resolveMsaa.
        glGenRenderbuffers(1, &t.msColor);
        glBindRenderbuffer(GL_RENDERBUFFER, t.msColor);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, width, height);
        glGenRenderbuffers(1, &t.msDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, t.msDepth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, width, height);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t.msColor);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t.msDepth);
        ok = complete("EFB MSAA renderbuffer");
        if (!ok) {
            glDeleteRenderbuffers(1, &t.msColor);  // detached from the bound framebuffer too
            glDeleteRenderbuffers(1, &t.msDepth);
            t.msColor = t.msDepth = 0;
        }
    }
    if (!ok) {
        samples = 0;
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.color, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0);
        complete("EFB");
    }
    t.samples = samples;
    if (samples) {
        // What reads the textures as a framebuffer (blits, SpaceWarp's
        // snapshot) goes through one of their own, single-sampled.
        glGenFramebuffers(1, &t.layerFbo[0]);
        glBindFramebuffer(GL_FRAMEBUFFER, t.layerFbo[0]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.color, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0);
        complete("EFB resolve");
        port_log("gl: EFB target %dx%d, %dx MSAA (%s)", width, height, samples,
                 t.msColor ? "renderbuffers resolved by blits" : "rendered to the textures multisampled");
    }
    attachSsFbo(t, sImpl->framebufferTextureMultiview);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return t;
}

void Renderer::Impl::resolveMsaa(EfbTarget& t) {
    if (t.samples && !t.msColor) {
        // Its pass ends here with its samples resolved into the textures;
        // whatever comes after goes single-sampled (EfbTarget::ssFbo).
        t.msaaPass = 1;
        return;
    }
    if (!t.msColor) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, t.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, t.layerFbo[0]);
    glDisable(GL_SCISSOR_TEST);
    glBlitFramebuffer(0, 0, t.width, t.height, 0, 0, t.width, t.height, GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT,
                      GL_NEAREST);
}

EfbTarget Renderer::createDepthTarget(int width, int height) {
    EfbTarget t;
    t.width = width;
    t.height = height;
    glGenTextures(1, &t.depth);
    glBindTexture(GL_TEXTURE_2D, t.depth);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH24_STENCIL8, width, height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) {
        port_log("gl: depth target %dx%d incomplete (0x%x)", width, height, st);
    }
    return t;
}

EfbTarget Renderer::createExternalTarget(int texW, int texH, int layers, int samples) {
    EfbTarget t;
    t.external = true;
    t.width = t.texW = texW;
    t.height = t.texH = texH;
    t.layers = layers > 1 ? 2 : 1;
    t.samples = msaaSamples(samples, t.layers);
    if (!sImpl->framebufferTexture2DMultisample && t.layers == 1) t.samples = 0;  // (no renderbuffers of its own here)
    GLenum target = t.layers > 1 ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
    glGenTextures(1, &t.depth);
    glBindTexture(target, t.depth);
    if (t.layers > 1) {
        glTexStorage3D(target, 1, GL_DEPTH24_STENCIL8, texW, texH, t.layers);
    } else {
        glTexStorage2D(target, 1, GL_DEPTH24_STENCIL8, texW, texH);
    }
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(target, 0);
    glGenFramebuffers(1, &t.fbo);
    for (int l = 0; l < t.layers; l++) glGenFramebuffers(1, &t.layerFbo[l]);
    if (t.layers == 1 && !t.samples) {
        glDeleteFramebuffers(1, &t.layerFbo[0]);  // reads go through fbo itself
        t.layerFbo[0] = 0;
    }
    return t;
}

bool Renderer::attachColor(EfbTarget& t, GLuint texture) {
    if (!t.external) return false;
    if (t.color == texture) return true;
    t.color = texture;
    auto complete = [&](const char* what) {
        GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (st != GL_FRAMEBUFFER_COMPLETE) {
            port_log("gl: external %s target %dx%d incomplete (0x%x)", what, t.texW, t.texH, st);
        }
        return st == GL_FRAMEBUFFER_COMPLETE;
    };
    bool ok = true;
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    if (t.layers > 1) {
        if (t.samples) {
            sImpl->framebufferTextureMultisampleMultiview(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0, t.samples, 0, 2);
            sImpl->framebufferTextureMultisampleMultiview(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, t.depth, 0, t.samples, 0, 2);
        } else {
            sImpl->framebufferTextureMultiview(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0, 0, 2);
            sImpl->framebufferTextureMultiview(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, t.depth, 0, 0, 2);
        }
        ok = complete("multiview");
        for (int l = 0; l < 2; l++) {
            glBindFramebuffer(GL_FRAMEBUFFER, t.layerFbo[l]);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0, l);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, t.depth, 0, l);
        }
    } else {
        if (t.samples) {
            sImpl->framebufferTexture2DMultisample(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0, t.samples);
            sImpl->framebufferTexture2DMultisample(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0, t.samples);
            glBindFramebuffer(GL_FRAMEBUFFER, t.layerFbo[0]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        } else {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0);
        }
        ok = complete("EFB");
    }
    attachSsFbo(t, sImpl->framebufferTextureMultiview);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return ok;
}

bool Renderer::setFoveation(EfbTarget& t, float focalX, float focalY, float gain, float foveaArea) {
    float fx[2] = {focalX, focalX}, fy[2] = {focalY, focalY};
    return setFoveation(t, fx, fy, gain, foveaArea);
}

bool Renderer::setFoveation(EfbTarget& t, const float* focalX, const float* focalY, float gain, float foveaArea) {
    typedef void (*FoveationParams)(GLuint, GLuint, GLuint, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat);
    static FoveationParams params = (FoveationParams)eglGetProcAddress("glTextureFoveationParametersQCOM");
    if (!params || !t.color || t.layers > 2) {
        return false;
    }
    while (glGetError() != GL_NO_ERROR) {
    }
    GLenum target = t.layers > 1 ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
    glBindTexture(target, t.color);
    if (!t.foveated) {
        // The feature bits can be set once a texture; turning foveation
        // "off" later is a gain of 0.
        const GLenum kFeatureBits = 0x8BFB;   // GL_TEXTURE_FOVEATED_FEATURE_BITS_QCOM
        const GLint kEnableBits = 0x1 | 0x2;  // FOVEATION_ENABLE | FOVEATION_SCALED_BIN_METHOD
        glTexParameteri(target, kFeatureBits, kEnableBits);
        if (glGetError() != GL_NO_ERROR) {
            glBindTexture(target, 0);
            return false;
        }
        t.foveated = true;
    }
    for (int layer = 0; layer < t.layers; layer++) {
        params(t.color, (GLuint)layer, 0, focalX[layer], focalY[layer], gain, gain, foveaArea);
    }
    glBindTexture(target, 0);
    return glGetError() == GL_NO_ERROR;
}

void Renderer::destroyTarget(EfbTarget& t) {
    glDeleteFramebuffers(2, t.layerFbo);
    if (t.ssFbo) glDeleteFramebuffers(1, &t.ssFbo);
    glDeleteRenderbuffers(1, &t.msColor);
    glDeleteRenderbuffers(1, &t.msDepth);
    glDeleteFramebuffers(1, &t.fbo);
    if (!t.external) glDeleteTextures(1, &t.color);
    glDeleteTextures(1, &t.depth);
    t = EfbTarget();
}

void Renderer::setFrame(std::shared_ptr<const Frame> frame) {
    flushDeletes();
    if (!frame || !sImpl) {
        return;
    }
    Impl& im = *sImpl;
    if (im.cur && im.cur->number == frame->number) {
        return;
    }
    std::unique_ptr<Prepared> p = im.spare ? std::move(im.spare) : std::unique_ptr<Prepared>(new Prepared());
    im.syncBuilder.build(std::move(frame), *p);
    im.upload(*p, true);
    im.spare = std::move(im.cur);
    im.cur = std::move(p);
    im.evictCopies();
}

// Hands the newest recorded frame to the worker if it has not had it yet.
void Renderer::Impl::requestLatest() {
    std::lock_guard<std::mutex> lock(workLock);
    auto latest = frameQueue().latest();
    if (latest && latest->number != lastRequested) {
        lastRequested = latest->number;
        wanted = std::move(latest);
        workCv.notify_one();
    }
}

// Game thread, as each frame is presented: preparation starts right away,
// so the frame is ready by the renderer's next refresh.
static void onFramePublished() {
    if (sImpl) {
        sImpl->requestLatest();
    }
}

bool Renderer::update() {
    flushDeletes();
    if (!sImpl) {
        return false;
    }
    Impl& im = *sImpl;
    if (!im.worker.joinable()) {
        im.startCompiler();
        PortHostAllocScope hostAlloc;
        im.worker = std::thread([&im] {
            PortHostAllocScope scope;
            im.workerMain();
        });
        frameQueue().setListener(onFramePublished);
    }
    im.requestLatest();
    std::unique_ptr<Prepared> done;
    {
        std::lock_guard<std::mutex> lock(im.workLock);
        done = std::move(im.built);
    }
    if (!done) {
        // (Still held while no newer frame arrives.)
        im.heldForCamera = im.heldForCamera && im.holdForCamera;
        return false;
    }
    // Held: the frame without a camera is passed over unseen, not uploaded
    // (its buffers would replace the shown frame's; its textures upload
    // with the first adopted frame that uses them).
    if (im.holdForCamera && !done->cam.valid && im.cur && im.cur->cam.valid && !(im.takeHudOverBlack && done->hudOverBlack)) {
        im.heldForCamera = true;
        done->frame.reset();
        std::lock_guard<std::mutex> lock(im.workLock);
        if (!im.spare) im.spare = std::move(done);
        return false;
    }
    im.heldForCamera = false;
    im.upload(*done, false);
    std::unique_ptr<Prepared> old = std::move(im.cur);
    im.cur = std::move(done);
    im.evictCopies();
    if (old) {
        old->frame.reset();  // let the recording's memory go
        std::lock_guard<std::mutex> lock(im.workLock);
        if (!im.spare) im.spare = std::move(old);
    }
    return true;
}

bool Renderer::hasFrame() const { return sImpl && sImpl->cur; }

void Renderer::setHoldForCamera(bool hold) {
    if (!sImpl) return;
    sImpl->holdForCamera = hold;
    if (!hold) sImpl->heldForCamera = false;
}

bool Renderer::heldForCamera() const { return sImpl && sImpl->heldForCamera; }

void Renderer::setTakeHudOverBlack(bool take) {
    if (sImpl) sImpl->takeHudOverBlack = take;
}

bool Renderer::hudOverBlack() const { return hasFrame() && sImpl->cur->hudOverBlack; }

uint64_t Renderer::frameNumber() const { return hasFrame() ? sImpl->cur->number : 0; }

const CameraInfo& Renderer::camera() const {
    static const CameraInfo none{};
    return hasFrame() ? sImpl->cur->cam : none;
}

void Renderer::render(EfbTarget& efb, const EyeView* eye, EfbTarget* hud, HudMode hudMode) {
    if (!hasFrame()) {
        if (sImpl) {
            sImpl->snapshotTaken = false;
            sImpl->hudDraws = 0;
            for (int k = 0; k < kMaxBalloons; k++) sImpl->balloonDraws[k] = 0;
        }
        return;
    }
    sImpl->execute(efb, eye, eye ? 1 : 0, hud, hudMode, *this);
}

bool Renderer::Impl::resolveMultiview(bool cut) {
    Prepared& p = *cur;
    const std::vector<Item>& items = p.items;
    if (p.mvOk == 0) {
        return false;
    }
    if (p.mvOk < 0) {
        // The HUD is drawn as for a single eye, from the 2D copies: a frame
        // with EFB copies in its HUD (made there, or sampled there) is left
        // to the per-eye path.
        bool inHud = false;
        for (const Item& it : items) {
            if (it.type == IT_MARKER && (it.marker == MARK_HUD_BEGIN || it.marker == MARK_HUD_END)) {
                inHud = it.marker == MARK_HUD_BEGIN;
            } else if (inHud && it.type == IT_COPY) {
                p.mvOk = 0;
            } else if (inHud && it.type == IT_DRAW) {
                for (int u = 0; u < 8; u++) {
                    if ((it.texMask & (1u << u)) && it.tex[u] != ~0u && (it.tex[u] & 0x80000000u)) p.mvOk = 0;
                }
            }
        }
        if (p.mvOk == 0) {
            return false;
        }
        p.mvOk = 1;
        p.mvProgs.assign(items.size(), 0);
        p.mvCutProgs.assign(items.size(), 0);
    }
    // Each draw outside the HUD: its program with multiview and the units
    // sampling EFB copies as arrays (and the cutaway variant of the 3D ones,
    // while the cutaway is on).  All must be ready.
    bool ready = true;
    bool inHud = false;
    for (size_t i = 0; i < items.size(); i++) {
        const Item& it = items[i];
        if (it.type == IT_MARKER && (it.marker == MARK_HUD_BEGIN || it.marker == MARK_HUD_END)) {
            inHud = it.marker == MARK_HUD_BEGIN;
            continue;
        }
        if (it.type != IT_DRAW || inHud || !it.program || !it.idxCount) {
            continue;
        }
        bool wantCut = cut && it.useVr;
        if (p.mvProgs[i] && (!wantCut || p.mvCutProgs[i])) {
            continue;
        }
        ShaderUid u = p.uids[it.uid];
        u.multiview = 1;
        for (int t = 0; t < 8; t++) {
            if ((it.texMask & (1u << t)) && it.tex[t] != ~0u && (it.tex[t] & 0x80000000u)) u.arrayTex |= 1u << t;
        }
        if (!p.mvProgs[i]) {
            p.mvProgs[i] = program(u, false);
        }
        if (wantCut && !p.mvCutProgs[i]) {
            u.cutaway = 1;
            p.mvCutProgs[i] = program(u, false);
        }
        ready = ready && p.mvProgs[i] && (!wantCut || p.mvCutProgs[i]);
    }
    return ready;
}

bool Renderer::multiviewSupported() const { return sImpl && sImpl->framebufferTextureMultiview; }

bool Renderer::renderStereo(EfbTarget& efb, const EyeView eyes[2], EfbTarget* hud) {
    if (!hasFrame() || !multiviewSupported() || efb.layers != 2 || eyes[0].flatStereo) {
        return false;
    }
    bool cut = eyes[0].focus[3] > 0.0f || eyes[1].focus[3] > 0.0f;
    if (!sImpl->resolveMultiview(cut)) {
        return false;
    }
    sImpl->execute(efb, eyes, 2, hud, HudMode::Target, *this);
    return true;
}

bool Renderer::frameBlank() const {
    if (!hasFrame()) return true;
    bool drawn = false;
    for (const Item& it : sImpl->cur->items) {
        drawn = drawn || it.type == IT_DRAW;
    }
    return !drawn;
}

bool Renderer::snapshotTaken() const { return sImpl && sImpl->snapshotTaken; }
int Renderer::hudDrawCount() const { return sImpl ? sImpl->hudDraws : 0; }
int Renderer::drawsOverWipe() const { return sImpl ? sImpl->drawsOverWipe : -1; }
int Renderer::balloonDrawCount(int slot) const { return sImpl && slot >= 0 && slot < kMaxBalloons ? sImpl->balloonDraws[slot] : 0; }
void Renderer::setBalloonTargets(EfbTarget* const* targets, int count) {
    if (!sImpl) return;
    sImpl->balloonTargetCount = targets ? (count < kMaxBalloons ? count : kMaxBalloons) : 0;
    for (int k = 0; k < kMaxBalloons; k++) sImpl->balloonTargets[k] = k < sImpl->balloonTargetCount ? targets[k] : nullptr;
}
const std::vector<BalloonInfo>& Renderer::balloons() const {
    static const std::vector<BalloonInfo> none;
    return hasFrame() ? sImpl->cur->balloons : none;
}

void setShaderCachePath(const char* path) { sShaderCachePath = path ? path : ""; }

Renderer& renderer() {
    static Renderer r;
    return r;
}

}  // namespace gpu
