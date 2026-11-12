// The player's controllers, drawn with the runtime's own models
// (XR_FB_render_model; xr_render_model.cpp loads them).
//
// A model is a skinned glTF: one mesh whose bones are the buttons, the
// trigger, the grip and the thumbstick (b_button_a, b_trigger_front, ...).
// Its one animation holds a pose per keyframe, at fixed indices (the
// convention Meta's own loader goes by, checked on the Touch Plus models):
// a button pressed at keyframe 5 (A / X), 8 (B / Y) or 24 (menu / Meta),
// the trigger pulled at 16, the grip squeezed at 21, and the thumbstick
// pushed in eight directions between 29 and 41.  Each bone is posed between
// its rest and those keyframes by the controller's inputs.
//
// Their base colour textures are KTX2 (Basis UASTC, Zstandard
// supercompressed), transcoded to RGBA8 with Basis Universal.
//
// The controllers go over everything else in the eye image: the VR view is
// well away from the hands, so they skip its depth.  The eye images have a
// depth buffer of their own for them (cleared at the start of each eye),
// which sorts the controller's own surfaces: the trigger behind the front.
#include "vr_renderer.h"

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#include <math.h>
#include <string.h>

#include <algorithm>

#include "basisu_transcoder.h"
#include "port/heap_routing.h"
#include "port/port.h"

