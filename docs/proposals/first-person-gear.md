# First-person gear: gloves, a star bit collector and shooter, a backpack

Status: proposal, 2026-11-12. For a modelling session to pick up (the
assets), and for the engineering that follows. Owner decisions are marked
**Decided**; the rest is a starting point to push back on.

## Why

The Dev tab's *First person* view (`dev_first_person`; `vr_game.cpp`, the
`sDevFirstPerson` branch) puts you in Mario's place, life size, standing on
your real floor. The user found it surprisingly fun. Today the hands are the
Quest's controller models and star bits use the game's one pointer, the
right controller's laser. In first person the hands should feel like *your*
gear: gloves, and two devices you draw from your hips. They work at once:
one vacuums star bits in, the other shoots them.

## Decided

- **Two pointers, working at the same time.** The collector and the
  shooter each drive a pointer of their own (see "Engineering" below: the
  game already has a second one).
- **Holsters.** Each device rests at a hip. You draw it by reaching there
  and squeezing grip, and let go near the hip to holster it again. An empty
  hand shows just the glove.
- **First person only.** The VR view (third person) keeps the controller
  models and the laser as they are.
- **Modelled assets**, made in a dedicated session. This doc is the brief.
- **The look** (2026-11-12, from the concept sheet,
  `first-person-gear-concepts.html` beside this file):
  - Gloves: five fingers, plain white, **no cuff** and no colour.
  - Collector: the bell mouth. Shooter: the rounded pod, **no fin**.
  - Colour coding: aqua for collecting (the intake ring, its socket on the
    pack), coral for shooting (the muzzle's glow ring, its socket). They echo
    Mario's blue and red without matching them.
  - Materials: cream enamel shells, indigo rubber grips, brass bands.
  - Backpack: a rounded canister with one tall window.
  - **A scope on each device**: a small stub (about 24 mm long, 22 mm
    across) with a lens in the device's colour and a reticle aligned to
    the aim. No magnification. It must not hurt the silhouette or cover
    the chamber: the collector's sits just behind the bell's top lip, its
    base, in the bell's cream, running down to hug the bell (not perched
    over it); the
    shooter's is clipped to the side of the nose nearer the face, ahead
    of the chamber and below its top, far enough out that its sight line
    passes beside the ball.
  - **The shooter after its first blockout** (sheet 5):
    - an open muzzle, a 16 mm bore with a coral glow ring around it (no
      crystal: the bits have to come out of somewhere);
    - a trigger that hooks forward and a strap guard with room for a
      gloved finger (22 mm) ahead of it, on a handle long enough for the
      other three below;
    - the chamber is a glass ball as wide as the body (62 mm), round from
      every side, with a dished floor and two ports in it.
  - **The collector's grip** (sheet 6): a handle sized for a gloved hand
    (four 22 mm fingers below the barrel), with a trigger on its front: an
    oval button in a darker shade of the grip's indigo, in a brass bezel,
    standing 6 mm out under the index finger, like a Touch controller's
    grip button.
  - **The collector only pulls while its trigger is held.**
  - **Hose grips, not pistol grips** (sheet 8). Mario's tools are
    appliances, like FLUDD: nothing here should look like a gun. Each
    device is the nozzle on the end of its tube: the tube comes up
    through the fist, the grip is a ribbed rubber cuff with a brass collar
    where the tube goes in, and both devices have the same oval trigger
    button under the index finger. The shooter's hooked trigger and its
    guard are gone. `socket_tube` is at the bottom of the grip.
