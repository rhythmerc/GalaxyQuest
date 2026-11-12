"""The star bit collector ("the Bell"): blockout.

  blender -b -P tools/gear/collector.py -- [--render]

Writes platform/data/gear/collector.glb; with --render, turnaround views in out/gear/.
Design frame as in gearlib: aims along -X, +Z up, millimetres, the barrel's axis on the
X axis. Numbers come from the concept sheet's side view (sheet 6): X = sheet x - 160,
Z = 85 - sheet y.
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mathutils import Matrix, Vector  # noqa: E402

import gearlib as g  # noqa: E402

BARREL_R = 29.0
MOUTH_X = -114.0                        # the front of the glow ring
RING_X, RING_R = -107.5, 56.5           # the ring's section: its centre, 13 x 9 mm
THROAT_X, THROAT_R = -40.0, 23.5
FAN_X = -47.0
SCOPE_C = Vector((-92.0, 0.0, 73.0))    # just behind the lip, on a saddle that hugs the bell
HANDLE_TOP = Vector((19.0, 0.0, -16.0))
HANDLE_BOTTOM = Vector((33.0, 0.0, -121.0))
GRIP_ORIGIN = Vector((27.0, 0.0, -70.0))
BUTTON_Z = -42.0                        # the trigger button's centre, under the index finger


def cubic(p0, p1, p2, p3, n):
    out = []
    for i in range(n + 1):
        t = i / n
        out.append(tuple((1 - t) ** 3 * a + 3 * (1 - t) ** 2 * t * b + 3 * (1 - t) * t * t * c + t ** 3 * d
                         for a, b, c, d in zip(p0, p1, p2, p3)))
    return out


def build():
    parts = []
    # Barrel: a cylinder with a rounded back end.
    prof = [(-36, 26), (-30, BARREL_R), (36, BARREL_R)]
    prof += [(36 + 22 * math.sin(math.radians(a)), 7 + 22 * math.cos(math.radians(a))) for a in (22.5, 45, 67.5, 90)]
    prof += [(58, 0)]
    parts.append(g.lathe("barrel", prof, "shell", segs=24))
    parts.append(g.lathe("band", [(-8, 28), (-8, 30), (2, 30), (2, 28)], "brass", segs=24))
    # Three vent slots a side, painted on: thin dark pads that follow the barrel.
    for sign in (1, -1):
        for x in (14.5, 24.5, 34.5):
            rings = []
            for i in range(5):
                a = math.radians(-27 + 54 * i / 4)
                rings.append([(x + dx, sign * r * math.cos(a), r * math.sin(a))
                              for dx, r in ((-2.5, 29.5), (2.5, 29.5), (2.5, 28.5), (-2.5, 28.5))])
            parts.append(g.loft(f"slot{sign}{x}", rings, "dark", cap_start="fan", cap_end="fan"))
    # Bell: the outside flares from the barrel to the lip; the inside funnels to the throat.
    outer = cubic((-28, 25), (-55, 27), (-80, 37), (-104, 55), 8)
    parts.append(g.lathe("bell", outer, "shell", segs=24))
    inner = cubic((-106, 52), (-84, 35), (-60, 25), (THROAT_X - 4, THROAT_R), 6)
    parts.append(g.lathe("bell_inside", inner, "shade", segs=24, inward=True))
    parts.append(g.lathe("throat", [(THROAT_X - 4, THROAT_R), (THROAT_X + 6, THROAT_R), (THROAT_X + 6, 0)], "dark",
                         segs=24, inward=True))
    # The glow ring around the mouth: the one emissive part.
    ring = [(RING_X + 6.5 * math.cos(math.radians(a)), RING_R + 4.5 * math.sin(math.radians(a)))
            for a in range(0, 360, 45)]
    parts.append(g.lathe("ring", ring + ring[:1], "aqua", "gear_glow", segs=32))
    # Fan in the throat: a node of its own, spinning about the aim.
    fan = [g.lathe("fan_hub", [(FAN_X - 5, 0), (FAN_X - 3, 4.5), (FAN_X + 2, 4.5)], "brass", segs=8)]
    for i in range(5):
        spin = Matrix.Rotation(2 * math.pi * i / 5, 4, "X")
        blade = spin @ Matrix.Translation((FAN_X, 0, 12.5)) @ Matrix.Rotation(math.radians(35), 4, "Z")
        fan.append(g.box(f"fan_blade{i}", (1.4, 10, 17), blade, "shell"))
    for part in fan:
        part["gear_node"] = "fan"
    parts += fan
    # Tube socket at the back.
    parts.append(g.lathe("socket", [(52, 13), (56, 15), (68, 15), (69, 14), (69, 9.5), (62, 9.5), (62, 0)],
                         "brass", segs=16))
    # Handle: sized for a gloved hand, four 22 mm fingers below the barrel.
    axis = (HANDLE_BOTTOM - HANDLE_TOP).normalized()
    fwd = Vector((0, 1, 0)).cross(axis).normalized()
    rings = []
    for t, k in ((-0.1, 1.0), (0.5, 1.0), (0.92, 1.04), (0.97, 0.92), (1.0, 0.6)):
        c = HANDLE_TOP + (HANDLE_BOTTOM - HANDLE_TOP) * t
        rings.append(g.ellipse_ring(c, fwd, (0, 1, 0), 17.0 * k, 14.0 * k, 14))
    parts.append(g.loft("handle", rings, "grip", cap_end="fan", cap_start="fan"))
    # Trigger: an oval button standing out of the grip's front, in a brass bezel. The button
    # is a node of its own: push it in along its +Z.
    t = (BUTTON_Z - HANDLE_TOP.z) / (HANDLE_BOTTOM.z - HANDLE_TOP.z)
    face = HANDLE_TOP + (HANDLE_BOTTOM - HANDLE_TOP) * t + fwd * 17.0

    def oval(out, long, wide):
        return g.ellipse_ring(face + fwd * out, axis, (0, 1, 0), long, wide, 12)

    parts.append(g.loft("bezel", [oval(-6, 15.5, 9.5), oval(1.0, 15.5, 9.5), oval(1.6, 15, 9), oval(1.6, 13.2, 7.2)],
                        "brass"))
    button = g.loft("button", [oval(-2, 13, 7), oval(4, 13, 7), oval(5.6, 10.5, 5.2)], "dark",
                    cap_end=tuple(face + fwd * 6.2))
    button["gear_node"] = "trigger"
    parts.append(button)
    # Scope: a stub just behind the lip. Its base, in the bell's cream, runs down and hugs the bell.
    sx0, sx1 = SCOPE_C.x - 11, SCOPE_C.x + 11
    place = lambda p: (p[0], p[1] + SCOPE_C.y, p[2] + SCOPE_C.z)  # noqa: E731
    parts.append(g.lathe("scope", [(sx0, 9), (sx0, 11), (sx1, 11), (sx1, 9), (sx0, 9)], "shell", segs=12, xform=place))
    parts.append(g.lathe("scope_front", [(sx0 - 2, 9), (sx0 - 2, 12.3), (sx0 + 2.5, 12.3), (sx0 + 2.5, 9)],
                         "brass", segs=12, xform=place))
    parts.append(g.lathe("scope_rear", [(sx1 - 2.5, 9), (sx1 - 2.5, 12.3), (sx1 + 2, 12.3), (sx1 + 2, 9)],
                         "grip", segs=12, xform=place))
    parts.append(g.disc("scope_lens_front", (sx0 + 1, SCOPE_C.y, SCOPE_C.z), 9.2, "aqua", "gear_glass", segs=12))
    parts.append(g.disc("scope_lens_rear", (sx1 - 1, SCOPE_C.y, SCOPE_C.z), 9.2, "glass", "gear_glass", segs=12))
    def bell_r(x):   # the bell's outside radius at this X
        for (xa, ra), (xb, rb) in zip(fine, fine[1:]):
            if xb <= x <= xa:
                return ra + (rb - ra) * (x - xa) / (xb - xa)
        return fine[-1][1]

    fine = cubic((-28, 25), (-55, 27), (-80, 37), (-104, 55), 40)
    rings = []
    for x in (-101.0, -96.0, -91.0, -86.0, -81.0):
        r = bell_r(x) - 0.8
        half = math.asin(12.5 / r)   # 25 mm across where it meets the bell
        ring = [(x, r * math.sin(half * k / 2), r * math.cos(half * k / 2)) for k in (-2, -1, 0, 1, 2)]
        rings.append(ring + [(x, 7.0, SCOPE_C.z - 9.5), (x, -7.0, SCOPE_C.z - 9.5)])
    parts.append(g.loft("scope_base", rings, "shell", cap_start="fan", cap_end="fan"))

    nodes = [
        g.empty("intake", (MOUTH_X, 0, 0), forward=(-1, 0, 0)),
        g.empty("socket_tube", (69, 0, 0), forward=(1, 0, 0)),
        g.empty("scope_lens", (sx0 + 1, SCOPE_C.y, SCOPE_C.z), forward=(-1, 0, 0)),
        g.empty("holster", (0, 0, 0), forward=(-1, 0, 0)),
    ]
    pivots = {"fan": (Vector((FAN_X, 0, 0)), Vector((-1, 0, 0))), "trigger": (face, fwd)}
    return parts, nodes, pivots


def main():
    args = g.script_args()
    g.reset_scene()
    parts, nodes, pivots = build()
    print(f"[gear] collector: {g.triangles(parts)} triangles in {len(parts)} parts")
    if "--render" in args:
        cam = g.setup_render()
        mid = (-25, 0, -25)
        g.render_view(cam, "side", (-25, -900, -25), mid, ortho=300, prefix="collector")
        g.render_view(cam, "front34", (-420, -300, 130), mid, prefix="collector")
        g.render_view(cam, "player", (330, 150, 230), (-30, 5, 5), prefix="collector")   # the left hand's view
        g.render_view(cam, "front", (-900, 0, -25), mid, ortho=260, prefix="collector")
        g.render_view(cam, "under", (-300, -260, -220), (-10, 0, -40), prefix="collector")
        g.render_view(cam, "grip", (-170, -150, -60), (15, 0, -60), lens=70, prefix="collector")
    to_grip = g.grip_matrix(GRIP_ORIGIN, HANDLE_BOTTOM, HANDLE_TOP)
    g.export_glb("collector", parts, nodes, to_grip, pivots=pivots)


main()