namespace vr {
namespace {

struct Trs {
    xm::Vec3 t{0.0f, 0.0f, 0.0f};
    xm::Quat r{0.0f, 0.0f, 0.0f, 1.0f};
    xm::Vec3 s{1.0f, 1.0f, 1.0f};
};

xm::Mat4 trsMatrix(const Trs& p) {
    xm::Mat4 m = xm::fromRotation(p.r);
    for (int c = 0; c < 3; c++) {
        float k = c == 0 ? p.s.x : c == 1 ? p.s.y : p.s.z;
        for (int r = 0; r < 3; r++) m.at(r, c) *= k;
    }
    m.at(0, 3) = p.t.x;
    m.at(1, 3) = p.t.y;
    m.at(2, 3) = p.t.z;
    return m;
}

xm::Quat nlerp(xm::Quat a, xm::Quat b, float f) {
    if (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f) b = {-b.x, -b.y, -b.z, -b.w};
    xm::Quat q{a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.z + (b.z - a.z) * f, a.w + (b.w - a.w) * f};
    float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 1e-8f ? xm::Quat{q.x / l, q.y / l, q.z / l, q.w / l} : a;
}

Trs blend(const Trs& a, const Trs& b, float f) {
    Trs o;
    o.t = a.t + (b.t - a.t) * f;
    o.r = nlerp(a.r, b.r, f);
    o.s = a.s + (b.s - a.s) * f;
    return o;
}

// The bones the inputs move, and the keyframes of their poses.
enum Role { kButton1, kButton2, kMenu, kTrigger, kGrip, kStick, kRoleCount };
const char* const kRoleNames[kRoleCount][2] = {
    {"button_a", "button_x"}, {"button_b", "button_y"}, {"button_oculus", nullptr},
    {"trigger_front", nullptr}, {"trigger_grip", nullptr}, {"thumbstick", nullptr},
};
const int kPressedKey[kRoleCount] = {5, 8, 24, 16, 21, -1};
// The thumbstick pushed up, up-right, right, ... (clockwise from up).
const int kStickKeys[8] = {29, 39, 34, 40, 31, 36, 32, 37};
const int kMaxJoints = 16;

struct Model {
    bool ready = false;
    GLuint vao = 0, vbo = 0, ibo = 0;
    GLuint texture = 0;           // base colour (sRGB), 0: none
    int indexCount = 0;
    std::vector<int> parent;      // per node, -1 at the roots
    std::vector<Trs> rest;        // per node
    std::vector<std::vector<Trs>> keys;  // per node: the animation's poses (empty: not animated)
    std::vector<int> joints;      // skin joints (node indices)
    std::vector<xm::Mat4> inverseBind;
    int roleNode[kRoleCount];
};

Model sModels[2];
std::vector<uint8_t> sPendingGlb[2];
bool sPending[2] = {false, false};
ControllerState sStates[2];

GLuint sProgram = 0;
GLint sMvpLoc = -1, sJointsLoc = -1, sModelLoc = -1, sLightLoc = -1, sTexLoc = -1, sTexturedLoc = -1, sEyeLoc = -1, sTranslucentLoc = -1;

const char* kControllerVs = R"(#version 320 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aJoints;
layout(location = 3) in vec4 aWeights;
layout(location = 4) in vec2 aUv;
uniform mat4 uMvp;       // clip from controller model
uniform mat4 uModel;     // stage from controller model
uniform mat4 uJoints[16];
out vec3 vNormal;        // stage space
out vec3 vPos;           // stage space
invariant gl_Position;   // the same depth in both translucent passes
out vec2 vUv;
void main() {
    vUv = aUv;
    mat4 skin = aWeights.x * uJoints[int(aJoints.x)] + aWeights.y * uJoints[int(aJoints.y)] +
                aWeights.z * uJoints[int(aJoints.z)] + aWeights.w * uJoints[int(aJoints.w)];
    vec4 p = skin * vec4(aPos, 1.0);
    vNormal = mat3(uModel) * mat3(skin) * aNormal;
    vPos = (uModel * p).xyz;
    gl_Position = uMvp * p;
}
)";

// The model's base colour (dark plastic without its texture), lit from
// above and a little in front, with a soft sheen.  Translucent: a blue
// shell, clearer where it faces the eye and brighter at its edges
// (premultiplied).
const char* kControllerFs = R"(#version 320 es
precision mediump float;
in vec3 vNormal;
in vec3 vPos;
in vec2 vUv;
uniform vec3 uLight;  // towards the light, stage space
uniform vec3 uEye;    // stage space
uniform sampler2D uTex;
uniform bool uTextured;
uniform bool uTranslucent;
out vec4 oColor;
void main() {
    vec3 n = normalize(vNormal);
    if (uTranslucent) {
        float facing = abs(dot(n, normalize(uEye - vPos)));
        float rim = pow(1.0 - facing, 2.0);
        float a = 0.22 + 0.6 * rim;
        vec3 c = vec3(0.12, 0.42, 1.0) * (0.55 + 0.45 * max(dot(n, uLight), 0.0)) + vec3(0.25, 0.5, 0.9) * rim;
        oColor = vec4(c * a, a);
        return;
    }
    float diffuse = max(dot(n, uLight), 0.0);
    float sky = 0.5 + 0.5 * n.y;
    vec3 base = uTextured ? texture(uTex, vUv).rgb : vec3(0.035, 0.037, 0.042);
    vec3 c = base * (0.3 + 0.35 * sky + 0.7 * diffuse) + vec3(0.04) * pow(diffuse, 24.0);
    oColor = vec4(c, 1.0);
}
)";

// SpaceWarp's motion vectors (see vr_game.cpp's kMotionFs): this frame's
// normalized device coordinates less the last frame's, the controller's last
// pose against this one (its buttons' small moves left out).
const char* kControllerMotionVs = R"(#version 320 es
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec4 aJoints;
layout(location = 3) in vec4 aWeights;
uniform mat4 uCurMvp;
uniform mat4 uPrevMvp;
uniform mat4 uJoints[16];
out highp vec4 vCur;
out highp vec4 vPrev;
void main() {
    mat4 skin = aWeights.x * uJoints[int(aJoints.x)] + aWeights.y * uJoints[int(aJoints.y)] +
                aWeights.z * uJoints[int(aJoints.z)] + aWeights.w * uJoints[int(aJoints.w)];
    vec4 p = skin * vec4(aPos, 1.0);
    vCur = uCurMvp * p;
    vPrev = uPrevMvp * p;
    gl_Position = vCur;
}
)";

