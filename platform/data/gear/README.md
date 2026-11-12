# First-person gear models

The brief is `docs/proposals/first-person-gear.md`; the agreed look is the concept
sheet beside it. Everything here is generated: don't edit the GLBs by hand.

    ~/.local/opt/blender-4.5.16-linux-x64/blender -b -P tools/gear/shooter.py -- --render
    ~/.local/opt/blender-4.5.16-linux-x64/blender -b -P tools/gear/collector.py -- --render

(`--render` also writes turnaround views to `out/gear/`.)

## Conventions

- Metres, glTF +Y up. A held piece's origin is the controller's **grip pose**:
  -Z runs up the handle, +X is the hand's right, +Y points back to the wrist.
- `gear_palette.png` is the one texture (4x4 flat swatches, sample it nearest).
  Every vertex's UV sits on a swatch.
- Each piece is a root node with up to three meshes under it, by material:
  - `<piece>_body`: opaque (`gear`);
  - `<piece>_glow`: emissive (`gear_glow`), e.g. the muzzle's ring;
  - `<piece>_glass`: alpha blended (`gear_glass`), drawn last.
- Named empties aim along their own -Z.
- A moving part is a mesh node of its own, its origin at the pivot. It either keeps the
  grip frame's axes or aims its -Z like an empty; the tables say which.

## shooter.glb (blockout)

| Node | Meaning |
| --- | --- |
| `muzzle` | The laser's and shots' origin; -Z is the aim. |
| `socket_tube` | Where the tube attaches; -Z leaves the device. |
| `scope_lens` | The scope's front lens centre: the reticle goes here. |
| `holster` | The point that docks at the hip (placeholder: the body's centre). |
| `trigger` | The trigger's mesh, its origin at the pivot, in the grip frame's axes. Turn it about its own X to pull it. |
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
| `socket_tube` | Where the tube attaches; -Z leaves the device. |
| `scope_lens` | The scope's front lens centre: the reticle goes here. |
| `holster` | The point that docks at the hip (placeholder: the barrel's centre). |
| `fan` | The fan's mesh, in the throat; -Z is the aim. Spin it about its own Z while it pulls. |
| `trigger` | The button's mesh on the grip's front; -Z points out of the grip. Push it in along +Z, up to 4 mm. |

`starbit_small.glb` is the pod-sized bit (24 triangles, 5 mm collision radius, white:
tint each instance). The pod holds 60.
