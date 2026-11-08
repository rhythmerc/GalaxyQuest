// The camera editor (docs/CONTROLS.md, "Camera editor"; only with the
// developer tooling, GQ_DEV_TOOLS): a long press of the left menu button
// holds the game still wherever it is (demos and bosses included:
// GameSystem::frameLoop draws but runs nothing, port_vr_editor_frozen) and
// opens two panels round the player, leaving the frozen scene in front:
//
// - Camera (left): every camera value of the VR view here in one list, each
//   with the value in use, where it comes from (a chip: All, the global
//   settings; Zone; Area, a camera area) and its controls.  "Edit for"
//   chooses where changes go: Everywhere (the global settings, saved in
//   petari_vr.ini), this Zone or this camera Area (camera tweak lines in
//   vr_camera.txt, port_vr_tweak_at).  Tapping a chip of the scope being
//   edited removes that scope's line: the value comes from the wider one.
// - Where (right): where Mario is and what applies there, and Resume.
//
// The game re-reads the tweaks on every frame it draws, frozen or not, so a
// change shows at once (eased in by the rig, as crossing into the place
// would).
#include <GLES3/gl32.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <string>
#include <vector>

#include "port/heap_routing.h"
#include "port/port.h"
#include "port/replay.h"
#include "port/test_director.h"
#include "ui_canvas.h"
#include "vr_renderer.h"
#include "xmath.h"

namespace {
std::atomic<int> sOpen{0};
}  // namespace

extern "C" int port_vr_editor_frozen(void) { return sOpen.load(); }