const char* kControllerMotionFs = R"(#version 320 es
precision highp float;
in vec4 vCur;
in vec4 vPrev;
uniform float uTag;
layout(location = 0) out vec4 oMotion;
void main() {
    oMotion = vec4(vPrev.w > 1e-6 ? vCur.xyz / vCur.w - vPrev.xyz / vPrev.w : vec3(0.0), uTag);
}
)";

GLuint sMotionProgram = 0;
GLint sMotionCurLoc = -1, sMotionPrevLoc = -1, sMotionJointsLoc = -1, sMotionTagLoc = -1;
// Each controller's pose in the last frame SpaceWarp got (stage from model).
xm::Mat4 sPrevModel[2];
bool sPrevValid[2] = {false, false};

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        port_fatal("controller shader compile failed: %s", log);
    }
    return s;
}

void ensureMotionProgram() {
    if (sMotionProgram) return;
    sMotionProgram = glCreateProgram();
    glAttachShader(sMotionProgram, compileShader(GL_VERTEX_SHADER, kControllerMotionVs));
    glAttachShader(sMotionProgram, compileShader(GL_FRAGMENT_SHADER, kControllerMotionFs));
    glLinkProgram(sMotionProgram);
    sMotionCurLoc = glGetUniformLocation(sMotionProgram, "uCurMvp");
    sMotionPrevLoc = glGetUniformLocation(sMotionProgram, "uPrevMvp");
    sMotionJointsLoc = glGetUniformLocation(sMotionProgram, "uJoints");
    sMotionTagLoc = glGetUniformLocation(sMotionProgram, "uTag");
}

void ensureProgram() {
    if (sProgram) return;
    sProgram = glCreateProgram();
    glAttachShader(sProgram, compileShader(GL_VERTEX_SHADER, kControllerVs));
    glAttachShader(sProgram, compileShader(GL_FRAGMENT_SHADER, kControllerFs));
    glLinkProgram(sProgram);
    sMvpLoc = glGetUniformLocation(sProgram, "uMvp");
    sModelLoc = glGetUniformLocation(sProgram, "uModel");
    sJointsLoc = glGetUniformLocation(sProgram, "uJoints");
    sLightLoc = glGetUniformLocation(sProgram, "uLight");
    sTexLoc = glGetUniformLocation(sProgram, "uTex");
    sTexturedLoc = glGetUniformLocation(sProgram, "uTextured");
    sEyeLoc = glGetUniformLocation(sProgram, "uEye");
    sTranslucentLoc = glGetUniformLocation(sProgram, "uTranslucent");
}

void freeModel(Model& m) {
    if (m.vao) glDeleteVertexArrays(1, &m.vao);
    if (m.vbo) glDeleteBuffers(1, &m.vbo);
    if (m.ibo) glDeleteBuffers(1, &m.ibo);
    if (m.texture) glDeleteTextures(1, &m.texture);
    m = Model();
}

Trs nodeTrs(const cgltf_node& n) {
    Trs p;
    if (n.has_translation) p.t = {n.translation[0], n.translation[1], n.translation[2]};
    if (n.has_rotation) p.r = {n.rotation[0], n.rotation[1], n.rotation[2], n.rotation[3]};
    if (n.has_scale) p.s = {n.scale[0], n.scale[1], n.scale[2]};
    return p;
}

bool nameHas(const char* name, const char* part) { return name && part && strstr(name, part); }

