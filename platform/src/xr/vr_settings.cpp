// The VR settings panel: a small panel beside the game's pause menu, drawn by
// the VR layer and worked with the pointer (aim the right controller, press
// A or the trigger).  It holds the settings of petari_vr.ini, on four tabs:
// the giant screen (its distance and tilt, the room around it, its
// stereoscopic 3D), the diorama (where Mario stands, the view's tilt, how
// the world follows him), the picture
// (SpaceWarp, anti-aliasing, the render resolution, the
// display's refresh rate) and the game (its language, the camera's turns,
// spinning with a shake, skipping cutscenes).  A change applies at once
// (the paused scene behind the menu moves), except the two that are read at
// the start (the language, the clock levels), and the settings file is
// updated when the menu closes:
// only the lines of the settings changed here, so the others keep following
// the defaults.  In the headset the panel goes out as a compositor layer of
// its own (vr::uiLayer), sharp whatever the eye images' size.
//
// The panel is drawn on the CPU into a texture whenever something on it
// changes: rounded shapes with anti-aliased edges and text from the baked
// glyph atlas (ui_canvas.h).
#include <GLES3/gl32.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "../gx/gl_renderer.h"
#include "port/heap_routing.h"
#include "port/port.h"
#include "port/replay.h"
#include "ui_canvas.h"
#include "vr_renderer.h"

