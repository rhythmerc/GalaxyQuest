// The first-person gear, as a demo to try in the headset (the Dev tab's
// dev_gear; docs/proposals/first-person-gear.md): the star bit collector in
// the left hand and the shooter in the right, in place of the controllers'
// models, each on a hose that runs from the bottom of its grip to a pack
// behind you.  Nothing here touches the game: it is there to judge how the
// devices sit in the hands and where the hoses go.
//
// The models are platform/data/gear's GLBs (tools/gear builds them), compiled
// in, or newer ones from a "gear" folder beside the settings file
// (PETARI_GEAR_DIR names another), read again whenever they change.  A
// device's origin is its grip point and its axes are the aim pose's (-Z the
// aim): it goes at the grip pose's position, turned to the aim pose.  Its
// meshes carry their colours per vertex (COLOR_0); the "trigger" and "fan"
// nodes move with the hand's trigger.
//
// A hose is a rope of points (Verlet): pinned at the grip's socket_tube node
// and at a socket on the pack, with a little stiffness, kept out of the head
// and the body.  The pack isn't drawn (you never see it): its sockets hang
// off a body that stands under the head and turns after it.  Where they are
// is the hose route (dev_gear_hose): over the shoulders, under the arms or
// low on the back.  "gear.txt" in the gear folder overrides any of the
// numbers (kTuneKeys), read again whenever it changes.
//
// The shooter's chamber holds loose star bits: balls kept inside the
// chamber's two spheres (the GLB's chamber and chamber_floor nodes), with
// the room's gravity, so they slosh as the hand moves.  The right trigger
// takes the one nearest the drain; the feed port gives it back.
//
// Like the controllers, all of it is drawn over everything else in the eye
// image, with the eye images' own depth.  It is left out of SpaceWarp's
// motion vectors.
#include "vr_renderer.h"

#include "cgltf.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <map>
#include <string>
#include <vector>

#include "port/heap_routing.h"
#include "port/port.h"

#include "gear_default.inc"

