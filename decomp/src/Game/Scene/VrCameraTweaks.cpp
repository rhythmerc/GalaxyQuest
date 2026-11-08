#include "Game/Scene/VrCameraTweaks.hpp"

#ifdef TARGET_PC
#include <stdlib.h>
#include <string.h>

namespace {
    const s32 kMaxEntries = 256;
    VrTweaks::Entry sEntries[kMaxEntries];
    s32 sCount = 0;
    u32 sVersion = 0;

    s32 groupOf(const char* behaviour) {
        if (strncmp(behaviour, "tower", 5) == 0) return VrTweaks::kTower;
        if (strncmp(behaviour, "fixed-view", 10) == 0 || strncmp(behaviour, "fixed-pose", 10) == 0 || strncmp(behaviour, "view", 4) == 0) {
            return VrTweaks::kView;
        }
        if (strncmp(behaviour, "level", 5) == 0) return VrTweaks::kLevel;
        if (strncmp(behaviour, "planet", 6) == 0) return VrTweaks::kPlanet;
        if (strncmp(behaviour, "demo", 4) == 0) return VrTweaks::kDemo;
        if (strncmp(behaviour, "zoom", 4) == 0) return VrTweaks::kZoom;
        if (strncmp(behaviour, "cutaway", 7) == 0) return VrTweaks::kCutaway;
        if (strncmp(behaviour, "flight", 6) == 0) return VrTweaks::kFlight;
        if (strncmp(behaviour, "offset", 6) == 0) return VrTweaks::kOffset;
        if (strncmp(behaviour, "turn", 4) == 0) return VrTweaks::kTurn;
        if (strncmp(behaviour, "tilt", 4) == 0) return VrTweaks::kTilt;
        if (strncmp(behaviour, "world", 5) == 0) return VrTweaks::kWorld;
        if (strncmp(behaviour, "gravity", 7) == 0) return VrTweaks::kGravity;
        return -1;
    }

    // "c:000a" (or "000a"): the camera area's number; -1 if it isn't one.
    s32 areaNumber(const char* text) {
        if (text[0] == 'c' && text[1] == ':') text += 2;
        char* end = nullptr;
        long n = strtol(text, &end, 16);
        return end != text ? (s32)n : -1;
    }

    // The next whitespace-separated word of `line` into `out`.
    const char* word(const char* line, char* out, s32 size) {
        while (*line == ' ' || *line == '\t') line++;
        s32 n = 0;
        while (*line && *line != ' ' && *line != '\t' && *line != '\n' && *line != '\r') {
            if (n < size - 1) out[n++] = *line;
            line++;
        }
        out[n] = 0;
        return line;
    }

