#pragma once

// The VR camera tweaks, parsed from their text (port_vr_tweaks_text; the
// format is in platform/data/vr_camera.txt): which places get which of the
// diorama's camera behaviours (GameScene::draw3D applies them).
#ifdef TARGET_PC
#include <revolution/types.h>

namespace VrTweaks {
    enum Group { kTower, kView, kLevel, kPlanet, kDemo, kZoom, kCutaway, kFlight };

    struct Entry {
        char stage[48];
        char zone[48];
        u16 areas[8];
        s32 areaCount;  // 0: any area
        s32 group;
        char behaviour[24];  // as in the table: "level-faces", "tower-off"...
        s32 eye;             // fixed-view: the camera area whose fixed eye it takes (-1: none)
        // planet: the small planet view's settings here (0: the global one):
        // size (of Mario's distance), vantage and centre below (degrees),
        // far and near radius (game units).
        f32 planetSize, planetVantage, planetBelow, planetFar, planetNear;
        // zoom: the diorama's distance here, of the global one (distance=).
        f32 zoomDistance;
    };

    // Parses the text again if it changed (each frame, game thread).
    void update();
    // The last entry of `group` for the place (a camera area number, or -1:
    // none), or null.  It may be one switching the group off ("level-off").
    const Entry* find(s32 group, const char* stage, const char* zone, s32 area);
    // Whether `entry` turns its group's behaviour on (not "...-off" or
    // "planet-auto"; for the planet group, check "planet-off" and "planet"
    // themselves).
    bool isOn(const Entry* entry);
}  // namespace VrTweaks
#endif