// A KTX2 image (Basis UASTC or ETC1S, maybe Zstandard-supercompressed: the
// models' textures, KHR_texture_basisu) as an sRGB texture with its mipmaps,
// transcoded to RGBA8.  0 if it can't be read.
GLuint loadKtx2(const uint8_t* data, size_t size) {
    PortHostAllocScope hostAlloc;  // the transcoder's allocations: off the game's heap
    static bool sInit = false;
    if (!sInit) {
        basist::basisu_transcoder_init();
        sInit = true;
    }
    basist::ktx2_transcoder t;
    if (!t.init(data, (uint32_t)size) || !t.start_transcoding()) return 0;
    uint32_t levels = t.get_levels() > 0 ? t.get_levels() : 1;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, (GLsizei)levels, GL_SRGB8_ALPHA8, (GLsizei)t.get_width(), (GLsizei)t.get_height());
    std::vector<uint32_t> pixels;
    for (uint32_t l = 0; l < levels; l++) {
        basist::ktx2_image_level_info info;
        if (!t.get_image_level_info(info, l, 0, 0)) break;
        pixels.resize((size_t)info.m_orig_width * info.m_orig_height);
        if (!t.transcode_image_level(l, 0, 0, pixels.data(), (uint32_t)pixels.size(), basist::transcoder_texture_format::cTFRGBA32)) {
            glDeleteTextures(1, &tex);
            return 0;
        }
        glTexSubImage2D(GL_TEXTURE_2D, (GLint)l, 0, 0, (GLsizei)info.m_orig_width, (GLsizei)info.m_orig_height, GL_RGBA, GL_UNSIGNED_BYTE,
                        pixels.data());
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

// Parses a GLB into GL buffers: the skinned controller mesh (the battery
// indicator quad is left out), the node tree and the animation's poses.
bool buildModel(Model& m, const std::vector<uint8_t>& glb, int hand) {
    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opts, glb.data(), glb.size(), &data) != cgltf_result_success) {
        port_log("vr: controller model %d: not a glTF", hand);
        return false;
    }
    bool ok = cgltf_load_buffers(&opts, data, nullptr) == cgltf_result_success;
    const cgltf_node* meshNode = nullptr;
    for (cgltf_size i = 0; ok && i < data->nodes_count; i++) {
        const cgltf_node& n = data->nodes[i];
        if (!meshNode && n.mesh && n.skin && n.mesh->primitives_count > 0 && !nameHas(n.name, "battery")) {
            meshNode = &n;
        }
    }
    if (!ok || !meshNode || meshNode->skin->joints_count > kMaxJoints) {
        port_log("vr: controller model %d: no skinned mesh", hand);
        cgltf_free(data);
        return false;
    }
    // Nodes.
    size_t nodeCount = data->nodes_count;
    m.parent.assign(nodeCount, -1);
    m.rest.resize(nodeCount);
    m.keys.assign(nodeCount, {});
    for (size_t i = 0; i < nodeCount; i++) {
        const cgltf_node& n = data->nodes[i];
        m.parent[i] = n.parent ? (int)(n.parent - data->nodes) : -1;
        m.rest[i] = nodeTrs(n);
    }
    for (int r = 0; r < kRoleCount; r++) {
        m.roleNode[r] = -1;
        for (size_t i = 0; i < nodeCount; i++) {
            const char* name = data->nodes[i].name;
            if (nameHas(name, kRoleNames[r][0]) || nameHas(name, kRoleNames[r][1])) {
                m.roleNode[r] = (int)i;
                break;
            }
        }
    }
    if (data->animations_count > 0) {
        const cgltf_animation& an = data->animations[0];
        for (cgltf_size c = 0; c < an.channels_count; c++) {
            const cgltf_animation_channel& ch = an.channels[c];
            if (!ch.target_node || !ch.sampler) continue;
            size_t node = ch.target_node - data->nodes;
            const cgltf_accessor* out = ch.sampler->output;
            std::vector<Trs>& keys = m.keys[node];
            if (keys.size() < out->count) keys.resize(out->count, m.rest[node]);
            for (cgltf_size k = 0; k < out->count; k++) {
                float v[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                if (ch.target_path == cgltf_animation_path_type_translation) {
                    cgltf_accessor_read_float(out, k, v, 3);
                    keys[k].t = {v[0], v[1], v[2]};
                } else if (ch.target_path == cgltf_animation_path_type_rotation) {
                    cgltf_accessor_read_float(out, k, v, 4);
                    keys[k].r = {v[0], v[1], v[2], v[3]};
                } else if (ch.target_path == cgltf_animation_path_type_scale) {
                    cgltf_accessor_read_float(out, k, v, 3);
                    keys[k].s = {v[0], v[1], v[2]};
                }
            }
        }
    }
    // Skin.
    const cgltf_skin& skin = *meshNode->skin;
    for (cgltf_size j = 0; j < skin.joints_count; j++) {
        m.joints.push_back((int)(skin.joints[j] - data->nodes));
        xm::Mat4 ibm = xm::Mat4::identity();
        if (skin.inverse_bind_matrices) cgltf_accessor_read_float(skin.inverse_bind_matrices, j, ibm.m, 16);
        m.inverseBind.push_back(ibm);
    }
    // Vertices: position, normal, joints, weights (12 floats).
    const cgltf_primitive& prim = meshNode->mesh->primitives[0];
    const cgltf_accessor *pos = nullptr, *nrm = nullptr, *jnt = nullptr, *wgt = nullptr, *uv = nullptr;
    for (cgltf_size a = 0; a < prim.attributes_count; a++) {
        const cgltf_attribute& at = prim.attributes[a];
        if (at.index != 0) continue;
        if (at.type == cgltf_attribute_type_position) pos = at.data;
        if (at.type == cgltf_attribute_type_normal) nrm = at.data;
        if (at.type == cgltf_attribute_type_joints) jnt = at.data;
        if (at.type == cgltf_attribute_type_weights) wgt = at.data;
        if (at.type == cgltf_attribute_type_texcoord) uv = at.data;
    }
    if (!pos || !nrm || !jnt || !wgt || !prim.indices) {
        port_log("vr: controller model %d: mesh attributes missing", hand);
        cgltf_free(data);
        return false;
    }
    // The base colour texture (KHR_texture_basisu's KTX2, or none).
    if (uv && prim.material && prim.material->has_pbr_metallic_roughness) {
        const cgltf_texture* tex = prim.material->pbr_metallic_roughness.base_color_texture.texture;
        const cgltf_image* image = tex ? (tex->has_basisu && tex->basisu_image ? tex->basisu_image : tex->image) : nullptr;
        const cgltf_buffer_view* bv = image ? image->buffer_view : nullptr;
        if (bv && bv->buffer && bv->buffer->data) {
            m.texture = loadKtx2((const uint8_t*)bv->buffer->data + bv->offset, bv->size);
            port_log("vr: controller model %d: texture %s", hand, m.texture ? "loaded" : "unreadable");
        }
    }
    std::vector<float> verts(pos->count * 16);
    for (cgltf_size v = 0; v < pos->count; v++) {
        float* o = &verts[v * 16];
        cgltf_accessor_read_float(pos, v, o, 3);
        cgltf_accessor_read_float(nrm, v, o + 3, 3);
        cgltf_uint j[4] = {0, 0, 0, 0};
        cgltf_accessor_read_uint(jnt, v, j, 4);
        for (int k = 0; k < 4; k++) o[6 + k] = (float)j[k];
        cgltf_accessor_read_float(wgt, v, o + 10, 4);
        if (uv) cgltf_accessor_read_float(uv, v, o + 14, 2);
    }
    std::vector<uint32_t> idx(prim.indices->count);
    for (cgltf_size i = 0; i < idx.size(); i++) idx[i] = (uint32_t)cgltf_accessor_read_index(prim.indices, i);
    cgltf_free(data);

    glGenVertexArrays(1, &m.vao);
    glBindVertexArray(m.vao);
    glGenBuffers(1, &m.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &m.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * sizeof(uint32_t), idx.data(), GL_STATIC_DRAW);
    const GLsizei stride = 16 * sizeof(float);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, (void*)(10 * sizeof(float)));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, (void*)(14 * sizeof(float)));
    glBindVertexArray(0);
    m.indexCount = (int)idx.size();
    m.ready = true;
    port_log("vr: controller model %d: %zu vertices, %d triangles, %zu joints, %zu animated nodes", hand, pos->count, m.indexCount / 3,
             m.joints.size(), (size_t)std::count_if(m.keys.begin(), m.keys.end(), [](const std::vector<Trs>& k) { return !k.empty(); }));
    return true;
}

