"""The star bit shooter ("the Pod"): blockout.

  blender -b -P tools/gear/shooter.py -- [--render] [--bits N]

Writes platform/data/gear/shooter.glb and starbit_small.glb; with --render, turnaround
views in out/gear/. Design frame as in gearlib: aims along -X, +Z up, millimetres, the
body's axis on the X axis. Numbers come from the concept sheet's side view (sheet 5).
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
DOME_C = Vector((2.0, 0.0, 30.0))       # the chamber: a glass ball sunk into the body
DOME_R = 31.0
BOWL_C = Vector((-6.0, 0.0, 78.0))      # its floor: a dish, part of this bigger sphere
BOWL_R = 60.0
PORT_R = 8.0                            # the bore and both ports
BIT_R = 5.0                             # pod-sized star bit (collision radius)
POD_CAPACITY = 60
MUZZLE_X = -108.0
SCOPE_C = Vector((-53.0, -45.0, 24.0))  # beside the nose, on the side nearer the face
HANDLE_TOP = Vector((26.0, 0.0, -18.0))
HANDLE_BOTTOM = Vector((40.0, 0.0, -127.0))
GRIP_ORIGIN = Vector((35.0, 0.0, -80.0))
TRIGGER_PIVOT = Vector((-2.0, 0.0, -29.0))


def on_bowl(x):
    """The floor's point at this X on the centre line."""
    dx = x - BOWL_C.x
    return Vector((x, 0.0, BOWL_C.z - math.sqrt(BOWL_R * BOWL_R - dx * dx)))


DRAIN = on_bowl(BOWL_C.x)               # out: the floor's low point, at the front
FEED = on_bowl(20.0)                    # in: at the back


def dome_rim_theta(phi):
    """Elevation at which the chamber's ball meets the body's cylinder, at azimuth phi."""
    def outside(theta):
        y = DOME_C.y + DOME_R * math.cos(theta) * math.sin(phi)
        z = DOME_C.z + DOME_R * math.sin(theta)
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
    return (DOME_C.x + DOME_R * math.cos(theta) * math.cos(phi),
            DOME_C.y + DOME_R * math.cos(theta) * math.sin(phi),
            DOME_C.z + DOME_R * math.sin(theta))


def quad(p0, p1, p2, t):
    return (1 - t) ** 2 * Vector(p0) + 2 * t * (1 - t) * Vector(p1) + t * t * Vector(p2)


def chamber_floor():
    """The dish, a skirt under its rim (seen through the glass at the sides) and the two
    ports: a brass lip and a dark well each."""
    parts = []
    up = (BOWL_C - DOME_C).normalized()
    dist = (BOWL_C - DOME_C).length
    rin = DOME_R - 0.8                           # just inside the glass
    a = (dist * dist + rin * rin - BOWL_R * BOWL_R) / (2 * dist)
    rim_r = math.sqrt(rin * rin - a * a)
    centre = DOME_C + up * a
    t = Vector((0, 1, 0)).cross(up).normalized()
    side = up.cross(t)

    def lift(x, y):
        r = math.hypot(x, y)
        if r > rim_r * 0.98:                     # keep the edge round after subdividing
            x, y, r = x * rim_r / r, y * rim_r / r, rim_r
        return BOWL_C - up * math.sqrt(BOWL_R * BOWL_R - r * r) + t * x + side * y

    loops = [[(rim_r * math.cos(2 * math.pi * i / 24), rim_r * math.sin(2 * math.pi * i / 24)) for i in range(24)]]
    for port in (DRAIN, FEED):
        d = (port - BOWL_C).normalized()
        e1 = d.cross(Vector((0, 1, 0))).normalized()
        e2 = d.cross(e1)
        beta = math.asin((PORT_R + 1.5) / BOWL_R)    # the hole's edge hides under the lip
        loop = []
        for i in range(12):
            ang = 2 * math.pi * i / 12
            p = BOWL_C + (d * math.cos(beta) + (e1 * math.cos(ang) + e2 * math.sin(ang)) * math.sin(beta)) * BOWL_R
            loop.append(((p - centre).dot(t), (p - centre).dot(side)))
        loops.append(loop)
    parts.append(g.sheet("dish", loops, lift, "shade", toward=BOWL_C))

    low = a - 16.0
    rings = [[tuple(DOME_C + up * h + (t * math.cos(2 * math.pi * i / 24) + side * math.sin(2 * math.pi * i / 24))
                    * math.sqrt(rin * rin - h * h)) for i in range(24)] for h in (a, low)]
    parts.append(g.loft("dish_skirt", rings, "shade"))

    for name, port in (("drain", DRAIN), ("feed", FEED)):
        place = g.axis_xform(port, BOWL_C - port)   # x runs up out of the floor
        parts.append(g.lathe(f"{name}_lip", [(-0.6, PORT_R + 3.5), (1.3, PORT_R + 2.5), (1.3, PORT_R)], "brass",
                             segs=12, xform=place))
        parts.append(g.lathe(f"{name}_well", [(1.3, PORT_R), (-12, PORT_R), (-12, 0)], "dark", segs=12,
                             xform=place, inward=True))
    return parts, (a, up)


