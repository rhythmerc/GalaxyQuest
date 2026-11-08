#include "vr_rig.h"

#include <math.h>
#include <string.h>

#include "port/port.h"

namespace vr {

namespace {

xm::Vec3 vec(const float* p) { return {p[0], p[1], p[2]}; }

// Removes the component of v along unit n.
xm::Vec3 flatten(xm::Vec3 v, xm::Vec3 n) { return v - n * xm::dot(v, n); }

float blend(float dt, float halfLife) { return halfLife > 0.0f ? 1.0f - exp2f(-dt / halfLife) : 1.0f; }

float angleBetween(xm::Vec3 a, xm::Vec3 b) { return acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(a, b)))); }

// Rotation taking unit vector a to unit vector b (the shortest way).
xm::Quat rotationBetween(xm::Vec3 a, xm::Vec3 b) {
    xm::Vec3 c = xm::cross(a, b);
    float d = xm::dot(a, b);
    if (d < -0.9999f) {
        // Opposite: half a turn about any axis at right angles to a.
        xm::Vec3 axis = xm::normalize(xm::cross(fabsf(a.x) < 0.9f ? xm::Vec3{1, 0, 0} : xm::Vec3{0, 1, 0}, a));
        return {axis.x, axis.y, axis.z, 0.0f};
    }
    float w = 1.0f + d;
    float n = sqrtf(w * w + xm::dot(c, c));
    return {c.x / n, c.y / n, c.z / n, w / n};
}

// Turns `v` about unit `axis` by `angle` radians.
xm::Vec3 turn(xm::Vec3 v, xm::Vec3 axis, float angle) {
    float h = angle * 0.5f;
    xm::Quat q{axis.x * sinf(h), axis.y * sinf(h), axis.z * sinf(h), cosf(h)};
    return xm::rotate(q, v);
}

// How high the eye is above Mario's horizon (radians), for the world's
// current up and facing: the eye sits at the anchor from Mario.
float eyeElevation(const RigState& rig, xm::Vec3 up) {
    xm::Vec3 eye = rig.up * -rig.anchor.y + rig.forward * rig.anchor.z;  // from Mario, metres (anchor z < 0: behind)
    float height = xm::dot(eye, up);
    return atan2f(height, xm::length(eye - up * height));
}

}  // namespace

// World axes of the rig: right, up, back map to stage X, Y, Z (the facing
// turned by the place's own turn).
static void rigAxes(const RigState& rig, xm::Vec3* r, xm::Vec3* u, xm::Vec3* b) {
    xm::Vec3 f = rig.forward;
    if (rig.viewTurn != 0.0f) {
        float c = cosf(rig.viewTurn), s = sinf(rig.viewTurn);
        xm::Vec3 side = xm::cross(rig.up, rig.forward);  // to the left
        f = rig.forward * c + side * s;
    }
    *r = xm::normalize(xm::cross(f, rig.up));
    *u = rig.up;
    *b = xm::normalize(f) * -1.0f;
}

namespace {
// World-from-view: inverse of the game camera's (rigid) view matrix.
xm::Mat4 worldFromViewOf(const gpu::CameraInfo& cam) {
    xm::Mat4 worldFromView = xm::Mat4::identity();
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            worldFromView.at(i, j) = cam.view[j * 4 + i];  // transpose of the rotation
        }
    }
    xm::Vec3 t{cam.view[3], cam.view[7], cam.view[11]};
    for (int i = 0; i < 3; i++) {
        worldFromView.at(i, 3) = -(worldFromView.at(i, 0) * t.x + worldFromView.at(i, 1) * t.y + worldFromView.at(i, 2) * t.z);
    }
    return worldFromView;
}
}  // namespace