// A node's pose for the controller's inputs.
Trs posedNode(const Model& m, int node, const ControllerState& st) {
    const Trs& rest = m.rest[node];
    const std::vector<Trs>& keys = m.keys[node];
    auto key = [&](int k) { return k >= 0 && k < (int)keys.size() ? keys[k] : rest; };
    for (int r = 0; r < kRoleCount; r++) {
        if (m.roleNode[r] != node || keys.empty()) continue;
        switch (r) {
            case kButton1: return blend(rest, key(kPressedKey[r]), st.button1 ? 1.0f : 0.0f);
            case kButton2: return blend(rest, key(kPressedKey[r]), st.button2 ? 1.0f : 0.0f);
            case kMenu: return blend(rest, key(kPressedKey[r]), st.menu ? 1.0f : 0.0f);
            case kTrigger: return blend(rest, key(kPressedKey[r]), fminf(1.0f, fmaxf(0.0f, st.trigger)));
            case kGrip: return blend(rest, key(kPressedKey[r]), fminf(1.0f, fmaxf(0.0f, st.squeeze)));
            case kStick: {
                float mag = fminf(1.0f, sqrtf(st.stickX * st.stickX + st.stickY * st.stickY));
                if (mag < 1e-3f) return rest;
                float turn = atan2f(st.stickX, st.stickY) / (2.0f * (float)M_PI);  // clockwise from up, -0.5..0.5
                float sector = (turn < 0.0f ? turn + 1.0f : turn) * 8.0f;
                int s0 = (int)sector % 8;
                Trs dir = blend(key(kStickKeys[s0]), key(kStickKeys[(s0 + 1) % 8]), sector - floorf(sector));
                return blend(rest, dir, mag);
            }
        }
    }
    return rest;
}

