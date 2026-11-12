"""The star bit shooter ("the Pod"): blockout.

  blender -b -P tools/gear/shooter.py -- [--render] [--bits N]

Writes platform/data/gear/shooter.glb and starbit_small.glb; with --render, turnaround
views in out/gear/. Design frame as in gearlib: aims along -X, +Z up, millimetres, the
body's axis on the X axis. Numbers come from the concept sheet's side view.
"""

import math
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import bpy  # noqa: E402
from mathutils import Matrix, Vector  # noqa: E402

import gearlib as g  # noqa: E402

BODY_R = 31.0
DOME_C = Vector((2.0, 0.0, 22.0))       # the chamber's ellipsoid: centre and semi-axes
DOME_AX = Vector((32.0, 28.0, 42.0))
BIT_R = 5.0                             # pod-sized star bit (collision radius)
POD_CAPACITY = 60
SCOPE_C = Vector((-53.0, -40.0, 26.0))  # beside the nose, on the side nearer the face
HANDLE_TOP = Vector((26.0, 0.0, -18.0))
HANDLE_BOTTOM = Vector((38.0, 0.0, -110.0))
GRIP_ORIGIN = Vector((32.0, 0.0, -64.0))


def dome_rim_theta(phi):
    """Elevation at which the chamber's ellipsoid meets the body's cylinder, at azimuth phi."""
    def outside(theta):
        y = DOME_C.y + DOME_AX.y * math.cos(theta) * math.sin(phi)
        z = DOME_C.z + DOME_AX.z * math.sin(theta)
        return z > 0 and y * y + z * z > (BODY_R - 0.6) ** 2
    lo, hi = math.radians(-80), math.radians(90)
    for _ in range(40):
        mid = (lo + hi) / 2
        if outside(mid):
            hi = mid
        else:
            lo = mid
    return hi


def dome_point(theta, phi):
    return (DOME_C.x + DOME_AX.x * math.cos(theta) * math.cos(phi),
            DOME_C.y + DOME_AX.y * math.cos(theta) * math.sin(phi),
            DOME_C.z + DOME_AX.z * math.sin(theta))