xm::Mat4 updateRig(RigState& rig, const RigParams& params, const gpu::CameraInfo& cam, float dt) {
    // A stage just entered: begun afresh, facing as the game camera does
    // there (as on walking in), with no facing of the last stage's to come
    // back to.  Kept, the galaxy's facing came back with the view in the
    // dome after a star (cut away to the dome's demo, its facing saved as
    // the one to return to).
    // (Nor shown away from Mario still: held through the dome's departure,
    // the view was "away" into Good Egg's opening shots, which then kept the
    // dome's up instead of taking the shot's, the planet tilted.)
    if (cam.stageKey != 0 && cam.stageKey != rig.stageKey) {
        rig.stageKey = cam.stageKey;
        rig.valid = false;
        rig.homeValid = false;
        rig.event = false;
        rig.away = false;
        rig.stageFresh = true;
    }
    // Held (PORT_GX_CAMERA_HOLD): the world stays exactly where it was.
    if ((cam.flags & PORT_GX_CAMERA_HOLD) && rig.valid && rig.lastStageValid) {
        rig.snapped = false;
        return rig.lastStage * worldFromViewOf(cam);
    }
    // Camera basis in world space: the view matrix rows are the camera's
    // right / up / back axes.
    xm::Vec3 camUp{cam.view[4], cam.view[5], cam.view[6]};
    xm::Vec3 camBack{cam.view[8], cam.view[9], cam.view[10]};

    bool player = (cam.flags & PORT_GX_CAMERA_PLAYER) != 0;
    // Up is against Mario's gravity, so he always stands upright.  The
    // camera's watch-up vector is the fallback (while Mario has no gravity):
    // some camera modes report plain world up there, which turned the
    // VR view (and with it the controls) upside down on small planets.
    xm::Vec3 up = vec(cam.playerUp);
    if (!player || xm::length(up) < 0.5f) {
        up = vec(cam.watchUp);
    }
    up = xm::normalize(up);
    if (xm::length(up) < 0.5f) {
        up = xm::normalize(camUp);
    }
    // Level (PORT_GX_CAMERA_LEVEL, chosen zones): with an up given, that
    // instead of his (the horizon of the face of a disc he was last on,
    // while he climbs something else); without, his own, as anywhere (on the
    // disc itself, turning with him round its rim).
    bool levelZone = player && (cam.flags & PORT_GX_CAMERA_LEVEL);
    if (levelZone && xm::length(vec(cam.heldUp)) > 0.5f) {
        up = xm::normalize(vec(cam.heldUp));
    }
    // The game camera showing something far from Mario (a demo's camera on
    // a star appearing elsewhere, a door opening; PORT_GX_CAMERA_CENTRE_PLAYER
    // off while he is there): the VR view goes to the point it watches behind
    // a blink, facing as the camera does, and its up holds there (the
    // camera's up at the blink: a camera rolling through its shot does not
    // turn the world).  A cut of the camera (its watched point jumping) is
    // another blink; back on Mario, a blink, facing as before.
    bool centre = player && (cam.flags & PORT_GX_CAMERA_CENTRE_PLAYER) != 0;
    // (Without Mario, as through a galaxy's opening shots, the same.)
    bool away = !centre;
    bool overview = (cam.flags & PORT_GX_CAMERA_OVERVIEW) != 0;
    xm::Vec3 watch = vec(cam.watch);
    bool leaving = rig.valid && away && !rig.away;
    bool returning = rig.valid && !away && rig.away;
    // A cut: the watched point jumping shotCutDistance, or half a metre in
    // the room at the world's scale (a shot of a whole planet moves far).
    float cutDistance = fmaxf(params.shotCutDistance, 0.5f / fmaxf(rig.scale, 1e-6f));
    bool shotCut = rig.valid && away && rig.away && xm::length(watch - rig.lastWatch) > cutDistance;
    float shotJump = rig.valid ? xm::length(watch - rig.lastWatch) : 0.0f;
    rig.lastWatch = watch;
    // Demos as the game camera's shots (PORT_GX_CAMERA_SHOTS): a cut is also
    // the camera's eye or its facing jumping (a new angle on the same point).
    bool shots = away && (cam.flags & PORT_GX_CAMERA_SHOTS) != 0;
    {
        xm::Vec3 camPos = vec(cam.pos);
        if (shots && rig.valid && rig.away && !shotCut &&
            (xm::length(camPos - rig.lastCamPos) > cutDistance || angleBetween(xm::normalize(camBack), rig.lastCamBack) > 0.35f)) {
            shotCut = true;
            shotJump = xm::length(camPos - rig.lastCamPos);
        }
        rig.lastCamPos = camPos;
        rig.lastCamBack = xm::normalize(camBack);
    }
    if (away) {
        if (rig.away && !shotCut) {
            up = rig.up;
        } else {
            xm::Vec3 u = vec(cam.watchUp);
            up = xm::length(u) > 0.5f ? xm::normalize(u) : xm::normalize(camUp);
        }
    }
    // The game camera's facing along the ground: the yaw the VR view takes on
    // a cut.  The more the camera looks down, the more its up vector (the top
    // of the picture) says it: seen from straight above, as over the Dino
    // Piranha's planet, the view direction alone has no horizontal part.
    xm::Vec3 fwd = flatten(camBack * -1.0f + camUp * fmaxf(0.0f, xm::dot(camBack, up)), up);
    if (xm::length(fwd) < 1e-3f) {
        fwd = flatten(camUp, up);
    }
    fwd = xm::normalize(fwd);

    // The VR view holds Mario, not the point the game camera watches: that
    // point leads, trails or frames things for a camera 10-20 m away, while
    // the player's eye sits a fixed distance from the anchor.  On a small
    // planet it trailed Mario through the planet (up to 1000 units below
    // him around the Dino Piranha's), which put the eye inside it.  Jumps:
    // the pivot stays at the height Mario left the ground from until he is
    // jumpDeadZone above it (the game camera's own jump damping did that).
    // The watched point stays the pivot where the game shows something
    // else (PORT_GX_CAMERA_CENTRE_PLAYER off: event cameras aimed far away).
    xm::Vec3 target = watch;
    // A launch star's flight, and the landing after it (until Mario is down
    // and the world level again).
    bool flight = (cam.flags & PORT_GX_CAMERA_FLIGHT) != 0;
    bool grounded = (cam.flags & PORT_GX_CAMERA_GROUNDED) != 0;
    if (flight && !rig.inFlight) rig.landing = false;
    if (!flight && rig.inFlight) rig.landing = true;
    rig.inFlight = flight;
    bool flying = flight || (rig.landing && !grounded);
    if (centre) {
        xm::Vec3 p = vec(cam.player);
        if (rig.valid && rig.centred && !grounded && !flight && !rig.landing) {
            rig.lift = fminf(params.jumpDeadZone, fmaxf(0.0f, rig.lift + xm::dot(p - rig.lastPlayer, up)));
        } else {
            rig.lift -= rig.lift * blend(dt, params.landingHalfLife);
        }
        rig.lastPlayer = p;
        target = p - up * rig.lift;
    }
    rig.centred = centre;

    // Which way Mario flies (see RigParams::flightAlignSpeed), measured
    // whenever he is there (also while the view is away on an opening's
    // shot, so it faces his heading as it comes back to him mid-flight).
    if (player && dt > 0.0f) {
        xm::Vec3 p = vec(cam.player);
        if (rig.flightPrevValid) {
            xm::Vec3 v = (p - rig.flightPrev) * (1.0f / dt);
            if (xm::length(v) > 15000.0f) {
                // A jump, not a flight (put elsewhere, or the view coming
                // back to him from an opening's shot): measured afresh.  Taken
                // in, it set the fly-in's facing the wrong way round.
                rig.flightVel = {0, 0, 0};
                rig.flightSamples = 0;
            } else {
                rig.flightVel = rig.flightVel + (v - rig.flightVel) * blend(dt, 0.25f);
                rig.flightSamples++;
            }
        }
        rig.flightPrev = p;
        rig.flightPrevValid = true;
    } else if (!player) {
        rig.flightVel = {0, 0, 0};
        rig.flightPrevValid = false;
        rig.flightSamples = 0;
    }
    if (!flying) rig.flightAligned = false;
    xm::Vec3 flightAlong = flatten(rig.flightVel, rig.valid ? rig.up : up);
    // (Only after a few updates measured: a tenth of a second at 60 Hz.)
    bool flightHeading = flying && centre && rig.flightPrevValid && rig.flightSamples >= 6 && xm::length(flightAlong) > params.flightAlignSpeed;
    xm::Vec3 flightDir = flightHeading ? xm::normalize(flightAlong) : fwd;
    // A launch star's path known at the launch (PORT_GX_CAMERA_FLIGHT_PATH,
    // words 34-39 a line along it): its heading from the start, not measured
    // from his speed once he is going (that blinked mid-flight).
    bool flightPath = flying && centre && (cam.flags & PORT_GX_CAMERA_FLIGHT_PATH) != 0;
    xm::Vec3 pathAlong = vec(cam.towerAxis) - vec(cam.towerPoint);
    if (flightPath) {
        xm::Vec3 f = flatten(pathAlong, rig.valid ? rig.up : up);
        if (xm::length(f) > 1.0f) {
            flightDir = xm::normalize(f);
            flightHeading = true;
        }
    }

    // A demo's camera facing far from the VR view (Mario posing with a star
    // towards it while the player sees his back): turned to its facing
    // behind a blink; after the demo, back to the facing from before it.
    bool event = (cam.flags & PORT_GX_CAMERA_EVENT) != 0 && !flight;
    xm::Vec3 heldForward = rig.forward;
    {
        xm::Vec3 f = flatten(rig.forward, up);
        heldForward = xm::length(f) > 1e-3f ? xm::normalize(f) : fwd;
    }
    xm::Vec3 homeNow = heldForward;  // the facing from before the demo, at Mario's up now
    if (rig.homeValid) {
        xm::Vec3 f = flatten(xm::rotate(rotationBetween(rig.homeUp, up), rig.homeForward), up);
        if (xm::length(f) > 1e-3f) homeNow = xm::normalize(f);
    }
    // A star's grab (PORT_GX_CAMERA2_FACE_PLAYER): facing Mario's front, so
    // he poses at the player, whatever the game camera's swoop does.
    bool facePlayer = event && centre && (cam.flags2 & PORT_GX_CAMERA2_FACE_PLAYER) != 0;
    if (facePlayer) {
        xm::Vec3 f = flatten(vec(cam.playerFront) * -1.0f, up);
        if (xm::length(f) > 1e-3f) fwd = xm::normalize(f);
    }
    float facingOff = angleBetween(heldForward, fwd);
    bool facing = (params.eventTurns || facePlayer) && rig.valid && event && !leaving && !returning &&
                  facingOff > (facePlayer ? 0.35f : params.eventTurnAngle);
    // Back on Mario while the demo's camera still faces far from the facing
    // to come back to: its facing instead.
    bool returnToCamera = params.eventTurns && returning && event && angleBetween(homeNow, fwd) > params.eventTurnAngle;
    bool home = rig.valid && !event && rig.event && !away && !returning && rig.homeValid && angleBetween(heldForward, homeNow) > 0.17f;

    // A fixed view (PORT_GX_CAMERA_FIXED_VIEW, chosen rooms): the player's
    // eyes at the room's fixed eye, facing its centre, level, with the
    // room's up (not Mario's), still but for the head; in and out behind a
    // blink.  Also through an event camera near Mario (a pipe's exit into
    // the room), so it is there from the moment he arrives.
    bool fixedView = rig.valid && centre && !flight && !rig.landing && (cam.flags & PORT_GX_CAMERA_FIXED_VIEW) != 0;
    bool fixedEnter = fixedView && !rig.fixedView;
    // Carried along a path (PORT_GX_CAMERA_SPAN, a vine to the next
    // planet): one zoom out to the whole path, held still; back on Mario
    // behind a blink once he has landed.
    bool span = rig.valid && player && (cam.flags & PORT_GX_CAMERA_SPAN) != 0;
    bool spanEnter = span && !rig.span;
    bool spanLeave = rig.valid && !span && rig.span;
    // A launch star's flight shown whole (a span with its path): faced side
    // on, so its arc runs across the view, not away into it; turned there
    // behind one blink at the launch if it is far off (not mid-flight).
    bool flightFrame = span && (cam.flags & PORT_GX_CAMERA_FLIGHT_PATH) != 0;
    xm::Vec3 sideOn = heldForward;
    bool flightFrameTurn = false;
    if (flightFrame && spanEnter) {
        xm::Vec3 s = flatten(xm::cross(up, pathAlong), up);
        if (xm::length(s) > 1e-3f) {
            sideOn = xm::normalize(s);
            if (xm::dot(sideOn, heldForward) < 0.0f) sideOn = sideOn * -1.0f;
        }
        flightFrameTurn = angleBetween(heldForward, sideOn) > params.flightAlignAngle;
    }
    bool fixedLeave = rig.valid && !fixedView && rig.fixedView;
    // A view held as it was set (PORT_GX_CAMERA_POSE: the camera editor's
    // "This view"): in and out behind a blink.
    bool pose = rig.valid && (cam.flags & PORT_GX_CAMERA_POSE) != 0;
    bool poseChange = rig.valid && pose != rig.pose;
    if (fixedEnter) {
        xm::Vec3 f = flatten(rig.forward, up);
        rig.fixedHome = xm::length(f) > 1e-3f ? xm::normalize(f) : fwd;
    }

    // Round a structure (RigParams::towerHalfLife): the facing from Mario's side
    // towards its axis (from inside one, away from it), turned by the snap
    // turns taken in it.  Not with Mario on the axis, nor through flights
    // and demos, which have their own facing.
    bool tower = !fixedView && rig.valid && centre && !flight && !rig.landing && !event && (cam.flags & PORT_GX_CAMERA_TOWER) != 0;
    xm::Vec3 towerFacing = heldForward;
    if (tower) {
        xm::Vec3 axis = vec(cam.towerAxis);
        axis = xm::length(axis) > 1e-3f ? xm::normalize(axis) : xm::Vec3{0, 1, 0};
        xm::Vec3 out = vec(cam.player) - vec(cam.towerPoint);
        out = out - axis * xm::dot(axis, out);
        xm::Vec3 f = flatten((cam.flags & PORT_GX_CAMERA_TOWER_INWARD) ? out : out * -1.0f, up);
        // A drum (CAM_TYPE_TRUNDLE) lying on its side, its axis level in the
        // VR view: facing the axis would look down into it, so the facing is
        // along Mario's way round it, out crossed with the axis, as the game
        // camera looks (CameraTrundle::calc).  Standing (Good Egg's
        // ReverseGravityTowerZone c:0002, held upright by its entrance
        // horizon) it is faced as a tower: along the way round it the wall
        // filled half the view.
        if ((cam.flags & PORT_GX_CAMERA_TOWER_TRUNDLE) && fabsf(xm::dot(axis, up)) < 0.7071f) f = flatten(xm::cross(out, axis), up);
        if (xm::length(out) > 50.0f && xm::length(f) > 1e-3f) {
            towerFacing = xm::normalize(flatten(turn(xm::normalize(f), up, rig.towerBias), up));
        } else {
            tower = false;
        }
    }
    if (!(cam.flags & PORT_GX_CAMERA_TOWER)) rig.towerBias = 0.0f;

    // (Not from a view held still: its pivot stays put while Mario moves.)
    float moved = rig.valid && !rig.fixedView && !rig.span && !rig.pose && !pose ? xm::length(target - rig.pivot) : 0.0f;

    // Moved elsewhere at once (a pipe's exit): there behind a blink, facing
    // as the game camera does (below).
    bool teleport = rig.valid && (cam.flags & PORT_GX_CAMERA_TELEPORT) != 0;
    bool flightAlign = rig.valid && flight && flightHeading && !rig.flightAligned && !span;
    float flightOff = 0.0f;
    if (flightAlign) {
        xm::Vec3 f = flatten(rig.forward, rig.up);
        flightOff = xm::length(f) > 1e-3f ? angleBetween(xm::normalize(f), flightDir) : 3.14159f;
        rig.flightAligned = true;
        flightAlign = flightOff > params.flightAlignAngle;
    }
    bool cut = !rig.valid || teleport || leaving || returning || shotCut || facing || home || flightAlign || fixedLeave || spanLeave || flightFrameTurn || poseChange ||
               moved > (flight || rig.landing ? 30000.0f : params.snapDistance);
    float gravityStep = rig.valid ? acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(rig.lastGravity, up)))) : 0.0f;
    rig.gravityRate = dt > 0.0f ? gravityStep / dt : 0.0f;
    if (gravityStep < 0.3f && (cam.flags & PORT_GX_CAMERA_GROUNDED)) {  // walking: not gravity switches, not flights
        rig.gravityRateSmooth += (rig.gravityRate - rig.gravityRateSmooth) * blend(dt, 0.2f);
    }
    rig.lastGravity = up;

    // The planet's radius: the game's (cam.groundRadius: a sphere's gravity
    // only, held over the whole planetoid; GameScene).  Not how fast
    // Mario's gravity turned as he walked (as before): a disc's rim and the
    // corners between flat faces turn it as fast as a small sphere does.
    if (centre) rig.fieldRadius = cam.groundRadius;
    float ramp = fmaxf(params.curveFar - params.curveNear, 1.0f);
    bool curveNow = leaving || returning || spanLeave || (rig.valid && (cam.flags & PORT_GX_CAMERA_TELEPORT) != 0);
    // The planet's shape (its fit, the tilt putting its centre ahead) from
    // one radius to another, eased (stepping up a planetoid's tiers, one
    // sphere at growing distances: Good Egg's c:00ca, replay 20261107-125608
    // marks 8-11; taken at once, the planet dropped in the view at each
    // tier), and off a planet the last one's kept while the view's amount
    // eases out (dropped at once, the horizon tilted in a frame as a launch
    // star took Mario out of its reach: marks 3-4).
    if (curveNow || !rig.valid) {
        rig.easedRadius = rig.fieldRadius;
    } else if (rig.fieldRadius > 0.0f) {
        rig.easedRadius = rig.easedRadius > 0.0f ? rig.easedRadius + (rig.fieldRadius - rig.easedRadius) * blend(dt, 0.4f) : rig.fieldRadius;
    }
    float radius = rig.fieldRadius > 0.0f ? rig.fieldRadius : 1e9f;  // the view's amount
    float shapeRadius = rig.easedRadius > 0.0f ? rig.easedRadius : 1e9f;
    rig.groundRadius = radius;
    // (Not while away on a point the camera shows elsewhere: a star's grab
    // far from the planet was framed as if on it.  Going there and back is a
    // blink, so the view's change is done at once then, as it is landing
    // after a vine's path.)
    float curveGoal = away ? 0.0f : fminf(1.0f, fmaxf(0.0f, (params.curveFar - radius) / ramp)) * params.smallPlanetView;
    rig.curveAmount += (curveGoal - rig.curveAmount) * (curveNow ? 1.0f : blend(dt, 0.8f));
    // Mario's place and the world's scale for this update: on curved ground
    // the eye goes round him (same distance) to curveElevation, the world
    // shrinks to fit the planet, and the VR view tilts round the head so the
    // planet is ahead of the player.
    // The anchor is set for the usual world size and goes with it: a bigger
    // world puts the eye as much further from Mario, so Mario keeps his
    // size in the view and only the world's size changes.
    {
        xm::Vec3 a = params.anchor * (params.scale * 500.0f);
        float d0 = sqrtf(a.y * a.y + a.z * a.z);
        // The planet's radius in the view at the usual scale is radius *
        // scale; shrunk to curvePlanetRadius * d0.
        float planetFit = fminf(1.0f, params.curvePlanetRadius * d0 / fmaxf(shapeRadius * params.scale, 1e-6f));
        rig.curveScale += (1.0f + curveGoal * (planetFit - 1.0f) - rig.curveScale) * (curveNow ? 1.0f : blend(dt, 0.8f));
        float e0 = atan2f(-a.y, -a.z);
        float e = e0 + rig.curveAmount * (params.curveElevation - e0);
        rig.anchor = {a.x, -d0 * sinf(e), -d0 * cosf(e)};
        rig.scale = params.scale * rig.curveScale;
        // The planet's centre is its radius under Mario: tilt until it is
        // curveCentreBelow under straight ahead.
        float below = 0.0f;
        if (shapeRadius < params.curveFar) {
            float rs = shapeRadius * rig.scale;
            below = fmaxf(0.0f, atan2f(-(rig.anchor.y - rs), -rig.anchor.z) - params.curveCentreBelow);
        }
        rig.tilt = rig.curveAmount * below;
    }
    // Shrunk through a flight: the world streams past at a calmer pace.
    float flightGoal = flying ? 1.0f : 0.0f;
    rig.flightAmount += (flightGoal - rig.flightAmount) * blend(dt, flightGoal > rig.flightAmount ? 0.25f : 0.6f);
    rig.scale *= 1.0f - rig.flightAmount * (1.0f - params.flightScale);
    // A sudden change of gravity (a gravity switch, walking over the edge of
    // a box-shaped room) or a snap turn: done at once behind a blink (the
    // caller fades from black), not as a turn of the whole world.  Sudden:
    // away from where it was a moment ago; running round a small planet turns
    // it steadily, and the world turns with it smoothly.
    // (Not in a flight, whose up holds, nor landing after one: that turns
    // smoothly to the planet arrived at.)
    // In a level zone only a near half turn: stepping over a disc's edge
    // swings his gravity 50-70 degrees at once, and the world is to turn
    // with him there (the up's smoothing can't turn through opposite ups).
    float snapAngle = levelZone ? 2.1f : params.gravitySnapAngle;
    // (Not in a view held still: it keeps its own up.)
    bool flip = rig.valid && !flight && !rig.landing && !pose && acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(rig.recentUp, up)))) > snapAngle;
    // So does an up trailing Mario's very far (thrown round a small planet);
    // not in a level zone, where walking round a disc's rim turns it fast
    // and it is to turn with him, not blink (it catches up).
    flip = flip || (rig.valid && !flight && !levelZone && !pose && acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(rig.up, up)))) > (rig.landing ? params.landingMaxLag : params.maxUpLag));
    // The horizon lock's re-levelling, with a blink.
    float lockAngle = params.horizonLock + rig.curveAmount * 0.35f;  // wider on small planets
    bool relevelBlink = rig.valid && params.horizonLock > 0.0f && params.relevelBlink && !flight && !rig.landing &&
                        (angleBetween(rig.up, up) > lockAngle || eyeElevation(rig, up) < params.minEyeElevation);
    flip = flip || relevelBlink;
    // Turned smoothly instead, where asked (PORT_GX_CAMERA_GRAVITY_SMOOTH:
    // a planetoid of flat faces, whose every edge was a blink): the up
    // below turns all the way to Mario's, however far.
    bool gravitySmooth = (cam.flags & PORT_GX_CAMERA_GRAVITY_SMOOTH) != 0;
    if (gravitySmooth) flip = false;
    // Snap turns without a blink (snapTurnBlink off): turned at turnSpeed
    // (round a structure, as its facing's offset).
    if (!params.snapTurnBlink && rig.valid && rig.pendingTurn != 0.0f && !fixedView && !span) {
        if (cam.flags & PORT_GX_CAMERA_TOWER) {
            rig.towerBias += rig.pendingTurn;
        } else {
            rig.turnLeft += rig.pendingTurn;
        }
        rig.pendingTurn = 0.0f;
    }
    // The view behind Mario, asked for (RigParams::recentreSmoothMax): his
    // facing along the ground.  Not where the facing isn't the player's (a
    // fixed room, a vine's path, a flight, a far point the camera shows).
    rig.recentred = false;
    bool recentreAsk = rig.valid && rig.recentres >= 0.0f && cam.recentres != rig.recentres;
    rig.recentres = cam.recentres;
    if (recentreAsk && centre && !fixedView && !span && !flight) {
        xm::Vec3 want = flatten(vec(cam.playerFront), rig.up);
        xm::Vec3 fl = flatten(rig.forward, rig.up);
        if (xm::length(want) > 1e-3f && xm::length(fl) > 1e-3f) {
            want = xm::normalize(want);
            fl = xm::normalize(fl);
            float off = atan2f(xm::dot(xm::cross(fl, want), rig.up), xm::dot(fl, want));
            rig.recentred = true;
            rig.recentreAmount = off;
            // (Past the angle always a blink, whatever snap turns do: the
            // snap turns' own setting is converted above, before this.)
            rig.recentreBlink = fabsf(off) > params.recentreSmoothMax;
            if (rig.recentreBlink) {
                rig.pendingTurn += off;  // a blink, as a snap turn's (round a structure, its offset too)
            } else if (cam.flags & PORT_GX_CAMERA_TOWER) {
                rig.towerBias += off;  // the structure's facing turns there smoothly
            } else {
                rig.turnLeft = off;
            }
        }
    }
    bool snapTurn = rig.valid && rig.pendingTurn != 0.0f;
    if (fixedView || span) {
        // Held still: Mario's gravity turning (walking onto a wall of the
        // room, swung round on a vine) and snap turns change nothing, so no
        // blink.
        flip = false;
        snapTurn = false;
        rig.pendingTurn = 0.0f;
    }
    rig.snapped = cut || flip || snapTurn || fixedEnter;
    if (cut) {
        rig.snapCause = !rig.valid      ? "first"
                        : teleport      ? "teleport"
                        : leaving       ? "away"
                        : returning     ? "back"
                        : shotCut       ? "shot"
                        : facing        ? "facing"
                        : home          ? "home"
                        : flightAlign   ? "flight"
                        : fixedLeave    ? "view"
                        : spanLeave     ? "span"
                        : flightFrameTurn ? "framed"
                        : poseChange    ? "pose"
                                        : "moved";
        rig.snapAmount = shotCut ? shotJump : facing ? facingOff : home ? angleBetween(heldForward, homeNow) : flightAlign ? flightOff : flightFrameTurn ? angleBetween(heldForward, sideOn) : moved;
    } else if (flip) {
        float jump = acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(rig.recentUp, up))));
        float lag = acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(rig.up, up))));
        bool sudden = jump > snapAngle;
        rig.snapCause = sudden ? "gravity" : lag > params.maxUpLag ? "lag" : "relevel";
        rig.snapAmount = sudden ? jump : lag;
    } else if (snapTurn) {
        rig.snapCause = "turn";
        rig.snapAmount = rig.pendingTurn;
    } else if (fixedEnter) {
        rig.snapCause = "view";
        rig.snapAmount = xm::length(vec(cam.towerPoint) - target);
    }
    rig.recentUp = rig.snapped ? up : xm::normalize(rig.recentUp + (up - rig.recentUp) * blend(dt, 0.07f));
    if (rig.snapped) {
        rig.turnLeft = 0.0f;
        rig.relevelling = false;
        rig.relevelSpeed = 0.0f;
        if (cut) rig.landing = false;
    }
    if (cut) {
        if (centre) {
            target = target + up * rig.lift;
            rig.lift = 0.0f;
        }
        rig.pivot = target;
        if ((leaving || facing) && !rig.homeValid) {
            // (A detour already under way keeps the facing from before it.)
            rig.homeForward = rig.forward;
            rig.homeUp = rig.up;
            rig.homeValid = true;
        } else if (away && !rig.away && !rig.valid) {
            rig.homeValid = false;  // away from the start: no facing to come back to
        }
        if (flightAlign || (returning && flight && flightHeading)) {
            // Behind Mario as he flies (the up holds through the flight);
            // coming back to him mid-flight, at once (one blink, not two).
            xm::Vec3 f = flatten(flightDir, flightAlign ? rig.up : up);
            rig.forward = xm::length(f) > 1e-3f ? xm::normalize(f) : rig.forward;
            rig.flightAligned = true;
            if (returning) rig.homeValid = false;
        } else if ((returning && rig.homeValid && !returnToCamera) || home) {
            // The facing from before, carried over to Mario's up now.
            rig.forward = homeNow;
            rig.homeValid = false;
        } else if (fixedLeave) {
            xm::Vec3 f = flatten(rig.fixedHome, up);
            rig.forward = xm::length(f) > 1e-3f ? xm::normalize(f) : fwd;
        } else if (spanLeave) {
            xm::Vec3 f = flatten(rig.spanForward, up);
            rig.forward = xm::length(f) > 1e-3f ? xm::normalize(f) : fwd;
        } else if (teleport && !returning) {
            // The game camera's yaw, as for a new area.  The facing from
            // before the pipe carried over (as it was) can be anything there:
            // out of Good Egg's walled room it was the one from before the
            // room, and put the view behind a wall on the disc's underside.
            rig.forward = fwd;
        } else {
            rig.forward = fwd;  // a new area: the game camera's yaw
        }
        if (!flightAlign) rig.up = up;
        // A room kept as first entered (PORT_GX_CAMERA2_ENTRY_FACING): on
        // Mario for the first time since coming back, its facing from then
        // (the dome after a star came back as the return demo's camera
        // last faced, 40 degrees off).
        if (rig.stageFresh && centre && !flight && (cam.flags2 & PORT_GX_CAMERA2_ENTRY_FACING)) {
            auto it = rig.stageFacing.find(cam.stageKey);
            xm::Vec3 f = it != rig.stageFacing.end() ? flatten(it->second, up) : xm::Vec3{0, 0, 0};
            if (xm::length(f) > 1e-3f) {
                rig.forward = xm::normalize(f);
                port_log("vr event: facing as on first entering stage %08x", cam.stageKey);
            }
        }
        rig.valid = true;
    }
    // The stage's first gameplay frame (on Mario, no demo, not flying): its
    // facing, kept for coming back to it (only the first time it is
    // entered).
    if (rig.stageFresh && rig.valid && centre && !event && !flying && cam.stageKey != 0) {
        rig.stageFresh = false;
        if (rig.stageFacing.emplace(cam.stageKey, rig.forward).second) {
            if (cam.flags2 & PORT_GX_CAMERA2_ENTRY_FACING) {
                port_log("vr event: stage %08x's facing kept: %.0f deg", cam.stageKey, atan2f(rig.forward.x, rig.forward.z) * 57.29578f);
            }
        }
    }
    if (!cut && flip) {
        // The yaw carried over to the new up (the world keeps its facing).
        xm::Vec3 f = flatten(xm::rotate(rotationBetween(rig.up, up), rig.forward), up);
        rig.forward = xm::length(f) > 1e-3f ? xm::normalize(f) : fwd;
        rig.up = up;
    }
    if (snapTurn) {
        rig.forward = xm::normalize(flatten(turn(rig.forward, rig.up, rig.pendingTurn), rig.up));
        if (cam.flags & PORT_GX_CAMERA_TOWER) rig.towerBias += rig.pendingTurn;
    }
    rig.pendingTurn = 0.0f;
    rig.away = away;
    rig.event = event;
    // A galaxy's opening shots: the world scaled so the eye is as far from
    // the watched point as the game camera is (each shot reads as a model
    // in front of the player), set at each blink and held through the shot.
    // So is a demo shown away from Mario (a star's grab, far from the
    // planet), as near as its camera too (up to twice the usual size): it
    // was shown from the usual distance, far further out than the game's.
    if (away && (overview || event)) {
        if (rig.snapped || rig.overviewScale <= 0.0f) {
            float d = xm::length(vec(cam.pos) - watch);
            float eye = xm::length(rig.anchor);
            float fit = d > 1.0f ? eye / d : rig.scale;
            rig.overviewScale = overview ? fminf(rig.scale, fit) : fminf(fmaxf(fit, rig.scale * 0.25f), rig.scale * 2.0f);
        }
        rig.scale = rig.overviewScale;
    } else {
        rig.overviewScale = 0.0f;
    }
    if (!rig.snapped) {
        xm::Vec3 prevUp = rig.up, prevFwd = rig.forward;
        // Follow Mario once he is more than followDeadZone away along the
        // ground: small steps back and forth leave the world where it is.
        xm::Vec3 d = target - rig.pivot;
        xm::Vec3 along = flatten(d, rig.up);
        float n = xm::length(along);
        xm::Vec3 goal = rig.pivot + (d - along) + (n > params.followDeadZone ? along * (1.0f - params.followDeadZone / n) : xm::Vec3{0, 0, 0});
        if (flying) {
            rig.pivot = rig.pivot + d * blend(dt, params.flightFollow);  // closely, every way
        } else {
            rig.pivot = rig.pivot + (goal - rig.pivot) * blend(dt, params.posHalfLife);
        }
        float elevation = eyeElevation(rig, up);
        if (flight) {
            // The up holds through the flight.
        } else if (rig.landing) {
            // After it: turn to the gravity of where he is going, eased out
            // as it arrives; done once he is down and level.
            float lag = angleBetween(rig.up, up);
            float step = fminf(params.landingTurnRate * dt, lag * blend(dt, 0.2f) + 0.1f * params.landingTurnRate * dt);
            if (lag > 1e-5f) {
                xm::Vec3 axis = xm::cross(rig.up, up);
                rig.up = xm::length(axis) > 1e-6f ? xm::normalize(turn(rig.up, xm::normalize(axis), fminf(step, lag))) : up;
            }
            if (grounded && angleBetween(rig.up, up) < 0.0175f) {
                rig.landing = false;
            }
        } else if (params.horizonLock > 0.0f) {
            // Horizon lock: the world's up holds while Mario's stays within
            // the lock angle of it and the eye above his horizon; then it
            // re-levels to his, eased in to relevelRate and out as it
            // arrives, and holds again.
            float lag = angleBetween(rig.up, up);
            if (!rig.relevelling && (lag > lockAngle || elevation < params.minEyeElevation)) {
                rig.relevelling = true;
            }
            if (rig.relevelling) {
                // At least as fast as Mario's gravity turns (running round a
                // small planet), or the lag only grows.
                float rate = fminf(fmaxf(params.relevelRate, rig.gravityRateSmooth * 1.2f), params.relevelRate * 2.5f);
                rig.relevelSpeed = fminf(rate, rig.relevelSpeed + rate * 3.0f * dt);
                float step = fminf(rig.relevelSpeed * dt, lag * blend(dt, 0.15f) + 0.2f * rate * dt);
                if (lag - step < 0.0175f) {  // within a degree: done
                    step = lag;
                    rig.relevelling = false;
                    rig.relevelSpeed = 0.0f;
                }
                if (lag > 1e-5f) {
                    xm::Vec3 axis = xm::cross(rig.up, up);
                    rig.up = xm::length(axis) > 1e-6f ? xm::normalize(turn(rig.up, xm::normalize(axis), fminf(step, lag))) : up;
                }
            }
        }
        // The up follows Mario's gently (horizon_lock 0).  While he runs round
        // a small planet away from the player it trails behind, and the eye
        // (placed from the trailing up) sank towards his horizon, then below
        // it and into the planet: while the eye is under minEyeElevation
        // above his horizon the up catches up faster, just as much as that
        // needs.
        if (gravitySmooth && !flight && !rig.landing && params.horizonLock <= 0.0f) {
            // Smooth gravity turns: along the shortest arc to his up, eased
            // (rotHalfLife) and at most gravityTurnRate; a half turn (no
            // shortest arc) about the view's own right, so the world rolls
            // over ahead of the player instead of spinning.
            float lag = angleBetween(rig.up, up);
            if (lag > 1e-5f) {
                xm::Vec3 axis = xm::cross(rig.up, up);
                if (xm::length(axis) < 1e-3f) axis = xm::cross(rig.forward, rig.up);
                float step = fminf(fminf(lag, params.gravityTurnRate * dt), fmaxf(lag * blend(dt, params.rotHalfLife), 0.2f * params.gravityTurnRate * dt));
                rig.up = xm::length(axis) > 1e-6f ? xm::normalize(turn(rig.up, xm::normalize(axis), step)) : up;
            }
        } else if (params.horizonLock <= 0.0f && !flight && !rig.landing) {
        float halfLife = params.rotHalfLife;
        bool catchUp = elevation < params.minEyeElevation;
        if (catchUp) {
            halfLife /= fminf(4.0f, 1.0f + 4.0f * (params.minEyeElevation - elevation) / params.minEyeElevation);
        }
        float k = blend(dt, halfLife);
        xm::Vec3 nextUp = xm::normalize(rig.up + (up - rig.up) * k);
        // Catching up never turns the world faster than maxCatchUpRate.
        float step = acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(rig.up, nextUp))));
        float maxStep = fmaxf(params.maxCatchUpRate * dt, acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(rig.up, xm::normalize(rig.up + (up - rig.up) * blend(dt, params.rotHalfLife)))))));
        if (catchUp && step > maxStep && step > 1e-6f) {
            nextUp = turn(rig.up, xm::normalize(xm::cross(rig.up, nextUp)), maxStep);
        }
        rig.up = nextUp;
        }
        // The yaw goes along with the up as it turns; it follows the game
        // camera only in the old way (turn_with_camera).
        xm::Vec3 f = xm::rotate(rotationBetween(prevUp, rig.up), rig.forward);
        if (params.turnWithCamera) {
            f = f + (fwd - f) * blend(dt, params.rotHalfLife);
        } else if (tower && !rig.snapped) {
            // Round a structure, smoothly: eased towards the facing, and not
            // faster than towerTurnRate.
            xm::Vec3 fl = flatten(f, rig.up), want = flatten(towerFacing, rig.up);
            if (xm::length(fl) > 1e-3f && xm::length(want) > 1e-3f) {
                fl = xm::normalize(fl);
                want = xm::normalize(want);
                float off = angleBetween(fl, want);
                float step = fminf(off * blend(dt, params.towerHalfLife), params.towerTurnRate * dt);
                xm::Vec3 axis = xm::cross(fl, want);
                if (xm::length(axis) > 1e-6f) f = turn(fl, xm::normalize(axis), step);
            }
        } else if (rig.turnLeft != 0.0f) {
            // The player's own turn (a snap turn without a blink, the view
            // behind Mario): at turnSpeed, constant, no easing.
            float left = rig.turnLeft;
            float step = fminf(params.turnSpeed * dt, fabsf(left));
            if (left < 0.0f) step = -step;
            xm::Vec3 fl = flatten(f, rig.up);
            if (xm::length(fl) > 1e-3f) f = turn(xm::normalize(fl), rig.up, step);
            rig.turnLeft = fabsf(left - step) < 1e-4f ? 0.0f : left - step;
        } else if (flight && rig.flightAligned && flightHeading) {
            // Loosely after the way he flies: only the part past the dead
            // zone, eased, and not faster than flightTrackRate.
            xm::Vec3 fl = flatten(f, rig.up), dir = flatten(flightDir, rig.up);
            // (Flying into a galaxy: closely, his back at a steady angle.)
            bool flyIn = (cam.flags & PORT_GX_CAMERA_FLY_IN) != 0;
            float deadZone = flyIn ? 0.0f : params.flightTrackDeadZone;
            float halfLife = flyIn ? params.flyInTrackHalfLife : params.flightTrackHalfLife;
            float rate = flyIn ? params.flyInTrackRate : params.flightTrackRate;
            if (xm::length(fl) > 1e-3f && xm::length(dir) > 1e-3f) {
                fl = xm::normalize(fl);
                dir = xm::normalize(dir);
                float off = angleBetween(fl, dir);
                if (off > deadZone) {
                    float step = fminf((off - deadZone) * blend(dt, halfLife), rate * dt);
                    xm::Vec3 axis = xm::cross(fl, dir);
                    if (xm::length(axis) > 1e-6f) f = turn(fl, xm::normalize(axis), step);
                }
            }
        }
        f = flatten(f, rig.up);
        if (xm::length(f) < 1e-3f) {
            f = flatten(fwd, rig.up);
        }
        rig.forward = xm::normalize(f);
        float du = acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(prevUp, rig.up))));
        float df = acosf(fminf(1.0f, fmaxf(-1.0f, xm::dot(prevFwd, rig.forward))));
        rig.turnRate = dt > 0.0f ? fmaxf(du, df) / dt : 0.0f;
    } else {
        rig.turnRate = 0.0f;
    }

    // A fixed view: the room held still around the player, who stands
    // in.  The room's centre is level ahead (at the eye's height: the room
    // vertically centred in the view), the eye where the game camera's
    // fixed eye is along the room's axis (GameScene puts it there): the
    // world is scaled so that distance is the anchor's.  The room's up, as
    // the game camera's (Good Egg's walled room: Mario comes in on the
    // ceiling, upside down).  Nothing follows Mario.
    if (fixedView) {
        xm::Vec3 eye = vec(cam.towerPoint), centre = vec(cam.towerAxis);
        xm::Vec3 roomUp = vec(cam.heldUp);
        roomUp = xm::length(roomUp) > 0.5f ? xm::normalize(roomUp) : up;
        xm::Vec3 flat = flatten(eye - centre, roomUp);
        float across = xm::length(flat);
        xm::Vec3 a = params.anchor * (params.scale * 500.0f);
        float d0 = sqrtf(a.y * a.y + a.z * a.z);
        rig.pivot = centre;
        rig.up = roomUp;
        if (across > 1e-3f) {
            rig.forward = flat * (-1.0f / across);
        } else {
            xm::Vec3 f = flatten(rig.forward, roomUp);
            rig.forward = xm::length(f) > 1e-3f ? xm::normalize(f) : fwd;
        }
        rig.anchor = {a.x, 0.0f, -d0};
        rig.tilt = 0.0f;
        rig.scale = d0 / fmaxf(across, 1.0f);
        rig.lift = 0.0f;
        rig.turnRate = 0.0f;
    }
    rig.fixedView = fixedView;

    // Carried along a path: from where it was, eased (one zoom out) to the
    // path's middle at the anchor, the world shrunk until the path is about
    // 1.4 m long (never grown), its up and facing as at the start.
    if (span) {
        xm::Vec3 a = params.anchor * (params.scale * 500.0f);
        xm::Vec3 from = vec(cam.towerPoint), to = vec(cam.towerAxis);
        float len = xm::length(to - from);
        if (spanEnter) {
            rig.spanPivot = rig.pivot;
            rig.spanScale = rig.scale;
            rig.spanUp = rig.up;
            rig.spanForward = flightFrame ? sideOn : rig.forward;
            // (A flight's arc about 2 m across; a vine's path 1.4 m long.)
            rig.spanGoal = fminf(rig.scale, (flightFrame ? 2.0f : 1.4f) / fmaxf(len, 1.0f));
            if (flightFrameTurn) {
                // Behind the launch's blink: framed at once.
                rig.spanPivot = (from + to) * 0.5f;
                rig.spanScale = rig.spanGoal;
            }
        }
        float k = blend(dt, 0.35f);
        rig.spanPivot = rig.spanPivot + ((from + to) * 0.5f - rig.spanPivot) * k;
        rig.spanScale = expf(logf(rig.spanScale) + (logf(rig.spanGoal) - logf(rig.spanScale)) * k);
        rig.pivot = rig.spanPivot;
        rig.scale = rig.spanScale;
        rig.up = rig.spanUp;
        rig.forward = rig.spanForward;
        rig.anchor = a;
        rig.tilt = 0.0f;
        rig.lift = 0.0f;
        rig.turnRate = 0.0f;
    }
    rig.span = span;

    // A demo as the game camera's shots: each shot framed as the camera has
    // it (on the point it watches, facing as it does, scaled to its distance
    // above, and from its height: the stage tilted so the point stays
    // ahead, as a fixed view's), set at its blink and held still through
    // it, however the camera moves within the shot.  The point is put
    // shotDrop below straight ahead, mid-view, not where Mario stands in
    // play (the anchor's 25-30 degrees below): there the Dino Piranha's
    // opening had its egg at the bottom edge under an empty sky.
    if (shots) {
        if (rig.snapped || !rig.shotValid) {
            xm::Vec3 a = params.anchor * (params.scale * 500.0f);
            float d0 = sqrtf(a.y * a.y + a.z * a.z);
            float e0 = atan2f(-a.y, -a.z);
            xm::Vec3 d = vec(cam.pos) - watch;
            float across = xm::length(flatten(d, rig.up));
            float ev = fminf(1.2f, fmaxf(0.0f, atan2f(xm::dot(d, rig.up), fmaxf(across, 1e-3f))));
            rig.shotPivot = watch;
            rig.shotUp = rig.up;
            rig.shotForward = rig.forward;
            rig.shotElevation = ev;
            rig.shotValid = true;
        }
        // (Its framing from the parameters each update, from the height
        // taken at the cut: the camera editor's distance shows at once.)
        {
            xm::Vec3 a = params.anchor * (params.scale * 500.0f);
            float d0 = sqrtf(a.y * a.y + a.z * a.z);
            float ev = rig.shotElevation;
            rig.shotAnchor = {a.x, -d0 * sinf(ev), -d0 * cosf(ev)};
            rig.shotTilt = ev - params.shotDrop;
        }
        rig.pivot = rig.shotPivot;
        rig.up = rig.shotUp;
        rig.forward = rig.shotForward;
        rig.anchor = rig.shotAnchor;
        rig.tilt = rig.shotTilt;
        rig.lift = 0.0f;
        rig.turnRate = 0.0f;
    } else {
        rig.shotValid = false;
    }

    // A place's own turn and tilt, on top (not kept in the state: the
    // facing is smoothed from itself).
    rig.viewTurn = params.viewTurn;
    rig.tilt += params.viewTilt;
    rig.anchor = rig.anchor + params.viewOffset * (params.scale * 500.0f);
    // A view held as set: everything as it was (its facing already turned).
    if (pose) {
        const float* q = cam.pose;
        rig.pivot = {q[0], q[1], q[2]};
        xm::Vec3 f{q[3], q[4], q[5]}, u{q[6], q[7], q[8]};
        rig.up = xm::length(u) > 0.5f ? xm::normalize(u) : up;
        rig.forward = xm::length(f) > 0.5f ? xm::normalize(f) : rig.forward;
        rig.scale = q[9] > 0.0f ? q[9] : rig.scale;
        rig.anchor = {q[10], q[11], q[12]};
        rig.tilt = q[13];
        rig.viewTurn = 0.0f;
        rig.lift = 0.0f;
        rig.turnRate = 0.0f;
    }
    rig.pose = pose;

    // Stage-from-world: world axes (right, up, back) -> stage X, Y, Z, scaled,
    // with the pivot at the anchor.
    xm::Vec3 r, u, b;
    rigAxes(rig, &r, &u, &b);
    xm::Mat4 rot = xm::Mat4::identity();
    rot.at(0, 0) = r.x, rot.at(0, 1) = r.y, rot.at(0, 2) = r.z;
    rot.at(1, 0) = u.x, rot.at(1, 1) = u.y, rot.at(1, 2) = u.z;
    rot.at(2, 0) = b.x, rot.at(2, 1) = b.y, rot.at(2, 2) = b.z;
    xm::Mat4 tilt = xm::Mat4::identity();
    float tc = cosf(rig.tilt), ts = sinf(rig.tilt);
    tilt.at(1, 1) = tc, tilt.at(1, 2) = -ts;
    tilt.at(2, 1) = ts, tilt.at(2, 2) = tc;
    xm::Mat4 stageFromWorld = tilt * xm::translation(rig.anchor) * xm::scale(rig.scale) * rot * xm::translation(rig.pivot * -1.0f);
    rig.lastStage = stageFromWorld;
    rig.lastStageValid = true;
    return stageFromWorld * worldFromViewOf(cam);
}