namespace {

using ui::Canvas;
using ui::Color;
using ui::kFontLarge;
using ui::kFontSmall;
using ui::rgb;

// ---------------------------------------------------------------------------
// The settings on the panel
// ---------------------------------------------------------------------------
enum Kind {
    kSwitch,   // on / off
    kStepper,  // - value +
    kSlider,   // - track +, the value above (two rows high)
    kInfo,     // the label and the hint only (the inspector's readouts)
};

struct Item {
    const char* key;    // the setting (vr::findSetting), and its line in the file
    const char* label;
    const char* hint;
    Kind kind;
    float min, max, step;  // what the panel offers (within the setting's own range)
    const char* format;    // of the value
    // Optional.  enabled: the setting has an effect as things are (dimmed
    // otherwise; it still works).  hintNow: a hint that depends on the state.
    // options: the values to step through, instead of min, max and step.
    // valueText: the value's text, instead of the format.  get, set and
    // fileText: a setting that is no number in the file (the language).
    // swatch: a colour shown in the row, beside the value (sRGB 0..255).
    bool (*enabled)();
    void (*hintNow)(char* out, size_t size);
    int (*options)(float* out, int max);
    void (*valueText)(float value, char* out, size_t size);
    float (*get)();
    void (*set)(float value);
    void (*fileText)(char* out, size_t size);
    Color (*swatch)();
};

bool setting(const char* key) {
    const vr::Setting* s = vr::findSetting(key);
    return s && s->get() != 0.0f;
}
bool giantOn() { return setting("giant_screen"); }
bool stereoOn() { return giantOn() && setting("stereo_screen"); }
bool passthroughUsable() { return giantOn() && vr::passthroughAvailable(); }
bool severalLanguages() { return port_language_count() > 1; }

void hintScreenOnly(char* out, size_t size, const char* hint) { snprintf(out, size, "%s", giantOn() ? hint : "Only on the giant screen"); }
void hintPassthrough(char* out, size_t size) {
    if (!vr::passthroughAvailable()) {
        snprintf(out, size, "Not available on this headset");
    } else {
        hintScreenOnly(out, size, "Your room around the screen");
    }
}
void hintStereo(char* out, size_t size) { hintScreenOnly(out, size, "A picture for each eye"); }
void hintDiorama(char* out, size_t size) { snprintf(out, size, "%s", giantOn() ? "Used while the giant screen is off" : "How far away Mario stands, at world size 1.0"); }
void hintScreenTilt(char* out, size_t size) { hintScreenOnly(out, size, "Lift it all to look up or lie back"); }
void hintDioramaTilt(char* out, size_t size) {
    snprintf(out, size, "%s", giantOn() ? "Used while the giant screen is off" : "Lift it all to look ahead, not down");
}
void hintScale(char* out, size_t size) {
    if (giantOn()) {
        snprintf(out, size, "The screen's picture is at %.2f now", roundf(vr::screenPictureScale() * 100.0f) / 100.0f);
    } else {
        snprintf(out, size, "Now %.2f; 1.00 is Meta's standard", roundf(vr::renderScale() * 100.0f) / 100.0f);
    }
}
void hintInvert(char* out, size_t size) {
    snprintf(out, size, "%s", setting("invert_camera") ? "Stick right turns the view right" : "Stick right moves the camera right");
}
void hintLanguage(char* out, size_t size) {
    int running = port_language_running();
    if (!severalLanguages()) {
        snprintf(out, size, "The only one on this disc");
    } else if (running >= 0 && running != port_language_wanted()) {
        snprintf(out, size, "Restart the game to change it");
    } else {
        snprintf(out, size, "The game's texts");
    }
}

int refreshOptions(float* out, int max) {
    int n = vr::refreshRates(out, max);
    if (n == 0) {
        const float usual[] = {72.0f, 90.0f, 120.0f};
        for (float r : usual) {
            if (n < max) out[n++] = r;
        }
    }
    return n;
}

int languageOptions(float* out, int max) {
    int n = port_language_count();
    n = n < max ? n : max;
    for (int i = 0; i < n; i++) out[i] = (float)i;
    return n;
}
void languageText(float value, char* out, size_t size) {
    snprintf(out, size, "%s", port_language_name((int)lroundf(value)));
    out[0] = (char)toupper((unsigned char)out[0]);
}
float languageGet() { return (float)port_language_wanted(); }
void languageSet(float value) { port_language_set(port_language_name((int)lroundf(value))); }
void languageFile(char* out, size_t size) { snprintf(out, size, "%s", port_language_name(port_language_wanted())); }

void controllerStyleText(float value, char* out, size_t size) {
    int v = (int)lroundf(value);
    snprintf(out, size, "%s", v <= 0 ? "Off" : v == 1 ? "Solid" : "Translucent");
}

void foveationText(float value, char* out, size_t size) {
    int v = (int)lroundf(value);
    snprintf(out, size, "%s", v <= 0 ? "Off" : v == 1 ? "Low" : v == 2 ? "Medium" : "High");
}

void skipText(float value, char* out, size_t size) {
    if (value <= 0.0f) {
        snprintf(out, size, "Off");
    } else {
        snprintf(out, size, "%.2f s", value);
    }
}

void spinStrengthText(float value, char* out, size_t size) { snprintf(out, size, "%.0f%%", value * 100.0f); }

void tiltText(float value, char* out, size_t size) {
    if (fabsf(value) < 0.5f) {
        snprintf(out, size, "Off");
    } else {
        snprintf(out, size, "%.0f deg", value);
    }
}

const Item kScreenItems[] = {
    {"giant_screen", "Giant screen", "Play on a big screen, no diorama", kSwitch},
    {"screen_distance", "Screen distance", "How far away the giant screen is", kSlider, 2.5f, 10.0f, 0.5f, "%.1f m", giantOn},
    {"screen_tilt", "View tilt", nullptr, kStepper, -20.0f, 90.0f, 5.0f, nullptr, giantOn, hintScreenTilt, nullptr, tiltText},
    {"passthrough", "Passthrough", nullptr, kSwitch, 0, 0, 0, nullptr, passthroughUsable, hintPassthrough},
    {"stereo_screen", "Stereoscopic 3D", nullptr, kSwitch, 0, 0, 0, nullptr, giantOn, hintStereo},
    {"stereo_depth", "3D depth", "More brings the world out of the screen", kStepper, 0.25f, 3.0f, 0.25f, "%.2f", stereoOn},
    {"stereo_far", "3D far depth", "How far behind the screen the sky is", kStepper, 0.5f, 1.0f, 0.05f, "%.2f", stereoOn},
    {"stereo_resolution", "3D resolution", "Size of each eye's picture", kStepper, 0.5f, 1.0f, 0.05f, "%.2f", stereoOn},
};
void percentText(float value, char* out, size_t size) { snprintf(out, size, "%.0f%%", value * 100.0f); }
const Item kDioramaItems[] = {
    {"diorama_distance", "Diorama distance", nullptr, kSlider, 0.6f, 4.0f, 0.1f, "%.1f m", nullptr, hintDiorama},
    {"diorama_height", "Height", "Mario below your eyes, at world size 1.0", kStepper, 0.0f, 1.6f, 0.05f, "%.2f m"},
    {"diorama_tilt", "View tilt", nullptr, kStepper, -20.0f, 90.0f, 5.0f, nullptr, nullptr, hintDioramaTilt, nullptr, tiltText},
    {"diorama_scale", "World size", "Mario's distance and height go with it", kStepper, 0.5f, 3.0f, 0.1f, "%.1f"},
    {"cutaway", "See through scenery", "Fade what hides Mario from you", kSwitch},
    // The panel with the menus, pop-ups and the game's HUD (vr_game.cpp).
    {"hud_distance", "Menu distance", "Menus, pop-ups and the HUD; same size", kSlider, 0.6f, 4.0f, 0.1f, "%.1f m"},
    {"hud_size", "Menu size", "Of the menus, pop-ups and the HUD", kSlider, 0.5f, 2.0f, 0.05f, nullptr, nullptr, nullptr, nullptr, percentText},
};
// How the diorama moves with Mario (and what softens it).
const Item kComfortItems[] = {
    {"follow_smoothing", "Follow smoothing", "How gently the world follows Mario", kStepper, 0.0f, 0.5f, 0.02f, "%.2f s"},
    {"turn_smoothing", "Turn smoothing", "How gently it turns with gravity", kStepper, 0.0f, 1.5f, 0.05f, "%.2f s"},
    {"vignette", "Turn vignette", "Darker edges while the world turns", kStepper, 0.0f, 1.0f, 0.1f, "%.1f"},
    {"turn_with_camera", "Turn with the camera", "The world swings with the game camera", kSwitch},
    {"horizon_lock", "Horizon lock", "How far Mario's gravity may tilt before the world levels", kStepper, 0.0f, 60.0f, 5.0f, nullptr, nullptr,
     nullptr, nullptr, tiltText},
    {"relevel_blink", "Level with a blink", "Instead of turning the world smoothly", kSwitch},
    {"relevel_speed", "Levelling speed", "How fast the world turns level", kStepper, 10.0f, 120.0f, 5.0f, "%.0f deg/s"},
    {"small_planet_view", "Small planet view", "Small planets shrink to sit ahead of you", kStepper, 0.0f, 1.0f, 0.25f, "%.2f"},
    {"snap_turn_blink", "Blink on snap turns", "Off: the view turns at the turn speed", kSwitch},
    {"turn_speed", "Turn speed", "Snap turns without a blink, recentring", kStepper, 30.0f, 720.0f, 30.0f, "%.0f deg/s"},
    {"recentre_smooth", "Recentre smoothly up to", "Left grip: behind Mario; past this, a blink", kStepper, 0.0f, 180.0f, 15.0f, "%.0f deg"},
};
const Item kPictureItems[] = {
    {"space_warp", "Smooth motion", "SpaceWarp: 120 frames a second", kSwitch},
    {"foveation", "Foveated rendering", "Less detail at the edges of the view, for speed", kStepper, 0.0f, 3.0f, 1.0f, nullptr, nullptr, nullptr, nullptr,
     foveationText},
    {"msaa", "Anti-aliasing", "2x MSAA: smoother edges", kSwitch},
    {"min_resolution", "Lowest resolution", nullptr, kStepper, 0.5f, 1.25f, 0.05f, "%.2f", nullptr, hintScale},
    {"resolution", "Highest resolution", "Used while the GPU has time to spare", kStepper, 0.5f, 2.0f, 0.05f, "%.2f"},
    {"refresh_rate", "Refresh rate", "120 fits the game's 60 frames a second", kStepper, 0, 0, 0, "%.0f Hz", nullptr, nullptr, refreshOptions},
    {"high_clocks", "High clocks", "Faster CPU and GPU; from the next start", kSwitch},
    {"dev_symmetric_fov", "Same view both eyes", "Symmetric projection; from the next start", kSwitch},
    {"dev_visibility_mask", "Visibility mask", "Nothing drawn where the lenses hide", kSwitch},
};
const Item kGameItems[] = {
    {"language", "Language", nullptr, kStepper, 0, 0, 0, nullptr, severalLanguages, hintLanguage, languageOptions, languageText, languageGet,
     languageSet, languageFile},
    {"invert_camera", "Invert camera", nullptr, kSwitch, 0, 0, 0, nullptr, nullptr, hintInvert},
    {"controllers", "Controllers", "Your controllers in your hands", kStepper, 0.0f, 2.0f, 1.0f, nullptr, nullptr, nullptr, nullptr, controllerStyleText},
    {"spin_shake_strength", "Spin shake strength", "Lower needs a gentler shake", kSlider, 0.2f, 1.6f, 0.1f, nullptr, nullptr, nullptr, nullptr,
     spinStrengthText},
    {"skip_hold", "Hold A to skip", "Cutscenes and dialogues", kStepper, 0.0f, 3.0f, 0.25f, nullptr, nullptr, nullptr, nullptr, skipText},
    {"record_replays", "Record replays", "Your last 10 sessions; from the next start", kSwitch},
};
// Developer switches: ways the eyes' render pass is kept whole, to compare.
bool fetchUsable() { return gpu::shadowFetchSupported(); }
void hintFetch(char* out, size_t size) {
    snprintf(out, size, "%s", fetchUsable() ? "Reads the frame instead of a copy of it" : "Not supported by this GPU");
}
// The pointer's colour: its hue, saturation and brightness, used while
// "Pointer colour" is on (dev_pointer_*, see pointerColor in vr_game.cpp).
bool pointerTinted() { return setting("dev_pointer_tint"); }
Color pointerSwatch() {
    auto value = [](const char* key) {
        const vr::Setting* s = vr::findSetting(key);
        return s ? s->get() : 0.0f;
    };
    float c[3];
    vr::hsvColor(value("dev_pointer_hue"), value("dev_pointer_saturation"), value("dev_pointer_brightness"), c);
    // Drawn with this colour into the sRGB eye images: encoded the same.
    auto encode = [](float x) { return (int)lroundf(255.0f * (x <= 0.0031308f ? 12.92f * x : 1.055f * powf(x, 1.0f / 2.4f) - 0.055f)); };
    return rgb(encode(c[0]), encode(c[1]), encode(c[2]));
}
void hintPointerTint(char* out, size_t size) {
    snprintf(out, size, "%s", pointerTinted() ? "Laser and reticle in the colour below" : "Off: a blue beam and a yellow reticle");
}
void hueText(float value, char* out, size_t size) { snprintf(out, size, "%.0f", value); }
const Item kDevItems[] = {
    {"dev_shadow_prepass", "Shadow outline apart", "Mario's shadow drawn before the eyes", kSwitch},
    {"dev_shadow_fetch", "Shadow fetch", nullptr, kSwitch, 0, 0, 0, nullptr, fetchUsable, hintFetch},
    {"dev_shadow_strip_full", "Outline apart: from the corner", "No negative viewports in it (diagnosis)", kSwitch},
    {"dev_shadow_dump", "Dump the shadow's copies", "The next frame's, beside the settings (diagnosis)", kSwitch},
    {"dev_fovea_corner", "Foveation on the corner", "Centred on the part drawn, at low res", kSwitch},
    {"dev_pointer_tint", "Pointer colour", nullptr, kSwitch, 0, 0, 0, nullptr, nullptr, hintPointerTint},
    {"dev_pointer_hue", "Pointer hue", "Red 0, green 120, blue 240", kSlider, 0.0f, 360.0f, 5.0f, nullptr, pointerTinted, nullptr, nullptr,
     hueText, nullptr, nullptr, nullptr, pointerSwatch},
    {"dev_pointer_saturation", "Saturation", "From white (0) to full colour", kStepper, 0.0f, 1.0f, 0.05f, "%.2f", pointerTinted},
    {"dev_pointer_brightness", "Brightness", "Of the pointer's colour", kStepper, 0.1f, 1.0f, 0.05f, "%.2f", pointerTinted},
};
// Developer tuning of the small-planet view (vr_rig.h, dev_planet_*).
void degreesText(float value, char* out, size_t size) { snprintf(out, size, "%.0f deg", value); }
void unitsText(float value, char* out, size_t size) { snprintf(out, size, "%.0f", value); }
void hintPlanetNow(char* out, size_t size, const char* what) {
    float view = 0.0f;
    float r = vr::groundRadius(&view);
    if (r >= 1e8f) {
        snprintf(out, size, "%s; flat ground now", what);
    } else {
        snprintf(out, size, "%s; now %.0f, in %.0f%%", what, r, view * 100.0f);
    }
}
void hintPlanetFar(char* out, size_t size) { hintPlanetNow(out, size, "Begins at"); }
void hintPlanetNear(char* out, size_t size) { hintPlanetNow(out, size, "Whole at"); }
// The Camera dev tab: the vanilla camera, and the small-planet view's
// tuning (vr_rig.h, dev_planet_*).
// The camera inspector (the Camera tab's top): where Mario is and the camera
// tweaks applied there (port_vr_get_context), and switches that write a
// tweak for this place into the overlay (port_vr_tweak_here; docs/
// TECHNICAL.md, "Camera tweaks").  Its rows' keys start "here_": they are
// no settings (not saved, not reset by Defaults).
PortVrContext hereContext() {
    PortVrContext c;
    if (!port_vr_get_context(&c)) memset(&c, 0, sizeof(c));
    return c;
}
void hereWhere(char* out, size_t size) {
    PortVrContext c = hereContext();
    if (!c.valid) {
        snprintf(out, size, "(no stage)");
    } else if (c.area >= 0) {
        snprintf(out, size, "%s / %s / c:%04x", c.stage, c.zone, c.area);
    } else {
        snprintf(out, size, "%s / %s", c.stage, c.zone);
    }
}
void hereCamera(char* out, size_t size) {
    PortVrContext c = hereContext();
    snprintf(out, size, "%s %s", c.cameraArea, c.cameraType);
}
void hereGravity(char* out, size_t size) {
    PortVrContext c = hereContext();
    if (c.planetRadius > 0.0f) {
        snprintf(out, size, "%s gravity, small planet r %.0f", c.gravity, c.planetRadius);
    } else {
        snprintf(out, size, "%s gravity", c.gravity);
    }
}
float hereLevelGet() {
    PortVrContext c = hereContext();
    return strcmp(c.level, "level-faces") == 0 ? 1.0f : strcmp(c.level, "level-entrance") == 0 ? 2.0f : 0.0f;
}
void hereLevelSet(float v) { port_vr_tweak_here(v >= 1.5f ? "level-entrance" : v >= 0.5f ? "level-faces" : "level-off"); }
void hereLevelText(float v, char* out, size_t size) { snprintf(out, size, "%s", v >= 1.5f ? "Entrance" : v >= 0.5f ? "Faces" : "Gravity"); }
float herePlanetGet() { return strcmp(hereContext().planet, "planet-off") == 0 ? 0.0f : 1.0f; }
void herePlanetSet(float v) { port_vr_tweak_here(v != 0.0f ? "planet-auto" : "planet-off"); }
float hereTowerGet() { return hereContext().tower[0] ? 1.0f : 0.0f; }
void hereTowerSet(float v) { port_vr_tweak_here(v != 0.0f ? "tower" : "tower-off"); }
bool hereTowerUsable() { return strstr(hereContext().cameraType, "TOWER") != nullptr || strcmp(hereContext().cameraType, "CAM_TYPE_TRUNDLE") == 0; }
float hereViewGet() { return hereContext().view[0] ? 1.0f : 0.0f; }
void hereViewSet(float v) { port_vr_tweak_here(v != 0.0f ? "fixed-view" : "view-off"); }
bool hereViewUsable() { return hereContext().area >= 0; }
bool isHereKey(const char* key) { return strncmp(key, "here_", 5) == 0; }
float hereDemoGet() { return hereContext().demo[0] ? 1.0f : 0.0f; }
void hereDemoSet(float v) { port_vr_tweak_here(v != 0.0f ? "demo-shots" : "demo-off"); }
// Launch star flights from this zone followed, not shown whole
// ("flight-follow"; off: "flight-auto", as everywhere).
float hereFlightGet() { return hereContext().flight[0] ? 1.0f : 0.0f; }
void hereFlightSet(float v) { port_vr_tweak_here(v != 0.0f ? "flight-follow" : "flight-auto"); }
// Seeing through scenery here (a "cutaway" tweak, Mario's camera area):
// Auto (where the game's own camera sees him), Off, Always.
float hereCutGet() {
    const char* c = hereContext().cutaway;
    return strcmp(c, "cutaway-off") == 0 ? 1.0f : strcmp(c, "cutaway") == 0 ? 2.0f : 0.0f;
}
void hereCutSet(float v) { port_vr_tweak_here(v >= 1.5f ? "cutaway" : v >= 0.5f ? "cutaway-off" : "cutaway-auto"); }
void hereCutText(float v, char* out, size_t size) { snprintf(out, size, "%s", v >= 1.5f ? "Always" : v >= 0.5f ? "Off" : "Auto"); }

// The small planet view's settings for this zone: the zone's own (a "planet"
// tweak) or the global ones (the Dev Camera tab's), changed here as the
// zone's own (all five written, so the zone is pinned).
struct PlanetSetting {
    const char* setting;  // the global one
    const char* key;      // in the tweak line
};
const PlanetSetting kPlanetSettings[5] = {
    {"dev_planet_size", "size"}, {"dev_planet_vantage", "vantage"}, {"dev_planet_below", "below"}, {"dev_planet_far", "far"}, {"dev_planet_near", "near"}};
float hereZonePlanet(const PortVrContext& c, int k) {
    const float v[5] = {c.planetSize, c.planetVantage, c.planetBelow, c.planetFar, c.planetNear};
    return v[k];
}
float herePlanetValue(int k) {
    PortVrContext c = hereContext();
    float own = hereZonePlanet(c, k);
    if (own != 0.0f) return own;
    const vr::Setting* s = vr::findSetting(kPlanetSettings[k].setting);
    return s ? s->get() : 0.0f;
}
void herePlanetWrite(int k, float value) {
    char line[160] = "planet";
    for (int i = 0; i < 5; i++) {
        size_t n = strlen(line);
        snprintf(line + n, sizeof(line) - n, " %s=%g", kPlanetSettings[i].key, i == k ? value : herePlanetValue(i));
    }
    port_vr_tweak_here(line);
}
void herePlanetText(int k, float value, const char* format, char* out, size_t size) {
    char v[32];
    snprintf(v, sizeof(v), format, value);
    snprintf(out, size, "%s%s", v, hereZonePlanet(hereContext(), k) != 0.0f ? "" : " (all)");
}
#define HERE_PLANET(k, name, fmt)                                                                                           \
    float herePlanetGet##name() { return herePlanetValue(k); }                                                               \
    void herePlanetSet##name(float v) { herePlanetWrite(k, v); }                                                             \
    void herePlanetText##name(float v, char* out, size_t size) { herePlanetText(k, v, fmt, out, size); }
HERE_PLANET(0, Size, "%.2f")
HERE_PLANET(1, Vantage, "%.0f deg")
HERE_PLANET(2, Below, "%.0f deg")
HERE_PLANET(3, Far, "%.0f")
HERE_PLANET(4, Near, "%.0f")
#undef HERE_PLANET
// The diorama's distance in this zone, of the global one (a "zoom" tweak;
// 1.00: the global, no line).
float hereZoomGet() { return hereContext().zoomDistance > 0.0f ? hereContext().zoomDistance : 1.0f; }
void hereZoomSet(float v) {
    if (fabsf(v - 1.0f) < 0.001f) {
        port_vr_tweak_here("zoom-off");
        return;
    }
    char line[48];
    snprintf(line, sizeof(line), "zoom distance=%.2f", v);
    port_vr_tweak_here(line);
}
void hereZoomText(float v, char* out, size_t size) { snprintf(out, size, "%.2fx%s", v, hereContext().zoomDistance > 0.0f ? "" : " (all)"); }

const Item kPlanetItems[] = {
    {"here_where", "Here", nullptr, kInfo, 0, 0, 0, nullptr, nullptr, hereWhere},
    {"here_camera", "Game camera", nullptr, kInfo, 0, 0, 0, nullptr, nullptr, hereCamera},
    {"here_gravity", "Gravity", nullptr, kInfo, 0, 0, 0, nullptr, nullptr, hereGravity},
    {"here_level", "Horizon here", "Gravity, Faces (a horizon each side), Entrance", kStepper, 0.0f, 2.0f, 1.0f, nullptr, nullptr, nullptr, nullptr,
     hereLevelText, hereLevelGet, hereLevelSet},
    {"here_planet", "Small planet view here", "Off: never in this zone", kSwitch, 0, 0, 0, nullptr, nullptr, nullptr, nullptr, nullptr, herePlanetGet,
     herePlanetSet},
    {"here_tower", "Turn round the tower here", "This tower camera's area", kSwitch, 0, 0, 0, nullptr, hereTowerUsable, nullptr, nullptr, nullptr,
     hereTowerGet, hereTowerSet},
    {"here_view", "Fixed view here", "This camera area, from its fixed eye", kSwitch, 0, 0, 0, nullptr, hereViewUsable, nullptr, nullptr, nullptr,
     hereViewGet, hereViewSet},
    {"here_demo", "Demo shots here", "Demos as the camera's shots, each held", kSwitch, 0, 0, 0, nullptr, nullptr, nullptr, nullptr, nullptr,
     hereDemoGet, hereDemoSet},
    {"here_flight", "Follow flights from here", "Off: a launch star's flight shown whole", kSwitch, 0, 0, 0, nullptr, nullptr, nullptr, nullptr,
     nullptr, hereFlightGet, hereFlightSet},
    {"here_cutaway", "See through here", "Auto: only where the game's camera sees Mario", kStepper, 0.0f, 2.0f, 1.0f, nullptr, nullptr, nullptr,
     nullptr, hereCutText, hereCutGet, hereCutSet},
    {"here_zoom", "Distance here", "The diorama's distance in this zone, of the usual", kStepper, 0.5f, 3.0f, 0.05f, nullptr, nullptr, nullptr,
     nullptr, hereZoomText, hereZoomGet, hereZoomSet},
    {"here_planet_size", "Planet size here", "This zone's; off and on above: the global", kStepper, 0.1f, 1.0f, 0.02f, nullptr, nullptr, nullptr,
     nullptr, herePlanetTextSize, herePlanetGetSize, herePlanetSetSize},
    {"here_planet_vantage", "Vantage here", "Your view's height over Mario's horizon", kStepper, 0.0f, 80.0f, 1.0f, nullptr, nullptr, nullptr,
     nullptr, herePlanetTextVantage, herePlanetGetVantage, herePlanetSetVantage},
    {"here_planet_below", "Centre below here", "The planet's centre under straight ahead", kStepper, -10.0f, 45.0f, 1.0f, nullptr, nullptr, nullptr,
     nullptr, herePlanetTextBelow, herePlanetGetBelow, herePlanetSetBelow},
    {"here_planet_far", "Far radius here", "The view begins under this radius", kStepper, 500.0f, 20000.0f, 250.0f, nullptr, nullptr, nullptr,
     nullptr, herePlanetTextFar, herePlanetGetFar, herePlanetSetFar},
    {"here_planet_near", "Near radius here", "Fully in at this radius", kStepper, 0.0f, 20000.0f, 250.0f, nullptr, nullptr, nullptr, nullptr,
     herePlanetTextNear, herePlanetGetNear, herePlanetSetNear},
    {"dev_vanilla_camera", "Vanilla camera", "Your view is the game's camera, unchanged", kSwitch},
    {"dev_flight_follow", "Follow every flight", "Launch star flights followed, never shown whole", kSwitch},
    {"dev_planet_size", "Planet size", "Its radius, of Mario's distance from you", kSlider, 0.1f, 1.0f, 0.02f, "%.2f"},
    {"dev_planet_vantage", "Vantage", "Your view's height over Mario's horizon", kSlider, 0.0f, 80.0f, 1.0f, nullptr, nullptr, nullptr,
     nullptr, degreesText},
    {"dev_planet_below", "Centre below", "The planet's centre under straight ahead", kSlider, -10.0f, 45.0f, 1.0f, nullptr, nullptr, nullptr,
     nullptr, degreesText},
    {"dev_planet_far", "Far radius", nullptr, kStepper, 500.0f, 20000.0f, 250.0f, nullptr, nullptr, hintPlanetFar, nullptr, unitsText},
    {"dev_planet_near", "Near radius", nullptr, kStepper, 0.0f, 20000.0f, 250.0f, nullptr, nullptr, hintPlanetNear, nullptr, unitsText},
};

struct Tab {
    const char* name;
    const Item* items;
    int count;
};
const int kMaxItems = 24;  // on a tab (more than fit scroll: see layoutRows)
#define TAB(name, items) {name, items, (int)(sizeof(items) / sizeof(items[0]))}
#define FITS(items) static_assert(sizeof(items) / sizeof(items[0]) <= kMaxItems, "too many settings on a tab")
// (The developer tabs only with the developer tooling: GQ_DEV_TOOLS.)
const Tab kTabs[] = {TAB("Screen", kScreenItems), TAB("Diorama", kDioramaItems), TAB("Comfort", kComfortItems), TAB("Picture", kPictureItems),
                     TAB("Game", kGameItems)
#ifdef GQ_DEV_TOOLS
                     ,
                     TAB("Dev", kDevItems), TAB("Camera", kPlanetItems)
#endif
};
FITS(kScreenItems);
FITS(kDioramaItems);
FITS(kComfortItems);
FITS(kPictureItems);
FITS(kGameItems);
FITS(kDevItems);
FITS(kPlanetItems);
#undef TAB
#undef FITS
const int kTabCount = (int)(sizeof(kTabs) / sizeof(kTabs[0]));

float itemValue(const Item& item) {
    if (item.get) return item.get();
    const vr::Setting* s = vr::findSetting(item.key);
    return s ? s->get() : 0.0f;
}

bool itemEnabled(const Item& item) { return !item.enabled || item.enabled(); }

void itemText(const Item& item, float value, char* out, size_t size) {
    if (item.valueText) {
        item.valueText(value, out, size);
    } else if (item.kind == kSwitch) {
        snprintf(out, size, "%s", value != 0.0f ? "On" : "Off");
    } else {
        snprintf(out, size, item.format ? item.format : "%g", value);
    }
}

void itemHint(const Item& item, char* out, size_t size) {
    if (item.hintNow) {
        item.hintNow(out, size);
    } else {
        snprintf(out, size, "%s", item.hint ? item.hint : "");
    }
}

// ---------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------
const int kTexW = 640, kTexH = 1424;
const float kWidthAt1 = 0.42f;  // metres with the HUD panel 1 m away; height from the texture's aspect
// Beside the pause menu's buttons, in the space right of them on the HUD
// panel (see kHudCenter in vr_game.cpp), a little in front of it and turned
// towards the player.
const xm::Vec3 kCenterAt1{0.60f, -0.12f, -0.88f};
// Both go with the HUD panel's distance (vr::hudDistance), so the panel
// stays beside the pause menu, as large in the view.
xm::Vec3 panelCenter() { return kCenterAt1 * vr::hudDistance(); }
float panelWidthM() { return kWidthAt1 * vr::hudDistance(); }

// Layout, in texture pixels (top-down rows).  Under the title, the tabs;
// under them the tab's settings, one row each (a slider takes two).
const float kDefaultsX0 = 460.0f, kDefaultsX1 = 608.0f, kDefaultsY0 = 24.0f, kDefaultsY1 = 70.0f;
// The developer tabs (Dev, Camera) have no room in the row: their buttons
// are in the title's, between it and Defaults.
const int kRowTabs = 5;
#ifdef GQ_DEV_TOOLS
const float kTitleTabX0[] = {268.0f, 348.0f}, kTitleTabX1[] = {340.0f, 452.0f};
const int kDevTabs = 2;
#else
const float kTitleTabX0[] = {0.0f}, kTitleTabX1[] = {0.0f};
const int kDevTabs = 0;
#endif
static_assert(kTabCount - kRowTabs == kDevTabs, "a title-row button for each developer tab");
const float kTabsY0 = 92.0f, kTabsY1 = 148.0f, kTabsX0 = 24.0f, kTabW = (kTexW - 48.0f) / kRowTabs;
const float kRowsTop = 172.0f, kRowH = 124.0f;
const float kControlY = 42.0f;  // a row's control, below the row's top
const float kButtonR = 30.0f;
const float kStepMinusX = 388.0f, kStepPlusX = 580.0f;
const float kSwitchX0 = 520.0f, kSwitchX1 = 608.0f, kSwitchR = 22.0f;
const float kSliderY = 166.0f, kSliderMinusX = 60.0f, kSliderPlusX = 580.0f, kTrackX0 = 116.0f, kTrackX1 = 524.0f;

// The rows' area ends here; a tab with more rows than fit scrolls a row at
// a time, with a bar above the rows when some are scrolled off the top and
// one below them when more follow (click them, or push the right stick up
// or down while pointing at the panel).
const float kListBottom = kTexH - 8.0f, kBarH = 60.0f;

// What the pointer is on.
enum Part { kNone, kDefaults, kTabButton, kToggle, kMinus, kPlus, kTrack, kScrollUp, kScrollDown };
struct Hit {
    Part part = kNone;
    int index = 0;  // the tab, or the item on the current tab
    bool operator==(const Hit& o) const { return part == o.part && index == o.index; }
    bool operator!=(const Hit& o) const { return !(*this == o); }
};

std::atomic<int> sMenuSelecting{0};
std::atomic<int64_t> sMenuReportedAt{0};

std::string sIniPath;
bool sReady = false;
GLuint sTex = 0;
Canvas sStatic, sCanvas;
std::vector<uint32_t> sUpload;
xm::Vec3 sRight, sUp, sNormal;
xm::Mat4 sModel;

int sTab = 0;
int sFirst[kTabCount] = {};    // each tab's first row shown (scrolled)
float sRowTops[kMaxItems];     // the current tab's rows' tops (-1: scrolled off), layoutRows
bool sMoreAbove = false, sMoreBelow = false;
float sAlpha = 0.0f;
bool sShown = false;
int64_t sLastUpdateNs = 0;
Hit sHover, sPressed;
bool sClickDown = false, sOwnsClick = false, sTick = false;
int64_t sPressNs = 0, sRepeatNs = 0;
bool sDirty = true, sUnsaved = false;
int64_t sChangedNs = 0;
bool sPointerOnPanel = false;
float sPointerPx = 0.0f, sPointerPy = 0.0f;  // where it is, texture pixels
std::string sShownState;                     // the values and hints on the panel's picture
bool sChanged[kTabCount][kMaxItems];         // settings changed here since they were last saved

float heightM() { return panelWidthM() * kTexH / kTexW; }

void setupPose() {
    sNormal = xm::normalize(panelCenter() * -1.0f);  // facing the player's starting head position
    sRight = xm::normalize(xm::cross(xm::Vec3{0.0f, 1.0f, 0.0f}, sNormal));
    sUp = xm::cross(sNormal, sRight);
    xm::Mat4 m = xm::Mat4::identity();
    xm::Vec3 axes[3] = {sRight * panelWidthM(), sUp * heightM(), sNormal};
    for (int c = 0; c < 3; c++) {
        m.at(0, c) = axes[c].x;
        m.at(1, c) = axes[c].y;
        m.at(2, c) = axes[c].z;
    }
    m.at(0, 3) = panelCenter().x;
    m.at(1, 3) = panelCenter().y;
    m.at(2, 3) = panelCenter().z;
    sModel = m;
}

float rowHeight(const Item& item) { return item.kind == kSlider ? 2.0f * kRowH : kRowH; }

// The current tab's rows from its first shown: where each is (sRowTops), and
// whether rows are scrolled off above or left over below.
void layoutRows() {
    const Tab& tab = kTabs[sTab];
    int& first = sFirst[sTab];
    if (first > tab.count - 1) first = tab.count > 0 ? tab.count - 1 : 0;
    if (first < 0) first = 0;
    sMoreAbove = first > 0;
    float y = kRowsTop + (sMoreAbove ? kBarH : 0.0f);
    float rest = 0.0f;
    for (int i = first; i < tab.count; i++) rest += rowHeight(tab.items[i]);
    sMoreBelow = y + rest > kListBottom;
    float limit = sMoreBelow ? kListBottom - kBarH : kListBottom;
    for (int i = 0; i < kMaxItems; i++) sRowTops[i] = -1.0f;
    for (int i = first; i < tab.count; i++) {
        float h = rowHeight(tab.items[i]);
        if (y + h > limit) break;
        sRowTops[i] = y;
        y += h;
    }
}

// The top of item `index`'s row on the current tab (-1: scrolled off).
float rowTop(int index) { return sRowTops[index]; }

void scrollTab(int dir) {
    layoutRows();
    if (dir > 0 && !sMoreBelow) return;
    if (dir < 0 && !sMoreAbove) return;
    sFirst[sTab] += dir > 0 ? 1 : -1;
    layoutRows();
    sDirty = true;
    port_log("vr settings: %s tab scrolled to row %d", kTabs[sTab].name, sFirst[sTab] + 1);
}

// The parts that never change: background and title.
void drawStatic() {
    Canvas& c = sStatic;
    c.init(kTexW, kTexH);
    c.roundRect(0, 0, kTexW, kTexH, 30.0f, rgb(78, 86, 106, 0.95f));
    c.roundRect(2, 2, kTexW - 2, kTexH - 2, 28.0f, rgb(22, 25, 33));
    c.text(32, 62, kFontLarge, "VR settings", rgb(255, 255, 255));
}

float sliderX(const Item& item, float value) { return kTrackX0 + (kTrackX1 - kTrackX0) * (value - item.min) / (item.max - item.min); }

// The values and hints the picture shows: it is drawn again when they differ.
std::string shownState() {
    std::string state = std::to_string(sFirst[sTab]) + ":";
    char text[96];
    const Tab& tab = kTabs[sTab];
    for (int i = 0; i < tab.count; i++) {
        const Item& item = tab.items[i];
        itemText(item, itemValue(item), text, sizeof(text));
        state += text;
        itemHint(item, text, sizeof(text));
        state += '|';
        state += text;
        state += itemEnabled(item) ? '+' : '-';
    }
    return state;
}

void drawPanel() {
    sCanvas.px = sStatic.px;
    Canvas& c = sCanvas;
    const Color accent = rgb(86, 160, 255);
    const Color bright = rgb(196, 202, 216), dim = rgb(140, 147, 163), white = rgb(255, 255, 255), line = rgb(58, 63, 78);
    const Tab& tab = kTabs[sTab];
    auto fill = [&](const Hit& h) { return sPressed == h ? accent : sHover == h ? rgb(84, 93, 116) : rgb(44, 49, 62); };

    // Defaults: the tab's settings back to their defaults.
    c.roundRect(kDefaultsX0, kDefaultsY0, kDefaultsX1, kDefaultsY1, 23.0f, fill({kDefaults, 0}));
    c.text((kDefaultsX0 + kDefaultsX1) * 0.5f, 56, kFontSmall, "Defaults", rgb(230, 234, 242), 1);

    // Tabs (the last one's button beside Defaults).
    for (int t = 0; t < kTabCount; t++) {
        bool row = t < kRowTabs;
        float x0 = row ? kTabsX0 + kTabW * t + 3.0f : kTitleTabX0[t - kRowTabs];
        float x1 = row ? kTabsX0 + kTabW * (t + 1) - 3.0f : kTitleTabX1[t - kRowTabs];
        float y0 = row ? kTabsY0 : kDefaultsY0, y1 = row ? kTabsY1 : kDefaultsY1;
        Hit h{kTabButton, t};
        Color back = t == sTab ? accent : sPressed == h || sHover == h ? rgb(84, 93, 116) : rgb(44, 49, 62);
        c.roundRect(x0, y0, x1, y1, row ? 20.0f : 23.0f, back);
        c.text((x0 + x1) * 0.5f, row ? kTabsY0 + 38.0f : 56.0f, kFontSmall, kTabs[t].name, t == sTab ? white : bright, 1);
    }

    // A round - or + button.
    auto drawButton = [&](const Hit& h, float x, float y, bool plus, bool live) {
        const float bar = 22.0f, thick = 5.0f;
        Color sign = live ? rgb(240, 243, 248) : dim;
        c.circle(x, y, kButtonR, fill(h));
        c.roundRect(x - bar * 0.5f, y - thick * 0.5f, x + bar * 0.5f, y + thick * 0.5f, thick * 0.5f, sign);
        if (plus) {
            c.roundRect(x - thick * 0.5f, y - bar * 0.5f, x + thick * 0.5f, y + bar * 0.5f, thick * 0.5f, sign);
        }
    };

    char text[96];
    layoutRows();
    // The scroll bars: a chevron in a pill, above or below the rows.
    auto drawBar = [&](const Hit& h, float y0, bool up) {
        c.roundRect(32, y0 + 8.0f, kTexW - 32, y0 + kBarH - 8.0f, 20.0f, fill(h));
        float cx = kTexW * 0.5f, cy = y0 + kBarH * 0.5f;
        for (int k = 0; k < 9; k++) {  // a chevron of dots
            float dx = (k - 4) * 6.0f, dy = (4 - fabsf((float)(k - 4))) * 3.5f * (up ? -1.0f : 1.0f);
            c.circle(cx + dx, cy + dy - (up ? -6.0f : 6.0f), 3.2f, bright);
        }
    };
    if (sMoreAbove) drawBar({kScrollUp, 0}, kRowsTop, true);
    if (sMoreBelow) drawBar({kScrollDown, 0}, kListBottom - kBarH, false);
    for (int i = 0; i < tab.count; i++) {
        const Item& item = tab.items[i];
        float top = rowTop(i);
        if (top < 0.0f) continue;
        float value = itemValue(item);
        bool live = itemEnabled(item);
        if (i > sFirst[sTab]) {
            c.roundRect(32, top - 1.0f, kTexW - 32, top + 1.0f, 1.0f, line);
        }
        c.text(32, top + kControlY + 10.0f, kFontSmall, item.label, live ? bright : dim);
        itemHint(item, text, sizeof(text));
        c.text(32, top + 96.0f, kFontSmall, text, dim);
        itemText(item, value, text, sizeof(text));
        float y = top + kControlY;
        if (item.kind == kInfo) {
            // (the label and the hint only)
        } else if (item.kind == kSwitch) {
            Hit h{kToggle, i};
            bool on = value != 0.0f;
            bool active = sHover == h || sPressed == h;
            Color pill = on ? (live ? accent : rgb(52, 84, 128)) : active ? rgb(84, 93, 116) : line;
            c.roundRect(kSwitchX0, y - kSwitchR, kSwitchX1, y + kSwitchR, kSwitchR, pill);
            c.circle(on ? kSwitchX1 - kSwitchR : kSwitchX0 + kSwitchR, y, active ? 19.0f : 17.0f, live ? white : rgb(150, 156, 170));
            c.text(kSwitchX0 - 16, y + 10, kFontSmall, text, live ? rgb(230, 234, 242) : dim, 2);
        } else if (item.kind == kStepper) {
            drawButton({kMinus, i}, kStepMinusX, y, false, live);
            drawButton({kPlus, i}, kStepPlusX, y, true, live);
            c.text((kStepMinusX + kStepPlusX) * 0.5f, y + 10, kFontSmall, text, live ? white : dim, 1);
        } else {
            c.text(608, top + kControlY + 14.0f, kFontLarge, text, live ? white : dim, 2);
            if (item.swatch) {
                // Left of the value.
                float x1 = 608.0f - ui::textWidth(kFontLarge, text) - 16.0f;
                c.roundRect(x1 - 64.0f, top + kControlY - 18.0f, x1, top + kControlY + 14.0f, 8.0f, line);
                c.roundRect(x1 - 62.0f, top + kControlY - 16.0f, x1 - 2.0f, top + kControlY + 12.0f, 6.0f, item.swatch());
            }
            float sy = top + kSliderY;
            drawButton({kMinus, i}, kSliderMinusX, sy, false, live);
            drawButton({kPlus, i}, kSliderPlusX, sy, true, live);
            // The track, the part up to the knob, and the knob; the default
            // as a tick under the track.
            float kx = sliderX(item, fminf(item.max, fmaxf(item.min, value)));
            c.roundRect(kTrackX0, sy - 6, kTrackX1, sy + 6, 6.0f, line);
            c.roundRect(kTrackX0, sy - 6, kx, sy + 6, 6.0f, live ? accent : rgb(52, 84, 128));
            if (const vr::Setting* s = vr::findSetting(item.key)) {
                float dx = sliderX(item, fminf(item.max, fmaxf(item.min, s->def)));
                c.roundRect(dx - 1.5f, sy + 14, dx + 1.5f, sy + 24, 1.5f, dim);
            }
            Hit h{kTrack, i};
            bool active = sHover == h || sPressed == h;
            if (active) {
                c.circle(kx, sy, 32.0f, rgb(86, 160, 255, 0.3f));
            }
            c.circle(kx, sy, active ? 22.0f : 19.0f, live ? white : rgb(150, 156, 170));
        }
    }
    sShownState = shownState();
}

void upload() {
    // Rows bottom up for GL.
    sUpload.resize((size_t)kTexW * kTexH);
    for (int y = 0; y < kTexH; y++) {
        memcpy(&sUpload[(size_t)y * kTexW], &sCanvas.px[(size_t)(kTexH - 1 - y) * kTexW], kTexW * 4);
    }
    glBindTexture(GL_TEXTURE_2D, sTex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTexW, kTexH, GL_RGBA, GL_UNSIGNED_BYTE, sUpload.data());
    glGenerateMipmap(GL_TEXTURE_2D);
}

// Writes `key = value` lines into the settings file, each replacing the
// key's line or appended; the other lines (comments included) stay as they
// are.
typedef std::vector<std::pair<std::string, std::string>> Lines;

void writeSettings(const std::string& path, const Lines& lines) {
    static std::mutex sWriteLock;
    std::lock_guard<std::mutex> lock(sWriteLock);
    std::string out;
    std::vector<bool> replaced(lines.size(), false);
    if (FILE* f = fopen(path.c_str(), "r")) {
        char line[1280];
        while (fgets(line, sizeof(line), f)) {
            const char* p = line;
            while (*p == ' ' || *p == '\t') p++;
            bool taken = false;
            for (size_t i = 0; i < lines.size() && !taken; i++) {
                size_t n = lines[i].first.size();
                const char* after = p + n;
                if (strncmp(p, lines[i].first.c_str(), n) != 0) continue;
                while (*after == ' ' || *after == '\t') after++;
                if (!replaced[i] && *after == '=') {
                    out += lines[i].first + " = " + lines[i].second + "\n";
                    replaced[i] = true;
                    taken = true;
                }
            }
            if (!taken) {
                out += line;
                if (!out.empty() && out.back() != '\n') out += '\n';
            }
        }
        fclose(f);
    } else {
        out = "# GalaxyQuest VR settings (see docs/CONTROLS.md)\n";
    }
    for (size_t i = 0; i < lines.size(); i++) {
        if (!replaced[i]) {
            out += lines[i].first + " = " + lines[i].second + "\n";
        }
    }
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) {
        port_log("vr: cannot write %s", tmp.c_str());
        return;
    }
    bool ok = fwrite(out.data(), 1, out.size(), f) == out.size();
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
        port_log("vr: cannot write %s", path.c_str());
        return;
    }
    for (const auto& l : lines) {
        port_log("vr: %s: %s = %s", path.c_str(), l.first.c_str(), l.second.c_str());
    }
}