def build():
    parts = []
    # Body: a capsule along X.
    parts.append(g.lathe("body", g.capsule_profile(-65, 65, BODY_R, 6), "shell", segs=24))
    # Nose cone, its brass collar and the crystal tip.
    parts.append(g.lathe("nose", [(-48, 24), (-56, 23), (-86, 15), (-89, 14.2), (-89.5, 11)], "shade", segs=24))
    parts.append(g.lathe("collar", [(-58, 20), (-58, 26.5), (-57, 27.5), (-48, 27.5), (-47, 26.5), (-47, 20),
                                    (-58, 20)], "brass", segs=24))
    parts.append(g.lathe("crystal", [(-112, 0), (-98, 8.5), (-88, 12.5), (-84, 10)], "coral", "gear_glow",
                         segs=6, smooth=False))
    # Tube socket at the back.
    parts.append(g.lathe("socket", [(58, 13), (62, 14.5), (75, 14.5), (76, 13.5), (76, 9.5), (68, 9.5), (68, 0)],
                         "brass", segs=16))
    # Handle: an oval section along the raked axis, rounded off at the bottom.
    axis = (HANDLE_BOTTOM - HANDLE_TOP).normalized()
    fwd = Vector((0, 1, 0)).cross(axis).normalized()
    rings = []
    for t, k in ((-0.1, 1.0), (0.5, 1.0), (0.9, 1.04), (0.96, 0.92), (1.0, 0.6)):
        c = HANDLE_TOP + (HANDLE_BOTTOM - HANDLE_TOP) * t
        rings.append(g.ellipse_ring(c, fwd, (0, 1, 0), 17.0 * k, 14.0 * k, 14))
    parts.append(g.loft("handle", rings, "grip", cap_end="fan", cap_start="fan"))
    # Trigger guard and trigger.
    guard = g.bezier((8, 0, -29), (-12, 0, -31), (-12, 0, -59), (16, 0, -59), 10)
    parts.append(g.tube_along("guard", guard, 2.2, "grip", segs=6))
    trig = g.bezier((6, 0, -29), (1, 0, -38), (2, 0, -45), (7, 0, -50), 5)
    parts.append(g.tube_along("trigger", trig, 3.0, "brass", segs=6))
    # Chamber: a glass canopy rising straight out of the body, with a brass rim where they meet.
    segs, rows = 24, 6
    thetas = [dome_rim_theta(2 * math.pi * i / segs) for i in range(segs)]
    rings = []
    for r in range(1, rows + 1):
        rings.append([dome_point(math.pi / 2 - (math.pi / 2 - thetas[i]) * r / rows, 2 * math.pi * i / segs)
                      for i in range(segs)])
    parts.append(g.loft("dome", rings, "glass", "gear_glass", cap_start=dome_point(math.pi / 2, 0)))
    parts.append(g.tube_along("dome_rim", rings[-1], 2.3, "brass", segs=5, closed=True))
    # Scope: a stub beside the nose, on a short brass arm from the collar.
    sx0, sx1 = SCOPE_C.x - 12, SCOPE_C.x + 12
    place = lambda p: (p[0], p[1] + SCOPE_C.y, p[2] + SCOPE_C.z)  # noqa: E731
    parts.append(g.lathe("scope", [(sx0, 9), (sx0, 11), (sx1, 11), (sx1, 9), (sx0, 9)], "shell", segs=12, xform=place))
    parts.append(g.lathe("scope_front", [(sx0 - 2, 9), (sx0 - 2, 12.3), (sx0 + 2.5, 12.3), (sx0 + 2.5, 9),
                                         (sx0 - 2, 9)], "brass", segs=12, xform=place))
    parts.append(g.lathe("scope_rear", [(sx1 - 2.5, 9), (sx1 - 2.5, 12.3), (sx1 + 2, 12.3), (sx1 + 2, 9),
                                        (sx1 - 2.5, 9)], "grip", segs=12, xform=place))
    parts.append(g.disc("scope_lens_front", (sx0 + 1, SCOPE_C.y, SCOPE_C.z), 9.2, "coral", "gear_glass", segs=12))
    parts.append(g.disc("scope_lens_rear", (sx1 - 1, SCOPE_C.y, SCOPE_C.z), 9.2, "glass", "gear_glass", segs=12))
    ang = math.atan2(SCOPE_C.z, SCOPE_C.y)
    arm = Matrix.Translation((SCOPE_C.x, 31.0 * math.cos(ang), 31.0 * math.sin(ang))) @ Matrix.Rotation(ang, 4, "X")
    parts.append(g.box("scope_arm", (12, 14, 10), arm, "brass"))

    nodes = [
        g.empty("muzzle", (-112, 0, 0), forward=(-1, 0, 0)),
        g.empty("socket_tube", (76, 0, 0), forward=(1, 0, 0)),
        g.empty("scope_lens", (sx0 + 1, SCOPE_C.y, SCOPE_C.z), forward=(-1, 0, 0)),
        g.empty("holster", (0, 0, 0), forward=(-1, 0, 0)),
        g.empty("chamber", DOME_C, scale=DOME_AX),   # unit sphere -> the canopy's ellipsoid
    ]
    return parts, nodes