// The skin's joint matrices for the controller's inputs (16 floats each).
void computeJoints(const Model& m, const ControllerState& st, float* joints) {
    // Global transforms (parents come before children in these models, but
    // walk up to be safe).
    size_t n = m.rest.size();
    std::vector<xm::Mat4> global(n);
    std::vector<char> done(n, 0);
    std::vector<xm::Mat4> local(n);
    for (size_t i = 0; i < n; i++) local[i] = trsMatrix(posedNode(m, (int)i, st));
    for (size_t i = 0; i < n; i++) {
        // Resolve the chain from the root down.
        int chain[64];
        int len = 0;
        for (int k = (int)i; k >= 0 && !done[k] && len < 64; k = m.parent[k]) chain[len++] = k;
        for (int c = len - 1; c >= 0; c--) {
            int k = chain[c];
            int p = m.parent[k];
            global[k] = p >= 0 ? global[p] * local[k] : local[k];
            done[k] = 1;
        }
    }
    for (size_t j = 0; j < m.joints.size(); j++) {
        xm::Mat4 jm = global[m.joints[j]] * m.inverseBind[j];
        memcpy(&joints[j * 16], jm.m, sizeof(jm.m));
    }
}

void drawModel(const Model& m, const ControllerState& st, const xm::Mat4& viewProj) {
    float joints[kMaxJoints * 16];
    computeJoints(m, st, joints);
    xm::Mat4 model = xm::poseMatrix(st.orientation, st.position);
    xm::Mat4 mvp = viewProj * model;
    glUniformMatrix4fv(sMvpLoc, 1, GL_FALSE, mvp.m);
    glUniformMatrix4fv(sModelLoc, 1, GL_FALSE, model.m);
    glUniformMatrix4fv(sJointsLoc, (GLsizei)m.joints.size(), GL_FALSE, joints);
    glUniform1i(sTexturedLoc, m.texture ? 1 : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m.texture);
    glBindSampler(0, 0);
    glUniform1i(sTexLoc, 0);
    glBindVertexArray(m.vao);
    glDrawElements(GL_TRIANGLES, m.indexCount, GL_UNSIGNED_INT, nullptr);
}

}  // namespace