namespace vr {
namespace {

bool sShown = false;
int sRoute = 1;

// ---- numbers that can be tuned (gear.txt) ----

struct Tune {
    // The devices against the hand: tipped about their own X (degrees, + the
    // nose up) and moved along their own axes (metres).
    float devicePitch = 0.0f, deviceRight = 0.0f, deviceUp = 0.0f, deviceBack = 0.0f;
    // The hose.
    float hoseRadius = 0.014f;
    float hoseLength = 1.0f;     // its longest, metres
    float hoseSlack = 1.25f;     // its length as a multiple of the straight distance (0: always hoseLength)
    float hoseShortest = 0.45f;  // with slack: never shorter
    float hoseGravity = 4.0f;    // m/s2 (a light, springy tube)
    float hoseStiffness = 0.25f; // 0 a rope .. 1 a rod
    float hoseDamping = 3.0f;    // per second
    // The pack's socket for a hand, from the point under the head: down from
    // the eyes, back from the body's axis, out to the hand's side; and the
    // direction the hose leaves it in (out to that side, up, back).
    float packDown = 0.17f, packBack = 0.19f, packApart = 0.085f;
    float packDirOut = 0.15f, packDirUp = 1.0f, packDirBack = 0.1f;
    float bodyFollow = 0.5f;     // the body turning after the head: half-life, s
    float collide = 1.0f;        // the hose kept out of the head and the body
    float bits = 60.0f;          // star bits in the chamber
};
struct TuneKey {
    const char* key;
    float Tune::*field;
};
const TuneKey kTuneKeys[] = {
    {"device_pitch", &Tune::devicePitch}, {"device_right", &Tune::deviceRight}, {"device_up", &Tune::deviceUp},
    {"device_back", &Tune::deviceBack},   {"hose_radius", &Tune::hoseRadius},   {"hose_length", &Tune::hoseLength},
    {"hose_slack", &Tune::hoseSlack},     {"hose_shortest", &Tune::hoseShortest}, {"hose_gravity", &Tune::hoseGravity},
    {"hose_stiffness", &Tune::hoseStiffness}, {"hose_damping", &Tune::hoseDamping}, {"pack_down", &Tune::packDown},
    {"pack_back", &Tune::packBack},       {"pack_apart", &Tune::packApart},     {"pack_dir_out", &Tune::packDirOut},
    {"pack_dir_up", &Tune::packDirUp},    {"pack_dir_back", &Tune::packDirBack}, {"body_follow", &Tune::bodyFollow},
    {"collide", &Tune::collide},          {"bits", &Tune::bits},
};
Tune sTune;
std::map<std::string, float> sOverrides;  // gear.txt

// The hose routes: where the pack's sockets are and how long the hose is.
const char* const kRouteNames[] = {"", "Over the shoulders", "Under the arms", "Low on the back"};
void applyRoute() {
    sTune = Tune();
    if (sRoute == 2) {
        sTune.packDown = 0.42f, sTune.packBack = 0.14f, sTune.packApart = 0.15f;
        sTune.packDirOut = 1.0f, sTune.packDirUp = -0.2f, sTune.packDirBack = -0.2f;
        sTune.hoseLength = 0.85f;
    } else if (sRoute == 3) {
        sTune.packDown = 0.58f, sTune.packBack = 0.12f, sTune.packApart = 0.12f;
        sTune.packDirOut = 0.6f, sTune.packDirUp = -0.8f, sTune.packDirBack = 0.0f;
        sTune.hoseLength = 0.95f;
    }
    for (const TuneKey& k : kTuneKeys) {
        auto it = sOverrides.find(k.key);
        if (it != sOverrides.end()) sTune.*k.field = it->second;
    }
}

// ---- files ----

std::string gearDir() {
    if (const char* dir = getenv("PETARI_GEAR_DIR")) return dir;
    std::string dir = settingsPath();
    size_t slash = dir.find_last_of('/');
    return (slash == std::string::npos ? std::string(".") : dir.substr(0, slash)) + "/gear";
}

// A file's time of last change and size as one number; 0: no such file.
long long fileStamp(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return 0;
    return (long long)st.st_mtime * 1000003LL + (long long)st.st_size + 1;
}

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(size > 0 ? (size_t)size : 0);
    bool ok = size > 0 && fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}

void readTuning(const std::string& path) {
    sOverrides.clear();
    std::vector<uint8_t> text;
    if (readFile(path, text)) {
        text.push_back(0);
        for (char* line = strtok((char*)text.data(), "\r\n"); line; line = strtok(nullptr, "\r\n")) {
            char key[64];
            float value;
            if (line[0] == '#' || sscanf(line, " %63[a-z_] = %f", key, &value) != 2) continue;
            bool known = false;
            for (const TuneKey& k : kTuneKeys) known = known || strcmp(k.key, key) == 0;
            if (known) sOverrides[key] = value;
            port_log("vr: gear: gear.txt: %s = %g%s", key, value, known ? "" : " (no such key)");
        }
    }
    applyRoute();
}

// ---- models ----

enum Kind { kBody, kGlow, kGlass };
struct Part {
    std::string name;  // its node
    int kind;
    int first, count;  // indices
    xm::Mat4 node;     // device from node
};
const int kVertexFloats = 10;  // position, normal, colour (linear; a: along a hose, metres)
struct Device {
    bool ready = false;
    GLuint vao = 0, vbo = 0, ibo = 0;
    std::vector<Part> parts;
    std::map<std::string, xm::Mat4> nodes;  // device from node, the named empties
    std::vector<float> verts;               // kept for the star bit, which is drawn in batches
    std::vector<uint32_t> indices;
    long long stamp = -1;                   // of the file it came from (0: compiled in)
};
enum { kCollector, kShooter, kStarBit, kDeviceCount };
Device sDevices[kDeviceCount];
const char* const kDeviceFiles[kDeviceCount] = {"collector.glb", "shooter.glb", "starbit_small.glb"};
long long sTuneStamp = -1;
double sLastFileCheck = -10.0;

void attributes() {
    const GLsizei stride = kVertexFloats * sizeof(float);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
}

void freeDevice(Device& d) {
    if (d.vao) glDeleteVertexArrays(1, &d.vao);
    if (d.vbo) glDeleteBuffers(1, &d.vbo);
    if (d.ibo) glDeleteBuffers(1, &d.ibo);
    d = Device();
}

bool buildDevice(Device& d, const uint8_t* glb, size_t size, const char* what) {
    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opts, glb, size, &data) != cgltf_result_success) {
        port_log("vr: gear: %s: not a glTF", what);
        return false;
    }
    if (cgltf_load_buffers(&opts, data, nullptr) != cgltf_result_success) {
        port_log("vr: gear: %s: its buffers can't be read", what);
        cgltf_free(data);
        return false;
    }
    for (cgltf_size i = 0; i < data->nodes_count; i++) {
        const cgltf_node& n = data->nodes[i];
        xm::Mat4 world;
        cgltf_node_transform_world(&n, world.m);
        std::string name = n.name ? n.name : "";
        if (!n.mesh) {
            d.nodes[name] = world;
            continue;
        }
        for (cgltf_size p = 0; p < n.mesh->primitives_count; p++) {
            const cgltf_primitive& prim = n.mesh->primitives[p];
            const cgltf_accessor *pos = nullptr, *nrm = nullptr, *col = nullptr;
            for (cgltf_size a = 0; a < prim.attributes_count; a++) {
                const cgltf_attribute& at = prim.attributes[a];
                if (at.index != 0) continue;
                if (at.type == cgltf_attribute_type_position) pos = at.data;
                if (at.type == cgltf_attribute_type_normal) nrm = at.data;
                if (at.type == cgltf_attribute_type_color) col = at.data;
            }
            if (!pos || !nrm || !prim.indices) continue;
            Part part;
            part.name = name;
            part.node = world;
            const char* material = prim.material && prim.material->name ? prim.material->name : "";
            part.kind = prim.material && prim.material->alpha_mode == cgltf_alpha_mode_blend ? kGlass : strstr(material, "glow") ? kGlow : kBody;
            part.first = (int)d.indices.size();
            part.count = (int)prim.indices->count;
            uint32_t base = (uint32_t)(d.verts.size() / kVertexFloats);
            int colourParts = col ? (int)cgltf_num_components(col->type) : 0;
            for (cgltf_size v = 0; v < pos->count; v++) {
                float o[kVertexFloats] = {0, 0, 0, 0, 0, 0, 1, 1, 1, 0};
                cgltf_accessor_read_float(pos, v, o, 3);
                cgltf_accessor_read_float(nrm, v, o + 3, 3);
                if (col) {
                    float c[4] = {1, 1, 1, 1};
                    cgltf_accessor_read_float(col, v, c, colourParts);
                    o[6] = c[0], o[7] = c[1], o[8] = c[2];
                }
                d.verts.insert(d.verts.end(), o, o + kVertexFloats);
            }
            for (cgltf_size k = 0; k < prim.indices->count; k++) d.indices.push_back(base + (uint32_t)cgltf_accessor_read_index(prim.indices, k));
            d.parts.push_back(part);
        }
    }
    cgltf_free(data);
    if (d.parts.empty()) {
        port_log("vr: gear: %s: no meshes", what);
        return false;
    }
    glGenVertexArrays(1, &d.vao);
    glBindVertexArray(d.vao);
    glGenBuffers(1, &d.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, d.vbo);
    glBufferData(GL_ARRAY_BUFFER, d.verts.size() * sizeof(float), d.verts.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &d.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, d.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, d.indices.size() * sizeof(uint32_t), d.indices.data(), GL_STATIC_DRAW);
    attributes();
    glBindVertexArray(0);
    d.ready = true;
    port_log("vr: gear: %s: %zu triangles in %zu parts, %zu nodes", what, d.indices.size() / 3, d.parts.size(), d.nodes.size());
    return true;
}

