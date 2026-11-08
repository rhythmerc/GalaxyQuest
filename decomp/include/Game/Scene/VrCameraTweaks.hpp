#pragma once

// The VR camera tweaks, parsed from their text (port_vr_tweaks_text; the
// format is in platform/data/vr_camera.txt): which places get which of the
// VR view's camera behaviours (GameScene::draw3D applies them).
#ifdef TARGET_PC
#include <revolution/types.h>

namespace VrTweaks {
    enum Group { kTower, kView, kLevel, kPlanet, kDemo, kZoom, kCutaway, kFlight, kOffset, kTurn, kTilt, kWorld, kGravity, kGroupCount };

    struct Entry {
        char stage[48];
        char zone[48];
        u16 areas[8];
        s32 areaCount;  // 0: any area
        u32 shots[4];   // event cameras' shots (s:<shotId>): only while one of them is on
        s32 shotCount;
        s32 group;
        char behaviour[24];  // as in the table: "level-faces", "tower-off"...
        s32 eye;             // fixed-view: the camera area whose fixed eye it takes (-1: none)
        // planet: the small planet view's settings here (0: the global one):
        // size (of Mario's distance), vantage and centre below (degrees),
        // far and near radius (game units).
        f32 planetSize, planetVantage, planetBelow, planetFar, planetNear;
        // zoom: the VR view's distance here, of the global one (distance=).
        f32 zoomDistance;
        // offset: the VR view moved from where it would be, metres at world
        // size 1 (x= right, y= up, z= towards the player); turn: its facing
        // turned, degrees (yaw=, to the left); tilt: tilted, degrees (deg=,
        // its far side down); world: its size, of the global (scale=).
        f32 offsetX, offsetY, offsetZ, turnYaw, tiltDeg, worldScale;
        bool fromOverlay;  // a line of the overlay (vr_camera.txt beside the settings), not the built-in table
        // fixed-pose: the view held (pose=, 14 numbers: PORT_GX_CAMERA_POSE).
        f32 pose[14];
        s32 poseCount;
    };

    // Parses the text again if it changed (each frame, game thread).
    void update();
    // The entry of `group` for the place (a camera area number, or -1: none),
    // or null: the most specific one (a camera area's over its zone's over a
    // wildcard zone's), the last of those.  It may be one switching the group
    // off ("level-off").
    const Entry* find(s32 group, const char* stage, const char* zone, s32 area, u32 shot = 0);
    // Where `entry` applies: 1 a zone (or any), 2 camera areas, 3 shots (0:
    // none).
    s32 scopeOf(const Entry* entry);
    // An event camera's shot, by its camera chunk's name (FNV-1a), as the
    // tweaks name it (s:%08x).
    u32 shotId(const char* name);
    // Whether `entry` turns its group's behaviour on (not "...-off" or
    // "planet-auto"; for the planet group, check "planet-off" and "planet"
    // themselves).
    bool isOn(const Entry* entry);
}  // namespace VrTweaks
#endif