void writeSettingsLater(const Lines& lines) {
    if (sIniPath.empty() || lines.empty()) return;
    std::string path = sIniPath;
    PortHostAllocScope hostAlloc;
    std::thread([path, lines] {
        PortHostAllocScope scope;
        writeSettings(path, lines);
    }).detach();
}

// The settings changed on the panel go to the file.
void save() {
    sUnsaved = false;
    Lines lines;
    char text[64];
    for (int t = 0; t < kTabCount; t++) {
        for (int i = 0; i < kTabs[t].count; i++) {
            if (!sChanged[t][i]) continue;
            sChanged[t][i] = false;
            const Item& item = kTabs[t].items[i];
            if (isHereKey(item.key)) continue;  // (the inspector writes its own file)
            if (item.fileText) {
                item.fileText(text, sizeof(text));
            } else {
                snprintf(text, sizeof(text), "%g", itemValue(item));
            }
            lines.emplace_back(item.key, text);
        }
    }
    writeSettingsLater(lines);
}

// Gives item `index` of the current tab the value `value` (within what the
// panel offers).
void setItem(int index, float value) {
    const Item& item = kTabs[sTab].items[index];
    if (item.kind != kSwitch && !item.options) {
        value = fminf(item.max, fmaxf(item.min, roundf(value / item.step) * item.step));
    }
    if (fabsf(value - itemValue(item)) < 1e-4f) return;
    if (item.set) {
        item.set(value);
    } else if (const vr::Setting* s = vr::findSetting(item.key)) {
        s->set(fminf(s->max, fmaxf(s->min, value)));
        port_replay_note_setting(item.key, s->get());  // a replay applies it here too
    }
    char text[64];
    itemText(item, itemValue(item), text, sizeof(text));
    port_log("vr settings: %s = %s", item.key, text);
    sChanged[sTab][index] = true;
    sDirty = true;
    sUnsaved = true;
    sChangedNs = port_host_time_ns();
}