def build():
    parts = []
    floor, (rim_h, up) = chamber_floor()
    # Body: a capsule along X, with a socket cut for the chamber's ball. The socket's wall
    # below the dish is never seen.
    body = g.lathe("body", g.capsule_profile(-65, 65, BODY_R, 6), "shell", segs=24)
    ball = [(DOME_C.x - DOME_R * math.cos(math.pi * i / 12), DOME_R * math.sin(math.pi * i / 12)) for i in range(13)]
    ball[0], ball[-1] = (ball[0][0], 0.0), (ball[-1][0], 0.0)
    cutter = g.lathe("ball_cut", ball, "shell", segs=24, xform=lambda p: (p[0], p[1], p[2] + DOME_C.z))
    g.carve(body, cutter, drop=lambda p: (p - DOME_C).length < DOME_R + 0.5 and (p - DOME_C).dot(up) < rim_h - 1.0)
    parts.append(body)
    parts += floor
    # Nose cone and its brass collar.
    parts.append(g.lathe("nose", [(-48, 24), (-56, 23), (-93, 12.3), (-96, 11.4)], "shade", segs=24))
    parts.append(g.lathe("collar", [(-58, 22), (-58, 26.5), (-57, 27.5), (-48, 27.5), (-47, 26.5), (-47, 22)],
                         "brass", segs=24))
    # Muzzle: a coral glow ring around the open bore.
    parts.append(g.lathe("muzzle_ring", [(-93, 9), (-93, 12.5), (-95.5, 15.3), (-100.5, 16), (-105.5, 15.3),
                                         (MUZZLE_X, 12.5), (MUZZLE_X, PORT_R)], "coral", "gear_glow", segs=16))
    parts.append(g.lathe("bore", [(MUZZLE_X, PORT_R), (-74, PORT_R), (-74, 0)], "dark", segs=16, inward=True))
    # Tube socket at the back.
    parts.append(g.lathe("socket", [(58, 13), (62, 14.5), (75, 14.5), (76, 13.5), (76, 9.5), (68, 9.5), (68, 0)],
                         "brass", segs=16))
    # Handle: an oval section along the raked axis, rounded off at the bottom.
    axis = (HANDLE_BOTTOM - HANDLE_TOP).normalized()
    fwd = Vector((0, 1, 0)).cross(axis).normalized()
    rings = []
    for t, k in ((-0.1, 1.0), (0.5, 1.0), (0.92, 1.04), (0.97, 0.92), (1.0, 0.6)):
        c = HANDLE_TOP + (HANDLE_BOTTOM - HANDLE_TOP) * t
        rings.append(g.ellipse_ring(c, fwd, (0, 1, 0), 17.0 * k, 14.0 * k, 14))
    parts.append(g.loft("handle", rings, "grip", cap_end="fan", cap_start="fan"))
    # Trigger guard: a flat strap from under the nose round to the handle's front. It leaves
    # 44 x 30 mm inside, for a gloved finger ahead of the trigger.
    guard = g.bezier((-38, 0, -25), (-46, 0, -50), (-36, 0, -62), (-17, 0, -62), 7) + [Vector((22, 0, -62))]
    parts.append(g.tube_along("guard", guard, 1.0, "grip", segs=8, squash=(3.5, 6.5)))
    # Trigger: hooks forward, its own node so it can follow the index finger.
    rings = []
    for i in range(7):
        t = i / 6
        front = quad((-8, 0, -25), (0, 0, -42), (-11, 0, -51), t)
        back = quad((6, 0, -25), (10, 0, -47), (-6, 0, -55), t)
        mid = (front + back) / 2
        w = 4.5 * (1 - 0.3 * t)
        rings.append([tuple(front + Vector((0, -w, 0))), tuple(front + Vector((0, w, 0))),
                      tuple(mid + Vector((0, w * 1.4, 0))), tuple(back + Vector((0, w, 0))),
                      tuple(back + Vector((0, -w, 0))), tuple(mid + Vector((0, -w * 1.4, 0)))])
    trigger = g.loft("trigger", rings, "brass", cap_start="fan", cap_end="fan")
    trigger["gear_node"] = "trigger"
    parts.append(trigger)
    # Chamber glass: the part of the ball above the body, with a brass rim where they meet.
    segs, rows = 24, 6
    thetas = [dome_rim_theta(2 * math.pi * i / segs) for i in range(segs)]
    rings = []
    for r in range(1, rows + 1):
        rings.append([dome_point(math.pi / 2 - (math.pi / 2 - thetas[i]) * r / rows, 2 * math.pi * i / segs)
                      for i in range(segs)])
    parts.append(g.loft("dome", rings, "glass", "gear_glass", cap_start=dome_point(math.pi / 2, 0)))
    parts.append(g.tube_along("dome_rim", rings[-1], 2.3, "brass", segs=4, closed=True))
    # Scope: a stub beside the nose, on a short brass arm from the collar.
    sx0, sx1 = SCOPE_C.x - 12, SCOPE_C.x + 12
    place = lambda p: (p[0], p[1] + SCOPE_C.y, p[2] + SCOPE_C.z)  # noqa: E731
    parts.append(g.lathe("scope", [(sx0, 9), (sx0, 11), (sx1, 11), (sx1, 9), (sx0, 9)], "shell", segs=12, xform=place))
    parts.append(g.lathe("scope_front", [(sx0 - 2, 9), (sx0 - 2, 12.3), (sx0 + 2.5, 12.3), (sx0 + 2.5, 9)],
                         "brass", segs=12, xform=place))
    parts.append(g.lathe("scope_rear", [(sx1 - 2.5, 9), (sx1 - 2.5, 12.3), (sx1 + 2, 12.3), (sx1 + 2, 9)],
                         "grip", segs=12, xform=place))
    parts.append(g.disc("scope_lens_front", (sx0 + 1, SCOPE_C.y, SCOPE_C.z), 9.2, "coral", "gear_glass", segs=12))
    parts.append(g.disc("scope_lens_rear", (sx1 - 1, SCOPE_C.y, SCOPE_C.z), 9.2, "glass", "gear_glass", segs=12))
    ang = math.atan2(SCOPE_C.z, SCOPE_C.y)
    arm = Matrix.Translation((SCOPE_C.x, 33.0 * math.cos(ang), 33.0 * math.sin(ang))) @ Matrix.Rotation(ang, 4, "X")
    parts.append(g.box("scope_arm", (12, 18, 10), arm, "brass"))

    nodes = [
        g.empty("muzzle", (MUZZLE_X, 0, 0), forward=(-1, 0, 0)),
        g.empty("socket_tube", (76, 0, 0), forward=(1, 0, 0)),
        g.empty("scope_lens", (sx0 + 1, SCOPE_C.y, SCOPE_C.z), forward=(-1, 0, 0)),
        g.empty("holster", (0, 0, 0), forward=(-1, 0, 0)),
        g.empty("chamber", DOME_C, scale=(DOME_R,) * 3),         # unit sphere -> the glass ball
        g.empty("chamber_floor", BOWL_C, scale=(BOWL_R,) * 3),   # unit sphere -> the dish's sphere
        g.empty("chamber_in", FEED, forward=BOWL_C - FEED),      # aims the way a refill arrives
        g.empty("chamber_out", DRAIN, forward=DRAIN - BOWL_C),   # aims the way a shot leaves
    ]
    return parts, nodes