// The stage's tilt round the head (rig.tilt), or back (sign -1).
static xm::Vec3 tiltStage(const RigState& rig, xm::Vec3 v, float sign) {
    float c = cosf(rig.tilt), s = sinf(rig.tilt) * sign;
    return {v.x, c * v.y - s * v.z, s * v.y + c * v.z};
}

// Untilted stage directions to world ones.
static xm::Vec3 untiltedDirToWorld(const RigState& rig, xm::Vec3 d) {
    xm::Vec3 r, u, b;
    rigAxes(rig, &r, &u, &b);
    return r * d.x + u * d.y + b * d.z;
}

xm::Vec3 stageDirToWorld(const RigState& rig, xm::Vec3 d) { return untiltedDirToWorld(rig, tiltStage(rig, d, -1.0f)); }

xm::Vec3 stageToWorld(const RigState& rig, const RigParams& params, xm::Vec3 p) {
    (void)params;
    return rig.pivot + untiltedDirToWorld(rig, (tiltStage(rig, p, -1.0f) - rig.anchor) * (1.0f / rig.scale));
}

xm::Vec3 pivotInStage(const RigState& rig) { return tiltStage(rig, rig.anchor, 1.0f); }

void rigPose(const RigState& rig, float out[14]) {
    xm::Vec3 r, u, b;
    rigAxes(rig, &r, &u, &b);
    const float v[14] = {rig.pivot.x, rig.pivot.y, rig.pivot.z, -b.x, -b.y, -b.z, u.x, u.y, u.z, rig.scale, rig.anchor.x, rig.anchor.y, rig.anchor.z,
                         rig.tilt};
    memcpy(out, v, sizeof(v));
}