// The models and the tuning, from the gear folder where it has them: looked
// at once a second, so a new file shows up while the game runs.
void checkFiles(double now) {
    if (now - sLastFileCheck < 1.0 && now >= sLastFileCheck) return;
    sLastFileCheck = now;
    static const struct {
        const unsigned char* data;
        size_t size;
    } kBuiltIn[kDeviceCount] = {
        {kGear_collector, sizeof(kGear_collector)}, {kGear_shooter, sizeof(kGear_shooter)}, {kGear_starbit_small, sizeof(kGear_starbit_small)}};
    std::string dir = gearDir();
    for (int i = 0; i < kDeviceCount; i++) {
        std::string path = dir + "/" + kDeviceFiles[i];
        long long stamp = fileStamp(path);
        if (stamp == sDevices[i].stamp) continue;
        freeDevice(sDevices[i]);
        std::vector<uint8_t> file;
        if (stamp && readFile(path, file) && buildDevice(sDevices[i], file.data(), file.size(), path.c_str())) {
            sDevices[i].stamp = stamp;
            continue;
        }
        freeDevice(sDevices[i]);
        buildDevice(sDevices[i], kBuiltIn[i].data, kBuiltIn[i].size, kDeviceFiles[i]);
        sDevices[i].stamp = stamp;  // (a file that can't be read: not tried again until it changes)
    }
    std::string tuning = dir + "/gear.txt";
    long long stamp = fileStamp(tuning);
    if (stamp != sTuneStamp) {
        sTuneStamp = stamp;
        readTuning(tuning);
    }
}

// ---- drawing ----

GLuint sProgram = 0;
GLint sMvpLoc = -1, sModelLoc = -1, sLightLoc = -1, sEyeLoc = -1, sGlowLoc = -1, sAlphaLoc = -1, sRibsLoc = -1;

const char* kGearVs = R"(#version 320 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;
uniform mat4 uMvp;    // clip from model
uniform mat4 uModel;  // stage from model
out vec3 vNormal;     // stage space
out vec3 vPos;        // stage space
out vec4 vColor;
void main() {
    vNormal = mat3(uModel) * aNormal;
    vPos = (uModel * vec4(aPos, 1.0)).xyz;
    vColor = aColor;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

// Flat, toon-like colour under one light from above and a little in front,
// with the sky's fill.  uGlow: unlit and that much brighter (the rings).
// uAlpha < 1: glass, clearer where it faces the eye (premultiplied).
// uRibs > 0: a hose, ribbed along its length (vColor.a, metres) at that pitch.
const char* kGearFs = R"(#version 320 es
precision mediump float;
in vec3 vNormal;
in vec3 vPos;
in vec4 vColor;
uniform vec3 uLight;  // towards the light, stage space
uniform vec3 uEye;    // stage space
uniform float uGlow;
uniform float uAlpha;
uniform float uRibs;
out vec4 oColor;
void main() {
    vec3 n = normalize(vNormal);
    if (!gl_FrontFacing) n = -n;
    vec3 base = vColor.rgb;
    if (uRibs > 0.0) base *= 0.78 + 0.22 * smoothstep(0.15, 0.6, abs(fract(vColor.a / uRibs) - 0.5) * 2.0);
    float diffuse = max(dot(n, uLight), 0.0);
    float sky = 0.5 + 0.5 * n.y;
    vec3 toEye = normalize(uEye - vPos);
    float facing = abs(dot(n, toEye));
    vec3 c = base * (0.3 + 0.25 * sky + 0.5 * diffuse) + vec3(0.05) * pow(max(dot(n, normalize(uLight + toEye)), 0.0), 24.0);
    if (uGlow >= 0.0) c = base * (0.7 + uGlow);
    float a = 1.0;
    if (uAlpha < 1.0) {
        float rim = pow(1.0 - facing, 2.0);
        a = uAlpha + 0.5 * rim;
        c += vec3(0.5) * rim;
    }
    oColor = vec4(c * a, a);
}
)";

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        port_fatal("gear shader compile failed: %s", log);
    }
    return s;
}