def settle_bits(count, seed=7, steps=900):
    """Drop `count` balls into the chamber: the same toy simulation the engine will run.
    The space is inside both spheres: the glass ball and the dish's."""
    rnd = random.Random(seed)

    def confine(p):
        for c, rad in ((DOME_C, DOME_R - BIT_R), (BOWL_C, BOWL_R - BIT_R)):
            q = p - c
            if q.length > rad:
                p = c + q.normalized() * rad
        return p

    pos = [confine(Vector((DOME_C.x + rnd.uniform(-18, 18), rnd.uniform(-14, 14), rnd.uniform(30, 55))))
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
          f"(ball top {DOME_C.z + DOME_R:.1f})")
    return pos, rnd


def add_render_bits(count):
    if count <= 0:
        return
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


def remove_render_bits():
    for o in list(bpy.data.objects):
        if o.name.startswith("bit"):
            bpy.data.objects.remove(o)


def main():
    args = g.script_args()
    bits = int(args[args.index("--bits") + 1]) if "--bits" in args else POD_CAPACITY
    g.reset_scene()
    parts, nodes = build()
    print(f"[gear] shooter: {g.triangles(parts)} triangles in {len(parts)} parts")
    if "--render" in args:
        cam = g.setup_render()
        mid = (-18, 0, -22)
        # Empty first: the floor and its two ports.
        g.render_view(cam, "empty_player", (300, -130, 250), (-15, -3, 12), prefix="shooter")
        g.render_view(cam, "empty_above", (-40, -60, 330), (0, 0, 20), lens=60, prefix="shooter")
        g.render_view(cam, "empty_side", (-18, -900, -22), mid, ortho=300, prefix="shooter")
        add_render_bits(bits)
        g.render_view(cam, "side", (-18, -900, -22), mid, ortho=300, prefix="shooter")
        g.render_view(cam, "front34", (-380, -330, 150), mid, prefix="shooter")
        g.render_view(cam, "player", (330, -150, 230), (-25, -5, 5), prefix="shooter")
        g.render_view(cam, "front", (-900, 0, -22), mid, ortho=250, prefix="shooter")
        g.render_view(cam, "under", (-260, -300, -200), (-10, 0, -30), prefix="shooter")
        remove_render_bits()
    to_grip = g.grip_matrix(GRIP_ORIGIN, HANDLE_BOTTOM, HANDLE_TOP)
    g.export_glb("shooter", parts, nodes, to_grip, pivots={"trigger": TRIGGER_PIVOT})
    # The pod-sized bit, white: the engine tints each instance.
    g.reset_scene()
    bit = g.star_bit("starbit_small", BIT_R, "white")
    g.export_glb("starbit_small", [bit], [], Matrix.Identity(4))


main()