// A cone from the eye that is 3 cm wide at the eye and 20 cm at the player,
// ending 25 cm short of the player's centre, plus a 12 cm sphere around the
// eye.
void setCutaway(gpu::EyeView& ev, const xm::Mat4& eyeFromView, const gpu::CameraInfo& cam, float amount, float widen) {
    if (!(cam.flags & PORT_GX_CAMERA_PLAYER) || amount < 0.01f) {
        return;
    }
    const float* v = cam.view;
    const float* p = cam.player;
    xm::Vec3 inView = {v[0] * p[0] + v[1] * p[1] + v[2] * p[2] + v[3], v[4] * p[0] + v[5] * p[1] + v[6] * p[2] + v[7],
                       v[8] * p[0] + v[9] * p[1] + v[10] * p[2] + v[11]};
    xm::Vec3 f = xm::transformPoint(eyeFromView, inView);
    if (xm::length(f) < 0.3f) {
        return;  // the player is at the eye: nothing sensible to cut
    }
    ev.focus[0] = f.x;
    ev.focus[1] = f.y;
    ev.focus[2] = f.z;
    ev.focus[3] = 1.0f;
    ev.cut[0] = 0.03f * widen * amount;
    ev.cut[1] = 0.20f * widen * amount;
    ev.cut[2] = 0.25f;
    ev.cut[3] = 0.12f * amount;
}

void toRowMajor(const xm::Mat4& m, float out[16]) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            out[r * 4 + c] = m.at(r, c);
        }
    }
}

}  // namespace vr