void ensureProgram() {
    if (sProgram) return;
    sProgram = glCreateProgram();
    glAttachShader(sProgram, compile(GL_VERTEX_SHADER, kGearVs));
    glAttachShader(sProgram, compile(GL_FRAGMENT_SHADER, kGearFs));
    glLinkProgram(sProgram);
    sMvpLoc = glGetUniformLocation(sProgram, "uMvp");
    sModelLoc = glGetUniformLocation(sProgram, "uModel");
    sLightLoc = glGetUniformLocation(sProgram, "uLight");
    sEyeLoc = glGetUniformLocation(sProgram, "uEye");
    sGlowLoc = glGetUniformLocation(sProgram, "uGlow");
    sAlphaLoc = glGetUniformLocation(sProgram, "uAlpha");
    sRibsLoc = glGetUniformLocation(sProgram, "uRibs");
}

xm::Mat4 rotationX(float a) {
    xm::Mat4 m = xm::Mat4::identity();
    m.at(1, 1) = cosf(a), m.at(1, 2) = -sinf(a), m.at(2, 1) = sinf(a), m.at(2, 2) = cosf(a);
    return m;
}
xm::Mat4 rotationZ(float a) {
    xm::Mat4 m = xm::Mat4::identity();
    m.at(0, 0) = cosf(a), m.at(0, 1) = -sinf(a), m.at(1, 0) = sinf(a), m.at(1, 1) = cosf(a);
    return m;
}
xm::Vec3 direction(const xm::Mat4& m, xm::Vec3 d) {
    return {m.m[0] * d.x + m.m[4] * d.y + m.m[8] * d.z, m.m[1] * d.x + m.m[5] * d.y + m.m[9] * d.z, m.m[2] * d.x + m.m[6] * d.y + m.m[10] * d.z};
}

// ---- state: what the hands hold ----

struct Hand {
    bool shown = false;
    xm::Mat4 model;      // stage from device
    float trigger = 0;   // 0..1
    float glow = 0;      // the ring's, eased
    float fanAngle = 0, fanSpeed = 0;
};
Hand sHands[2];
double sLastTime = -1.0;

// A hose: a rope of kHosePoints, and its tube.
const int kHosePoints = 24, kHoseSides = 8, kHoseRings = (kHosePoints - 1) * 2 + 1;
struct Hose {
    bool live = false;
    xm::Vec3 p[kHosePoints], prev[kHosePoints];
    GLuint vao = 0, vbo = 0, ibo = 0;
    int indexCount = 0;
};
Hose sHoses[2];
float sBodyYaw = 0.0f;
bool sBodyKnown = false;

// The star bits in the shooter's chamber.
const int kMaxBits = 60;
const float kBitRadius = 0.005f;
struct Bits {
    int count = 0;
    bool live = false;
    xm::Vec3 p[kMaxBits], prev[kMaxBits];
    xm::Quat turn[kMaxBits];
    int colour[kMaxBits];
    double lastFed = 0.0;
    bool triggerWas = false;
    GLuint vao = 0, vbo = 0, ibo = 0;
    int indexCount = 0;
    std::vector<float> verts;
    std::vector<uint32_t> indices;
};
Bits sBits;
// Yellow, green, purple, blue, pink (the palette's, linear).
const float kBitColours[5][3] = {{1.0f, 0.644f, 0.050f}, {0.159f, 0.694f, 0.144f}, {0.456f, 0.262f, 1.0f}, {0.109f, 0.474f, 1.0f}, {1.0f, 0.275f, 0.440f}};

uint32_t sSeed = 12345;
float rnd() {  // 0..1
    sSeed = sSeed * 1664525u + 1013904223u;
    return (float)(sSeed >> 8) / 16777216.0f;
}

const xm::Mat4* node(const Device& d, const char* name) {
    auto it = d.nodes.find(name);
    return it == d.nodes.end() ? nullptr : &it->second;
}

// A hand's socket on the pack and the direction its hose leaves it in.
void packSocket(int hand, xm::Vec3 head, xm::Vec3* at, xm::Vec3* dir) {
    float side = hand ? 1.0f : -1.0f;
    xm::Vec3 fwd{sinf(sBodyYaw), 0.0f, -cosf(sBodyYaw)}, up{0, 1, 0};
    xm::Vec3 right = xm::cross(fwd, up), back = fwd * -1.0f;
    xm::Vec3 axis = head + back * 0.08f;  // the neck, behind the eyes
    *at = axis - up * sTune.packDown + back * sTune.packBack + right * (side * sTune.packApart);
    *dir = xm::normalize(right * (side * sTune.packDirOut) + up * sTune.packDirUp + back * sTune.packDirBack);
}

