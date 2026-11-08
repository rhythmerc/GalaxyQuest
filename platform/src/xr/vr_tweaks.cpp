// The VR camera tweaks' text (port_vr_tweaks_*, compat.h): the built-in
// table compiled in from platform/data/vr_camera.txt, and the overlay the
// Dev tab's inspector writes beside the settings file; where Mario is
// (port_vr_set_context), for the inspector, marks and the log.  The game
// side (GameScene, VrCameraTweaks.cpp) parses the text and applies it.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "port/heap_routing.h"
#include "port/port.h"

namespace {

const char kBuiltIn[] =
#include "vr_camera_default.inc"
    ;

std::string sText;                // the built-in table and the overlay (game thread)
std::atomic<unsigned int> sVersion{0};
std::atomic<int> sOverlayChanged{1};  // written by the inspector: look again now
std::mutex sPathLock;
std::string sOverlayPath;
long long sOverlayStamp = -2;  // the overlay's size and time when last read (-1: none)
long long sLastLook = 0;

std::mutex sContextLock;
PortVrContext sContext;

long long overlayStamp(const std::string& path) {
    struct stat st;
    if (path.empty() || stat(path.c_str(), &st) != 0) return -1;
    return (long long)st.st_mtime * 1000003LL + (long long)st.st_size;
}

std::string overlayPath() {
    std::lock_guard<std::mutex> lock(sPathLock);
    if (const char* env = getenv("PETARI_VRCAMERA")) return env;
    return sOverlayPath;
}

const char* groupOf(const char* behaviour) {
    if (strncmp(behaviour, "tower", 5) == 0) return "tower";
    if (strncmp(behaviour, "fixed-view", 10) == 0 || strncmp(behaviour, "fixed-pose", 10) == 0 || strncmp(behaviour, "view", 4) == 0) return "view";
    if (strncmp(behaviour, "level", 5) == 0) return "level";
    if (strncmp(behaviour, "planet", 6) == 0) return "planet";
    if (strncmp(behaviour, "demo", 4) == 0) return "demo";
    if (strncmp(behaviour, "zoom", 4) == 0) return "zoom";
    if (strncmp(behaviour, "cutaway", 7) == 0) return "cutaway";
    if (strncmp(behaviour, "flight", 6) == 0) return "flight";
    if (strncmp(behaviour, "offset", 6) == 0) return "offset";
    if (strncmp(behaviour, "turn", 4) == 0) return "turn";
    if (strncmp(behaviour, "tilt", 4) == 0) return "tilt";
    if (strncmp(behaviour, "world", 5) == 0) return "world";
    if (strncmp(behaviour, "gravity", 7) == 0) return "gravity";
    return "";
}

}  // namespace

namespace vr {
// The overlay goes beside the settings file (settingsInit).
void setTweaksOverlayDir(const std::string& settingsFile) {
    PortHostAllocScope host;
    std::lock_guard<std::mutex> lock(sPathLock);
    size_t slash = settingsFile.find_last_of('/');
    sOverlayPath = (slash == std::string::npos ? std::string(".") : settingsFile.substr(0, slash)) + "/vr_camera.txt";
    sOverlayChanged.store(1);
}
}  // namespace vr

extern "C" unsigned int port_vr_tweaks_version(void) {
    PortHostAllocScope host;
    long long now = port_host_time_ns();
    bool forced = sOverlayChanged.exchange(0) != 0;
    if (!forced && now - sLastLook < 1000000000LL && sOverlayStamp != -2) return sVersion.load();
    sLastLook = now;
    std::string path = overlayPath();
    long long stamp = overlayStamp(path);
    // (Written here: read again whatever the stamp says.  Two edits in one
    // second of the same size, offset y=0.05 then y=0.10, kept the first.)
    if (!forced && stamp == sOverlayStamp) return sVersion.load();
    sOverlayStamp = stamp;
    sText = kBuiltIn;
    int lines = 0;
    if (FILE* f = stamp >= 0 ? fopen(path.c_str(), "r") : nullptr) {
        sText += "\n# overlay: ";
        sText += path;
        sText += "\n";
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            sText += line;
            if (line[0] != '#' && line[0] != '\n') lines++;
        }
        if (!sText.empty() && sText.back() != '\n') sText += "\n";
        fclose(f);
    }
    unsigned int v = sVersion.fetch_add(1) + 1;
    port_log("vr tweaks: built-in table and %d overlay lines (%s)", lines, stamp >= 0 ? path.c_str() : "no overlay");
    return v;
}

extern "C" const char* port_vr_tweaks_text(void) { return sText.c_str(); }

extern "C" void port_vr_set_context(const PortVrContext* context) {
    std::lock_guard<std::mutex> lock(sContextLock);
    sContext = *context;
}

extern "C" int port_vr_get_context(PortVrContext* out) {
    std::lock_guard<std::mutex> lock(sContextLock);
    *out = sContext;
    return sContext.valid;
}