// A step down (-1) or up (1): along the item's options, or by its step.
void stepItem(int index, int dir) {
    const Item& item = kTabs[sTab].items[index];
    float value = itemValue(item);
    if (!item.options) {
        setItem(index, value + dir * item.step);
        return;
    }
    float options[16];
    int n = item.options(options, 16);
    if (n == 0) return;
    // The option nearest the value, then its neighbour.
    int at = 0;
    for (int i = 1; i < n; i++) {
        if (fabsf(options[i] - value) < fabsf(options[at] - value)) at = i;
    }
    at += dir;
    setItem(index, options[at < 0 ? 0 : at >= n ? n - 1 : at]);
}

void resetTab() {
    const Tab& tab = kTabs[sTab];
    for (int i = 0; i < tab.count; i++) {
        const Item& item = tab.items[i];
        if (isHereKey(item.key)) continue;  // the inspector: no defaults
        if (item.get) {
            setItem(i, 0.0f);  // the language: the disc's own
        } else if (const vr::Setting* s = vr::findSetting(item.key)) {
            setItem(i, s->def);
        }
    }
}

void describe(const Hit& h, char* out, size_t size) {
    const Tab& tab = kTabs[sTab];
    switch (h.part) {
    case kDefaults:
        snprintf(out, size, "Defaults (%s)", tab.name);
        break;
    case kTabButton:
        snprintf(out, size, "the %s tab", kTabs[h.index].name);
        break;
    case kToggle:
        snprintf(out, size, "the %s switch", tab.items[h.index].label);
        break;
    case kMinus:
    case kPlus:
        snprintf(out, size, "%s %s", tab.items[h.index].label, h.part == kMinus ? "-" : "+");
        break;
    case kTrack:
        snprintf(out, size, "the %s slider", tab.items[h.index].label);
        break;
    case kScrollUp:
    case kScrollDown:
        snprintf(out, size, "scroll %s", h.part == kScrollUp ? "up" : "down");
        break;
    default:
        snprintf(out, size, "nothing");
        break;
    }
}