#ifdef GQ_DEV_TOOLS
namespace {
using ui::Canvas;
using ui::Color;
using ui::kFontLarge;
using ui::kFontSmall;
using ui::rgb;

// Where changes go ("Edit for").
enum { kEverywhere, kZone, kArea, kShot, kScopeCount };
const char* const kScopeNames[kScopeCount] = {"Everywhere", "Zone", "Area", "Shot"};
int portScope(int s) { return s == kZone ? PORT_VR_SCOPE_ZONE : s == kShot ? PORT_VR_SCOPE_SHOT : PORT_VR_SCOPE_AREA; }

// The list's rows.
enum RowId {
    kRowDistance,
    kRowHeight,  // (Everywhere: Mario below the eyes)
    kRowUp,      // (a place's offset)
    kRowSide,
    kRowNear,
    kRowTurn,
    kRowTilt,
    kRowWorld,
    kRowHorizon,
    kRowGravity,
    kRowPlanet,
    kRowPlanetSize,
    kRowPlanetVantage,
    kRowPlanetBelow,
    kRowPlanetFar,
    kRowPlanetNear,
    kRowTower,
    kRowView,
    kRowCutaway,
    kRowDemo,
    kRowFlight,
    kRowCount
};
enum Control { kStepper, kCycle };
struct RowInfo {
    const char* label;
    int value;  // PORT_VR_VALUE_*: its source, and the tweak group to clear
    Control control;
    float step;
};
const RowInfo kRows[kRowCount] = {
    {"Distance", PORT_VR_VALUE_DISTANCE, kStepper, 0.05f},
    {"Height", PORT_VR_VALUE_COUNT, kStepper, 0.05f},
    {"Move up", PORT_VR_VALUE_OFFSET, kStepper, 0.05f},
    {"Move right", PORT_VR_VALUE_OFFSET, kStepper, 0.05f},
    {"Move nearer", PORT_VR_VALUE_OFFSET, kStepper, 0.05f},
    {"Turn left", PORT_VR_VALUE_TURN, kStepper, 5.0f},
    {"Tilt", PORT_VR_VALUE_TILT, kStepper, 5.0f},
    {"World size", PORT_VR_VALUE_WORLD, kStepper, 0.05f},
    {"Horizon", PORT_VR_VALUE_HORIZON, kCycle, 1.0f},
    {"Gravity turns", PORT_VR_VALUE_GRAVITY, kCycle, 1.0f},
    {"Small planet view", PORT_VR_VALUE_PLANET, kCycle, 1.0f},
    {"Planet size", PORT_VR_VALUE_PLANET, kStepper, 0.02f},
    {"Vantage", PORT_VR_VALUE_PLANET, kStepper, 1.0f},
    {"Centre below", PORT_VR_VALUE_PLANET, kStepper, 1.0f},
    {"Far radius", PORT_VR_VALUE_PLANET, kStepper, 250.0f},
    {"Near radius", PORT_VR_VALUE_PLANET, kStepper, 250.0f},
    {"Turn round the tower", PORT_VR_VALUE_TOWER, kCycle, 1.0f},
    {"Fixed view", PORT_VR_VALUE_VIEW, kCycle, 1.0f},
    {"See through scenery", PORT_VR_VALUE_CUTAWAY, kCycle, 1.0f},
    {"Demos as held shots", PORT_VR_VALUE_DEMO, kCycle, 1.0f},
    {"Follow flights", PORT_VR_VALUE_FLIGHT, kCycle, 1.0f},
};
// The global settings rows stand for at Everywhere (null: none there).
const char* const kGlobalKey[kRowCount] = {
    "diorama_distance", "diorama_height", nullptr, nullptr, nullptr, nullptr, "diorama_tilt", "diorama_scale", nullptr, "gravity_smooth", "small_planet_view",
    "dev_planet_size", "dev_planet_vantage", "dev_planet_below", "dev_planet_far", "dev_planet_near", nullptr, nullptr, "cutaway", nullptr,
    "dev_flight_follow"};
const char* const kGroupName[PORT_VR_VALUE_COUNT] = {"zoom", "offset", "turn", "tilt", "world", "level", "planet", "tower", "view", "cutaway", "demo", "flight", "gravity"};

int sScope = kZone;
PortVrContext sCtx;
bool sCtxValid = false;

float globalValue(const char* key) {
    const vr::Setting* s = vr::findSetting(key);
    return s ? s->get() : 0.0f;
}

void setGlobal(const char* key, float value) {
    const vr::Setting* s = vr::findSetting(key);
    if (!s) return;
    value = fminf(s->max, fmaxf(s->min, value));
    s->set(value);
    port_replay_note_setting(key, s->get());
    vr::saveSetting(key, s->get());
    port_log("vr editor: %s = %g (everywhere)", key, s->get());
}

bool towerHere() { return strstr(sCtx.cameraType, "TOWER") != nullptr || strcmp(sCtx.cameraType, "CAM_TYPE_TRUNDLE") == 0; }

// Whether a row is shown at the scope being edited.
bool rowShown(int row) {
    if (sScope == kEverywhere) return kGlobalKey[row] != nullptr;
    // (A shot: its framing only.)
    if (sScope == kShot) return row == kRowDistance || (row >= kRowUp && row <= kRowWorld);
    if (row == kRowHeight) return false;  // (a place moves the VR view with the offsets)
    if (row == kRowTower) return towerHere();
    if (row == kRowView) return sScope == kZone || sCtx.area >= 0;
    if (row >= kRowPlanetSize && row <= kRowPlanetNear) return strcmp(sCtx.planet, "planet-off") != 0;
    return true;
}

// This scope's own lines, or the ones it starts from when it has none (an
// area's, its zone's; a zone's, none).
const PortVrScopeValues& scopeValues() { return sCtx.scoped[portScope(sScope)]; }
const PortVrScopeValues* baseValues(int value) {
    const PortVrScopeValues& own = scopeValues();
    if (own.has[value]) return &own;
    if (sScope == kShot && sCtx.scoped[PORT_VR_SCOPE_AREA].has[value]) return &sCtx.scoped[PORT_VR_SCOPE_AREA];
    if ((sScope == kArea || sScope == kShot) && sCtx.scoped[PORT_VR_SCOPE_ZONE].has[value]) return &sCtx.scoped[PORT_VR_SCOPE_ZONE];
    return nullptr;
}

// The planet's five settings at the scope being edited (its own line's,
// else the one it starts from, else the global).
float planetValue(int k) {
    static const char* const keys[5] = {"dev_planet_size", "dev_planet_vantage", "dev_planet_below", "dev_planet_far", "dev_planet_near"};
    const PortVrScopeValues* b = baseValues(PORT_VR_VALUE_PLANET);
    if (b && strcmp(b->behaviour[PORT_VR_VALUE_PLANET], "planet") == 0 && b->planet[k] != 0.0f) return b->planet[k];
    return globalValue(keys[k]);
}

// The value a stepper row shows: at Everywhere the global setting; at a
// place that scope's own (or what it starts from: an area its zone's; else
// the global default).  The chip says where the value in use comes from.
float rowValue(int row) {
    if (sScope == kEverywhere && kGlobalKey[row]) return globalValue(kGlobalKey[row]);
    const PortVrScopeValues* b = baseValues(kRows[row].value < PORT_VR_VALUE_COUNT ? kRows[row].value : 0);
    switch (row) {
    case kRowDistance: return b && b->zoom > 0.0f ? b->zoom : 1.0f;
    case kRowUp: return b ? b->offset[1] : 0.0f;
    case kRowSide: return b ? b->offset[0] : 0.0f;
    case kRowNear: return b ? b->offset[2] : 0.0f;
    case kRowTurn: return b ? b->turn : 0.0f;
    case kRowTilt: return b ? b->tilt : 0.0f;
    case kRowWorld: return b && b->world > 0.0f ? b->world : 1.0f;
    case kRowPlanetSize: return planetValue(0);
    case kRowPlanetVantage: return planetValue(1);
    case kRowPlanetBelow: return planetValue(2);
    case kRowPlanetFar: return planetValue(3);
    case kRowPlanetNear: return planetValue(4);
    default: return 0.0f;
    }
}

// The options of a cycle row and which one is in use.
int cycleOptions(int row, const char* const** names) {
    static const char* const onOff[] = {"Off", "On"};
    static const char* const horizon[] = {"Gravity", "Faces", "Entrance"};
    static const char* const planet[] = {"Auto", "Off", "Own settings"};
    static const char* const cut[] = {"Auto", "Off", "Always"};
    static const char* const view[] = {"Off", "Game's fixed eye", "This view"};
    static const char* const gravity[] = {"Blink", "Smooth"};
    switch (row) {
    case kRowGravity: *names = gravity; return 2;
    case kRowHorizon: *names = horizon; return 3;
    case kRowPlanet: *names = planet; return 3;
    case kRowCutaway: *names = sScope == kEverywhere ? onOff : cut; return sScope == kEverywhere ? 2 : 3;
    case kRowView: *names = view; return 3;
    default: *names = onOff; return 2;
    }
}

int cycleValue(int row) {
    if (sScope == kEverywhere) return globalValue(kGlobalKey[row]) != 0.0f ? 1 : 0;
    switch (row) {
    case kRowHorizon: return strcmp(sCtx.level, "level-entrance") == 0 ? 2 : strcmp(sCtx.level, "level-faces") == 0 ? 1 : 0;
    case kRowPlanet: return strcmp(sCtx.planet, "planet-off") == 0 ? 1 : strcmp(sCtx.planet, "planet") == 0 ? 2 : 0;
    case kRowTower: return sCtx.tower[0] ? 1 : 0;
    case kRowView: return strcmp(sCtx.view, "fixed-pose") == 0 ? 2 : sCtx.view[0] ? 1 : 0;
    case kRowCutaway: return strcmp(sCtx.cutaway, "cutaway-off") == 0 ? 1 : strcmp(sCtx.cutaway, "cutaway") == 0 ? 2 : 0;
    case kRowDemo: return sCtx.demo[0] ? 1 : 0;
    case kRowFlight: return sCtx.flight[0] ? 1 : 0;
    case kRowGravity: return strcmp(sCtx.gravityTurns, "gravity-smooth") == 0 ? 1 : sCtx.gravityTurns[0] ? 0 : port_vr_gravity_smooth() ? 1 : 0;
    default: return 0;
    }
}

// A change written and not yet back from the game (the context's tweaks
// version unchanged): the next step waits for it, so it starts from the
// value just written (held repeats came faster than the game's frames).
bool sWriteInFlight = false;
unsigned int sWriteVersion = 0;
int64_t sWriteNs = 0;

void noteWrite() {
    sWriteInFlight = true;
    sWriteVersion = sCtx.tweaksVersion;
    sWriteNs = port_host_time_ns();
}

bool scopeLive(int s) {
    return s == kEverywhere || (s == kZone && strcmp(sCtx.zone, "-") != 0) || (s == kArea && sCtx.area >= 0) || (s == kShot && sCtx.shot != 0);
}

// The scope to edit when the one chosen no longer applies (or as it opens):
// a shot's while one is on, else the zone's, else everywhere.
int bestScope() { return scopeLive(kShot) ? kShot : scopeLive(kZone) ? kZone : kEverywhere; }

void writeTweak(const char* behaviour) {
    if (!port_vr_tweak_at(portScope(sScope), behaviour)) {
        port_log("vr editor: no %s here for %s", kScopeNames[sScope], behaviour);
        return;
    }
    noteWrite();
}

// The planet line with setting k changed to v (the others as in use here).
void writePlanet(int k, float v) {
    float p[5];
    for (int i = 0; i < 5; i++) p[i] = i == k ? v : planetValue(i);
    char line[160];
    snprintf(line, sizeof(line), "planet size=%.2f vantage=%.0f below=%.1f far=%.0f near=%.0f", p[0], p[1], p[2], p[3], p[4]);
    writeTweak(line);
}

void stepRow(int row, int dir) {
    const RowInfo& info = kRows[row];
    if (sScope == kEverywhere) {
        const char* key = kGlobalKey[row];
        if (!key) return;
        if (info.control == kCycle) {
            setGlobal(key, globalValue(key) != 0.0f ? 0.0f : 1.0f);
        } else {
            float step = row == kRowDistance || row == kRowWorld ? 0.1f : row == kRowPlanet ? 0.25f : info.step;
            setGlobal(key, roundf((globalValue(key) + dir * step) / step) * step);
        }
        return;
    }
    char line[160];
    if (info.control == kCycle) {
        const char* const* names;
        int n = cycleOptions(row, &names);
        int next = (cycleValue(row) + (dir < 0 ? n - 1 : 1)) % n;
        static const char* const horizon[] = {"level-off", "level-faces", "level-entrance"};
        static const char* const cut[] = {"cutaway-auto", "cutaway-off", "cutaway"};
        switch (row) {
        case kRowHorizon: writeTweak(horizon[next]); break;
        case kRowPlanet:
            if (next == 2) {
                writePlanet(-1, 0.0f);
            } else {
                writeTweak(next == 1 ? "planet-off" : "planet-auto");
            }
            break;
        case kRowTower: writeTweak(next ? "tower" : "tower-off"); break;
        case kRowView:
            if (next == 2) {
                // This view: held exactly as it is now.
                float q[14];
                if (!vr::currentRigPose(q)) break;
                char pose[400];
                int n = snprintf(pose, sizeof(pose), "fixed-pose pose=");
                for (int k = 0; k < 14; k++) n += snprintf(pose + n, sizeof(pose) - n, k ? ",%.5g" : "%.5g", q[k]);
                writeTweak(pose);
            } else {
                writeTweak(next ? "fixed-view" : "view-off");
            }
            break;
        case kRowCutaway: writeTweak(cut[next]); break;
        case kRowDemo: writeTweak(next ? "demo-shots" : "demo-off"); break;
        case kRowFlight: writeTweak(next ? "flight-follow" : "flight-auto"); break;
        case kRowGravity: writeTweak(next ? "gravity-smooth" : "gravity-blink"); break;
        default: break;
        }
        return;
    }
    float v = roundf((rowValue(row) + dir * info.step) / info.step) * info.step;
    switch (row) {
    case kRowDistance:
        snprintf(line, sizeof(line), "zoom distance=%.2f", fminf(4.0f, fmaxf(0.2f, v)));
        writeTweak(line);
        break;
    case kRowUp:
    case kRowSide:
    case kRowNear: {
        float o[3] = {rowValue(kRowSide), rowValue(kRowUp), rowValue(kRowNear)};
        o[row == kRowSide ? 0 : row == kRowUp ? 1 : 2] = v;
        snprintf(line, sizeof(line), "offset x=%.2f y=%.2f z=%.2f", o[0], o[1], o[2]);
        writeTweak(line);
        break;
    }
    case kRowTurn:
        snprintf(line, sizeof(line), "turn yaw=%.0f", v);
        writeTweak(line);
        break;
    case kRowTilt:
        snprintf(line, sizeof(line), "tilt deg=%.0f", v);
        writeTweak(line);
        break;
    case kRowWorld:
        snprintf(line, sizeof(line), "world scale=%.2f", fminf(4.0f, fmaxf(0.2f, v)));
        writeTweak(line);
        break;
    default:
        if (row >= kRowPlanetSize && row <= kRowPlanetNear) writePlanet(row - kRowPlanetSize, v);
        break;
    }
}

// The scope being edited has its own line for the row's value, in the
// overlay: its chip removes it.  (A built-in line is changed by setting
// another value, which the overlay's line then holds.)
bool rowOwned(int row) {
    if (sScope == kEverywhere || kRows[row].value >= PORT_VR_VALUE_COUNT) return false;
    return scopeValues().has[kRows[row].value] == 2;
}

// ---------------------------------------------------------------------------
// Grabbing the VR view (the right grip away from the panels)
// ---------------------------------------------------------------------------
struct Grab {
    bool held = false;     // the grip is held on the VR view
    bool showing = false;  // its values shown (held, or written and not back yet)
    xm::Vec3 from{0, 0, 0};
    float fromYaw = 0.0f;
    float base[3] = {0, 0, 0}, baseTurn = 0.0f, baseZoom = 1.0f;
    float offset[3] = {0, 0, 0}, turn = 0.0f, zoom = 1.0f;
    int64_t lastNs = 0;
} sGrab;

float handYaw(xm::Quat q) {
    xm::Vec3 f = xm::rotate(q, xm::Vec3{0, 0, -1});
    return atan2f(-f.x, -f.z) * 57.29578f;  // degrees, counter-clockwise seen from above
}

void endGrab() {
    sGrab.held = false;
    char line[160];
    bool moved = fabsf(sGrab.offset[0] - sGrab.base[0]) + fabsf(sGrab.offset[1] - sGrab.base[1]) + fabsf(sGrab.offset[2] - sGrab.base[2]) > 0.002f;
    bool turned = fabsf(sGrab.turn - sGrab.baseTurn) > 0.2f;
    bool zoomed = fabsf(sGrab.zoom - sGrab.baseZoom) > 0.002f;
    port_log("vr editor: grab let go: moved %.3f %.3f %.3f, turned %.1f, distance %.3f", sGrab.offset[0] - sGrab.base[0], sGrab.offset[1] - sGrab.base[1],
             sGrab.offset[2] - sGrab.base[2], sGrab.turn - sGrab.baseTurn, sGrab.zoom);
    if (moved) {
        snprintf(line, sizeof(line), "offset x=%.3f y=%.3f z=%.3f", sGrab.offset[0], sGrab.offset[1], sGrab.offset[2]);
        writeTweak(line);
    }
    if (turned) {
        snprintf(line, sizeof(line), "turn yaw=%.1f", sGrab.turn);
        writeTweak(line);
    }
    if (zoomed) {
        snprintf(line, sizeof(line), "zoom distance=%.3f", sGrab.zoom);
        writeTweak(line);
    }
    // (Shown until the game has them: no jump back meanwhile.)
    sGrab.showing = moved || turned || zoomed;
}

void clearRow(int row) {
    if (!rowOwned(row)) return;
    if (port_vr_tweak_clear(portScope(sScope), kGroupName[kRows[row].value])) noteWrite();
}

void rowText(int row, char* out, size_t size) {
    if (kRows[row].control == kCycle) {
        const char* const* names;
        int n = cycleOptions(row, &names);
        int v = cycleValue(row);
        snprintf(out, size, "%s", names[v < n ? v : 0]);
        return;
    }
    float v = rowValue(row);
    bool global = sScope == kEverywhere;
    switch (row) {
    case kRowDistance:
        if (global) {
            snprintf(out, size, "%.1f m", v);
        } else {
            snprintf(out, size, "%.2fx (%.1f m)", v, v * globalValue("diorama_distance"));
        }
        break;
    case kRowHeight: snprintf(out, size, "%.2f m", v); break;
    case kRowUp:
    case kRowSide:
    case kRowNear: snprintf(out, size, "%+.2f m", v); break;
    case kRowTurn:
    case kRowTilt:
    case kRowPlanetVantage:
    case kRowPlanetBelow: snprintf(out, size, "%.0f deg", v); break;
    case kRowWorld: snprintf(out, size, global ? "%.1f" : "%.2fx", v); break;
    case kRowPlanet: snprintf(out, size, "%.2f", v); break;
    case kRowPlanetSize: snprintf(out, size, "%.2f", v); break;
    default: snprintf(out, size, "%.0f", v); break;
    }
}

// Where a row's value comes from: 0 the global settings, 1 a zone, 2 an
// area.
int rowSource(int row) {
    int v = kRows[row].value;
    return v < PORT_VR_VALUE_COUNT ? sCtx.source[v] : 0;
}

// ---------------------------------------------------------------------------
// Panels
// ---------------------------------------------------------------------------
enum Action { kActNone, kActScope, kActMinus, kActPlus, kActCycle, kActChip, kActResume, kActScrollUp, kActScrollDown };
struct HitRect {
    float x0, y0, x1, y1;
    int action, arg;
};
struct Panel {
    int w, h;
    float widthM;
    float yawDeg, drop;  // where it stands: turned from the head's facing, and below the eyes (m)
    Canvas canvas;
    GLuint tex = 0;
    bool dirty = true;
    std::string state;
    std::vector<HitRect> hits;
    xm::Vec3 centre{0, 0, 0}, right{1, 0, 0}, up{0, 1, 0}, normal{0, 0, 1};
    float heightM() const { return widthM * h / w; }
};
enum { kListPanel, kWherePanel, kPanelCount };
Panel sPanels[kPanelCount];
bool sReady = false;
float sAlpha = 0.0f;
int64_t sLastNs = 0;
int sFirstRow = 0;  // the list scrolled
bool sMoreBelow = false;
// The pointer.
int sHoverPanel = -1, sHoverAction = kActNone, sHoverArg = 0;
int sPressPanel = -1, sPressAction = kActNone, sPressArg = 0;
bool sClickWas = false, sOwnsClick = false;
int64_t sPressNs = 0, sRepeatNs = 0;
float sPointerPx = 0.0f, sPointerPy = 0.0f;
int sPointerPanel = -1;
// The head when it opened: the panels stand round it.
xm::Vec3 sHeadPos{0, 0, 0};
xm::Vec3 sHeadForward{0, 0, -1};
xm::Vec3 sOpenHead{0, 0, 0}, sOpenForward{0, 0, -1};

const Color kBack = rgb(22, 25, 33), kRim = rgb(78, 86, 106, 0.95f), kAccent = rgb(86, 160, 255), kBright = rgb(196, 202, 216),
            kDim = rgb(140, 147, 163), kWhite = rgb(255, 255, 255), kLine = rgb(58, 63, 78), kButton = rgb(44, 49, 62), kHoverFill = rgb(84, 93, 116),
            kZoneChip = rgb(64, 150, 110), kAreaChip = rgb(196, 136, 60), kShotChip = rgb(150, 96, 200);

void placePanels() {
    xm::Vec3 f = sOpenForward;
    f.y = 0.0f;
    f = xm::length(f) > 1e-3f ? xm::normalize(f) : xm::Vec3{0, 0, -1};
    for (int i = 0; i < kPanelCount; i++) {
        Panel& p = sPanels[i];
        float a = p.yawDeg / 57.29578f;
        xm::Vec3 left = xm::cross(xm::Vec3{0, 1, 0}, f);  // (f x up points right; up x f left)
        xm::Vec3 dir = f * cosf(a) + left * sinf(a);
        p.centre = sOpenHead + dir * 0.85f + xm::Vec3{0, -p.drop, 0};
        p.normal = xm::normalize(dir * -1.0f);
        p.right = xm::normalize(xm::cross(xm::Vec3{0, 1, 0}, p.normal));
        p.up = xm::cross(p.normal, p.right);
    }
}

void hit(Panel& p, float x0, float y0, float x1, float y1, int action, int arg) { p.hits.push_back({x0, y0, x1, y1, action, arg}); }

Color fillFor(int panel, int action, int arg) {
    if (sPressPanel == panel && sPressAction == action && sPressArg == arg) return kAccent;
    if (sHoverPanel == panel && sHoverAction == action && sHoverArg == arg) return kHoverFill;
    return kButton;
}

void panelFrame(Canvas& c, int w, int h, const char* title) {
    c.init(w, h);
    c.roundRect(0, 0, w, h, 30.0f, kRim);
    c.roundRect(2, 2, w - 2, h - 2, 28.0f, kBack);
    c.text(32, 62, kFontLarge, title, kWhite);
}

void drawButton(Canvas& c, int panel, float x, float y, bool plus, int action, int arg) {
    const float r = 28.0f, bar = 20.0f, thick = 5.0f;
    c.circle(x, y, r, fillFor(panel, action, arg));
    c.roundRect(x - bar * 0.5f, y - thick * 0.5f, x + bar * 0.5f, y + thick * 0.5f, thick * 0.5f, kWhite);
    if (plus) c.roundRect(x - thick * 0.5f, y - bar * 0.5f, x + thick * 0.5f, y + bar * 0.5f, thick * 0.5f, kWhite);
}

const float kRowsTop = 196.0f, kRowH = 92.0f;

void drawList() {
    Panel& p = sPanels[kListPanel];
    Canvas& c = p.canvas;
    p.hits.clear();
    panelFrame(c, p.w, p.h, "Camera");
    // Edit for: the scopes.
    c.text(32, 122, kFontSmall, "Edit for", kDim);
    float x = 150.0f;
    for (int s = 0; s < kScopeCount; s++) {
        float w = ui::textWidth(kFontSmall, kScopeNames[s]) + 40.0f;
        bool on = s == sScope;
        bool live = scopeLive(s);
        Color fill = on ? kAccent : fillFor(kListPanel, kActScope, s);
        c.roundRect(x, 92, x + w, 140, 22.0f, fill);
        c.text(x + w * 0.5f, 124, kFontSmall, kScopeNames[s], live ? kWhite : kDim, 1);
        if (live) hit(p, x, 92, x + w, 140, kActScope, s);
        x += w + 12.0f;
    }
    // What the chips mean.
    c.text(32, 176, kFontSmall, sScope == kEverywhere ? "The global settings (saved in petari_vr.ini)" : "Tap this scope's chip to go back to the wider one", kDim);
    // The rows shown at this scope, from the first scrolled to.
    std::vector<int> rows;
    for (int r = 0; r < kRowCount; r++) {
        if (rowShown(r)) rows.push_back(r);
    }
    if (sFirstRow > (int)rows.size() - 1) sFirstRow = rows.empty() ? 0 : (int)rows.size() - 1;
    if (sFirstRow < 0) sFirstRow = 0;
    float y = kRowsTop;
    if (sFirstRow > 0) {
        c.roundRect(32, y + 6, p.w - 32, y + 50, 18.0f, fillFor(kListPanel, kActScrollUp, 0));
        c.text(p.w * 0.5f, y + 38, kFontSmall, "more above", kBright, 1);
        hit(p, 32, y + 6, p.w - 32, y + 50, kActScrollUp, 0);
        y += 56.0f;
    }
    sMoreBelow = false;
    char text[96];
    for (size_t i = sFirstRow; i < rows.size(); i++) {
        if (y + kRowH > p.h - 64.0f) {
            sMoreBelow = true;
            break;
        }
        int r = rows[i];
        if (i > (size_t)sFirstRow) c.roundRect(32, y - 1.0f, p.w - 32, y + 1.0f, 1.0f, kLine);
        float cy = y + kRowH * 0.5f;
        c.text(32, cy + 10, kFontSmall, kRows[r].label, kBright);
        // The chip: where the value comes from (this scope's own: solid,
        // tap to clear).
        int src = sScope == kEverywhere ? 0 : rowSource(r);
        const char* chip = src == 3 ? "Shot" : src == 2 ? "Area" : src == 1 ? "Zone" : "All";
        Color chipFill = src == 3 ? kShotChip : src == 2 ? kAreaChip : src == 1 ? kZoneChip : kLine;
        bool owned = rowOwned(r);
        float chipX0 = 336.0f, chipX1 = 416.0f;
        if (sScope != kEverywhere) {
            Color f = owned && sHoverPanel == kListPanel && sHoverAction == kActChip && sHoverArg == r ? kHoverFill : chipFill;
            c.roundRect(chipX0, cy - 20, chipX1, cy + 20, 20.0f, owned ? f : rgb((int)chipFill.r, (int)chipFill.g, (int)chipFill.b, 0.45f));
            c.text((chipX0 + chipX1) * 0.5f, cy + 9, kFontSmall, chip, owned ? kWhite : kBright, 1);
            if (owned) hit(p, chipX0, cy - 24, chipX1, cy + 24, kActChip, r);
        }
        rowText(r, text, sizeof(text));
        if (kRows[r].control == kStepper) {
            drawButton(c, kListPanel, 476.0f, cy, false, kActMinus, r);
            drawButton(c, kListPanel, p.w - 60.0f, cy, true, kActPlus, r);
            c.text((476.0f + p.w - 60.0f) * 0.5f, cy + 10, kFontSmall, text, kWhite, 1);
            hit(p, 440.0f, cy - 36, 512.0f, cy + 36, kActMinus, r);
            hit(p, p.w - 96.0f, cy - 36, p.w - 24.0f, cy + 36, kActPlus, r);
        } else {
            c.roundRect(448.0f, cy - 26, p.w - 32.0f, cy + 26, 26.0f, fillFor(kListPanel, kActCycle, r));
            c.text((448.0f + p.w - 32.0f) * 0.5f, cy + 10, kFontSmall, text, kWhite, 1);
            hit(p, 448.0f, cy - 30, p.w - 32.0f, cy + 30, kActCycle, r);
        }
        y += kRowH;
    }
    if (sMoreBelow) {
        float y0 = p.h - 60.0f;
        c.roundRect(32, y0, p.w - 32, y0 + 44, 18.0f, fillFor(kListPanel, kActScrollDown, 0));
        c.text(p.w * 0.5f, y0 + 32, kFontSmall, "more below", kBright, 1);
        hit(p, 32, y0, p.w - 32, y0 + 44, kActScrollDown, 0);
    }
}

void drawWhere() {
    Panel& p = sPanels[kWherePanel];
    Canvas& c = p.canvas;
    p.hits.clear();
    panelFrame(c, p.w, p.h, "Where (paused)");
    char text[160];
    float y = 118.0f;
    auto line = [&](const char* label, const char* value) {
        c.text(32, y, kFontSmall, label, kDim);
        c.text(200, y, kFontSmall, value, kWhite);
        y += 44.0f;
    };
    line("Stage", sCtx.stage);
    line("Zone", sCtx.zone);
    if (sCtx.area >= 0) {
        snprintf(text, sizeof(text), "c:%04x", sCtx.area);
    } else {
        snprintf(text, sizeof(text), "- (none)");
    }
    line("Area", text);
    snprintf(text, sizeof(text), "%s (%s)", sCtx.cameraArea, sCtx.cameraZone);
    line("Camera", text);
    line("Type", sCtx.cameraType);
    if (sCtx.planetRadius > 0.0f) {
        snprintf(text, sizeof(text), "%s, small planet r %.0f", sCtx.gravity, sCtx.planetRadius);
    } else {
        snprintf(text, sizeof(text), "%s", sCtx.gravity);
    }
    line("Gravity", text);
    if (sCtx.shot != 0) {
        snprintf(text, sizeof(text), "%.40s", sCtx.shotName);
        line("Shot", text);
    }
    y += 8.0f;
    c.roundRect(32, y - 30, p.w - 32, y - 28, 1.0f, kLine);
    c.text(32, y + 10, kFontSmall, "Chips: All = global; Zone, Area, Shot = a tweak", kDim);
    y += 48.0f;
    c.text(32, y, kFontSmall, "Long-press the menu button or Resume to go on", kDim);
    y += 40.0f;
    c.text(32, y, kFontSmall, "Right grip, away from the panels: move the", kDim);
    y += 34.0f;
    c.text(32, y, kFontSmall, "VR view, twist to turn it; left stick: distance", kDim);
    // Resume.
    float y0 = p.h - 96.0f;
    c.roundRect(32, y0, p.w - 32, y0 + 64, 32.0f, fillFor(kWherePanel, kActResume, 0));
    c.text(p.w * 0.5f, y0 + 43, kFontLarge, "Resume", kWhite, 1);
    hit(p, 32, y0, p.w - 32, y0 + 64, kActResume, 0);
}

std::string panelState(int i) {
    char s[96];
    snprintf(s, sizeof(s), "%d|%d|%d|%d|%d|%d|%u|%d", sScope, sFirstRow, sHoverPanel == i ? sHoverAction : -1, sHoverPanel == i ? sHoverArg : -1,
             sPressPanel == i ? sPressAction : -1, sPressPanel == i ? sPressArg : -1, sCtx.tweaksVersion, sCtx.area);
    std::string st = s;
    if (i == kListPanel) {
        char t[96];
        for (int r = 0; r < kRowCount; r++) {
            if (!rowShown(r)) continue;
            rowText(r, t, sizeof(t));
            st += t;
            st += (char)('0' + rowSource(r));
        }
        for (const char* k : kGlobalKey) {
            if (k) st += std::to_string(globalValue(k));
        }
    } else {
        st += sCtx.stage;
        st += sCtx.zone;
        st += sCtx.cameraArea;
        st += sCtx.cameraType;
        st += sCtx.gravity;
    }
    return st;
}

void panelUpload(Panel& p) {
    std::vector<uint32_t> rows((size_t)p.w * p.h);
    for (int y = 0; y < p.h; y++) memcpy(&rows[(size_t)y * p.w], &p.canvas.px[(size_t)(p.h - 1 - y) * p.w], p.w * 4);
    glBindTexture(GL_TEXTURE_2D, p.tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, p.w, p.h, GL_RGBA, GL_UNSIGNED_BYTE, rows.data());
    glGenerateMipmap(GL_TEXTURE_2D);
}

// PETARI_EDITORLOG: where each control is in the room as drawn, for
// scripted aims (PETARI_XRSIM_AIM).
void logControls(int i) {
    static const bool sLog = getenv("PETARI_EDITORLOG") != nullptr;
    if (!sLog) return;
    static const char* const names[] = {"none", "scope", "minus", "plus", "cycle", "chip", "resume", "up", "down"};
    const Panel& p = sPanels[i];
    for (const HitRect& h : p.hits) {
        float px = (h.x0 + h.x1) * 0.5f, py = (h.y0 + h.y1) * 0.5f;
        xm::Vec3 q = p.centre + p.right * ((px / p.w - 0.5f) * p.widthM) + p.up * ((0.5f - py / p.h) * p.heightM());
        const char* what = h.action == kActScope ? kScopeNames[h.arg] : (h.action >= kActMinus && h.action <= kActChip) ? kRows[h.arg].label : "";
        port_log("vr editor: aim %s %s %s: %.4f,%.4f,%.4f", i == kListPanel ? "list" : "where", names[h.action], what, q.x, q.y, q.z);
    }
}

void panelRefresh(int i) {
    Panel& p = sPanels[i];
    std::string st = panelState(i);
    if (!p.dirty && st == p.state) return;
    if (i == kListPanel) {
        drawList();
    } else {
        drawWhere();
    }
    panelUpload(p);
    // (Logged again whenever the controls move: another scope or scroll.)
    static int sLoggedLayout[kPanelCount] = {-1, -1};
    int layout = sScope * 1000 + sFirstRow;
    if (layout != sLoggedLayout[i]) {
        sLoggedLayout[i] = layout;
        logControls(i);
    }
    p.state = st;
    p.dirty = false;
}

void editorInit() {
    if (sReady) return;
    ui::initFonts();
    sPanels[kListPanel].w = 840;
    sPanels[kListPanel].h = 1500;
    sPanels[kListPanel].widthM = 0.52f;
    sPanels[kListPanel].yawDeg = 42.0f;
    sPanels[kListPanel].drop = 0.12f;
    sPanels[kWherePanel].w = 640;
    sPanels[kWherePanel].h = 760;
    sPanels[kWherePanel].widthM = 0.40f;
    sPanels[kWherePanel].yawDeg = -42.0f;
    sPanels[kWherePanel].drop = 0.12f;
    for (Panel& p : sPanels) {
        p.canvas.init(p.w, p.h);
        glGenTextures(1, &p.tex);
        glBindTexture(GL_TEXTURE_2D, p.tex);
        int levels = 1 + (int)floorf(log2f((float)(p.w > p.h ? p.w : p.h)));
        glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, p.w, p.h);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    sReady = true;
}

void editorAct(int panel, int action, int arg, bool repeat) {
    static const char* const names[] = {"nothing", "scope", "-", "+", "cycle", "chip", "resume", "scroll up", "scroll down"};
    if (!repeat) {
        port_log("vr editor: click on %s %s", names[action],
                 action == kActScope ? kScopeNames[arg] : (action >= kActMinus && action <= kActChip) ? kRows[arg].label : "");
    }
    // (A value step waits for the last change to come back from the game.)
    bool change = action == kActMinus || action == kActPlus || action == kActCycle || action == kActChip;
    if (change && sWriteInFlight) return;
    switch (action) {
    case kActScope:
        sScope = arg;
        sFirstRow = 0;
        port_log("vr editor: edit for %s", kScopeNames[arg]);
        break;
    case kActMinus: stepRow(arg, -1); break;
    case kActPlus: stepRow(arg, 1); break;
    case kActCycle:
        if (!repeat) stepRow(arg, 1);
        break;
    case kActChip:
        if (!repeat) clearRow(arg);
        break;
    case kActResume:
        if (!repeat) vr::editorSetOpen(false);
        break;
    case kActScrollUp: sFirstRow--; break;
    case kActScrollDown:
        if (sMoreBelow) sFirstRow++;
        break;
    default: break;
    }
    for (Panel& p : sPanels) p.dirty = true;
}
}  // namespace