- **Real star bits in the shooter's chamber**: loose, physically jiggling
  bits that match the game's count, not banded fill meshes. Bits shrink as
  they enter the collector and grow as they leave the shooter (see "Star
  bits in the chamber").
- **A third-person set too**: the backpack, both devices holstered and the
  tubes, sized to attach to the game's Mario, even if it goes unused.

## The experience

### Gloves (both hands)

- Chunky, soft, cartoon-proportioned white gloves with a cuff, readable at
  arm's length.
- An **original design**: model our own. Don't copy or extract the game's
  Mario model or any other existing asset.
- **Posed from the controller:**
  - grip → the hand closes (around a drawn device's handle, or into a fist
    when empty);
  - trigger → the index finger curls;
  - thumb resting on the stick or a face button (capacitive touch) → the
    thumb comes down, otherwise it lifts.
- No finger tracking is needed: four blended poses per hand.
- The real controllers are not drawn in first person.

### Collector (left hip, left hand)

- **Silhouette:** a short, wide intake: a funnel or bell mouth on a
  pistol-style handle.
- **Look:** a glowing intake ring at the mouth, and a soft "air" shimmer
  in its cone while it is pulling. A trigger button on the grip follows
  the left index trigger.
- **Behaviour:**
  - While drawn with its trigger held, it is a pointer: star bits it
    points at (within a cone) are collected, as the original pointer's
    touch collects them. With the trigger released it collects nothing:
    the ring dims and the fan stops.
  - Collected bits visibly fly into the mouth: the game's own fly-to-
    pointer, ending at the nozzle.
  - The left stick still moves Mario, so the left hand holds the device and
    keeps its thumb on the stick (pose the hand for that).

### Shooter (right hip, right hand)

- **Silhouette:** a compact, rounded blaster with an open muzzle ringed
  in coral light.
- **Look:**
  - A glass ball on top holds loose star bits, one for each you hold (see
    "Star bits in the chamber").
  - The trigger is a part of its own, so it can follow the index finger.
- **Behaviour:**
  - While drawn, it is the main pointer: the laser comes out of its muzzle,
    not the controller.
  - The trigger fires a star bit from the muzzle, as B does now.
  - With the shooter holstered, the right hand has no pointer in play: no
    laser. Menus still need one, so menus may keep a plain laser from the
    glove's index finger.

### Backpack and tubes

- Mario wears a rounded canister backpack: original design, with a window
  showing the star bit level, matching the shooter.
- In first person you never see the pack itself. You see **two springy
  tubes**, one from the bottom of each device's grip, running back to it
  behind you. Holstered devices keep theirs too (at the hips). Where they
  meet the pack (over the shoulders, under the arms or low on the back)
  is being tried in the headset: the Dev tab's *Gear demo*.
- The tubes should be drawn by the engine, not modelled: a curve from
  the device's tube socket to a socket on the back, with a little sag and
  lag, its thickness and material from the asset.

### Star bits in the chamber

- Each bit in the chamber is a small ball in a simulation of its own: real
  gravity, the hand's shakes and tilts, the glass and its neighbours. It
  is cosmetic, outside the game's logic (`MR::getStarPieceNum` only sets
  how many there are), so replays are unaffected.
- **Sizes:** the chamber is a ball of 31 mm radius. Sixty bits of 10 mm
  fill it about three quarters of the way; all 999 would have to be about
  4 mm each.
- **Shape:** the bits live inside two spheres at once: the glass ball and
  a larger one (60 mm radius) whose underside is the dished floor. That
  is the whole collision test.
- **Ports:** the floor has two brass-rimmed openings. Refills come up the
  feed port at the back (from the tube socket); the floor slopes to the
  drain at the front, which drops into the bore. A shot takes the bit
  nearest the drain; a refill pops out of the feed port.
- **Decided:** the pod holds the first 60, one ball each. Past that it
  stays full and the backpack's window shows the rest, which gives the
  window a real meaning. A shot takes one ball out, and while the pack
  has spares another comes in.
- **Size change:** a collected bit shrinks to pod size as it crosses the
  intake ring; a fired one leaves the muzzle small and swells to full
  size over its first half metre.
- Draw the bits as one instanced batch of a tiny mesh (about 24
  triangles).

### Feedback (for later polish)

- A soft rumble while the collector pulls a bit in.
- A sharp tick on each shot.
- A click on drawing and holstering.

