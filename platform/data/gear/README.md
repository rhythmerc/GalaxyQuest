# First-person gear models

The brief is `docs/proposals/first-person-gear.md`; the agreed look is the concept
sheet beside it. Everything here is generated: don't edit the GLBs by hand.

    ~/.local/opt/blender-4.5.16-linux-x64/blender -b -P tools/gear/shooter.py -- --render

(`--render` also writes turnaround views to `out/gear/`.)

## Conventions

- Metres, glTF +Y up. A held piece's origin is the controller's **grip pose**:
  -Z runs up the handle, +X is the hand's right, +Y points back to the wrist.
- `gear_palette.png` is the one texture (4x4 flat swatches, sample it nearest).
  Every vertex's UV sits on a swatch.
- Each piece is a root node with up to three meshes under it, by material:
  - `<piece>_body`: opaque (`gear`);
  - `<piece>_glow`: emissive (`gear_glow`), e.g. the crystal;
  - `<piece>_glass`: alpha blended (`gear_glass`), drawn last.
- Named empties aim along their own -Z.

## shooter.glb (blockout)

| Node | Meaning |
| --- | --- |
| `muzzle` | The laser's and shots' origin; -Z is the aim. |
| `socket_tube` | Where the tube attaches; -Z leaves the device. |
| `scope_lens` | The scope's front lens centre: the reticle goes here. |
| `holster` | The point that docks at the hip (placeholder: the body's centre). |
| `chamber` | The star bit chamber: a unit sphere under this node's transform is the glass canopy's ellipsoid. The bits live inside it and outside the body, a cylinder of radius 31 mm about the `holster`-`muzzle` axis. |

`starbit_small.glb` is the pod-sized bit (24 triangles, 5 mm collision radius, white:
tint each instance). The pod holds 60.
