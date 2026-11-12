"""Shared helpers for the first-person gear models (docs/proposals/first-person-gear.md).

Run through Blender, headless:  blender -b -P tools/gear/<piece>.py -- [--render]

Parts are built in a *design frame*, in millimetres, matching the concept sheet's
side views: the device aims along -X, +Z is up and -Y is its left side (the side
the sheet draws). export_glb() then bakes everything into the controller's grip
frame (see grip_matrix) and writes a GLB in metres, +Y up.
"""

import math
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

MM = 0.001

# One shared palette texture: every part's UVs sit on one swatch of it.
PALETTE = [
    ("shell", "#f6f1e4"), ("shade", "#ddd5c0"), ("grip", "#45558c"), ("brass", "#e2aa3c"),
    ("aqua", "#3fdccd"), ("coral", "#ff7a59"), ("glass", "#bfe9f5"), ("tube", "#bfeee6"),
    ("glove", "#fdfdf9"), ("dark", "#27325a"), ("white", "#ffffff"), ("bit_yellow", "#ffd23f"),
    ("bit_green", "#6fd96a"), ("bit_purple", "#b48cff"), ("bit_blue", "#5db7ff"), ("bit_pink", "#ff8fb1"),
]
PALETTE_GRID = 4
PALETTE_CELL = 8  # pixels

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GEAR_DIR = os.path.join(REPO, "platform", "data", "gear")
RENDER_DIR = os.path.join(REPO, "out", "gear")


def script_args():
    return sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []


def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def swatch_linear(name):
    """A swatch's colour in linear light: the vertex colour (COLOR_0) the GLBs also carry,
    for a renderer that doesn't read the texture."""
    hexc = dict(PALETTE)[name]
    out = []
    for k in (1, 3, 5):
        c = int(hexc[k:k + 2], 16) / 255.0
        out.append(c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4)
    return (out[0], out[1], out[2], 1.0)