extern "C" void port_vr_context_text(char* out, int size) {
    PortVrContext c;
    if (!port_vr_get_context(&c)) {
        snprintf(out, size, "(no stage)");
        return;
    }
    char area[16] = "-";
    if (c.area >= 0) snprintf(area, sizeof(area), "c:%04x", c.area);
    char tweaks[96] = "";
    const char* applied[] = {c.tower, c.view, c.level, c.planet, c.demo, c.zoom, c.cutaway, c.flight};
    for (const char* a : applied) {
        if (!a[0]) continue;
        size_t n = strlen(tweaks);
        snprintf(tweaks + n, sizeof(tweaks) - n, "%s%s", n ? ", " : "", a);
    }
    char planet[32] = "";
    if (c.planetRadius > 0.0f) snprintf(planet, sizeof(planet), ", small planet r %.0f", c.planetRadius);
    snprintf(out, size, "%s / %s / %s; camera %s %s (%s); %s gravity%s; tweaks: %s", c.stage, c.zone, area, c.cameraArea, c.cameraType, c.cameraZone,
             c.gravity, planet, tweaks[0] ? tweaks : "none");
}

namespace {
// The overlay's line for place `key` ("stage zone areas") and `group`
// replaced by `line` (null: removed), the rest kept as they are.
void writeOverlay(const char* key, const char* group, const char* line) {
    std::string path = overlayPath();
    if (path.empty()) {
        port_log("vr tweak: no overlay file (no settings file): %s %s", key, line ? line : "(cleared)");
        return;
    }
    std::vector<std::string> keep;
    bool removed = false;
    if (FILE* f = fopen(path.c_str(), "r")) {
        char l[512];
        while (fgets(l, sizeof(l), f)) {
            std::string s(l);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            char st[64] = "", zo[64] = "", ar[96] = "", be[32] = "";
            if (!s.empty() && s[0] != '#' && sscanf(s.c_str(), "%63s %63s %95s %31s", st, zo, ar, be) == 4) {
                char k[256];
                snprintf(k, sizeof(k), "%s %s %s", st, zo, ar);
                if (strcmp(k, key) == 0 && strcmp(groupOf(be), group) == 0) {  // replaced
                    removed = true;
                    continue;
                }
            }
            keep.push_back(s);
        }
        fclose(f);
    } else {
        keep.push_back("# GalaxyQuest VR camera tweaks written by the camera editor and inspector");
        keep.push_back("# (see platform/data/vr_camera.txt for the format); copy lines worth keeping there.");
    }
    if (!line && !removed) return;
    if (line) keep.push_back(line);
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) {
        port_log("vr tweak: cannot write %s", tmp.c_str());
        return;
    }
    for (const std::string& s : keep) fprintf(f, "%s\n", s.c_str());
    bool ok = fclose(f) == 0;
    if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
        port_log("vr tweak: cannot write %s", path.c_str());
        return;
    }
    sOverlayChanged.store(1);
    if (line) {
        port_log("vr tweak: %s", line);
    } else {
        port_log("vr tweak: %s %s cleared", key, group);
    }
}

// The place a tweak of `group` goes to at `scope` (PORT_VR_SCOPE_*): a
// tower's is the game camera's own area, the others' Mario's.  False if
// there is none (no camera area there).
bool placeKey(const PortVrContext& c, const char* group, int scope, char* key, size_t size) {
    bool tower = strcmp(group, "tower") == 0;
    const char* zone = tower ? c.cameraZone : c.zone;
    if (scope == PORT_VR_SCOPE_DEFAULT) {
        // As the inspector always did: a tower's camera area, a fixed view's
        // and seeing through Mario's, the others his zone.
        if (tower || strcmp(group, "view") == 0 || (strcmp(group, "cutaway") == 0 && c.area >= 0)) {
            scope = PORT_VR_SCOPE_AREA;
        } else {
            scope = PORT_VR_SCOPE_ZONE;
        }
    }
    if (scope == PORT_VR_SCOPE_ZONE) {
        snprintf(key, size, "%s %s -", c.stage, zone);
        return strcmp(zone, "-") != 0;
    }
    if (scope == PORT_VR_SCOPE_SHOT) {
        // An event camera's shot, wherever Mario is (in this stage).
        snprintf(key, size, "%s * s:%08x", c.stage, c.shot);
        return c.shot != 0;
    }
    if (tower) {
        snprintf(key, size, "%s %s %s", c.stage, zone, c.cameraArea);
        return strcmp(c.cameraArea, "-") != 0;
    }
    if (c.area < 0) return false;
    snprintf(key, size, "%s %s c:%04x", c.stage, zone, c.area);
    return true;
}
}  // namespace

extern "C" int port_vr_tweak_at(int scope, const char* behaviour) {
    PortHostAllocScope host;
    PortVrContext c;
    if (!port_vr_get_context(&c)) return 0;
    const char* group = groupOf(behaviour);
    char key[160];
    if (!group[0] || !placeKey(c, group, scope, key, sizeof(key))) return 0;
    char line[256];
    if (strcmp(behaviour, "fixed-view") == 0) {
        if (c.area < 0) return 0;
        snprintf(line, sizeof(line), "%s fixed-view eye=c:%04x", key, c.area);
    } else {
        snprintf(line, sizeof(line), "%s %s", key, behaviour);
    }
    writeOverlay(key, group, line);
    return 1;
}

extern "C" int port_vr_tweak_clear(int scope, const char* group) {
    PortHostAllocScope host;
    PortVrContext c;
    if (!port_vr_get_context(&c)) return 0;
    char key[160];
    if (!placeKey(c, groupOf(group), scope, key, sizeof(key))) return 0;
    writeOverlay(key, groupOf(group), nullptr);
    return 1;
}

extern "C" void port_vr_tweak_here(const char* behaviour) { port_vr_tweak_at(PORT_VR_SCOPE_DEFAULT, behaviour); }