Hit hitAt(float x, float y) {
    auto near = [](float x, float y, float cx, float cy, float r) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r; };
    if (x >= kDefaultsX0 - 8 && x <= kDefaultsX1 + 8 && y >= kDefaultsY0 - 8 && y <= kDefaultsY1 + 8) return {kDefaults, 0};
    for (int t = kRowTabs; t < kTabCount; t++) {
        float x0 = kTitleTabX0[t - kRowTabs], x1 = kTitleTabX1[t - kRowTabs];
        if (x >= x0 - 3 && x <= x1 + 3 && y >= kDefaultsY0 - 8 && y <= kDefaultsY1 + 8) return {kTabButton, t};
    }
    if (y >= kTabsY0 - 6 && y <= kTabsY1 + 6 && x >= kTabsX0 && x < kTabsX0 + kTabW * kRowTabs) {
        return {kTabButton, (int)((x - kTabsX0) / kTabW)};
    }
    const Tab& tab = kTabs[sTab];
    layoutRows();
    if (sMoreAbove && x >= 24.0f && x <= kTexW - 24.0f && y >= kRowsTop && y <= kRowsTop + kBarH) return {kScrollUp, 0};
    if (sMoreBelow && x >= 24.0f && x <= kTexW - 24.0f && y >= kListBottom - kBarH && y <= kListBottom) return {kScrollDown, 0};
    for (int i = 0; i < tab.count; i++) {
        const Item& item = tab.items[i];
        float top = rowTop(i);
        if (top < 0.0f) continue;
        float cy = top + kControlY;
        if (item.kind == kInfo) {
            continue;
        } else if (item.kind == kSwitch) {
            if (x >= 24.0f && x <= kTexW - 16.0f && y >= top + 4.0f && y <= top + kRowH - 4.0f) return {kToggle, i};  // the whole row
        } else if (item.kind == kStepper) {
            if (near(x, y, kStepMinusX, cy, kButtonR + 10.0f)) return {kMinus, i};
            if (near(x, y, kStepPlusX, cy, kButtonR + 10.0f)) return {kPlus, i};
        } else {
            float sy = top + kSliderY;
            if (near(x, y, kSliderMinusX, sy, kButtonR + 10.0f)) return {kMinus, i};
            if (near(x, y, kSliderPlusX, sy, kButtonR + 10.0f)) return {kPlus, i};
            if (x >= kTrackX0 - 16.0f && x <= kTrackX1 + 16.0f && y >= sy - 34.0f && y <= sy + 34.0f) return {kTrack, i};
        }
    }
    return {};
}

