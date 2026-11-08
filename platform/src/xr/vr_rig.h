// VR camera rig: places the game world in the player's space for the VR view.
//
// Mario is held near a fixed anchor in front of the player and the world is
// scaled down around him (without Mario, the point the game camera watches).
// The world's up follows his anti-gravity direction.  Its yaw stays where it
// is: the game camera swinging round Mario turned the whole world around the
// player, the strongest cause of nausea; the player turns it in steps (snap
// turns), and it takes the game camera's yaw again only on a cut (a new
// area).  The game camera's pitch and roll never move the player's head.
// Moving follows smoothly with a small dead zone, ordinary jumps do not move
// the world, and a sudden change of gravity (a wall that becomes the floor)
// happens at once behind a short blink instead of turning the world.
#pragma once

#include "../gx/gl_renderer.h"
#include "xmath.h"

#include <unordered_map>

namespace vr {

struct RigParams {
    float scale = 1.0f / 500.0f;             // metres per game unit
    xm::Vec3 anchor = {0.0f, -0.8f, -1.5f};  // stage position of the watched point at the default scale (goes with scale)
    float posHalfLife = 0.12f;               // seconds
    float rotHalfLife = 0.35f;               // seconds
    float snapDistance = 3000.0f;            // game units: jump instead of glide
    float followDeadZone = 100.0f;           // game units Mario moves along the ground before the world follows
    float gravitySnapAngle = 0.785f;         // radians (45 deg): gravity jumping this far at once snaps behind a blink
    float minEyeElevation = 0.17f;           // radians (10 deg): the eye above Mario's horizon; below, the up catches up
    float maxUpLag = 1.75f;                  // radians (100 deg): the up trailing further snaps behind a blink
    float maxCatchUpRate = 2.0f;             // radians per second the up turns at most while catching up
    float shotDrop = 0.17f;                  // radians (10 deg): a held shot's watched point below straight ahead
    float gravityTurnRate = 2.1f;            // radians per second (120 deg): smooth gravity turns at most (PORT_GX_CAMERA_GRAVITY_SMOOTH)
    bool turnWithCamera = false;             // the old way: the yaw follows the game camera, smoothed
    float jumpDeadZone = 350.0f;             // game units Mario rises off the ground before the world follows
    float landingHalfLife = 0.25f;           // seconds: back on Mario after landing
    // Horizon lock: the world's up holds still while Mario's stays within
    // this angle of it (and the eye above his horizon); beyond, it re-levels
    // to his, turning at up to relevelRate, or at once behind a blink.  0
    // (the default): the up follows his continually (rotHalfLife).  His up
    // is the gravity field where he is (GameScene::draw3D), so that already
    // ignores slopes and objects underfoot and orbits round planets with him.
    float horizonLock = 0.0f;                // radians
    float relevelRate = 0.70f;               // radians per second (40 deg)
    bool relevelBlink = false;
    // Small planets (curved ground): the world shrinks until the planet's
    // radius is curvePlanetRadius times Mario's distance from the eye (the
    // same size in the view whatever the VR view's distance), the eye goes
    // to curveElevation above Mario's horizon, and the whole VR view tilts
    // round the player's head (a camera tilted down) until the planet's
    // centre is curveCentreBelow under straight ahead: the planet sits in
    // front of the player, seen from above, not under the view.  The ground's
    // radius is a sphere's (its gravity's centre to Mario, held over the
    // whole planetoid: GameScene; other gravity is never a small planet);
    // curveFar and nearer radii (game units)
    // bring the view in from 0 to smallPlanetView at curveNear and below
    // (Megaleg's Moon's first planet: about 2000 on its cage).  All on the
    // Dev settings' Camera tab (dev_planet_*).
    float smallPlanetView = 1.0f;            // 0 = off
    float curvePlanetRadius = 0.4f;          // of Mario's distance from the eye
    float curveElevation = 0.44f;            // radians (25 deg)
    float curveCentreBelow = 0.14f;          // radians (8 deg)
    float curveFar = 4500.0f, curveNear = 2200.0f;
    // A place's own framing (camera tweaks "turn" and "tilt", the camera
    // editor): the facing turned round the up (radians, to the left) and the
    // stage tilted round the head (radians, its far side down), on top of
    // everything else.
    float viewTurn = 0.0f, viewTilt = 0.0f;
    // and the VR view moved (metres at world size 1, stage axes: right, up,
    // towards the player), in every mode but a view held as set.
    xm::Vec3 viewOffset{0.0f, 0.0f, 0.0f};
    // A launch star's flight (PORT_GX_CAMERA_FLIGHT): the world's up holds,
    // the pivot follows Mario closely (flightFollow, no dead zone) and the
    // world shrinks to flightScale.  After it, until he is down and level
    // again, the up turns to his gravity at up to landingTurnRate (a blink
    // only past landingMaxLag) and the size comes back.
    // Through a flight the world faces the way Mario flies (his movement
    // along the ground, once faster than flightAlignSpeed): set behind a
    // blink as he gets going (when off by more than flightAlignAngle), then
    // followed loosely, only past flightTrackDeadZone and at most
    // flightTrackRate, so his weaving does not swing the world.
    float flightScale = 0.7f;
    float flightFollow = 0.0f;               // seconds (0: exactly on him; any lag at flight speeds is metres)
    float flightAlignSpeed = 600.0f;         // game units per second
    float flightAlignAngle = 0.52f;          // radians (30 deg)
    float flightTrackDeadZone = 0.44f;       // radians (25 deg)
    float flightTrackHalfLife = 1.2f;        // seconds
    float flightTrackRate = 0.79f;           // radians per second (45 deg)
    // Flying into a galaxy (PORT_GX_CAMERA_FLY_IN): behind his back at a
    // steady angle, so his heading is tracked closely, with no dead zone.
    float flyInTrackHalfLife = 0.3f;         // seconds
    float flyInTrackRate = 3.0f;             // radians per second
    float landingTurnRate = 1.57f;           // radians per second (90 deg)
    float landingMaxLag = 2.6f;              // radians (150 deg)
    // Away on a far point the game camera shows (PORT_GX_CAMERA_CENTRE_PLAYER
    // off): its watched point jumping this far in one update is a cut of the
    // camera, shown behind a blink.
    float shotCutDistance = 400.0f;          // game units
    // A demo's camera (PORT_GX_CAMERA_EVENT) facing this far from the
    // VR view's facing: with eventTurns, the VR view turns to it behind a
    // blink, and back to the facing from before the demo after it.  Off:
    // demos play in the gameplay view, without cuts (the player looks round
    // for a star appearing, a vine growing, a boss coming in).
    bool eventTurns = false;
    float eventTurnAngle = 1.31f;            // radians (75 deg)
    // Round a structure the game camera circles, where GameScene marks it
    // (PORT_GX_CAMERA_TOWER: chosen tower camera areas, not every one; the
    // whole Observatory is one): the VR view faces the structure's axis from
    // Mario's side as he goes round it, as the game camera does, so it never
    // comes between the player and him (outward from inside one,
    // PORT_GX_CAMERA_TOWER_INWARD).  Turned smoothly, eased (towerHalfLife)
    // and at most towerTurnRate (the turn vignette darkens the edges as it
    // turns), coming into one facing elsewhere too: never a blink.  A snap
    // turn in one is kept as an offset from the facing it keeps.
    float towerHalfLife = 0.5f;              // seconds
    float towerTurnRate = 0.79f;             // radians per second (45 deg)
    // The player's own turns: snap turns (pendingTurn), behind a blink, or
    // with snapTurnBlink off turned at turnSpeed; and the view behind Mario
    // on request (C: the left grip; the record's recentres count), turned
    // at turnSpeed when it is within recentreSmoothMax of where the view
    // faces, else behind a blink (even with snapTurnBlink off).  Turned at a constant speed, no easing
    // in or out (the user found ease-in uncomfortable for these).
    bool snapTurnBlink = true;               // the Comfort tab's "Snap turns"
    float turnSpeed = 3.1416f;               // radians per second (180 deg); "Turn speed"
    float recentreSmoothMax = 0.785f;        // radians (45 deg); the Comfort tab's "Recentre smoothly up to"
};

struct RigState {
    bool valid = false;
    // The last update's stage-from-world placement, for a view held
    // (PORT_GX_CAMERA_HOLD).
    xm::Mat4 lastStage = xm::Mat4::identity();
    bool lastStageValid = false;
    // Each stage's facing on first entering it (its key: CameraInfo::
    // stageKey), the "normal" orientation of a room: one kept so
    // (PORT_GX_CAMERA2_ENTRY_FACING, the dome) faces that again on coming
    // back, not as a demo's camera last did (the return after a star).
    std::unordered_map<uint32_t, xm::Vec3> stageFacing;
    uint32_t stageKey = 0;        // the stage of the last update (CameraInfo::stageKey; a change: a new stage)
    bool stageFresh = false;      // no gameplay frame yet since the stage began
    bool snapped = false;  // the last update jumped instead of gliding
    // Why it jumped (the event log): "first", "moved" (the target jumped
    // snapAmount game units), "gravity" (Mario's up jumped snapAmount
    // radians), "lag" (the up trailed his by snapAmount radians), "turn" (a
    // snap turn), "away" / "back" (to a far point the camera shows and back
    // to Mario, snapAmount game units), "shot" (that point jumped), "facing"
    // (a demo's camera turned snapAmount radians from the VR view's facing),
    // "home" (back to the facing from before a demo, snapAmount radians),
    // "flight" (behind Mario as a flight gets going, snapAmount radians),
    // "view" (into or out of a fixed view, snapAmount game units), "span"
    // (back on Mario after being carried along a path, game units).
    const char* snapCause = "";
    float snapAmount = 0.0f;
    float gravityRate = 0.0f;  // radians per second Mario's own up turned in the last update
    float gravityRateSmooth = 0.0f;  // the same over the last ~0.2 s
    float turnRate = 0.0f; // radians per second the world turned in the last update
    xm::Vec3 pivot{0, 0, 0};
    xm::Vec3 up{0, 1, 0};
    xm::Vec3 forward{0, 0, -1};
    // While Mario is off the ground the pivot stays this far below him
    // (0..jumpDeadZone), so the world holds still under a jump.
    float lift = 0.0f;
    bool centred = false;  // the last update centred Mario
    xm::Vec3 lastPlayer{0, 0, 0};
    // Snap turns asked for (radians about up; positive: the view goes round
    // Mario to the right), done at the next update.
    float pendingTurn = 0.0f;
    // Mario's up followed within about 0.1 s: gravity that jumps away from it
    // changed suddenly (a switch, a room's wall), not by Mario running round
    // a small planet (that it keeps up with).
    xm::Vec3 recentUp{0, 1, 0};
    xm::Vec3 lastGravity{0, 1, 0};  // Mario's up at the last update
    // Horizon lock: re-levelling now, and how fast it turns (eased in).
    bool relevelling = false;
    float relevelSpeed = 0.0f;
    // How far into the small planet view (0..1, eased).
    float curveAmount = 0.0f;
    float curveScale = 1.0f;  // the world's size on it, relative to the usual (eased)
    float fieldRadius = 0.0f;  // the planet's radius (a sphere's gravity, GameScene; 0: none)
    float easedRadius = 0.0f;  // fieldRadius eased from one planet's to the next (0: none)
    float viewTurn = 0.0f;     // RigParams::viewTurn this update (the axes turned by it)
    bool pose = false;         // a view held as set (PORT_GX_CAMERA_POSE)
    float groundRadius = 1e9f;  // the ground's radius in use this update (1e9: flat)
    // The VR view tilted round the head (radians; positive: what is ahead
    // rises), on small planets.  The stage is tilt * (anchor + the world).
    float tilt = 0.0f;
    // Where Mario is held and the world's scale this update (the params'
    // anchor and scale moved by the small-planet view).
    xm::Vec3 anchor{0.0f, -0.8f, -1.5f};
    float scale = 1.0f / 500.0f;
    // Launch star flights: in one, landing after one, and how far the world
    // is shrunk for it (0..1).
    bool inFlight = false, landing = false;
    float flightAmount = 0.0f;
    // Mario's movement through it (game units per second, smoothed), the
    // last target it was measured from, and whether the facing was set.
    xm::Vec3 flightVel{0, 0, 0}, flightPrev{0, 0, 0};
    bool flightPrevValid = false, flightAligned = false;
    int flightSamples = 0;  // updates measured since the last restart (a jump restarts it)
    // On a far point the game camera shows instead of Mario, or turned to a
    // demo's camera, the facing and up to come back to (homeValid), and the
    // point the camera watched last update.
    bool away = false, homeValid = false, event = false;
    xm::Vec3 homeForward{0, 0, -1}, homeUp{0, 1, 0};
    float overviewScale = 0.0f;  // the world's scale through an opening shot (0: none)
    xm::Vec3 lastWatch{0, 0, 0};
    // Snap turns taken while turning round a structure (PORT_GX_CAMERA_TOWER):
    // the facing kept is the structure's turned by this; cleared out of one.
    float towerBias = 0.0f;
    // The player's requests for the view behind Mario seen so far (-1: none
    // yet), the player's turn still to go (radians about up: a snap turn
    // without a blink, the view behind Mario), and this update's request
    // (for the log; radians, and whether it blinks).
    float recentres = -1.0f;
    float turnLeft = 0.0f;
    bool recentred = false, recentreBlink = false;
    float recentreAmount = 0.0f;
    // In a fixed view (PORT_GX_CAMERA_FIXED_VIEW): a room held still, its
    // centre level ahead, with the room's up; and the facing from before it,
    // back on Mario after it.
    bool fixedView = false;
    xm::Vec3 fixedHome{0, 0, -1};
    // Carried along a path (PORT_GX_CAMERA_SPAN, a vine): the world zoomed
    // out round the path's middle (eased there from where it was), its up
    // and facing held from the start.
    bool span = false;
    // A demo as the game camera's shots (PORT_GX_CAMERA_SHOTS): each shot's
    // framing, set at its blink and held (shotValid), and the camera's eye
    // and facing last update (a cut: either jumping).
    bool shotValid = false;
    xm::Vec3 shotPivot{0, 0, 0}, shotUp{0, 1, 0}, shotForward{0, 0, -1}, shotAnchor{0, -0.8f, -1.5f};
    float shotTilt = 0.0f;
    float shotElevation = 0.0f;  // the shot's height taken at its cut (radians)
    xm::Vec3 lastCamPos{0, 0, 0}, lastCamBack{0, 0, 1};
    xm::Vec3 spanPivot{0, 0, 0}, spanUp{0, 1, 0}, spanForward{0, 0, -1};
    float spanScale = 1.0f / 500.0f, spanGoal = 1.0f / 500.0f;
};

// Advances the rig towards the camera's framing by dt seconds and returns
// stage-from-view (the game's view space to the player's space, metres).
xm::Mat4 updateRig(RigState& rig, const RigParams& params, const gpu::CameraInfo& cam, float dt);

// Stage-space point / direction -> game world, for the rig's current state.
xm::Vec3 stageToWorld(const RigState& rig, const RigParams& params, xm::Vec3 p);
xm::Vec3 stageDirToWorld(const RigState& rig, xm::Vec3 d);
// Where Mario (the pivot) is in the stage: the anchor, tilted.
xm::Vec3 pivotInStage(const RigState& rig);
// The view as it is now, as a held view's 14 numbers (PORT_GX_CAMERA_POSE):
// the pivot, the facing (turned), the up, the scale, the anchor, the tilt.
void rigPose(const RigState& rig, float out[14]);

// Row-major copy for gpu::EyeView.
void toRowMajor(const xm::Mat4& m, float out[16]);

// Fills the eye's cutaway around the player (gpu::EyeView::focus / cut) for
// eye-from-game-view `eyeFromView`.  `amount` (0..1) grows it in and out;
// `widen` scales the cone (tests).
void setCutaway(gpu::EyeView& ev, const xm::Mat4& eyeFromView, const gpu::CameraInfo& cam, float amount, float widen = 1.0f);

}  // namespace vr