void setControllers(const ControllerState states[2]) {
    sStates[0] = states[0];
    sStates[1] = states[1];
}

const ControllerState& controllerState(int hand) { return sStates[hand == 1 ? 1 : 0]; }

void setControllerModel(int hand, const std::vector<uint8_t>& glb) {
    if (hand < 0 || hand > 1) return;
    sPendingGlb[hand] = glb;
    sPending[hand] = true;
}

void drawControllers(const xm::Mat4& viewProj, xm::Vec3 eye, ControllerPass pass) {
    for (int h = 0; h < 2; h++) {
        if (sPending[h]) {
            sPending[h] = false;
            freeModel(sModels[h]);
            if (!sPendingGlb[h].empty()) buildModel(sModels[h], sPendingGlb[h], h);
            sPendingGlb[h].clear();
            sPendingGlb[h].shrink_to_fit();
        }
    }
    if (!(sModels[0].ready && sStates[0].tracked) && !(sModels[1].ready && sStates[1].tracked)) return;
    ensureProgram();
    glUseProgram(sProgram);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    xm::Vec3 light = xm::normalize(xm::Vec3{0.3f, 1.0f, 0.4f});
    glUniform3f(sLightLoc, light.x, light.y, light.z);
    glUniform3f(sEyeLoc, eye.x, eye.y, eye.z);
    glUniform1i(sTranslucentLoc, pass == kControllersTranslucent ? 1 : 0);
    if (pass == kControllersDepth) {
        // Depth only, a hair behind, so the colour pass's nearest surface
        // passes for sure (the two passes' depths can differ by rounding).
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.0f, 4.0f);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
    } else if (pass == kControllersTranslucent) {
        // The nearest surface only, blended (premultiplied).
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
    }
    for (int h = 0; h < 2; h++) {
        if (sModels[h].ready && sStates[h].tracked) drawModel(sModels[h], sStates[h], viewProj);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(0);
}

void drawControllersMotion(const xm::Mat4& viewProj, const xm::Mat4& prevViewProj, float tag) {
    if (!(sModels[0].ready && sStates[0].tracked) && !(sModels[1].ready && sStates[1].tracked)) return;
    ensureMotionProgram();
    glUseProgram(sMotionProgram);
    glUniform1f(sMotionTagLoc, tag);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    for (int h = 0; h < 2; h++) {
        const Model& m = sModels[h];
        const ControllerState& st = sStates[h];
        if (!m.ready || !st.tracked) continue;
        float joints[kMaxJoints * 16];
        computeJoints(m, st, joints);
        xm::Mat4 model = xm::poseMatrix(st.orientation, st.position);
        xm::Mat4 cur = viewProj * model;
        xm::Mat4 prev = prevViewProj * (sPrevValid[h] ? sPrevModel[h] : model);
        glUniformMatrix4fv(sMotionCurLoc, 1, GL_FALSE, cur.m);
        glUniformMatrix4fv(sMotionPrevLoc, 1, GL_FALSE, prev.m);
        glUniformMatrix4fv(sMotionJointsLoc, (GLsizei)m.joints.size(), GL_FALSE, joints);
        glBindVertexArray(m.vao);
        glDrawElements(GL_TRIANGLES, m.indexCount, GL_UNSIGNED_INT, nullptr);
    }
    glDisable(GL_CULL_FACE);
    glBindVertexArray(0);
}

void controllersMotionDone() {
    for (int h = 0; h < 2; h++) {
        sPrevValid[h] = sStates[h].tracked;
        if (sPrevValid[h]) sPrevModel[h] = xm::poseMatrix(sStates[h].orientation, sStates[h].position);
    }
}

}  // namespace vr