// The stage point of a point of the panel's picture.
xm::Vec3 stagePoint(float px, float py) {
    return panelCenter() + sRight * ((px / kTexW - 0.5f) * panelWidthM()) + sUp * ((0.5f - py / kTexH) * heightM());
}

// PETARI_PANELLOG: where each control is in the room, for scripted aims
// (PETARI_XRSIM_AIM, PETARI_VRAIM).
void logControls() {
    auto log = [](const char* tab, const char* what, float px, float py) {
        xm::Vec3 p = stagePoint(px, py);
        port_log("vr settings: aim %s / %s: %.4f,%.4f,%.4f", tab, what, p.x, p.y, p.z);
    };
    log("any", "Defaults", (kDefaultsX0 + kDefaultsX1) * 0.5f, (kDefaultsY0 + kDefaultsY1) * 0.5f);
    int tabWas = sTab;
    for (int t = 0; t < kTabCount; t++) {
        if (t < kRowTabs) {
            log("any", kTabs[t].name, kTabsX0 + kTabW * (t + 0.5f), (kTabsY0 + kTabsY1) * 0.5f);
        } else {
            log("any", kTabs[t].name, (kTitleTabX0[t - kRowTabs] + kTitleTabX1[t - kRowTabs]) * 0.5f, (kDefaultsY0 + kDefaultsY1) * 0.5f);
        }
        sTab = t;
        layoutRows();
        if (sMoreBelow) log(kTabs[t].name, "scroll down", kTexW * 0.5f, kListBottom - kBarH * 0.5f);
        for (int i = 0; i < kTabs[t].count; i++) {
            const Item& item = kTabs[t].items[i];
            float top = rowTop(i);
            if (top < 0.0f || item.kind == kInfo) continue;  // (scrolled off: only those shown)
            char what[64];
            if (item.kind == kSwitch) {
                log(kTabs[t].name, item.key, (kSwitchX0 + kSwitchX1) * 0.5f, top + kControlY);
                continue;
            }
            float y = item.kind == kSlider ? top + kSliderY : top + kControlY;
            snprintf(what, sizeof(what), "%s -", item.key);
            log(kTabs[t].name, what, item.kind == kSlider ? kSliderMinusX : kStepMinusX, y);
            snprintf(what, sizeof(what), "%s +", item.key);
            log(kTabs[t].name, what, item.kind == kSlider ? kSliderPlusX : kStepPlusX, y);
        }
    }
    sTab = tabWas;
    layoutRows();
}

}  // namespace