    void parse(const char* text) {
        sCount = 0;
        s32 lineNo = 0;
        bool overlay = false;  // past the "# overlay:" line (port_vr_tweaks_version)
        while (text && *text) {
            const char* end = strchr(text, '\n');
            s32 len = end ? (s32)(end - text) : (s32)strlen(text);
            char line[512];
            if (len > (s32)sizeof(line) - 1) len = sizeof(line) - 1;
            memcpy(line, text, len);
            line[len] = 0;
            text = end ? end + 1 : nullptr;
            lineNo++;
            if (strncmp(line, "# overlay:", 10) == 0) overlay = true;
            char* hash = strchr(line, '#');
            if (hash) *hash = 0;
            char stage[48], zone[48], areas[128], behaviour[24];
            const char* p = word(line, stage, sizeof(stage));
            if (!stage[0]) continue;
            p = word(p, zone, sizeof(zone));
            p = word(p, areas, sizeof(areas));
            p = word(p, behaviour, sizeof(behaviour));
            s32 group = groupOf(behaviour);
            if (!zone[0] || !areas[0] || group < 0 || sCount >= kMaxEntries) {
                port_log("vr tweaks: line %d not understood: %s", lineNo, line);
                continue;
            }
            VrTweaks::Entry& e = sEntries[sCount++];
            memset(&e, 0, sizeof(e));
            strcpy(e.stage, stage);
            strcpy(e.zone, zone);
            strcpy(e.behaviour, behaviour);
            e.group = group;
            e.eye = -1;
            e.fromOverlay = overlay;
            if (strcmp(areas, "-") != 0) {
                char* save = areas;
                while (save && *save && e.areaCount < 8) {
                    char* comma = strchr(save, ',');
                    if (comma) *comma = 0;
                    if (save[0] == 's' && save[1] == ':') {
                        if (e.shotCount < 4) e.shots[e.shotCount++] = (u32)strtoul(save + 2, nullptr, 16);
                    } else {
                        s32 n = areaNumber(save);
                        if (n >= 0) e.areas[e.areaCount++] = (u16)n;
                    }
                    save = comma ? comma + 1 : nullptr;
                }
            }
            // key=value parameters.
            char param[256];  // (a pose is 14 numbers)
            for (p = word(p, param, sizeof(param)); param[0]; p = word(p, param, sizeof(param))) {
                if (strncmp(param, "eye=", 4) == 0) e.eye = areaNumber(param + 4);
                if (strncmp(param, "size=", 5) == 0) e.planetSize = (f32)atof(param + 5);
                if (strncmp(param, "vantage=", 8) == 0) e.planetVantage = (f32)atof(param + 8);
                if (strncmp(param, "below=", 6) == 0) e.planetBelow = (f32)atof(param + 6);
                if (strncmp(param, "far=", 4) == 0) e.planetFar = (f32)atof(param + 4);
                if (strncmp(param, "near=", 5) == 0) e.planetNear = (f32)atof(param + 5);
                if (strncmp(param, "distance=", 9) == 0) e.zoomDistance = (f32)atof(param + 9);
                if (strncmp(param, "x=", 2) == 0) e.offsetX = (f32)atof(param + 2);
                if (strncmp(param, "y=", 2) == 0) e.offsetY = (f32)atof(param + 2);
                if (strncmp(param, "z=", 2) == 0) e.offsetZ = (f32)atof(param + 2);
                if (strncmp(param, "yaw=", 4) == 0) e.turnYaw = (f32)atof(param + 4);
                if (strncmp(param, "deg=", 4) == 0) e.tiltDeg = (f32)atof(param + 4);
                if (strncmp(param, "scale=", 6) == 0) e.worldScale = (f32)atof(param + 6);
                if (strncmp(param, "pose=", 5) == 0) {
                    const char* q = param + 5;
                    while (*q && e.poseCount < 14) {
                        char* next = nullptr;
                        e.pose[e.poseCount++] = (f32)strtod(q, &next);
                        if (next == q) break;
                        q = *next == ',' ? next + 1 : next;
                    }
                }
            }
            if (e.group == VrTweaks::kView && strcmp(e.behaviour, "fixed-view") == 0 && e.eye < 0) {
                e.eye = e.areaCount > 0 ? e.areas[0] : -1;
            }
        }
        port_log("vr tweaks: %d entries", sCount);
    }
}  // namespace

namespace VrTweaks {
    void update() {
        u32 v = port_vr_tweaks_version();
        if (v != sVersion) {
            sVersion = v;
            parse(port_vr_tweaks_text());
        }
    }

    u32 shotId(const char* name) {
        u32 h = 2166136261u;
        for (const unsigned char* p = (const unsigned char*)(name != nullptr ? name : ""); *p; p++) h = (h ^ *p) * 16777619u;
        return h != 0 ? h : 1;
    }

    const Entry* find(s32 group, const char* stage, const char* zone, s32 area, u32 shot) {
        const Entry* found = nullptr;
        s32 best = -1;
        for (s32 i = 0; i < sCount; i++) {
            const Entry& e = sEntries[i];
            if (e.group != group) continue;
            if (strcmp(e.stage, "*") != 0 && (stage == nullptr || strcmp(e.stage, stage) != 0)) continue;
            if (strcmp(e.zone, "*") != 0 && (zone == nullptr || strcmp(e.zone, zone) != 0)) continue;
            if (e.areaCount > 0) {
                bool in = false;
                for (s32 k = 0; k < e.areaCount; k++) in = in || e.areas[k] == area;
                if (!in) continue;
            }
            if (e.shotCount > 0) {
                bool in = false;
                for (s32 k = 0; k < e.shotCount; k++) in = in || (shot != 0 && e.shots[k] == shot);
                if (!in) continue;
            }
            // The most specific wins, then the last: a shot's line over a
            // camera area's over its zone's (whichever file or order), a
            // zone's over "*".
            s32 specific = (e.shotCount > 0 ? 4 : 0) + (e.areaCount > 0 ? 2 : 0) + (strcmp(e.zone, "*") != 0 ? 1 : 0);
            if (specific >= best) {
                best = specific;
                found = &e;
            }
        }
        return found;
    }

    s32 scopeOf(const Entry* entry) { return entry == nullptr ? 0 : entry->shotCount > 0 ? 3 : entry->areaCount > 0 ? 2 : 1; }

    bool isOn(const Entry* entry) {
        if (entry == nullptr) return false;
        size_t n = strlen(entry->behaviour);
        return !(n > 4 && strcmp(entry->behaviour + n - 4, "-off") == 0) && strcmp(entry->behaviour, "planet-auto") != 0 &&
               strcmp(entry->behaviour, "cutaway-auto") != 0 && strcmp(entry->behaviour, "flight-auto") != 0;
    }
}  // namespace VrTweaks
#endif
