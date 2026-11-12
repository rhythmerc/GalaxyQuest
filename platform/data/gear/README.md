# First-person gear models

The brief is `docs/proposals/first-person-gear.md`; the agreed look is the concept
sheet beside it. Everything here is generated: don't edit the GLBs by hand.

    ~/.local/opt/blender-4.5.16-linux-x64/blender -b -P tools/gear/shooter.py -- --render
    ~/.local/opt/blender-4.5.16-linux-x64/blender -b -P tools/gear/collector.py -- --render

(`--render` also writes turnaround views to `out/gear/`.)

## Conventions

- Metres, glTF +Y up. A device's origin is its **grip point** (the middle of the fist, on
  the grip's axis) and its axes are the controller's **aim pose's**: -Z the aim, +Y up, +X
  to the right. The engine puts it at the grip pose's position, turned to the aim pose.
- Every vertex also carries its swatch's colour (`COLOR_0`, linear), for a renderer that
  doesn't read the texture (the gear demo doesn't).
- `gear_palette.png` is the one texture (4x4 flat swatches, sample it nearest).
  Every vertex's UV sits on a swatch.
- Each piece is a root node with up to three meshes under it, by material:
  - `<piece>_body`: opaque (`gear`);
  - `<piece>_glow`: emissive (`gear_glow`), e.g. the muzzle's ring;
  - `<piece>_glass`: alpha blended (`gear_glass`), drawn last.
- Named empties aim along their own -Z.
- A moving part is a mesh node of its own, its origin at the pivot, aiming its -Z like an
  empty.
- Both devices have the same hose grip (`gearlib.hose_grip`): the tube attaches at its
  bottom (`socket_tube`), and the `trigger` node is the oval button on its front.

## shooter.glb (blockout)

| Node | Meaning |
| --- | --- |
| `muzzle` | The laser's and shots' origin; -Z is the aim. |
| `socket_tube` | Where the tube attaches, at the bottom of the grip; -Z leaves the device. |
| `scope_lens` | The scope's front lens centre: the reticle goes here. |
| `holster` | The point that docks at the hip (placeholder: the body's centre). |
| `trigger` | The button's mesh on the grip's front; -Z points out of the grip. Push it in along +Z, up to 4 mm. |
| `chamber` | The star bit chamber: a unit sphere under this node's transform is the glass ball (31 mm radius). |
| `chamber_floor` | A unit sphere under this node is the sphere (60 mm radius) whose underside is the dished floor. |
| `chamber_in` | The feed port at the back of the floor; -Z is the way a refill arrives. |
| `chamber_out` | The drain at the front of the floor; -Z is the way a shot leaves, down into the bore. |

The bits live inside both spheres, `chamber` and `chamber_floor`: two distance tests per
ball. The ports are 16 mm across, like the bore.

## collector.glb (blockout)

| Node | Meaning |
| --- | --- |
| `intake` | The mouth's centre; -Z is the aim, the vacuum cone's axis. |
| `socket_tube` | Where the tube attaches, at the bottom of the grip; -Z leaves the device. |
| `scope_lens` | The scope's front lens centre: the reticle goes here. |
| `holster` | The point that docks at the hip (placeholder: the barrel's centre). |
| `fan` | The fan's mesh, in the throat; -Z is the aim. Spin it about its own Z while it pulls. |
| `trigger` | The button's mesh on the grip's front; -Z points out of the grip. Push it in along +Z, up to 4 mm. |

`starbit_small.glb` is the pod-sized bit (24 triangles, 5 mm collision radius, white:
tint each instance). The pod holds 60.

## Trying it in the headset

The Dev tab's **Gear demo** (`dev_gear`; `platform/src/xr/vr_gear.cpp`) puts the collector
in the left hand and the shooter in the right, on simulated hoses to a pack behind you,
and **Hose route** (`dev_gear_hose`) moves where they meet it. The GLBs here are compiled
into the game, so a normal build and `tools/headset.sh deploy` is enough.

To change things while the game runs, without a build:

    tools/gear/push.sh            # the GLBs here, and out/gear/gear.txt if there is one
    tools/gear/push.sh tuning     # only out/gear/gear.txt
    tools/gear/push.sh clear      # back to what is compiled in

The game looks at its `gear` folder (beside the settings file) once a second and takes
whatever changed. `gear.txt` here lists every number that can be tuned (how the devices
sit in the hand, the hoses, the pack's sockets): copy it to `out/gear/gear.txt` and edit
that.

On the desktop: `tools/scenario.sh boot-observatory PETARI_XRSIM=1
PETARI_VRSET="giant_screen=0;dev_first_person=1;dev_gear=1;dev_gear_hose=2"
PETARI_XRHEAD="0,-55"` shows it through the simulated headset (`PETARI_XRSIM_CTRL=t`
holds the triggers; `PETARI_GEAR_DIR` names another gear folder).