extern "C" void port_vr_pause_menu(int selecting) {
    sMenuSelecting.store(selecting);
    sMenuReportedAt.store(port_host_time_ns());
}

namespace vr {

void saveGamePath(const std::string& folder) { writeSettingsLater({{"game_path", folder}}); }

void saveSetting(const char* key, float value) {
    char text[32];
    snprintf(text, sizeof(text), "%g", value);
    writeSettingsLater({{key, text}});
}

void settingsInit(const char* iniPath) {
    sIniPath = iniPath ? iniPath : "";
    ui::initFonts();
    setupPose();
    drawStatic();
    sCanvas.init(kTexW, kTexH);
    glGenTextures(1, &sTex);
    glBindTexture(GL_TEXTURE_2D, sTex);
    int levels = 1 + (int)floorf(log2f((float)kTexW));
    glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, kTexW, kTexH);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // The panel opens on the tab of the way the game is shown.
    sTab = giantOn() ? 0 : 1;
    // Tests: PETARI_PANEL_TAB=<tab name>[:<first row shown, from 1>].
    if (const char* want = getenv("PETARI_PANEL_TAB")) {
        for (int t = 0; t < kTabCount; t++) {
            size_t n = strlen(kTabs[t].name);
            if (strncmp(want, kTabs[t].name, n) == 0 && (want[n] == 0 || want[n] == ':')) {
                sTab = t;
                if (want[n] == ':') sFirst[t] = atoi(want + n + 1) - 1;
            }
        }
    }
    if (getenv("PETARI_PANELLOG")) {
        logControls();
    }
    sReady = true;
}