void stepHose(Hose& h, xm::Vec3 a, xm::Vec3 aDir, xm::Vec3 b, xm::Vec3 bDir, xm::Vec3 head, float dt) {
    const int n = kHosePoints;
    float straight = xm::length(b - a);
    float length = sTune.hoseSlack > 0.0f ? fminf(sTune.hoseLength, fmaxf(sTune.hoseShortest, straight * sTune.hoseSlack)) : sTune.hoseLength;
    length = fmaxf(length, straight * 1.02f);  // it stretches before it tears
    float seg = length / (float)(n - 1);
    if (!h.live || xm::length(h.p[0] - a) > 0.5f) {
        for (int i = 0; i < n; i++) h.p[i] = h.prev[i] = a + (b - a) * ((float)i / (float)(n - 1));
        h.live = true;
    }
    float keep = expf(-sTune.hoseDamping * dt);
    for (int i = 2; i < n - 2; i++) {
        xm::Vec3 v = (h.p[i] - h.prev[i]) * keep;
        h.prev[i] = h.p[i];
        h.p[i] = h.p[i] + v + xm::Vec3{0.0f, -sTune.hoseGravity * dt * dt, 0.0f};
    }
    // The body: a ball for the head, a capsule under it.
    xm::Vec3 fwd{sinf(sBodyYaw), 0.0f, -cosf(sBodyYaw)};
    xm::Vec3 neck = head - fwd * 0.08f - xm::Vec3{0, 0.16f, 0};
    const float kHeadR = 0.13f, kBodyR = 0.15f, kBodyLen = 0.6f;
    for (int iter = 0; iter < 14; iter++) {
        h.p[0] = a, h.p[1] = a + aDir * seg;
        h.p[n - 1] = b, h.p[n - 2] = b + bDir * seg;
        for (int i = 0; i < n - 1; i++) {
            xm::Vec3 d = h.p[i + 1] - h.p[i];
            float len = xm::length(d);
            if (len < 1e-6f) continue;
            xm::Vec3 push = d * ((len - seg) / len * 0.5f);
            bool pinA = i < 2 || i > n - 3, pinB = i + 1 < 2 || i + 1 > n - 3;
            if (!pinA) h.p[i] = h.p[i] + push * (pinB ? 2.0f : 1.0f);
            if (!pinB) h.p[i + 1] = h.p[i + 1] - push * (pinA ? 2.0f : 1.0f);
        }
        // Stiffness: next-but-one points kept apart, as far as a straight hose has them.
        for (int i = 0; i < n - 2 && sTune.hoseStiffness > 0.0f; i++) {
            xm::Vec3 d = h.p[i + 2] - h.p[i];
            float len = xm::length(d);
            if (len < 1e-6f || len >= 2.0f * seg) continue;
            xm::Vec3 push = d * ((len - 2.0f * seg) / len * 0.5f * sTune.hoseStiffness);
            if (i >= 2) h.p[i] = h.p[i] + push;
            if (i + 2 <= n - 3) h.p[i + 2] = h.p[i + 2] - push;
        }
        if (sTune.collide > 0.5f) {
            float r = sTune.hoseRadius;
            for (int i = 2; i < n - 2; i++) {
                xm::Vec3 d = h.p[i] - head;
                float len = xm::length(d);
                if (len < kHeadR + r && len > 1e-5f) h.p[i] = head + d * ((kHeadR + r) / len);
                float down = fminf(kBodyLen, fmaxf(0.0f, neck.y - h.p[i].y));
                xm::Vec3 c = neck - xm::Vec3{0, down, 0};
                d = h.p[i] - c;
                len = xm::length(d);
                if (len < kBodyR + r && len > 1e-5f) h.p[i] = c + d * ((kBodyR + r) / len);
            }
        }
    }
    h.p[0] = a, h.p[1] = a + aDir * seg;
    h.p[n - 1] = b, h.p[n - 2] = b + bDir * seg;
}