## Brief for the modelling session

Engine constraints (from `platform/src/xr/vr_controllers.cpp`, which the
gear will share or extend):

- **Format:** GLB (glTF 2.0 binary), loaded with cgltf.
  - Skinned meshes are supported, with **at most 16 joints** per skinned
    mesh (`kMaxJoints`). Gloves need 16 or fewer: wrist, thumb ×3,
    index ×3, middle ×3, and the ring and little fingers may share joints.
  - **Poses are stored as keyframes** of one animation, posed between rest
    and those keys by the inputs. Agree the indices with engineering (e.g.
    0 rest/open, 1 grip fist, 2 index curl, 3 thumb down, 4 holding the
    collector, 5 holding the shooter).
- **Units and axes:** metres, glTF's +Y up. A **device's** origin is its
  grip point (the middle of the fist, on the grip's axis) and its axes are
  the controller's **aim pose's**: -Z the aim, +Y up, +X to the right. The
  engine puts it at the grip pose's position, turned to the aim pose, so
  it points where the hand's pointer points whatever the runtime's grip
  orientation is. A **glove's** origin is the controller's grip pose
  (OpenXR's grip space; the controllers' own models are drawn at it
  today). Its axes:
  - -Z runs through the tube the closed fingers make, from the little
    finger towards the thumb;
  - +X is normal to the palm: away from it on the left hand, into it on
    the right;
  - +Y completes the right-handed frame.
  - Model the glove hand around a Touch Plus controller's grip, so the
    fingers close on it naturally.
  - The devices' handles sit where the controller's grip is.
- **Named nodes** (empties) the engine looks up:
  - `socket_tube`: where the tube attaches, on each device.
  - `muzzle` (shooter): the laser and shots' origin, and its aim direction
    (-Z).
  - `intake` (collector): the vacuum cone's origin and axis (-Z).
  - `chamber` (shooter): the glass ball's centre, its scale the radius;
    the engine simulates and draws the bits inside it.
  - `chamber_floor` (shooter): the floor's sphere, the same way.
  - `chamber_in`, `chamber_out` (shooter): the feed port and the drain,
    each aiming (-Z) the way a bit travels through it.
  - `trigger` (both devices): the button's mesh; it pushes in along its
    own +Z, about 4 mm.
  - `fan` (collector): the fan's mesh; it spins about its own Z.
  - `scope_lens` (both devices): the lens's centre, looking along -Z.
  - `window_fill` (backpack): a node scaled 0..1 on Y for the fill level.
  - `holster`: on each device, the point that docks at the hip.
- **Budget:** the frame is GPU-bound on Quest 3 (see TECHNICAL.md's perf
  notes). Aim for **≤ 3k triangles per glove and per device**, one
  material each, and one texture each at 512² or less.
  - Textures are currently KTX2 (Basis UASTC). PNG or vertex colours are
    fine to hand over; engineering converts them.
  - Prefer flat, toon-like colour so lighting stays cheap.
- **Shading:** today's controller shader is one directional light
  (`uLight`) plus a base colour texture. If the look needs a rim light or
  emissive (the glowing intake ring, the chamber), ask for an emissive
  factor or a second texture and engineering will add it.
- **Deliver:**
  - `glove_left.glb`, `glove_right.glb` (or one mirrored, said so);
  - `collector.glb`, `shooter.glb`;
  - a tube material swatch (colour and thickness);
  - `backpack.glb` (not seen in first person; for the third-person set,
    menus or a future mirror);
  - `starbit_small.glb`, the pod-sized bit.
  - Put them in `platform/data/gear/` with a short README of the node names
    and pose indices.
- **Tools:** Blender 4.5 LTS, headless, under `~/.local/opt` on the host
  (not in the `melee-xr` distrobox). `tools/gear/*.py` build the models:
  `platform/data/gear/README.md` has the commands.

## Engineering (after the assets)

### 1. The second pointer

SMG already has two pointers: the co-star's Wii Remote is pad channel 1.

- `StarPointerDirector` runs a `StarPointerController` for each channel
  `MR::isConnectedWPad` says is there.
- `StarPieceDirector` collects star bits for either pointer.
- The port feeds pads with `port_input_set(chan, &state)`
  (`platform/include/port/input.h`); only channel 0 is fed today
  (`xr_app.cpp`).

Plan:

- Collector → channel 1, shooter → channel 0. Channel 0 keeps all the VR
  pointer work: the 3D ray, the aim end and reach, shots along the ray.
- In first person, while the collector is drawn, set channel 1
  `connected`, with only its pointer and no buttons. Don't send it A or B:
  the co-star's B also shoots, and its A makes Mario jump.
- Give channel 1 its own 3D ray.
  - `port_vr_pointer_ray` and its peers are channel 0 only today; the
    `WPAD_CHAN0` tests are in `StarPointerController.cpp`
    (`movement`/`vrRay`) and `StarPieceDirector.cpp` (316, 455, 494).
  - Generalise them to take a channel (or add `port_vr_pointer_ray2`).
  - The collector's cone could be a fatter touch radius, or a few rays.
- **Risks to check:**
  - What else a connected channel 1 turns on: its cursor layout (hide it
    in first person and draw our own effect), co-star tutorials or
    prompts, and anything that pauses for "controller 2 disconnected".
  - That the game's grab or stop of enemies by pointer doesn't fire for
    the collector unless we want it to.

### 2. Holsters and the body

The hips and back need a body position.

- **Preferred:** Meta's body tracking (`XR_FB_body_tracking`; Quest 3
  estimates the upper body from the head and hands, hips included). Check
  its cost and that it gives a stable hip and chest.