namespace vr {

bool editorOpen() { return sOpen.load() != 0; }

void editorSetOpen(bool open) {
    if (open == editorOpen()) return;
    if (open) {
        editorInit();
        sOpenHead = sHeadPos;
        sOpenForward = sHeadForward;
        placePanels();
        sCtxValid = port_vr_get_context(&sCtx) != 0;
        sScope = bestScope();
        sFirstRow = 0;
        for (Panel& p : sPanels) p.dirty = true;
    }
    sOpen.store(open ? 1 : 0);
    port_log("vr editor: %s", open ? "opened, the game held still" : "closed, the game goes on");
    if (open) port_test_mark("editor", nullptr);  // (tests time their aims from it: "editor+0.5")
}

void editorHead(xm::Vec3 position, xm::Vec3 forward) {
    sHeadPos = position;
    sHeadForward = forward;
}

float editorPointer(xm::Vec3 origin, xm::Vec3 dir, bool clickDown) {
    int64_t now = port_host_time_ns();
    float dt = sLastNs ? fminf(0.1f, (now - sLastNs) / 1e9f) : 0.0f;
    sLastNs = now;
    bool open = editorOpen();
    sAlpha = open ? fminf(1.0f, sAlpha + dt / 0.15f) : fmaxf(0.0f, sAlpha - dt / 0.12f);
    if (!open || !sReady) {
        sOwnsClick = false;
        sPressPanel = -1;
        sClickWas = clickDown;
        sPointerPanel = -1;
        return 0.0f;
    }
    sCtxValid = port_vr_get_context(&sCtx) != 0;
    if (!scopeLive(sScope)) sScope = bestScope();
    if (sWriteInFlight && (sCtx.tweaksVersion != sWriteVersion || now - sWriteNs > 1000000000)) sWriteInFlight = false;
    // The panel the ray meets first.
    float bestT = 0.0f;
    int best = -1;
    float bx = 0.0f, by = 0.0f;
    for (int i = 0; i < kPanelCount; i++) {
        Panel& p = sPanels[i];
        float dn = xm::dot(dir, p.normal);
        if (dn > -1e-4f) continue;
        float t = xm::dot(p.centre - origin, p.normal) / dn;
        xm::Vec3 q = origin + dir * t - p.centre;
        float u = xm::dot(q, p.right) / p.widthM + 0.5f, v = xm::dot(q, p.up) / p.heightM() + 0.5f;
        if (t > 0.0f && u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f && (best < 0 || t < bestT)) {
            best = i;
            bestT = t;
            bx = u * p.w;
            by = (1.0f - v) * p.h;
        }
    }
    sPointerPanel = best;
    sPointerPx = bx;
    sPointerPy = by;
    int action = kActNone, arg = 0;
    if (best >= 0) {
        for (const HitRect& h : sPanels[best].hits) {
            if (bx >= h.x0 && bx <= h.x1 && by >= h.y0 && by <= h.y1) {
                action = h.action;
                arg = h.arg;
            }
        }
    }
    if (best != sHoverPanel || action != sHoverAction || arg != sHoverArg) {
        sHoverPanel = action != kActNone ? best : -1;
        sHoverAction = action;
        sHoverArg = arg;
    }
    if (clickDown && !sClickWas && best >= 0) {
        sOwnsClick = true;
        sPressPanel = best;
        sPressAction = action;
        sPressArg = arg;
        sPressNs = sRepeatNs = now;
        if (action != kActNone) editorAct(best, action, arg, false);
    }
    if (sOwnsClick && clickDown && (sPressAction == kActMinus || sPressAction == kActPlus) && sHoverAction == sPressAction &&
        sHoverArg == sPressArg && now - sPressNs > 450000000 && now - sRepeatNs > 130000000) {
        sRepeatNs = now;
        editorAct(sPressPanel, sPressAction, sPressArg, true);
    }
    if (!clickDown) {
        sOwnsClick = false;
        sPressPanel = -1;
        sPressAction = kActNone;
    }
    sClickWas = clickDown;
    return best >= 0 ? bestT : 0.0f;
}

bool editorPointerOnPanel() { return editorOpen() && sPointerPanel >= 0; }

void editorGrab(bool squeezed, xm::Vec3 position, xm::Quat orientation, float stickY) {
    int64_t now = port_host_time_ns();
    float dt = sGrab.lastNs ? fminf(0.1f, (now - sGrab.lastNs) / 1e9f) : 0.0f;
    sGrab.lastNs = now;
    if (sGrab.showing && !sGrab.held && !sWriteInFlight) sGrab.showing = false;  // the game has them
    // (Not at Everywhere: these are a place's own.)
    bool can = editorOpen() && sReady && sScope != kEverywhere && sCtxValid;
    if (sGrab.held && (!squeezed || !can)) {
        endGrab();
        return;
    }
    if (!can) return;
    if (squeezed && !sGrab.held && sPointerPanel < 0 && !sWriteInFlight) {
        sGrab.held = sGrab.showing = true;
        sGrab.from = position;
        sGrab.fromYaw = handYaw(orientation);
        sGrab.base[0] = sGrab.offset[0] = rowValue(kRowSide);
        sGrab.base[1] = sGrab.offset[1] = rowValue(kRowUp);
        sGrab.base[2] = sGrab.offset[2] = rowValue(kRowNear);
        sGrab.baseTurn = sGrab.turn = rowValue(kRowTurn);
        sGrab.baseZoom = sGrab.zoom = rowValue(kRowDistance);
        port_log("vr editor: grab for %s", kScopeNames[sScope]);
    }
    if (!sGrab.held) return;
    // The hand's move, in metres at world size 1 (the offset's), the
    // world turned the way the hand turns, the stick pushed up zooming in.
    float worldSize = globalValue("diorama_scale") * (sCtx.worldScale > 0.0f ? sCtx.worldScale : 1.0f);
    xm::Vec3 d = (position - sGrab.from) * (1.0f / fmaxf(worldSize, 0.05f));
    sGrab.offset[0] = sGrab.base[0] + d.x;
    sGrab.offset[1] = sGrab.base[1] + d.y;
    sGrab.offset[2] = sGrab.base[2] + d.z;
    float twist = handYaw(orientation) - sGrab.fromYaw;
    while (twist > 180.0f) twist -= 360.0f;
    while (twist < -180.0f) twist += 360.0f;
    sGrab.turn = sGrab.baseTurn - twist;
    if (fabsf(stickY) > 0.2f) sGrab.zoom = fminf(4.0f, fmaxf(0.2f, sGrab.zoom * expf(-stickY * dt * 0.8f)));
}

bool editorPreview(float offset[3], float* turnDeg, float* zoom) {
    if (!sGrab.showing) return false;
    memcpy(offset, sGrab.offset, sizeof(sGrab.offset));
    *turnDeg = sGrab.turn;
    *zoom = sGrab.zoom;
    return true;
}

void editorScroll(int dir) {
    if (!editorOpen() || sPointerPanel != kListPanel) return;
    editorAct(kListPanel, dir < 0 ? kActScrollUp : kActScrollDown, 0, false);
}

void editorLayerSize(int which, int* width, int* height) {
    editorInit();
    *width = sPanels[which].w;
    *height = sPanels[which].h;
}

UiLayer editorLayer(int which) {
    UiLayer l;
    if (!sReady) return l;
    const Panel& p = sPanels[which];
    l.visible = sAlpha > 0.0f;
    l.changed = l.visible;
    xm::Mat4 basis = xm::Mat4::identity();
    xm::Vec3 axes[3] = {p.right, p.up, p.normal};
    for (int c = 0; c < 3; c++) {
        basis.at(0, c) = axes[c].x;
        basis.at(1, c) = axes[c].y;
        basis.at(2, c) = axes[c].z;
    }
    l.orientation = xm::quatFromMatrix(basis);
    l.position = p.centre;
    l.width = p.widthM;
    l.height = p.heightM();
    return l;
}

void editorDrawLayer(int which) {
    if (!sReady) return;
    panelRefresh(which);
    drawOverlayQuad(sPanels[which].tex, xm::scale(2.0f), sAlpha);
    if (sPointerPanel == which) {
        const Panel& p = sPanels[which];
        const float r = 13.0f;
        drawReticle2d(sPointerPx / p.w * 2.0f - 1.0f, 1.0f - sPointerPy / p.h * 2.0f, r / p.w * 2.0f, r / p.h * 2.0f);
    }
}

void editorDraw(const xm::Mat4& viewProj) {
    if (!sReady || sAlpha <= 0.0f) return;
    for (int i = 0; i < kPanelCount; i++) {
        Panel& p = sPanels[i];
        panelRefresh(i);
        xm::Mat4 m = xm::Mat4::identity();
        xm::Vec3 axes[3] = {p.right * p.widthM, p.up * p.heightM(), p.normal};
        for (int c = 0; c < 3; c++) {
            m.at(0, c) = axes[c].x;
            m.at(1, c) = axes[c].y;
            m.at(2, c) = axes[c].z;
        }
        m.at(0, 3) = p.centre.x;
        m.at(1, 3) = p.centre.y;
        m.at(2, 3) = p.centre.z;
        drawOverlayQuad(p.tex, viewProj * m, sAlpha);
    }
}

}  // namespace vr

#else  // no developer tooling: no editor

namespace vr {
bool editorOpen() { return false; }
void editorSetOpen(bool) {}
void editorHead(xm::Vec3, xm::Vec3) {}
float editorPointer(xm::Vec3, xm::Vec3, bool) { return 0.0f; }
bool editorPointerOnPanel() { return false; }
void editorScroll(int) {}
void editorGrab(bool, xm::Vec3, xm::Quat, float) {}
bool editorPreview(float*, float*, float*) { return false; }
void editorLayerSize(int, int* width, int* height) { *width = *height = 16; }
UiLayer editorLayer(int) { return UiLayer(); }
void editorDrawLayer(int) {}
void editorDraw(const xm::Mat4&) {}
}  // namespace vr

#endif