float settingsPointer(xm::Vec3 origin, xm::Vec3 dir, bool clickDown) {
    setupPose();  // (the HUD panel's distance may have changed)
    int64_t now = port_host_time_ns();
    float dt = sLastUpdateNs ? fminf(0.1f, (now - sLastUpdateNs) / 1e9f) : 0.0f;
    sLastUpdateNs = now;
    // Shown while the pause menu takes input (reported each game frame).
    bool wanted = sReady && sMenuSelecting.load() && now - sMenuReportedAt.load() < 250000000;
    sAlpha = wanted ? fminf(1.0f, sAlpha + dt / 0.15f) : fmaxf(0.0f, sAlpha - dt / 0.12f);
    if (sShown && !wanted && sUnsaved) {
        save();  // the menu closed
    } else if (sUnsaved && now - sChangedNs > 3000000000ll) {
        save();  // or three seconds after the last change, in case it never does
    }
    if (wanted != sShown) {
        port_log("vr settings: panel %s", wanted ? "shown" : "hidden");
    }
    sShown = wanted;

    float hitT = 0.0f;
    float px = 0.0f, py = 0.0f;
    if (wanted) {
        float dn = xm::dot(dir, sNormal);
        if (dn < -1e-4f) {
            float t = xm::dot(panelCenter() - origin, sNormal) / dn;
            xm::Vec3 p = origin + dir * t - panelCenter();
            float u = xm::dot(p, sRight) / panelWidthM() + 0.5f, v = xm::dot(p, sUp) / heightM() + 0.5f;
            if (t > 0.0f && u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f) {
                hitT = t;
                px = u * kTexW;
                py = (1.0f - v) * kTexH;
            }
        }
    }
    Hit over = hitT > 0.0f ? hitAt(px, py) : Hit{};
    sPointerPx = px;
    sPointerPy = py;
    // What the panel shows follows the settings and what its hints tell (the
    // render scale, the display's refresh rates...).
    if (wanted && !sDirty && shownState() != sShownState) {
        sDirty = true;
    }
    if (over != sHover) {
        sHover = over;
        sDirty = true;
        if (over.part != kNone) sTick = true;
    }
    bool onPanel = hitT > 0.0f;
    if (onPanel != sPointerOnPanel) {
        sPointerOnPanel = onPanel;
        port_log("vr settings: pointer %s the panel", onPanel ? "on" : "off");
    }
    // A click (A or the trigger) made on the panel belongs to it until
    // released; one that started elsewhere stays the game's.
    if (clickDown && !sClickDown && hitT > 0.0f) {
        char what[96];
        describe(over, what, sizeof(what));
        port_log("vr settings: click on %s", what);
        sOwnsClick = true;
        sPressed = over;
        sPressNs = sRepeatNs = now;
        if (over.part == kTabButton) sTab = over.index;
        if (over.part == kDefaults) resetTab();
        if (over.part == kToggle) setItem(over.index, itemValue(kTabs[sTab].items[over.index]) != 0.0f ? 0.0f : 1.0f);
        if (over.part == kMinus) stepItem(over.index, -1);
        if (over.part == kPlus) stepItem(over.index, 1);
        if (over.part == kScrollUp) scrollTab(-1);
        if (over.part == kScrollDown) scrollTab(1);
        sDirty = true;
    }
    if (sOwnsClick && clickDown) {
        if (sPressed.part == kTrack && hitT > 0.0f) {
            const Item& item = kTabs[sTab].items[sPressed.index];
            setItem(sPressed.index, item.min + (item.max - item.min) * (px - kTrackX0) / (kTrackX1 - kTrackX0));
        }
        // Held on - or +: repeats after a moment.
        if ((sPressed.part == kMinus || sPressed.part == kPlus) && over == sPressed && now - sPressNs > 450000000 && now - sRepeatNs > 130000000) {
            sRepeatNs = now;
            stepItem(sPressed.index, sPressed.part == kPlus ? 1 : -1);
        }
    }
    if (!clickDown) {
        if (sPressed.part != kNone) sDirty = true;
        sOwnsClick = false;
        sPressed = {};
    }
    sClickDown = clickDown;
    return hitT;
}

bool settingsOwnsClick() { return sOwnsClick; }

bool settingsPointerOnPanel() { return settingsShown() && sPointerOnPanel; }

void settingsScroll(int dir) {
    if (sReady && dir != 0) scrollTab(dir);
}

bool settingsShown() { return sReady && sAlpha > 0.0f; }

void settingsLayerSize(int* width, int* height) {
    *width = kTexW;
    *height = kTexH;
}

UiLayer settingsLayer() {
    UiLayer l;
    l.visible = settingsShown();
    l.changed = l.visible;  // a small image: redrawn each frame it is up (fade, reticle)
    xm::Mat4 basis = xm::Mat4::identity();
    xm::Vec3 axes[3] = {sRight, sUp, sNormal};
    for (int c = 0; c < 3; c++) {
        basis.at(0, c) = axes[c].x;
        basis.at(1, c) = axes[c].y;
        basis.at(2, c) = axes[c].z;
    }
    l.orientation = xm::quatFromMatrix(basis);
    l.position = panelCenter();
    l.width = panelWidthM();
    l.height = heightM();
    return l;
}

void settingsDrawLayer() {
    if (!sReady) return;
    if (sDirty) {
        drawPanel();
        upload();
        sDirty = false;
    }
    drawOverlayQuad(sTex, xm::scale(2.0f), sAlpha);
    // The laser's reticle is in the eye images, under this layer: the
    // panel shows where it points itself.
    if (sPointerOnPanel) {
        const float r = 13.0f;
        drawReticle2d(sPointerPx / kTexW * 2.0f - 1.0f, 1.0f - sPointerPy / kTexH * 2.0f, r / kTexW * 2.0f, r / kTexH * 2.0f);
    }
}

bool settingsTakeTick() {
    bool t = sTick;
    sTick = false;
    return t;
}

void settingsDraw(const xm::Mat4& viewProj) {
    if (!sReady || sAlpha <= 0.0f) return;
    if (sDirty) {
        drawPanel();
        upload();
        sDirty = false;
    }
    drawOverlayQuad(sTex, viewProj * sModel, sAlpha);
}

}  // namespace vr