- **Fallback:** a torso under the head, its yaw following the head lazily,
  as the first-person HUD now does (`updateHudFollow` in `vr_game.cpp`).
  The hips sit about 0.55 of the head's height above the floor, 0.15 m to
  each side; the back is 0.15 m behind the neck.
- **Drawing a device:** grip pressed with the hand within about 0.2 m of
  its holster. **Holstering:** grip released within about 0.25 m of it.
  Released elsewhere, it springs back to the holster (no dropping).
- **Input conflicts to settle:**
  - Today the left grip is C (the view behind Mario) and the right grip is
    the pointer in play (`xr_app.cpp`, the bindings comment).
  - First person has to own the grips for holding; C and the pointer grip
    move elsewhere or go away there.

### 3. Rendering

- Extend `vr_controllers.cpp` (it already parses skinned GLBs and draws
  over the scene with its own depth). Gear models load from
  `platform/data/gear/` instead of the runtime's render models.
- In first person, draw the gloves and devices instead of the controllers,
  with the scene's depth this time, since they are among the world.
  - The controllers skip the scene's depth today because the VR view is
    far from the hands. In first person the gear must sort against the
    world: walls, Mario's surroundings.
- Tubes: a swept circle along a Bézier curve or a short verlet rope,
  rebuilt each frame (a few hundred triangles).
- The laser starts at the shooter's `muzzle`. The collector draws a
  translucent cone or shimmer while it pulls.

### 4. Polish

- Haptics.
- Collected bits flying to the intake: hook the star bit's fly-to-pointer
  target (`StarPiece.cpp`) to the nozzle's 3D point.
- The chamber's bits: a small ball simulation (60 balls is trivial; a
  grid if it ever holds hundreds), driven by the device's acceleration,
  its count from `MR::getStarPieceNum`.
- The size tween on collected and fired bits.

## Open questions


- With both devices holstered, does the right hand still point at the
  world (a finger laser) or only at menus?
- Should the collector also catch star bits on contact (sweeping it
  through them), or only by pointing?
- Should anything happen when a device is out of star bits, like a dry
  click or the chamber flashing?
- Is backpack visibility worth a mirror moment (e.g. the Observatory's
  menu), or is it truly never seen?