// The hose's tube: a ring of kHoseSides at each point of the smoothed rope.
void meshHose(Hose& h) {
    static float verts[kHoseRings * kHoseSides * kVertexFloats];
    const float kMint[3] = {0.521f, 0.855f, 0.791f};
    auto point = [&](int i) { return h.p[i < 0 ? 0 : i >= kHosePoints ? kHosePoints - 1 : i]; };
    xm::Vec3 centre[kHoseRings];
    for (int k = 0; k < kHoseRings; k++) {
        int i = k / 2;
        float t = (k % 2) * 0.5f;
        xm::Vec3 p0 = point(i - 1), p1 = point(i), p2 = point(i + 1), p3 = point(i + 2);
        float t2 = t * t, t3 = t2 * t;  // Catmull-Rom
        centre[k] = (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 + (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) * 0.5f;
    }
    xm::Vec3 normal{0, 0, 0};
    float along = 0.0f;
    for (int k = 0; k < kHoseRings; k++) {
        xm::Vec3 tangent = xm::normalize(centre[k + 1 < kHoseRings ? k + 1 : k] - centre[k > 0 ? k - 1 : k]);
        if (k == 0) {
            normal = xm::normalize(xm::cross(tangent, fabsf(tangent.y) < 0.9f ? xm::Vec3{0, 1, 0} : xm::Vec3{1, 0, 0}));
        } else {
            along += xm::length(centre[k] - centre[k - 1]);
            xm::Vec3 n2 = normal - tangent * xm::dot(normal, tangent);
            if (xm::length(n2) > 1e-4f) normal = xm::normalize(n2);
        }
        xm::Vec3 binormal = xm::cross(tangent, normal);
        for (int s = 0; s < kHoseSides; s++) {
            float ang = 6.2831853f * (float)s / (float)kHoseSides;
            xm::Vec3 out = normal * cosf(ang) + binormal * sinf(ang);
            xm::Vec3 pos = centre[k] + out * sTune.hoseRadius;
            float* o = &verts[(k * kHoseSides + s) * kVertexFloats];
            o[0] = pos.x, o[1] = pos.y, o[2] = pos.z;
            o[3] = out.x, o[4] = out.y, o[5] = out.z;
            o[6] = kMint[0], o[7] = kMint[1], o[8] = kMint[2], o[9] = along;
        }
    }
    if (!h.vao) {
        static uint32_t indices[(kHoseRings - 1) * kHoseSides * 6];
        int count = 0;
        for (int k = 0; k < kHoseRings - 1; k++) {
            for (int s = 0; s < kHoseSides; s++) {
                uint32_t a = (uint32_t)(k * kHoseSides + s), b = (uint32_t)(k * kHoseSides + (s + 1) % kHoseSides);
                uint32_t c = a + kHoseSides, d = b + kHoseSides;
                indices[count++] = a, indices[count++] = c, indices[count++] = b;
                indices[count++] = b, indices[count++] = c, indices[count++] = d;
            }
        }
        h.indexCount = count;
        glGenVertexArrays(1, &h.vao);
        glBindVertexArray(h.vao);
        glGenBuffers(1, &h.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, h.vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(verts), nullptr, GL_DYNAMIC_DRAW);
        glGenBuffers(1, &h.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, h.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
        attributes();
        glBindVertexArray(0);
    }
    glBindBuffer(GL_ARRAY_BUFFER, h.vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// The chamber's bits: balls inside two spheres at once, the glass ball and
// the one whose underside is the dished floor.
void stepBits(const Hand& hand, const Device& shooter, double now, float dt) {
    Bits& s = sBits;
    const xm::Mat4 *ball = node(shooter, "chamber"), *floor = node(shooter, "chamber_floor");
    const xm::Mat4 *feed = node(shooter, "chamber_in"), *drain = node(shooter, "chamber_out");
    if (!ball || !floor || !feed || !drain) {
        s.count = 0;
        return;
    }
    xm::Vec3 c1 = xm::transformPoint(hand.model * *ball, {0, 0, 0}), c2 = xm::transformPoint(hand.model * *floor, {0, 0, 0});
    float r1 = xm::length(xm::Vec3{ball->m[0], ball->m[1], ball->m[2]}) - kBitRadius;
    float r2 = xm::length(xm::Vec3{floor->m[0], floor->m[1], floor->m[2]}) - kBitRadius;
    xm::Vec3 feedAt = xm::transformPoint(hand.model * *feed, {0, 0, -0.008f});
    xm::Vec3 drainAt = xm::transformPoint(hand.model * *drain, {0, 0, 0});
    int wanted = (int)fminf((float)kMaxBits, fmaxf(0.0f, sTune.bits));
    auto add = [&](xm::Vec3 at) {
        int i = s.count++;
        s.p[i] = s.prev[i] = at;
        float a = rnd() * 6.283f, b = rnd() * 6.283f;
        s.turn[i] = {sinf(a) * cosf(b), sinf(a) * sinf(b), cosf(a) * sinf(b * 0.5f), cosf(a) * cosf(b * 0.5f)};
        float l = sqrtf(s.turn[i].x * s.turn[i].x + s.turn[i].y * s.turn[i].y + s.turn[i].z * s.turn[i].z + s.turn[i].w * s.turn[i].w);
        s.turn[i] = l > 1e-4f ? xm::Quat{s.turn[i].x / l, s.turn[i].y / l, s.turn[i].z / l, s.turn[i].w / l} : xm::Quat{0, 0, 0, 1};
        s.colour[i] = (int)(rnd() * 4.999f);
    };
    if (!s.live) {
        s.live = true;
        s.count = 0;
        while (s.count < wanted) add(c1 + xm::Vec3{rnd() - 0.5f, rnd() - 0.2f, rnd() - 0.5f} * 0.03f);
    }
    // The trigger takes the bit nearest the drain; the feed port gives one
    // back every half second.
    bool pulled = hand.trigger > 0.6f;
    if (pulled && !s.triggerWas && s.count > 0) {
        int best = 0;
        for (int i = 1; i < s.count; i++) {
            if (xm::length(s.p[i] - drainAt) < xm::length(s.p[best] - drainAt)) best = i;
        }
        int last = --s.count;
        s.p[best] = s.p[last], s.prev[best] = s.prev[last], s.turn[best] = s.turn[last], s.colour[best] = s.colour[last];
        s.lastFed = now;
    }
    s.triggerWas = pulled;
    if (s.count > wanted) s.count = wanted;
    if (s.count < wanted && now - s.lastFed > 0.5) {
        add(feedAt);
        s.lastFed = now;
    }
    auto confine = [&](xm::Vec3 p) {
        xm::Vec3 d = p - c1;
        float len = xm::length(d);
        if (len > r1) p = c1 + d * (r1 / len);
        d = p - c2;
        len = xm::length(d);
        if (len > r2) p = c2 + d * (r2 / len);
        return p;
    };
    float keep = expf(-2.0f * dt);
    for (int i = 0; i < s.count; i++) {
        xm::Vec3 v = (s.p[i] - s.prev[i]) * keep;
        s.prev[i] = s.p[i];
        s.p[i] = s.p[i] + v + xm::Vec3{0.0f, -9.8f * dt * dt, 0.0f};
    }
    for (int iter = 0; iter < 5; iter++) {
        for (int i = 0; i < s.count; i++) {
            for (int j = i + 1; j < s.count; j++) {
                xm::Vec3 d = s.p[j] - s.p[i];
                float len = xm::length(d);
                if (len < 1e-6f || len >= 2.0f * kBitRadius) continue;
                xm::Vec3 push = d * ((2.0f * kBitRadius - len) / len * 0.5f);
                s.p[i] = s.p[i] - push;
                s.p[j] = s.p[j] + push;
            }
        }
        for (int i = 0; i < s.count; i++) {
            xm::Vec3 q = confine(s.p[i]);
            // Carried by the chamber's wall (the hand moved): no speed of its own from that.
            if (xm::length(q - s.p[i]) > 0.02f) s.prev[i] = q;
            s.p[i] = q;
        }
    }
}

void meshBits(const Hand& hand, const Device& bit) {
    Bits& s = sBits;
    PortHostAllocScope hostAlloc;
    size_t vertexCount = bit.verts.size() / kVertexFloats;
    s.verts.resize((size_t)s.count * bit.verts.size());
    s.indices.resize((size_t)s.count * bit.indices.size());
    xm::Mat4 deviceTurn = hand.model;
    deviceTurn.at(0, 3) = deviceTurn.at(1, 3) = deviceTurn.at(2, 3) = 0.0f;
    for (int i = 0; i < s.count; i++) {
        xm::Mat4 m = xm::translation(s.p[i]) * deviceTurn * xm::fromRotation(s.turn[i]);
        const float* tint = kBitColours[s.colour[i] % 5];
        for (size_t v = 0; v < vertexCount; v++) {
            const float* in = &bit.verts[v * kVertexFloats];
            float* o = &s.verts[((size_t)i * vertexCount + v) * kVertexFloats];
            xm::Vec3 p = xm::transformPoint(m, {in[0], in[1], in[2]}), nrm = direction(m, {in[3], in[4], in[5]});
            o[0] = p.x, o[1] = p.y, o[2] = p.z, o[3] = nrm.x, o[4] = nrm.y, o[5] = nrm.z;
            o[6] = tint[0], o[7] = tint[1], o[8] = tint[2], o[9] = 0.0f;
        }
        for (size_t k = 0; k < bit.indices.size(); k++) s.indices[(size_t)i * bit.indices.size() + k] = bit.indices[k] + (uint32_t)((size_t)i * vertexCount);
    }
    if (!s.vao) {
        glGenVertexArrays(1, &s.vao);
        glBindVertexArray(s.vao);
        glGenBuffers(1, &s.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, s.vbo);
        glGenBuffers(1, &s.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s.ibo);
        attributes();
    }
    glBindVertexArray(s.vao);
    glBindBuffer(GL_ARRAY_BUFFER, s.vbo);
    glBufferData(GL_ARRAY_BUFFER, s.verts.size() * sizeof(float), s.verts.data(), GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, s.indices.size() * sizeof(uint32_t), s.indices.data(), GL_DYNAMIC_DRAW);
    glBindVertexArray(0);
    s.indexCount = (int)s.indices.size();
}

// Once a frame: the hands' devices, the hoses and the bits, moved on to `now`.
void update(const FrameInfo& frame) {
    double now = frame.time;
    float dt = sLastTime < 0.0 ? 0.0f : (float)fmin(0.05, fmax(0.0, now - sLastTime));
    sLastTime = now;
    checkFiles(now);
    xm::Vec3 head = (frame.eyes[0].position + frame.eyes[1].position) * 0.5f;
    // The body turns after the head.
    xm::Vec3 look = xm::rotate(frame.eyes[0].orientation, {0, 0, -1});
    if (look.x * look.x + look.z * look.z > 0.05f) {
        float yaw = atan2f(look.x, -look.z);
        if (!sBodyKnown) sBodyYaw = yaw;
        sBodyKnown = true;
        float diff = remainderf(yaw - sBodyYaw, 6.2831853f);
        sBodyYaw += diff * (sTune.bodyFollow > 0.0f ? 1.0f - expf(-dt * 0.6931472f / sTune.bodyFollow) : 1.0f);
    }
    for (int h = 0; h < 2; h++) {
        const ControllerState& st = controllerState(h);
        const Device& device = sDevices[h ? kShooter : kCollector];
        Hand& hand = sHands[h];
        hand.shown = st.tracked && device.ready;
        if (!hand.shown) {
            sHoses[h].live = false;
            if (h) sBits.live = false;
            continue;
        }
        hand.model = xm::poseMatrix(st.aimValid ? st.aim : st.orientation, st.position) *
                     xm::translation({sTune.deviceRight, sTune.deviceUp, sTune.deviceBack}) * rotationX(sTune.devicePitch * 0.0174533f);
        hand.trigger = fminf(1.0f, fmaxf(0.0f, st.trigger));
        // The collector's ring and fan come up while its trigger is held;
        // the shooter's ring flashes with a shot.
        float want = h ? (hand.trigger > 0.6f && !sBits.triggerWas ? 2.0f : 0.25f) : 0.1f + 0.9f * hand.trigger;
        hand.glow = want > hand.glow ? want : hand.glow + (want - hand.glow) * (1.0f - expf(-dt * 8.0f));
        hand.fanSpeed += (hand.trigger * 30.0f - hand.fanSpeed) * (1.0f - expf(-dt * 4.0f));
        hand.fanAngle = fmodf(hand.fanAngle + hand.fanSpeed * dt, 6.2831853f);
        if (const xm::Mat4* socket = node(device, "socket_tube")) {
            xm::Mat4 m = hand.model * *socket;
            xm::Vec3 at, dir;
            packSocket(h, head, &at, &dir);
            const int kSteps = 2;
            for (int s = 0; s < kSteps && dt > 0.0f; s++) {
                stepHose(sHoses[h], xm::transformPoint(m, {0, 0, 0}), xm::normalize(direction(m, {0, 0, -1})), at, dir, head, dt / kSteps);
            }
            if (dt <= 0.0f) stepHose(sHoses[h], xm::transformPoint(m, {0, 0, 0}), xm::normalize(direction(m, {0, 0, -1})), at, dir, head, 0.0f);
            meshHose(sHoses[h]);
        } else {
            sHoses[h].live = false;
        }
        if (h && sDevices[kStarBit].ready) {
            const int kSteps = 2;
            if (dt <= 0.0f) stepBits(hand, device, now, 0.0f);
            for (int s = 0; s < kSteps && dt > 0.0f; s++) stepBits(hand, device, now, dt / kSteps);
            meshBits(hand, sDevices[kStarBit]);
        }
    }
}

void drawParts(const Device& d, const Hand& hand, const xm::Mat4& viewProj, int kind) {
    glBindVertexArray(d.vao);
    for (const Part& part : d.parts) {
        if (part.kind != kind) continue;
        xm::Mat4 m = hand.model * part.node;
        if (part.name == "trigger") m = m * xm::translation({0.0f, 0.0f, 0.004f * hand.trigger});
        if (part.name == "fan") m = m * rotationZ(hand.fanAngle);
        xm::Mat4 mvp = viewProj * m;
        glUniformMatrix4fv(sMvpLoc, 1, GL_FALSE, mvp.m);
        glUniformMatrix4fv(sModelLoc, 1, GL_FALSE, m.m);
        glDrawElements(GL_TRIANGLES, part.count, GL_UNSIGNED_INT, (void*)(size_t)(part.first * sizeof(uint32_t)));
    }
}

}  // namespace

void gearSetShown(bool shown) {
    if (shown && !sShown) {
        sLastTime = -1.0;
        sHoses[0].live = sHoses[1].live = false;
        sBits.live = false;
    }
    sShown = shown;
}
bool gearShown() { return sShown; }
void gearSetRoute(int route) {
    sRoute = route < 1 ? 1 : route > 3 ? 3 : route;
    applyRoute();
}
int gearRoute() { return sRoute; }
const char* gearRouteName(int route) { return kRouteNames[route < 1 ? 1 : route > 3 ? 3 : route]; }

void gearDraw(const FrameInfo& frame, const xm::Mat4& viewProj, xm::Vec3 eye) {
    if (!sShown) return;
    PortHostAllocScope hostAlloc;  // the models' containers: off the game's heap
    if (frame.time != sLastTime) update(frame);
    if (!sHands[0].shown && !sHands[1].shown) return;
    ensureProgram();
    glUseProgram(sProgram);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    xm::Vec3 light = xm::normalize(xm::Vec3{0.3f, 1.0f, 0.4f});
    glUniform3f(sLightLoc, light.x, light.y, light.z);
    glUniform3f(sEyeLoc, eye.x, eye.y, eye.z);
    glUniform1f(sAlphaLoc, 1.0f);
    glUniform1f(sRibsLoc, 0.0f);
    glUniform1f(sGlowLoc, -1.0f);
    xm::Mat4 none = xm::Mat4::identity();
    for (int h = 0; h < 2; h++) {
        if (sHands[h].shown) drawParts(sDevices[h ? kShooter : kCollector], sHands[h], viewProj, kBody);
    }
    // The hoses and the bits are in stage space already.
    glUniformMatrix4fv(sMvpLoc, 1, GL_FALSE, viewProj.m);
    glUniformMatrix4fv(sModelLoc, 1, GL_FALSE, none.m);
    if (sHands[1].shown && sBits.indexCount > 0 && sBits.count > 0) {
        glBindVertexArray(sBits.vao);
        glDrawElements(GL_TRIANGLES, sBits.indexCount, GL_UNSIGNED_INT, nullptr);
    }
    glUniform1f(sRibsLoc, 0.012f);
    for (int h = 0; h < 2; h++) {
        if (!sHands[h].shown || !sHoses[h].live || !sHoses[h].vao) continue;
        glBindVertexArray(sHoses[h].vao);
        glDrawElements(GL_TRIANGLES, sHoses[h].indexCount, GL_UNSIGNED_INT, nullptr);
    }
    glUniform1f(sRibsLoc, 0.0f);
    for (int h = 0; h < 2; h++) {
        if (!sHands[h].shown) continue;
        glUniform1f(sGlowLoc, sHands[h].glow);
        drawParts(sDevices[h ? kShooter : kCollector], sHands[h], viewProj, kGlow);
    }
    glUniform1f(sGlowLoc, -1.0f);
    // Glass last, over what is behind it (premultiplied), both of its sides.
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glUniform1f(sAlphaLoc, 0.16f);
    for (int h = 0; h < 2; h++) {
        if (sHands[h].shown) drawParts(sDevices[h ? kShooter : kCollector], sHands[h], viewProj, kGlass);
    }
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(0);
}

}  // namespace vr