def settle_bits(count, seed=7, steps=900):
    """Drop `count` balls into the chamber: the same toy simulation the engine will run.
    The space is the canopy's ellipsoid, above the body's cylinder."""
    rnd = random.Random(seed)
    inner = DOME_AX - Vector((BIT_R, BIT_R, BIT_R))
    floor = BODY_R + BIT_R

    def confine(p):
        q = Vector(((p.x - DOME_C.x) / inner.x, (p.y - DOME_C.y) / inner.y, (p.z - DOME_C.z) / inner.z))
        if q.length > 1.0:
            q.normalize()
            p = Vector((DOME_C.x + q.x * inner.x, DOME_C.y + q.y * inner.y, DOME_C.z + q.z * inner.z))
        d = math.hypot(p.y, p.z)
        if d < floor:
            if d < 1e-6:
                p.z, d = 1e-3, 1e-3
            p.y, p.z = p.y * floor / d, abs(p.z) * floor / d
        return p

    pos = [confine(Vector((DOME_C.x + rnd.uniform(-20, 20), rnd.uniform(-14, 14), rnd.uniform(34, 58))))
           for _ in range(count)]
    prev = [p.copy() for p in pos]
    for _ in range(steps):
        for i in range(count):
            vel = (pos[i] - prev[i]) * 0.9
            prev[i] = pos[i].copy()
            pos[i] = pos[i] + vel + Vector((0, 0, -0.12))
        for _ in range(4):
            for i in range(count):
                for j in range(i + 1, count):
                    d = pos[j] - pos[i]
                    dist = d.length
                    if 1e-6 < dist < 2 * BIT_R:
                        push = d * ((2 * BIT_R - dist) / dist * 0.5)
                        pos[i] -= push
                        pos[j] += push
            pos = [confine(p) for p in pos]
    overlap = 0.0
    for i in range(count):
        for j in range(i + 1, count):
            overlap = max(overlap, 2 * BIT_R - (pos[j] - pos[i]).length)
    print(f"[gear] {count} bits settled; worst overlap {overlap:.2f} mm; top at z={max(p.z for p in pos) + BIT_R:.1f} "
          f"(canopy top {DOME_C.z + DOME_AX.z:.1f})")
    return pos, rnd


def add_render_bits(count):
    pos, rnd = settle_bits(count)
    colours = ["bit_yellow", "bit_green", "bit_purple", "bit_blue", "bit_pink"]
    protos = [g.star_bit(f"bit_{c}", BIT_R, c) for c in colours]
    for i, p in enumerate(pos):
        proto = protos[i % len(protos)]
        o = bpy.data.objects.new(f"bit{i}", proto.data)
        o.location = p * g.MM
        o.rotation_euler = (rnd.uniform(0, 6.3), rnd.uniform(0, 6.3), rnd.uniform(0, 6.3))
        bpy.context.scene.collection.objects.link(o)
    for proto in protos:
        proto.hide_render = True


def main():
    args = g.script_args()
    bits = int(args[args.index("--bits") + 1]) if "--bits" in args else POD_CAPACITY
    g.reset_scene()
    parts, nodes = build()
    print(f"[gear] shooter: {g.triangles(parts)} triangles in {len(parts)} parts")
    if "--render" in args:
        add_render_bits(bits)
        cam = g.setup_render()
        mid = (-18, 0, -15)
        g.render_view(cam, "side", (-18, -900, -15), mid, ortho=290, prefix="shooter")
        g.render_view(cam, "front34", (-380, -330, 150), mid, prefix="shooter")
        g.render_view(cam, "player", (330, -150, 230), (-25, -5, 5), prefix="shooter")
        g.render_view(cam, "front", (-900, 0, -15), mid, ortho=230, prefix="shooter")
        for o in list(bpy.data.objects):
            if o.name.startswith("bit"):
                bpy.data.objects.remove(o)
    to_grip = g.grip_matrix(GRIP_ORIGIN, HANDLE_BOTTOM, HANDLE_TOP)
    g.export_glb("shooter", parts, nodes, to_grip)
    # The pod-sized bit, white: the engine tints each instance.
    g.reset_scene()
    bit = g.star_bit("starbit_small", BIT_R, "white")
    g.export_glb("starbit_small", [bit], [], Matrix.Identity(4))


main()