def swatch_uv(name):
    i = [n for n, _ in PALETTE].index(name)
    return ((i % PALETTE_GRID + 0.5) / PALETTE_GRID, (i // PALETTE_GRID + 0.5) / PALETTE_GRID)


def palette_image():
    img = bpy.data.images.get("gear_palette")
    if img:
        return img
    size = PALETTE_GRID * PALETTE_CELL
    img = bpy.data.images.new("gear_palette", size, size, alpha=False)
    px = [0.0] * (size * size * 4)
    for i, (_, hexc) in enumerate(PALETTE):
        rgb = [int(hexc[k:k + 2], 16) / 255.0 for k in (1, 3, 5)]
        col, row = i % PALETTE_GRID, i // PALETTE_GRID
        for y in range(row * PALETTE_CELL, (row + 1) * PALETTE_CELL):
            for x in range(col * PALETTE_CELL, (col + 1) * PALETTE_CELL):
                o = (y * size + x) * 4
                px[o:o + 4] = rgb + [1.0]
    img.pixels = px
    os.makedirs(GEAR_DIR, exist_ok=True)
    img.filepath_raw = os.path.join(GEAR_DIR, "gear_palette.png")
    img.file_format = "PNG"
    img.save()
    return img


def material(kind):
    """kind: 'gear' (opaque), 'gear_glow' (emissive), 'gear_glass' (alpha blended)."""
    mat = bpy.data.materials.get(kind)
    if mat:
        return mat
    mat = bpy.data.materials.new(kind)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = palette_image()
    tex.interpolation = "Closest"
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    bsdf.inputs["Roughness"].default_value = 0.45
    if kind == "gear_glow":
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Emission Color"])
        bsdf.inputs["Emission Strength"].default_value = 0.35
    if kind == "gear_glass":
        bsdf.inputs["Alpha"].default_value = 0.22
        bsdf.inputs["Roughness"].default_value = 0.08
        mat.surface_render_method = "BLENDED"
    return mat


# ---- mesh building -------------------------------------------------------------------

def _finish(bm, name, swatch, kind, smooth, sharp_deg, inward=False, toward=None):
    """inward: face the centroid (the inside of a pipe). toward: face this point (mm)
    instead, for an open sheet such as a dish."""
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-7)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    if toward is not None:
        to = Vector(toward) * MM
        side = sum(f.normal.dot(to - f.calc_center_median()) * f.calc_area() for f in bm.faces)
    else:
        # Outward: the signed volume about the centroid must be positive.
        ref = Vector((0, 0, 0))
        for v in bm.verts:
            ref += v.co
        ref /= max(1, len(bm.verts))
        side = sum(f.normal.dot(f.calc_center_median() - ref) * f.calc_area() for f in bm.faces)
        if inward:
            side = -side
    if side < 0:
        bmesh.ops.reverse_faces(bm, faces=bm.faces)
    uv = bm.loops.layers.uv.new("UVMap")
    col = bm.loops.layers.float_color.new("Col")
    su, sc = swatch_uv(swatch), swatch_linear(swatch)
    for f in bm.faces:
        f.smooth = smooth
        for loop in f.loops:
            loop[uv].uv = su
            loop[col] = sc
    if smooth:
        lim = math.radians(sharp_deg)
        for e in bm.edges:
            if len(e.link_faces) == 2:
                e.smooth = e.calc_face_angle(0.0) < lim
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    mesh.materials.append(material(kind))
    obj["gear_kind"] = kind
    return obj


def loft(name, rings, swatch, kind="gear", cap_start=None, cap_end=None, closed_path=False,
         smooth=True, sharp_deg=35, inward=False):
    """Skin a surface over rings (lists of mm points, equal length, each ring closed).
    cap_*: None (open), 'fan' (flat, to the ring's centre) or a point (an apex)."""
    bm = bmesh.new()
    vr = [[bm.verts.new(Vector(p) * MM) for p in ring] for ring in rings]
    n = len(vr[0])
    pairs = list(zip(vr, vr[1:])) + ([(vr[-1], vr[0])] if closed_path else [])
    for a, b in pairs:
        for i in range(n):
            j = (i + 1) % n
            bm.faces.new((a[i], a[j], b[j], b[i]))
    for cap, ring in ((cap_start, vr[0]), (cap_end, vr[-1])):
        if cap is None:
            continue
        if isinstance(cap, str):
            c = Vector((0, 0, 0))
            for v in ring:
                c += v.co
            c /= n
        else:
            c = Vector(cap) * MM
        cv = bm.verts.new(c)
        for i in range(n):
            bm.faces.new((ring[i], ring[(i + 1) % n], cv))
    return _finish(bm, name, swatch, kind, smooth, sharp_deg, inward=inward)


def lathe(name, profile, swatch, kind="gear", segs=24, xform=None, smooth=True, sharp_deg=35,
          inward=False):
    """Spin a profile [(x, r)...] about the X axis. r == 0 at an end makes an apex.
    xform maps each (x, y, z) to its final place (default: as is)."""
    xform = xform or (lambda p: p)
    prof = list(profile)
    cap_start = cap_end = None
    if prof[0][1] <= 1e-9:
        cap_start = xform((prof[0][0], 0.0, 0.0))
        prof = prof[1:]
    if prof[-1][1] <= 1e-9:
        cap_end = xform((prof[-1][0], 0.0, 0.0))
        prof = prof[:-1]
    rings = []
    for x, r in prof:
        rings.append([xform((x, r * math.cos(2 * math.pi * i / segs), r * math.sin(2 * math.pi * i / segs)))
                      for i in range(segs)])
    return loft(name, rings, swatch, kind, cap_start, cap_end, smooth=smooth, sharp_deg=sharp_deg, inward=inward)


def axis_xform(origin, axis):
    """For lathe(): put the lathe's X axis along `axis`, starting at `origin` (mm)."""
    o, a = Vector(origin), Vector(axis).normalized()
    ref = Vector((0, 1, 0)) if abs(a.y) < 0.9 else Vector((1, 0, 0))
    e1 = a.cross(ref).normalized()
    e2 = a.cross(e1)
    return lambda p: tuple(o + a * p[0] + e1 * p[1] + e2 * p[2])


def sheet(name, loops, to_surface, swatch, kind="gear", toward=None, cuts=1):
    """A curved sheet with holes: `loops` are closed 2D outlines (the outer one and any
    holes), filled, subdivided and then lifted by to_surface(x, y) -> a point (mm)."""
    bm = bmesh.new()
    for loop in loops:
        vs = [bm.verts.new((x, y, 0.0)) for x, y in loop]
        for i, v in enumerate(vs):
            bm.edges.new((v, vs[(i + 1) % len(vs)]))
    bmesh.ops.triangle_fill(bm, use_beauty=True, use_dissolve=False, edges=bm.edges[:])
    if cuts:
        bmesh.ops.subdivide_edges(bm, edges=bm.edges[:], cuts=cuts, use_grid_fill=True)
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
    for v in bm.verts:
        v.co = Vector(to_surface(v.co.x, v.co.y)) * MM
    return _finish(bm, name, swatch, kind, True, 35, toward=toward)


def carve(obj, cutter, drop=None, sharp_deg=35):
    """Cut the closed mesh `cutter` out of the closed mesh `obj` (the cutter is removed).
    drop(point_mm) -> True marks vertices whose faces should then be deleted, for cut
    walls nothing will ever see."""
    mod = obj.modifiers.new("carve", "BOOLEAN")
    mod.operation = "DIFFERENCE"
    mod.solver = "EXACT"
    mod.object = cutter
    bpy.context.view_layer.update()
    with bpy.context.temp_override(object=obj, active_object=obj, selected_objects=[obj],
                                   selected_editable_objects=[obj]):
        bpy.ops.object.modifier_apply(modifier=mod.name)
    bpy.data.objects.remove(cutter)
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    if drop:
        dead = [f for f in bm.faces if all(drop(v.co / MM) for v in f.verts)]
        bmesh.ops.delete(bm, geom=dead, context="FACES")
    lim = math.radians(sharp_deg)
    for f in bm.faces:
        f.smooth = True
    for e in bm.edges:
        e.smooth = len(e.link_faces) != 2 or e.calc_face_angle(0.0) < lim
    bm.to_mesh(obj.data)
    bm.free()
    return obj


def hose_grip(top, bottom, button_z, collar=10.0):
    """The grip both devices share: a ribbed rubber cuff on the end of the pack's tube, a
    brass collar where the tube goes in, and an oval trigger button under the index
    finger. top and bottom are the handle's axis (mm); the tube leaves at bottom.
    Returns the parts (the button tagged for a "trigger" node) and that node's pivot."""
    top, bottom = Vector(top), Vector(bottom)
    axis = (bottom - top).normalized()
    length = (bottom - top).length
    fwd = Vector((0, 1, 0)).cross(axis).normalized()

    def ring(s, k):
        return ellipse_ring(top + axis * s, fwd, (0, 1, 0), 17.0 * k, 14.0 * k, 12)

    s_button = (button_z - top.z) / axis.z
    cuff_end = length - collar
    stations = [(-8.0, 1.0), (s_button + 20.0, 1.0)]
    s = s_button + 24.0
    while s + 9.0 <= cuff_end:
        stations += [(s, 1.0), (s + 3.0, 1.07), (s + 6.0, 1.07)]
        s += 11.0
    stations.append((cuff_end, 1.0))
    parts = [loft("cuff", [ring(s, k) for s, k in stations], "grip", cap_start="fan", cap_end="fan")]
    parts.append(loft("cuff_collar", [ring(cuff_end - 1.0, 1.0), ring(cuff_end - 1.0, 1.1), ring(length - 1.5, 1.1),
                                      ring(length, 1.03), ring(length, 0.6)], "brass", cap_end="fan"))
    face = top + axis * s_button + fwd * 17.0

    def oval(out, long, wide):
        return ellipse_ring(face + fwd * out, axis, (0, 1, 0), long, wide, 12)

    parts.append(loft("bezel", [oval(-6, 15.5, 9.5), oval(1.0, 15.5, 9.5), oval(1.6, 15, 9), oval(1.6, 13.2, 7.2)],
                      "brass"))
    button = loft("button", [oval(-2, 13, 7), oval(4, 13, 7), oval(5.6, 10.5, 5.2)], "dark",
                  cap_end=tuple(face + fwd * 6.2))
    button["gear_node"] = "trigger"
    parts.append(button)
    return parts, (face, fwd), axis


def capsule_profile(x0, x1, r, n=8):
    pts = []
    for i in range(n + 1):
        a = math.pi / 2 * i / n
        pts.append((x0 + r - r * math.cos(a), r * math.sin(a)))
    for i in range(1, n + 1):
        a = math.pi / 2 * i / n
        pts.append((x1 - r + r * math.sin(a), r * math.cos(a)))
    return pts


def ellipse_ring(centre, u, v, ru, rv, segs):
    c, u, v = Vector(centre), Vector(u).normalized(), Vector(v).normalized()
    return [tuple(c + u * (ru * math.cos(2 * math.pi * i / segs)) + v * (rv * math.sin(2 * math.pi * i / segs)))
            for i in range(segs)]


def bezier(p0, p1, p2, p3, n):
    p0, p1, p2, p3 = (Vector(p) for p in (p0, p1, p2, p3))
    out = []
    for i in range(n + 1):
        t = i / n
        out.append((1 - t) ** 3 * p0 + 3 * (1 - t) ** 2 * t * p1 + 3 * (1 - t) * t * t * p2 + t ** 3 * p3)
    return out


def tube_along(name, points, radius, swatch, kind="gear", segs=8, closed=False, squash=(1.0, 1.0)):
    """A round tube along a polyline (mm). closed: the path is a loop."""
    pts = [Vector(p) for p in points]
    n = len(pts)
    rings = []
    normal = None
    for i, p in enumerate(pts):
        if closed:
            tan = (pts[(i + 1) % n] - pts[i - 1]).normalized()
        else:
            tan = (pts[min(i + 1, n - 1)] - pts[max(i - 1, 0)]).normalized()
        if normal is None:
            ref = Vector((0, 1, 0)) if abs(tan.y) < 0.9 else Vector((1, 0, 0))
            normal = tan.cross(ref).normalized()
        else:
            normal = (normal - tan * normal.dot(tan)).normalized()
        binormal = tan.cross(normal)
        rings.append(ellipse_ring(p, normal, binormal, radius * squash[0], radius * squash[1], segs))
    if closed:
        return loft(name, rings, swatch, kind, closed_path=True)
    return loft(name, rings, swatch, kind, cap_start="fan", cap_end="fan")


def box(name, size, matrix, swatch, kind="gear"):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    sx, sy, sz = size
    for v in bm.verts:
        v.co = (matrix @ Vector((v.co.x * sx, v.co.y * sy, v.co.z * sz))) * MM
    return _finish(bm, name, swatch, kind, False, 35)


def disc(name, centre, radius, swatch, kind="gear", segs=16):
    """A flat disc facing along X."""
    c = Vector(centre)
    ring = ellipse_ring(c, (0, 1, 0), (0, 0, 1), radius, radius, segs)
    bm = bmesh.new()
    vs = [bm.verts.new(Vector(p) * MM) for p in ring]
    bm.faces.new(vs)
    return _finish(bm, name, swatch, kind, False, 35)


def star_bit(name, radius, swatch, kind="gear"):
    """A stellated octahedron: 24 triangles, reads as a little star candy."""
    a, t = radius, radius * 0.95 / math.sqrt(3)
    bm = bmesh.new()
    for sx in (1, -1):
        for sy in (1, -1):
            for sz in (1, -1):
                va = bm.verts.new(Vector((sx * a, 0, 0)) * MM)
                vb = bm.verts.new(Vector((0, sy * a, 0)) * MM)
                vc = bm.verts.new(Vector((0, 0, sz * a)) * MM)
                vt = bm.verts.new(Vector((sx * t * 1.55, sy * t * 1.55, sz * t * 1.55)) * MM)
                bm.faces.new((va, vb, vt))
                bm.faces.new((vb, vc, vt))
                bm.faces.new((vc, va, vt))
    return _finish(bm, name, swatch, kind, False, 35)


def node_matrix(pos, forward=None, scale=None):
    """A node's place in the design frame. forward becomes its -Z in the GLB; +Z stays up."""
    if forward is None:
        m = Matrix.Identity(4)
    else:
        y = Vector(forward).normalized()  # Blender +Y is the GLB's -Z
        z = Vector((0, 0, 1)) if abs(y.z) < 0.95 else Vector((-1, 0, 0))
        x = y.cross(z).normalized()
        z = x.cross(y)
        m = Matrix((x, y, z)).transposed().to_4x4()
    m.translation = Vector(pos) * MM
    if scale is not None:
        m = m @ Matrix.Diagonal(Vector((scale[0] * MM, scale[1] * MM, scale[2] * MM, 1.0)))
    return m


def empty(name, pos, forward=None, scale=None):
    """A named node (see node_matrix)."""
    e = bpy.data.objects.new(name, None)
    e.empty_display_size = 0.01
    bpy.context.scene.collection.objects.link(e)
    e.matrix_world = node_matrix(pos, forward, scale)
    return e


def triangles(objs):
    return sum(len(p.vertices) - 2 for o in objs if o.type == "MESH" for p in o.data.polygons)


# ---- rendering -----------------------------------------------------------------------

def setup_render(width=900, height=700, samples=48):
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.samples = samples
    sc.cycles.use_denoising = True
    sc.render.resolution_x, sc.render.resolution_y = width, height
    sc.view_settings.view_transform = "Standard"
    world = bpy.data.worlds.new("board")
    world.use_nodes = True
    bg = world.node_tree.nodes["Background"]
    bg.inputs["Color"].default_value = (0.74, 0.79, 0.85, 1.0)
    bg.inputs["Strength"].default_value = 0.7
    sc.world = world
    sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN"))
    sun.data.energy = 2.0
    sun.data.angle = math.radians(12)
    sun.rotation_euler = (math.radians(50), math.radians(-10), math.radians(-35))
    sc.collection.objects.link(sun)
    cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
    cam.data.clip_start, cam.data.clip_end = 0.005, 20.0
    sc.collection.objects.link(cam)
    sc.camera = cam
    return cam


def render_view(cam, name, eye, target, ortho=None, lens=50, prefix="shot"):
    eye, target = Vector(eye) * MM, Vector(target) * MM
    cam.location = eye
    cam.rotation_euler = (target - eye).to_track_quat("-Z", "Y").to_euler()
    if ortho:
        cam.data.type = "ORTHO"
        cam.data.ortho_scale = ortho * MM
    else:
        cam.data.type = "PERSP"
        cam.data.lens = lens
    os.makedirs(RENDER_DIR, exist_ok=True)
    bpy.context.scene.render.filepath = os.path.join(RENDER_DIR, f"{prefix}_{name}.png")
    bpy.ops.render.render(write_still=True)


# ---- export --------------------------------------------------------------------------

def grip_matrix(grip_origin, handle_bottom, handle_top):
    """Design frame (mm) -> the GLB's grip frame, as a Blender-space matrix (the exporter
    then turns Blender's Z-up into glTF's Y-up).

    OpenXR's grip pose: -Z runs up the handle (little finger to thumb), +X points to the
    hand's right, +Y completes it (it ends up pointing back, towards the wrist)."""
    h = (Vector(handle_top) - Vector(handle_bottom)).normalized()
    xg = Vector((0, 1, 0))            # the design frame's right
    zg = -h
    yg = zg.cross(xg).normalized()
    rot = Matrix((xg, -zg, yg)).to_4x4()   # Blender (x, y, z) = glTF (x, -z, y)
    return rot @ Matrix.Translation(-Vector(grip_origin) * MM)


def aim_matrix(grip_origin):
    """Design frame (mm) -> the GLB's frame for a held device, as a Blender-space matrix.

    The origin is the grip point (the middle of the fist, on the handle's axis). The axes
    are the controller's aim pose's: -Z the aim, +Y up, +X to the right. The engine puts
    the device at the grip pose's position, turned to the aim pose: what must line up is
    where it points, and how a runtime's grip is turned against its aim isn't ours to
    choose."""
    rot = Matrix(((0, 1, 0), (-1, 0, 0), (0, 0, 1))).to_4x4()
    return rot @ Matrix.Translation(-Vector(grip_origin) * MM)


def export_glb(name, parts, nodes, to_grip, pivots=None):
    """Join parts by material kind, bake into the grip frame and write <name>.glb.
    pivots: {node: point_mm or (point_mm, forward)}. Parts tagged obj["gear_node"] = node
    become that mesh node of their own, with its origin at the point, so the engine can
    move it. With a forward the node is turned like an empty (-Z along forward); without,
    it keeps the grip frame's axes."""
    for o in bpy.context.selected_objects:
        o.select_set(False)
    root = bpy.data.objects.new(name, None)
    bpy.context.scene.collection.objects.link(root)
    out = [root]
    kinds = (("gear", "body"), ("gear_glow", "glow"), ("gear_glass", "glass"))
    moving = {node: [p for p in parts if p.get("gear_node") == node] for node in (pivots or {})}
    parts = [p for p in parts if not p.get("gear_node")]
    groups = {kind: [p for p in parts if p["gear_kind"] == kind] for kind, _ in kinds}   # joining frees parts
    groups.update(moving)
    kinds = kinds + tuple((node, None) for node in moving)
    for kind, suffix in kinds:
        group = groups[kind]
        if not group:
            continue
        for o in bpy.context.selected_objects:
            o.select_set(False)
        for p in group:
            p.select_set(True)
        bpy.context.view_layer.objects.active = group[0]
        if len(group) > 1:
            bpy.ops.object.join()
        obj = bpy.context.view_layer.objects.active
        obj.name = obj.data.name = f"{name}_{suffix}" if suffix else kind
        obj.matrix_world = to_grip @ obj.matrix_world
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        if not suffix:
            pivot = pivots[kind]
            if isinstance(pivot, tuple) and len(pivot) == 2:
                world = to_grip @ node_matrix(*pivot)
            else:
                world = Matrix.Translation(to_grip @ (Vector(pivot) * MM))
            obj.data.transform(world.inverted())
            obj.matrix_world = world
        obj.parent = root
        out.append(obj)
    for e in nodes:
        e.matrix_world = to_grip @ e.matrix_world
        e.parent = root
        out.append(e)
    for o in bpy.context.selected_objects:
        o.select_set(False)
    for o in out:
        o.select_set(True)
    os.makedirs(GEAR_DIR, exist_ok=True)
    path = os.path.join(GEAR_DIR, f"{name}.glb")
    for o in out:
        if o.type == "MESH" and "Col" in o.data.color_attributes:
            o.data.color_attributes.active_color = o.data.color_attributes["Col"]
            o.data.color_attributes.render_color_index = o.data.color_attributes.find("Col")
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_yup=True,
                              export_apply=True, export_animations=False, export_cameras=False,
                              export_lights=False, export_vertex_color="ACTIVE")
    print(f"[gear] wrote {path}: {triangles(out)} triangles")
    return path
