import bpy, bmesh, math
from mathutils import Vector

MM = 0.001

# Exact REAL physical ESP32-S3-CAM N16R8 (RBD-2789 / DevKitC-1) 2x22 Header Pin Order (Front -Y = idx 0 -> Rear +Y = idx 21)
# Looking down (-Z) with antenna at Front (-Y) and USB-C at Rear (+Y):
#   -X (Left)  = J3 (GND, 43, 44, 1, 2, 42..19, GND, GND)
#   +X (Right) = J1 (3V3, 3V3, RST, 4..14, 5V, GND)
ESP_LEFT_PINS = [
    "GND_L", "GPIO43", "GPIO44", "GPIO1", "GPIO2", "GPIO42", "GPIO41", "GPIO40",
    "GPIO39", "GPIO38", "GPIO37", "GPIO36", "GPIO35", "GPIO0", "GPIO45", "GPIO48",
    "GPIO47", "GPIO21", "GPIO20", "GPIO19", "GND_L2", "GND_L3",
]
ESP_RIGHT_PINS = [
    "3V3", "3V3_B", "RST", "GPIO4", "GPIO5", "GPIO6", "GPIO7", "GPIO15",
    "GPIO16", "GPIO17", "GPIO18", "GPIO8", "GPIO3", "GPIO46", "GPIO9", "GPIO10",
    "GPIO11", "GPIO12", "GPIO13", "GPIO14", "5V", "GND_R",
]


def esp_pin_xyz(pin_name):
    """Returns exact (x, y, z) mm of any named pin on the TOP-FACING 2x22 ESP32-S3-CAM header (above ESP_Clip Z=47.0!)."""
    pitch = 2.54
    y0 = -21 * pitch * 0.5  # -26.67 mm -> +26.67 mm
    z_tip = 51.0            # Top of female Dupont socket seated on top-facing gold header pin!
    if pin_name in ESP_LEFT_PINS:
        idx = ESP_LEFT_PINS.index(pin_name)
        return (-12.0, y0 + idx * pitch, z_tip)
    if pin_name in ESP_RIGHT_PINS:
        idx = ESP_RIGHT_PINS.index(pin_name)
        return (12.0, y0 + idx * pitch, z_tip)
    raise KeyError(f"Unknown ESP32 pin: {pin_name}")


def assign_mat(obj, mat):
    obj.data.materials.clear()
    obj.data.materials.append(mat)


def shade_smooth(obj):
    for p in obj.data.polygons:
        p.use_smooth = True


def apply_sharp_flats(obj, angle_deg=32.0):
    es = obj.modifiers.new("SharpFlats", "EDGE_SPLIT")
    es.use_edge_angle = True
    es.split_angle = math.radians(angle_deg)
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.modifier_apply(modifier="SharpFlats")


def bool_op(target, cutter, op='DIFFERENCE', delete_cutter=True):
    bpy.ops.object.select_all(action='DESELECT')
    target.select_set(True)
    bpy.context.view_layer.objects.active = target
    m = target.modifiers.new("Bool", "BOOLEAN")
    m.operation = op
    m.solver = 'MANIFOLD'
    m.object = cutter
    bpy.ops.object.modifier_apply(modifier="Bool")
    if delete_cutter and cutter.name in bpy.data.objects:
        bpy.data.objects.remove(cutter, do_unlink=True)


def set_planar_uv(obj, axis='Z'):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    uv_layer = bm.loops.layers.uv.verify()
    xs = [v.co.x for v in bm.verts]
    ys = [v.co.y for v in bm.verts]
    zs = [v.co.z for v in bm.verts]
    xmin, xmax = min(xs), max(xs)
    ymin, ymax = min(ys), max(ys)
    zmin, zmax = min(zs), max(zs)
    dx = max(1e-6, xmax - xmin)
    dy = max(1e-6, ymax - ymin)
    dz = max(1e-6, zmax - zmin)
    for f in bm.faces:
        for lp in f.loops:
            co = lp.vert.co
            if axis == 'Z':
                u, v = (co.x - xmin) / dx, (co.y - ymin) / dy
            elif axis == 'Y':
                u, v = 1.0 - (co.x - xmin) / dx, (co.z - zmin) / dz
            else:
                u, v = (co.y - ymin) / dy, (co.z - zmin) / dz
            lp[uv_layer].uv = (u, v)
    bm.to_mesh(obj.data)
    bm.free()


def set_cyl_uv_x(obj):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    uv_layer = bm.loops.layers.uv.verify()
    xs = [v.co.x for v in bm.verts]
    ys = [v.co.y for v in bm.verts]
    zs = [v.co.z for v in bm.verts]
    xmin, xmax = min(xs), max(xs)
    cy = 0.5 * (min(ys) + max(ys))
    cz = 0.5 * (min(zs) + max(zs))
    dx = max(1e-6, xmax - xmin)
    for f in bm.faces:
        for lp in f.loops:
            co = lp.vert.co
            u = (co.x - xmin) / dx
            ang = math.atan2(co.z - cz, co.y - cy)
            v = (ang + math.pi) / (2.0 * math.pi)
            lp[uv_layer].uv = (u, v)
    bm.to_mesh(obj.data)
    bm.free()


def make_box(name, loc_mm, size_mm, mat=None, rot=(0, 0, 0), bevel_mm=0.0, uv_axis=None):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=tuple(v * MM for v in loc_mm), rotation=rot)
    o = bpy.context.active_object
    o.name = name
    o.scale = tuple(v * MM for v in size_mm)
    bpy.ops.object.transform_apply(scale=True)
    if bevel_mm > 0:
        bev = o.modifiers.new("Bev", "BEVEL")
        bev.width = bevel_mm * MM
        bev.segments = 2
        bev.use_clamp_overlap = True
        bpy.ops.object.modifier_apply(modifier="Bev")
    if mat:
        assign_mat(o, mat)
    if uv_axis:
        set_planar_uv(o, axis=uv_axis)
    return o


def make_cyl(name, loc_mm, r_mm, d_mm, axis='Z', segs=32, mat=None, rot=None, uv_axis=None):
    if rot is None:
        rot = (0, 0, 0)
        if axis == 'X':
            rot = (0, math.radians(90), 0)
        elif axis == 'Y':
            rot = (math.radians(90), 0, 0)
    bpy.ops.mesh.primitive_cylinder_add(
        vertices=segs, radius=r_mm * MM, depth=d_mm * MM,
        location=tuple(v * MM for v in loc_mm), rotation=rot,
    )
    o = bpy.context.active_object
    o.name = name
    if mat:
        assign_mat(o, mat)
    shade_smooth(o)
    if uv_axis == 'CYL_X':
        set_cyl_uv_x(o)
    elif uv_axis:
        set_planar_uv(o, axis=uv_axis)
    return o


def make_rrect_prism(name, axis, loc_mm, w_mm, h_mm, d_mm, r_mm, arc_segs=12, mat=None, rot=(0, 0, 0)):
    r = min(r_mm, 0.48 * min(w_mm, h_mm)) * MM
    hw, hh, hd = (w_mm * 0.5) * MM, (h_mm * 0.5) * MM, (d_mm * 0.5) * MM
    corners = [
        ( hw - r,  hh - r, 0.0, math.pi * 0.5),
        (-hw + r,  hh - r, math.pi * 0.5, math.pi),
        (-hw + r, -hh + r, math.pi, math.pi * 1.5),
        ( hw - r, -hh + r, math.pi * 1.5, math.pi * 2.0),
    ]
    pts = []
    for cx, cy, a0, a1 in corners:
        for i in range(arc_segs):
            a = a0 + (a1 - a0) * (i / arc_segs)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    bm = bmesh.new()
    if axis == 'Y':
        vf = [bm.verts.new((px, -hd, py)) for px, py in pts]
        vb = [bm.verts.new((px,  hd, py)) for px, py in pts]
    elif axis == 'X':
        vf = [bm.verts.new((-hd, px, py)) for px, py in pts]
        vb = [bm.verts.new(( hd, px, py)) for px, py in pts]
    else:
        vf = [bm.verts.new((px, py, -hd)) for px, py in pts]
        vb = [bm.verts.new((px, py,  hd)) for px, py in pts]
    n = len(pts)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((vf[i], vf[j], vb[j], vb[i]))
    bm.faces.new(list(reversed(vf)))
    bm.faces.new(vb)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_m")
    bm.to_mesh(mesh)
    bm.free()
    o = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(o)
    o.location = tuple(v * MM for v in loc_mm)
    o.rotation_euler = rot
    if mat:
        assign_mat(o, mat)
    shade_smooth(o)
    return o


def make_spur_gear_x(name, loc_mm, r_outer_mm, thickness_mm, teeth=10, mat=None):
    cx, cy, cz = loc_mm
    bm = bmesh.new()
    hx = (thickness_mm * 0.5) * MM
    r_root = r_outer_mm * 0.78
    pts = []
    for k in range(teeth):
        a0 = (2.0 * math.pi * k) / teeth
        step = (2.0 * math.pi) / teeth
        for frac, rad in ((0.0, r_root), (0.20, r_outer_mm), (0.50, r_outer_mm), (0.70, r_root)):
            a = a0 + frac * step
            pts.append((cy + rad * math.cos(a), cz + rad * math.sin(a)))
    vl = [bm.verts.new(((cx * MM) - hx, py * MM, pz * MM)) for py, pz in pts]
    vr = [bm.verts.new(((cx * MM) + hx, py * MM, pz * MM)) for py, pz in pts]
    n = len(pts)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((vl[i], vl[j], vr[j], vr[i]))
    bm.faces.new(list(reversed(vl)))
    bm.faces.new(vr)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_m")
    bm.to_mesh(mesh)
    bm.free()
    o = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(o)
    if mat:
        assign_mat(o, mat)
    return o


def make_soic_ic(name, loc_mm, body_size_mm, pins_per_side=4, axis='Y', mats=None):
    x, y, z = loc_mm
    bw, bd, bh = body_size_mm
    parts = [make_box(name + "_b", loc_mm, body_size_mm, mat=mats["ic_epoxy"], bevel_mm=0.15)]
    if axis == 'Y':
        pitch = (bd * 0.82) / max(1, pins_per_side - 1) if pins_per_side > 1 else 0
        y0 = y - 0.5 * pitch * (pins_per_side - 1)
        for s in (-1, 1):
            for i in range(pins_per_side):
                parts.append(make_box(
                    f"{name}_l_{s}_{i}",
                    (x + s * (bw * 0.5 + 0.42), y0 + i * pitch, z - bh * 0.28),
                    (0.95, 0.35, 0.28), mat=mats["steel"],
                ))
    else:
        pitch = (bw * 0.82) / max(1, pins_per_side - 1) if pins_per_side > 1 else 0
        x0 = x - 0.5 * pitch * (pins_per_side - 1)
        for s in (-1, 1):
            for i in range(pins_per_side):
                parts.append(make_box(
                    f"{name}_l_{s}_{i}",
                    (x0 + i * pitch, y + s * (bd * 0.5 + 0.42), z - bh * 0.28),
                    (0.35, 0.95, 0.28), mat=mats["steel"],
                ))
    return parts


def make_smd_cap(name, loc_mm, size_mm=(2.0, 1.2, 1.0), mats=None):
    x, y, z = loc_mm
    w, d, h = size_mm
    return [
        make_box(name + "_c", (x, y, z), (w * 0.68, d, h), mat=mats["kapton"]),
        make_box(name + "_e1", (x - w * 0.42, y, z), (w * 0.22, d * 1.02, h * 1.02), mat=mats["steel"]),
        make_box(name + "_e2", (x + w * 0.42, y, z), (w * 0.22, d * 1.02, h * 1.02), mat=mats["steel"]),
    ]


def join_parts(name, objs, angle_deg=32.0):
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.join()
    out = bpy.context.active_object
    out.name = name
    apply_sharp_flats(out, angle_deg=angle_deg)
    return out


def make_full_phillips_screw(name, head_loc_mm, head_r_mm=1.8, head_h_mm=1.0,
                             shank_r_mm=0.95, shank_l_mm=5.5, axis='Z', sign=1,
                             mat_head=None, mat_shank=None):
    sx, sy, sz = head_loc_mm
    sc = make_cyl(name + "_hd", head_loc_mm, head_r_mm, head_h_mm, axis, 24, mat=mat_head)
    bev = sc.modifiers.new("ScrewBevel", "BEVEL")
    bev.width = 0.22 * MM
    bev.segments = 2
    bev.use_clamp_overlap = True
    bpy.ops.object.select_all(action='DESELECT')
    sc.select_set(True)
    bpy.context.view_layer.objects.active = sc
    bpy.ops.object.modifier_apply(modifier="ScrewBevel")

    slot_w, slot_l, slot_d = head_r_mm * 0.28, head_r_mm * 1.24, head_h_mm * 0.48
    if axis == 'Y':
        s1 = make_box(name + "_s1", (sx, sy + sign * (head_h_mm * 0.5), sz), (slot_l, slot_d * 2.0, slot_w))
        s2 = make_box(name + "_s2", (sx, sy + sign * (head_h_mm * 0.52), sz), (slot_w, slot_d * 2.0, slot_l))
        shank_loc = (sx, sy - sign * (head_h_mm * 0.5 + shank_l_mm * 0.5), sz)
    else:
        s1 = make_box(name + "_s1", (sx, sy, sz + sign * (head_h_mm * 0.5)), (slot_l, slot_w, slot_d * 2.0))
        s2 = make_box(name + "_s2", (sx, sy, sz + sign * (head_h_mm * 0.52)), (slot_w, slot_l, slot_d * 2.0))
        shank_loc = (sx, sy, sz - sign * (head_h_mm * 0.5 + shank_l_mm * 0.5))
    bool_op(s1, s2, 'UNION', True)
    bool_op(sc, s1, 'DIFFERENCE', True)

    parts = [sc]
    if shank_l_mm > 0.5:
        parts.append(make_cyl(name + "_sh", shank_loc, shank_r_mm, shank_l_mm, axis, 18, mat=mat_shank or mat_head))
    return join_parts(name, parts, angle_deg=32.0)


def make_pin_header(name, loc_mm, count, pitch=2.54, axis='Y', pin_dir=1, mats=None):
    objs = []
    half = (count - 1) * pitch * 0.5
    if axis == 'Y':
        objs.append(make_box(name + "_h", loc_mm, (2.2, count * pitch + 0.4, 2.2), mat=mats["ic_epoxy"]))
        for i in range(count):
            objs.append(make_box(f"{name}_p{i}", (loc_mm[0], loc_mm[1] - half + i * pitch, loc_mm[2] + pin_dir * 1.4), (0.64, 0.64, 4.0), mat=mats["gold"]))
    else:
        objs.append(make_box(name + "_h", loc_mm, (count * pitch + 0.4, 2.2, 2.2), mat=mats["ic_epoxy"]))
        for i in range(count):
            objs.append(make_box(f"{name}_p{i}", (loc_mm[0] - half + i * pitch, loc_mm[1], loc_mm[2] + pin_dir * 1.4), (0.64, 0.64, 4.0), mat=mats["gold"]))
    return objs


def make_resistor_14w(name, loc_mm, axis='Y', bands=("band_brown", "band_green", "band_orange", "gold"), mats=None):
    x, y, z = loc_mm
    parts = [
        make_cyl(name + "_b", (x, y, z), 1.15, 6.2, axis, 18, mat=mats["res_blue"]),
        make_cyl(name + "_l", (x, y, z), 0.28, 11.6, axis, 10, mat=mats["steel"]),
    ]
    for idx, (off, bkey) in enumerate(zip((-1.9, -0.7, 0.5, 1.9), bands)):
        pos = (x + off, y, z) if axis == 'X' else ((x, y + off, z) if axis == 'Y' else (x, y, z + off))
        parts.append(make_cyl(f"{name}_c{idx}", pos, 1.19, 0.55, axis, 18, mat=mats[bkey]))
    return join_parts(name, parts, angle_deg=35.0)


# ===================== MORPH-ANIMATED CORRIDOR-ROUTED WIRING =====================
def eval_polyline_smooth(pts, n_samples=22):
    """Samples a smooth, zero-overshoot polyline (corner-filleted) so wires NEVER overshoot into solid parts!"""
    vecs = [Vector(p) for p in pts]
    if len(vecs) == 2:
        return [vecs[0].lerp(vecs[1], i / (n_samples - 1)) for i in range(n_samples)]
    # Subdivide corners using Chaikin corner cutting (strictly convex hull — GUARANTEED zero overshoot!)
    cur = vecs
    for _ in range(3):
        nxt = [cur[0]]
        for i in range(len(cur) - 1):
            p0, p1 = cur[i], cur[i + 1]
            if i > 0:
                nxt.append(p0.lerp(p1, 0.22))
            if i < len(cur) - 2:
                nxt.append(p0.lerp(p1, 0.78))
        nxt.append(cur[-1])
        cur = nxt
    # Resample uniformly by arc length
    cum = [0.0]
    for i in range(len(cur) - 1):
        cum.append(cum[-1] + (cur[i + 1] - cur[i]).length)
    total = max(1e-6, cum[-1])
    out = []
    for s in range(n_samples):
        target = (s / (n_samples - 1)) * total
        idx = 0
        while idx < len(cum) - 2 and cum[idx + 1] < target:
            idx += 1
        seg_len = max(1e-6, cum[idx + 1] - cum[idx])
        f = (target - cum[idx]) / seg_len
        out.append(cur[idx].lerp(cur[idx + 1], f))
    return out


def sample_tube_verts(center_pts_mm, radius_mm, sides=8):
    verts = []
    r = radius_mm * MM
    prev_n = None
    for i, p in enumerate(center_pts_mm):
        if i == 0:
            tang = (center_pts_mm[1] - center_pts_mm[0]).normalized()
        elif i == len(center_pts_mm) - 1:
            tang = (center_pts_mm[-1] - center_pts_mm[-2]).normalized()
        else:
            tang = (center_pts_mm[i + 1] - center_pts_mm[i - 1]).normalized()
        if prev_n is None:
            up = Vector((0.0, 0.0, 1.0)) if abs(tang.z) < 0.9 else Vector((1.0, 0.0, 0.0))
            n = tang.cross(up).normalized()
        else:
            n = prev_n - tang * prev_n.dot(tang)
            if n.length < 1e-5:
                up = Vector((0.0, 0.0, 1.0)) if abs(tang.z) < 0.9 else Vector((1.0, 0.0, 0.0))
                n = tang.cross(up)
            n.normalize()
        prev_n = n
        b = tang.cross(n).normalized()
        pm = p * MM
        for k in range(sides):
            ang = (2.0 * math.pi * k) / sides
            verts.append(pm + (n * math.cos(ang) + b * math.sin(ang)) * r)
    return verts


def make_morph_wire_tube(name, pts_closed_mm, pts_exploded_mm, radius_mm=0.52, mat=None, n_samples=22, sides=8):
    c_pts = eval_polyline_smooth(pts_closed_mm, n_samples)
    e_pts = eval_polyline_smooth(pts_exploded_mm, n_samples)
    v_closed = sample_tube_verts(c_pts, radius_mm, sides)
    v_exploded = sample_tube_verts(e_pts, radius_mm, sides)

    bm = bmesh.new()
    rings = []
    for i in range(n_samples):
        rings.append([bm.verts.new(v_closed[i * sides + k]) for k in range(sides)])
    for i in range(n_samples - 1):
        r0, r1 = rings[i], rings[i + 1]
        for k in range(sides):
            kn = (k + 1) % sides
            bm.faces.new((r0[k], r0[kn], r1[kn], r1[k]))
    bm.faces.new(list(reversed(rings[0])))
    bm.faces.new(rings[-1])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_m")
    bm.to_mesh(mesh)
    bm.free()

    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    if mat:
        assign_mat(obj, mat)
    shade_smooth(obj)

    obj.shape_key_add(name="Basis", from_mix=False)
    sk = obj.shape_key_add(name="Exploded", from_mix=False)
    for idx, co in enumerate(v_exploded):
        sk.data[idx].co = co
    sk.value = 0.0
    return obj


def sample_ribbon_verts(center_pts_mm, width_mm, thick_mm):
    verts = []
    hw, ht = width_mm * 0.5, thick_mm * 0.5
    right = Vector((1.0, 0.0, 0.0))
    for i, p in enumerate(center_pts_mm):
        if i == 0:
            tang = (center_pts_mm[1] - center_pts_mm[0]).normalized()
        elif i == len(center_pts_mm) - 1:
            tang = (center_pts_mm[-1] - center_pts_mm[-2]).normalized()
        else:
            tang = (center_pts_mm[i + 1] - center_pts_mm[i - 1]).normalized()
        norm = right.cross(tang)
        if norm.length < 1e-4:
            norm = Vector((0.0, 0.0, 1.0))
        else:
            norm.normalize()
        for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            verts.append((p + right * (sx * hw) + norm * (sz * ht)) * MM)
    return verts


def make_morph_flat_ribbon(name, pts_closed_mm, pts_exploded_mm, width_mm=6.6, thick_mm=0.24, mat=None, n_samples=20):
    c_pts = eval_polyline_smooth(pts_closed_mm, n_samples)
    e_pts = eval_polyline_smooth(pts_exploded_mm, n_samples)
    v_closed = sample_ribbon_verts(c_pts, width_mm, thick_mm)
    v_exploded = sample_ribbon_verts(e_pts, width_mm, thick_mm)

    bm = bmesh.new()
    rings = []
    for i in range(n_samples):
        rings.append([bm.verts.new(v_closed[i * 4 + k]) for k in range(4)])
    for i in range(n_samples - 1):
        r0, r1 = rings[i], rings[i + 1]
        for k in range(4):
            kn = (k + 1) % 4
            bm.faces.new((r0[k], r0[kn], r1[kn], r1[k]))
    bm.faces.new(list(reversed(rings[0])))
    bm.faces.new(rings[-1])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_m")
    bm.to_mesh(mesh)
    bm.free()

    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    if mat:
        assign_mat(obj, mat)
    shade_smooth(obj)

    obj.shape_key_add(name="Basis", from_mix=False)
    sk = obj.shape_key_add(name="Exploded", from_mix=False)
    for idx, co in enumerate(v_exploded):
        sk.data[idx].co = co
    sk.value = 0.0
    return obj


def build_all_realistic_hardware(cfg, mats):
    """Builds all 23 zero-float RoboticsBD hardware modules (seated on real ribs/deck/foam pads) + 13 full-shank screws."""
    ips_y, ips_z = cfg["ips_y"], cfg["ips_z"]
    cam_y, cam_z = cfg["cam_y"], cfg["cam_z"]
    ny, nz = cfg["ny"], cfg["nz"]
    tilt = cfg["FACE_TILT_RAD"]
    ROOF_IN_Z = cfg["ROOF_IN_Z"]
    AXLE_F_Y, AXLE_R_Y = cfg["AXLE_F_Y"], cfg["AXLE_R_Y"]
    WHEEL_OD_R = cfg["WHEEL_OD_R"]

    out = {}
    # Pin registry: exact (x, y, z) mm of every wired pin across all boards!
    pins = {}

    # 1) 2x RBD-1073 LiPo seated flush on the 3 printed Batt_Rib ribs (rib top = Z 16.2 mm -> LiPo bottom 16.2, center 28.4)
    lipo_p = [
        make_box("lp_pad",   (-7.5, 50.2, 16.4), (36.0, 14.0, 0.4), mat=mats["sensor_dark"]),
        make_box("lp1",      (-7.5, 46.1, 28.7), (39.6, 7.6, 24.2), mat=mats["lipo_foil"], bevel_mm=1.3),
        make_box("lp2",      (-7.5, 54.3, 28.7), (39.6, 7.6, 24.2), mat=mats["lipo_foil"], bevel_mm=1.3),
        make_box("lp_seal1", (-7.5, 46.1, 40.9), (38.8, 7.2, 1.8), mat=mats["kapton"], bevel_mm=0.3),
        make_box("lp_seal2", (-7.5, 54.3, 40.9), (38.8, 7.2, 1.8), mat=mats["kapton"], bevel_mm=0.3),
        make_box("lp_lbl_b", (-7.5, 58.18, 28.7), (30.0, 0.25, 18.0), mat=mats["tex_lipo"], uv_axis='Y'),
        make_box("lp_lbl_f", (-7.5, 42.22, 28.7), (30.0, 0.25, 18.0), mat=mats["tex_lipo"], uv_axis='Y'),
        make_box("lp_jst",   (12.2, 50.2, 38.8), (4.2, 6.2, 3.6), mat=mats["led_pkg"], bevel_mm=0.3),
    ]
    out["lipo"] = join_parts("INT_2x_RBD1073_LiPo", lipo_p)
    pins["lipo_B+"] = (14.2, 48.2, 38.8)
    pins["lipo_BM"] = (14.2, 50.2, 38.8)
    pins["lipo_B-"] = (14.2, 52.2, 38.8)

    # 2) RBD-3448 2S 5A Round BMS seated flush on battery floor rib (Z = 16.2 + R 9.0 = 25.2 mm!) with VHB pad
    r_bms = (math.radians(90), 0, math.radians(55))
    bms_z = 25.4
    bms_p = [
        make_box("bms_base", (22.0, 50.2, 16.6), (11.0, 12.0, 1.2), mat=mats["sensor_dark"]),
        make_cyl("bms_pcb",  (22.0, 50.2, bms_z), 9.0, 1.6, 'Z', 40, mat=mats["tex_bms"], rot=r_bms, uv_axis='Y'),
        make_box("bms_m1",   (21.4, 49.4, bms_z + 2.2), (4.6, 1.5, 3.8), mat=mats["ic_epoxy"], rot=(0, 0, math.radians(55))),
        make_box("bms_m2",   (22.6, 51.0, bms_z - 2.2), (4.6, 1.5, 3.8), mat=mats["ic_epoxy"], rot=(0, 0, math.radians(55))),
        make_box("bms_ic",   (20.6, 48.2, bms_z),       (2.4, 1.3, 2.4), mat=mats["ic_epoxy"], rot=(0, 0, math.radians(55))),
    ]
    bms_pads = [
        ("bms_B+",  5.8, -2.0), ("bms_P+",  5.8,  2.0), ("bms_BM",  0.0,  5.2),
        ("bms_B-", -5.8, -2.0), ("bms_P-", -5.8,  2.0),
    ]
    for pname, dz_pad, dxy in bms_pads:
        px = 22.0 + dxy * math.cos(math.radians(55))
        py = 50.2 + dxy * math.sin(math.radians(55))
        pz = bms_z + dz_pad
        bms_p.append(make_cyl(f"pd_{pname}", (px, py, pz), 1.25, 1.85, 'Z', 16, mat=mats["gold"], rot=r_bms))
        pins[pname] = (px, py, pz)
    out["bms"] = join_parts("INT_RBD3448_BMS", bms_p)

    # 3-6) 4x RBD-0951 N20 Metal-Gear Motors seated flush inside the 4 chassis cradles
    out["n20s"] = []
    for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
        for side in (-1, 1):
            s = float(side)
            lbl = "L" if side < 0 else "R"
            np_p = [
                make_cyl(f"n20_can_{axle_tag}_{lbl}", (s * 20.0, ay, WHEEL_OD_R), 5.0, 12.6, 'X', 32, mat=mats["steel"]),
                make_box(f"n20_end_{axle_tag}_{lbl}", (s * 13.5, ay, WHEEL_OD_R), (1.4, 9.4, 8.6), mat=mats["ic_epoxy"], bevel_mm=0.3),
                make_box(f"n20_t1_{axle_tag}_{lbl}",  (s * 12.5, ay - 2.6, WHEEL_OD_R + 1.4), (1.8, 1.2, 2.2), mat=mats["brass"]),
                make_box(f"n20_t2_{axle_tag}_{lbl}",  (s * 12.5, ay + 2.6, WHEEL_OD_R + 1.4), (1.8, 1.2, 2.2), mat=mats["brass"]),
                make_box(f"n20_gp1_{axle_tag}_{lbl}", (s * 26.8, ay, WHEEL_OD_R), (1.4, 11.8, 9.8), mat=mats["brass"], bevel_mm=0.2),
                make_box(f"n20_gp2_{axle_tag}_{lbl}", (s * 36.2, ay, WHEEL_OD_R), (1.6, 11.8, 9.8), mat=mats["brass"], bevel_mm=0.2),
                make_box(f"n20_gtop_{axle_tag}_{lbl}", (s * 31.5, ay, WHEEL_OD_R + 4.4), (8.2, 11.6, 1.0), mat=mats["brass"]),
                make_box(f"n20_gbot_{axle_tag}_{lbl}", (s * 31.5, ay, WHEEL_OD_R - 4.4), (8.2, 11.6, 1.0), mat=mats["brass"]),
                make_spur_gear_x(f"n20_gr1_{axle_tag}_{lbl}", (s * 29.2, ay - 1.8, WHEEL_OD_R + 1.0), 3.3, 1.8, 10, mat=mats["steel"]),
                make_spur_gear_x(f"n20_gr2_{axle_tag}_{lbl}", (s * 31.6, ay + 1.8, WHEEL_OD_R - 0.8), 3.8, 2.0, 12, mat=mats["brass"]),
                make_spur_gear_x(f"n20_gr3_{axle_tag}_{lbl}", (s * 33.9, ay,       WHEEL_OD_R),       4.2, 2.0, 12, mat=mats["steel"]),
                make_cyl(f"n20_bsh_{axle_tag}_{lbl}", (s * 38.0, ay, WHEEL_OD_R), 2.3, 2.2, 'X', 20, mat=mats["brass"]),
                make_cyl(f"n20_shf_{axle_tag}_{lbl}", (s * 44.5, ay, WHEEL_OD_R), 1.48, 12.8, 'X', 20, mat=mats["steel"]),
            ]
            out["n20s"].append((side, join_parts(f"INT_N20_{axle_tag}_{lbl}", np_p)))
            pins[f"n20_{axle_tag}_{lbl}_+"] = (s * 12.0, ay - 2.6, WHEEL_OD_R + 1.4)
            pins[f"n20_{axle_tag}_{lbl}_-"] = (s * 12.0, ay + 2.6, WHEEL_OD_R + 1.4)

    # 7) RBD-3802 1.69" ST7789V2 TFT IPS seated directly inside real 04_visor_bezel IPS_Guide_L/R rails
    disp_p = [
        make_box("dp_pcb",  (0.0, ips_y - 6.4 * ny, ips_z - 6.4 * nz), (48.0, 1.6, 31.0), mat=mats["tex_tft"], rot=(-tilt, 0, 0), bevel_mm=0.4, uv_axis='Y'),
        make_box("dp_can",  (0.0, ips_y - 5.1 * ny, ips_z - 5.1 * nz), (35.0, 1.2, 27.6), mat=mats["tft_back"], rot=(-tilt, 0, 0)),
        make_box("dp_fpc",  (0.0, ips_y - 7.5 * ny, (ips_z - 6.4 * nz) - 6.0), (14.0, 0.35, 11.0), mat=mats["kapton"], rot=(-tilt, 0, 0)),
        make_box("dp_ic",   (12.0, ips_y - 7.5 * ny, (ips_z - 6.4 * nz) + 4.0), (3.8, 1.0, 3.8), mat=mats["ic_epoxy"], rot=(-tilt, 0, 0)),
        make_box("dp_hdr",  (0.0, ips_y - 8.0 * ny, (ips_z - 6.4 * nz) - 12.4), (20.8, 2.4, 2.4), mat=mats["ic_epoxy"], rot=(-tilt, 0, 0)),
    ]
    tft_names = ["GND", "VCC", "SCL", "SDA", "RES", "DC", "CS", "BLK"]
    for i, tname in enumerate(tft_names):
        px = -8.89 + i * 2.54
        py = ips_y - 9.2 * ny
        pz = (ips_z - 6.4 * nz) - 12.4
        disp_p.append(make_box(f"dp_p{i}", (px, py, pz), (0.64, 3.4, 0.64), mat=mats["gold"], rot=(-tilt, 0, 0)))
        pins[f"tft_{tname}"] = (px, py + 1.4, pz)
    for sx_h in (-21.5, 21.5):
        for sz_h in (-12.5, 12.5):
            disp_p.append(make_cyl(f"dp_mh_{sx_h}_{sz_h}", (sx_h, ips_y - 6.4 * ny, (ips_z - 6.4 * nz) + sz_h), 1.5, 1.8, 'Y', 16, mat=mats["gold"], rot=(math.radians(90) - tilt, 0, 0)))
    out["disp"] = join_parts("INT_RBD3802_Display", disp_p)

    # 8) Bundled OV2640 Camera Module mounted cleanly behind Bezel_Cam_Win with VHB backing
    cam_rig_rot = (-tilt, 0, 0)
    cam_cyl_rot = (math.radians(90) - tilt, 0, 0)
    ov_p = [
        make_box("ov_mnt",  (0.0, cam_y - 2.6 * ny, cam_z - 2.6 * nz), (9.6, 1.2, 9.2), mat=mats["sensor_dark"], rot=cam_rig_rot),
        make_box("ov_body", (0.0, cam_y - 4.2 * ny, cam_z - 4.2 * nz), (8.4, 5.2, 8.4), mat=mats["pcb_black"], rot=cam_rig_rot, bevel_mm=0.35),
        make_cyl("ov_ring", (0.0, cam_y - 0.8 * ny, cam_z - 0.8 * nz), 3.2, 1.8, 'Y', 28, mat=mats["steel"], rot=cam_cyl_rot),
        make_cyl("ov_bar",  (0.0, cam_y - 0.4 * ny, cam_z - 0.4 * nz), 2.5, 1.6, 'Y', 24, mat=mats["trim"], rot=cam_cyl_rot),
        make_cyl("ov_lens", (0.0, cam_y - 0.1 * ny, cam_z - 0.1 * nz), 1.45, 1.2, 'Y', 24, mat=mats["lens_blue"], rot=cam_cyl_rot),
    ]
    out["cam"] = join_parts("INT_OV2640_Camera", ov_p)

    # 9) RBD-3099 VL53L0X Laser ToF mounted behind Bezel_Cam_Win with foam pad (X=12.0 clears OV2640 X_max=4.8 by 0.6mm!)
    tof_p = [
        make_box("tf_mnt", (12.0, cam_y - 2.4 * ny, cam_z - 2.4 * nz), (12.8, 1.0, 9.6), mat=mats["sensor_dark"], rot=cam_rig_rot),
        make_box("tf_pcb", (12.0, cam_y - 3.6 * ny, cam_z - 3.6 * nz), (13.2, 1.6, 10.4), mat=mats["pcb_purple"], rot=cam_rig_rot, bevel_mm=0.3),
        make_box("tf_mod", (12.0, cam_y - 2.1 * ny, cam_z - 2.1 * nz), (4.6, 1.5, 2.6), mat=mats["sensor_dark"], rot=cam_rig_rot),
        make_cyl("tf_e1",  (10.9, cam_y - 1.2 * ny, cam_z - 1.2 * nz), 0.72, 0.8, 'Y', 18, mat=mats["lens_blue"], rot=cam_cyl_rot),
        make_cyl("tf_e2",  (13.1, cam_y - 1.2 * ny, cam_z - 1.2 * nz), 0.72, 0.8, 'Y', 18, mat=mats["lens_blue"], rot=cam_cyl_rot),
        make_box("tf_ldo", (16.0, cam_y - 2.5 * ny, (cam_z - 3.6 * nz) + 2.2), (2.2, 0.9, 1.6), mat=mats["ic_epoxy"], rot=cam_rig_rot),
        make_box("tf_hdr", (12.0, cam_y - 4.6 * ny, (cam_z - 3.6 * nz) - 3.8), (11.5, 1.4, 1.6), mat=mats["gold"], rot=cam_rig_rot),
    ]
    out["tof"] = join_parts("INT_RBD3099_VL53L0X", tof_p)
    pins["tof_SCL"] = (11.0, cam_y - 5.2 * ny, (cam_z - 3.6 * nz) - 3.8)
    pins["tof_SDA"] = (13.0, cam_y - 5.2 * ny, (cam_z - 3.6 * nz) - 3.8)

    # 10) RBD-2789 ESP32-S3-CAM N16R8 seated FLUSH on printed ESP_Wall rails (rail top Z=44.7 -> PCB center Z=45.5!)
    esp_z = 45.5
    esp_p = [
        make_box("e_pcb",  (0.0, 0.0, esp_z), (28.0, 57.0, 1.6), mat=mats["tex_esp_pcb"], bevel_mm=0.35, uv_axis='Z'),
        make_box("e_rf",   (0.0, -7.5, esp_z + 2.4), (17.2, 18.8, 3.2), mat=mats["tex_esp_rf"], bevel_mm=0.35, uv_axis='Z'),
        make_box("e_ant",  (0.0, -21.8, esp_z + 0.95), (16.0, 6.2, 0.3), mat=mats["gold"]),
        make_box("e_fpc",  (0.0, -19.5, esp_z - 1.2), (12.2, 4.6, 1.8), mat=mats["led_pkg"]),
        make_box("e_fpcl", (0.0, -17.8, esp_z - 1.4), (12.4, 1.4, 1.6), mat=mats["ic_epoxy"]),
        make_rrect_prism("e_u1", 'Y', (-6.5, 25.4, esp_z + 2.2), 8.9, 3.2, 7.2, 1.4, 12, mat=mats["steel"]),
        make_rrect_prism("e_u2", 'Y', ( 6.5, 25.4, esp_z + 2.2), 8.9, 3.2, 7.2, 1.4, 12, mat=mats["steel"]),
        make_box("e_b1",   (-6.5, 16.5, esp_z + 1.4), (3.4, 4.2, 1.4), mat=mats["steel"]),
        make_cyl("e_b1k",  (-6.5, 16.5, esp_z + 2.2), 0.9, 0.7, 'Z', 14, mat=mats["ic_epoxy"]),
        make_box("e_b2",   ( 6.5, 16.5, esp_z + 1.4), (3.4, 4.2, 1.4), mat=mats["steel"]),
        make_cyl("e_b2k",  ( 6.5, 16.5, esp_z + 2.2), 0.9, 0.7, 'Z', 14, mat=mats["ic_epoxy"]),
        make_box("e_sd",   (0.0, 9.5, esp_z + 1.8), (13.6, 14.2, 1.8), mat=mats["steel"], bevel_mm=0.2),
        make_box("e_rgb",  ( 8.8, 5.5, esp_z + 1.3), (3.2, 3.2, 1.0), mat=mats["led_pkg"]),
        make_cyl("e_rgbd", ( 8.8, 5.5, esp_z + 1.85), 1.0, 0.15, 'Z', 14, mat=mats["cyan"]),
    ]
    esp_p += make_soic_ic("e_uart", (-8.8, 8.2, esp_z + 1.3), (4.2, 5.6, 1.1), pins_per_side=4, axis='Y', mats=mats)
    esp_p += make_smd_cap("e_c1", (-8.8, 13.0, esp_z + 1.2), (2.2, 1.2, 0.9), mats)
    esp_p += make_smd_cap("e_c2", ( 8.8, 11.5, esp_z + 1.2), (2.2, 1.2, 0.9), mats)
    # TOP-FACING 2x22 gold headers (Z = 47.4 -> pins rise to 50.8 mm, cleanly ABOVE ESP_Clip Z=47.0!)
    esp_p += make_pin_header("e_pl", (-12.0, 0.0, esp_z + 1.8), 22, 2.54, 'Y', pin_dir=1, mats=mats)
    esp_p += make_pin_header("e_pr", ( 12.0, 0.0, esp_z + 1.8), 22, 2.54, 'Y', pin_dir=1, mats=mats)
    # Real black female Dupont plug housings seated on every active wired pin!
    active_esp_pins = [
        "3V3", "RST", "GPIO3", "GPIO46", "GPIO14", "5V", "GND_R",
        "GPIO1", "GPIO2", "GPIO42", "GPIO41", "GPIO40", "GPIO39", "GPIO38",
        "GPIO0", "GPIO45", "GPIO48", "GPIO47", "GPIO21", "GPIO20", "GPIO19",
    ]
    for pname in active_esp_pins:
        px, py, pz = esp_pin_xyz(pname)
        esp_p.append(make_box(f"dup_{pname}", (px, py, pz - 1.6), (2.1, 2.1, 3.4), mat=mats["ic_epoxy"]))
    out["esp32"] = join_parts("INT_RBD2789_ESP32_S3", esp_p)

    # 11) RBD-3456 DRV8833 seated FLUSH on 05_internal_deck (Z=29.3) via 0.8mm VHB foam pad
    drv_p = [
        make_box("dv_pad", (-24.5, 2.0, 29.65), (14.6, 17.0, 0.7), mat=mats["sensor_dark"]),
        make_box("dv_pcb", (-24.5, 2.0, 30.8),  (16.0, 18.5, 1.6), mat=mats["tex_drv"], bevel_mm=0.3, uv_axis='Z'),
    ]
    drv_p += make_soic_ic("dv_ic", (-24.5, 2.0, 32.2), (4.6, 6.4, 1.2), pins_per_side=8, axis='Y', mats=mats)
    drv_p += make_smd_cap("dv_c1", (-24.5, -4.0, 32.1), (3.0, 1.6, 1.3), mats)
    drv_p += make_smd_cap("dv_c2", (-24.5,  8.0, 32.1), (3.0, 1.6, 1.3), mats)
    drv_p += make_pin_header("dv_p1", (-31.0, 2.0, 31.8), 6, 2.54, 'Y', pin_dir=1, mats=mats)
    drv_p += make_pin_header("dv_p2", (-18.0, 2.0, 31.8), 6, 2.54, 'Y', pin_dir=1, mats=mats)
    out["drv"] = join_parts("INT_RBD3456_DRV8833", drv_p)
    for i, nm in enumerate(("AOUT1", "AOUT2", "BOUT2", "BOUT1", "GND", "VM")):
        pins[f"drv_{nm}"] = (-31.0, 2.0 - 2.5 * 2.54 + i * 2.54, 34.4)
    for i, nm in enumerate(("AIN1", "AIN2", "BIN1", "BIN2", "EEP", "ULT")):
        pins[f"drv_{nm}"] = (-18.0, 2.0 - 2.5 * 2.54 + i * 2.54, 34.4)

    # 12) RBD-1769 Mini MP1584EN 5V Buck seated FLUSH on 05_internal_deck via VHB foam pad
    mp_p = [
        make_box("mp_pad", (24.5, 2.0, 29.65), (15.6, 20.6, 0.7), mat=mats["sensor_dark"]),
        make_box("mp_pcb", (24.5, 2.0, 30.8),  (17.0, 22.2, 1.6), mat=mats["tex_mp"], bevel_mm=0.3, uv_axis='Z'),
        make_box("mp_ind", (24.5, 6.8, 33.2),  (7.2, 7.2, 3.4), mat=mats["ic_epoxy"], bevel_mm=0.5),
        make_box("mp_pot", (21.2, -5.0, 32.8), (4.6, 4.6, 2.2), mat=mats["steel"]),
        make_cyl("mp_scr", (21.2, -5.0, 34.0), 1.4, 0.45, 'Z', 16, mat=mats["brass"]),
        make_box("mp_dio", (19.6, 1.5, 32.4),  (3.4, 5.0, 1.8), mat=mats["ic_epoxy"]),
    ]
    mp_p += make_soic_ic("mp_ic", (28.2, -0.5, 32.2), (3.8, 5.0, 1.2), pins_per_side=4, axis='Y', mats=mats)
    mp_p += make_smd_cap("mp_c1", (28.2, -7.2, 32.2), (3.0, 1.8, 1.4), mats)
    mp_p += make_smd_cap("mp_c2", (28.2,  9.4, 32.2), (3.0, 1.8, 1.4), mats)
    for dx_p in (-6.5, 6.5):
        for dy_p in (-9.2, 9.2):
            mp_p.append(make_cyl(f"mp_pd_{dx_p}_{dy_p}", (24.5 + dx_p, 2.0 + dy_p, 30.9), 1.5, 1.8, 'Z', 14, mat=mats["gold"]))
    out["mp"] = join_parts("INT_RBD1769_MP1584EN", mp_p)
    pins["mp_IN+"]  = (31.0,  11.2, 31.8)
    pins["mp_IN-"]  = (18.0,  11.2, 31.8)
    pins["mp_OUT+"] = (31.0,  -7.2, 31.8)
    pins["mp_OUT-"] = (18.0,  -7.2, 31.8)

    # 13) RBD-2919 MAX98357A I2S Amp seated FLUSH on 05_internal_deck via VHB foam pad
    amp_p = [
        make_box("am_pad", (-24.5, -19.5, 29.65), (16.4, 17.4, 0.7), mat=mats["sensor_dark"]),
        make_box("am_pcb", (-24.5, -19.5, 30.8),  (18.0, 19.0, 1.6), mat=mats["tex_amp"], bevel_mm=0.3, uv_axis='Z'),
        make_box("am_ic",  (-24.5, -19.0, 32.0),  (3.6, 3.6, 0.9), mat=mats["ic_epoxy"]),
        make_box("am_trm", (-24.5, -25.8, 34.0),  (8.2, 6.4, 5.2), mat=mats["term_green"], bevel_mm=0.3),
        make_cyl("am_s1",  (-26.4, -25.8, 36.7),  1.4, 0.5, 'Z', 16, mat=mats["steel"]),
        make_cyl("am_s2",  (-22.6, -25.8, 36.7),  1.4, 0.5, 'Z', 16, mat=mats["steel"]),
    ]
    amp_p += make_smd_cap("am_c1", (-19.2, -19.0, 32.0), (2.2, 1.2, 1.0), mats)
    amp_p += make_smd_cap("am_c2", (-29.8, -19.0, 32.0), (2.2, 1.2, 1.0), mats)
    amp_p += make_pin_header("am_p", (-24.5, -11.6, 31.8), 7, 2.3, 'X', pin_dir=1, mats=mats)
    out["amp"] = join_parts("INT_RBD2919_MAX98357A", amp_p)
    for i, nm in enumerate(("LRC", "BCLK", "DIN", "GAIN", "SD", "GND", "VIN")):
        pins[f"amp_{nm}"] = (-24.5 - 3.0 * 2.3 + i * 2.3, -11.6, 34.4)
    pins["amp_SPK+"] = (-26.4, -28.8, 34.0)
    pins["amp_SPK-"] = (-22.6, -28.8, 34.0)

    # 14) RBD-0104 GY-521 MPU-6050 seated FLUSH on 05_internal_deck via 1.5mm vibration-damping foam tape
    imu_p = [
        make_box("im_foam", (24.5, -21.0, 30.05), (14.8, 19.4, 1.5), mat=mats["sensor_dark"]),
        make_box("im_pcb",  (24.5, -21.0, 31.6),  (16.0, 21.0, 1.6), mat=mats["tex_mpu"], bevel_mm=0.3, uv_axis='Z'),
        make_box("im_ic",   (24.5, -20.5, 32.8),  (4.0, 4.0, 0.9), mat=mats["ic_epoxy"]),
        make_box("im_ldo",  (21.2, -16.0, 32.8),  (2.8, 1.8, 1.0), mat=mats["ic_epoxy"]),
        make_box("im_led",  (20.0, -26.2, 32.8),  (1.8, 1.0, 0.8), mat=mats["chg_led"]),
    ]
    imu_p += make_smd_cap("im_c1", (28.5, -20.5, 32.8), (2.0, 1.1, 0.9), mats)
    imu_p += make_smd_cap("im_c2", (28.5, -16.5, 32.8), (2.0, 1.1, 0.9), mats)
    imu_names = ["VCC", "GND", "SCL", "SDA", "XDA", "XCL", "AD0", "INT"]
    for i, nm in enumerate(imu_names):
        px = 18.2 + i * 1.8
        imu_p.append(make_cyl(f"im_pd{i}", (px, -11.8, 31.7), 0.75, 1.8, 'Z', 12, mat=mats["gold"]))
        pins[f"imu_{nm}"] = (px, -11.8, 32.6)
    for sx_i in (-6.0, 6.0):
        imu_p.append(make_cyl(f"im_mh_{sx_i}", (24.5 + sx_i, -29.0, 31.7), 1.4, 1.8, 'Z', 14, mat=mats["gold"]))
    out["imu"] = join_parts("INT_RBD0104_MPU6050", imu_p)

    # 15) RBD-4226 1000uF 50V Electrolytic Capacitor seated inside printed Cap_Saddle on 05_internal_deck
    cap_p = [
        make_cyl("cp_body", (0.0, 31.0, 36.5), 6.5, 20.6, 'X', 40, mat=mats["tex_cap"], uv_axis='CYL_X'),
        make_cyl("cp_top",  (10.35, 31.0, 36.5), 5.6, 0.5, 'X', 32, mat=mats["steel"]),
        make_cyl("cp_bung", (-10.35, 31.0, 36.5), 5.8, 0.5, 'X', 28, mat=mats["ic_epoxy"]),
        make_cyl("cp_l1",   (-12.2, 31.0, 39.0), 0.45, 4.2, 'X', 12, mat=mats["steel"]),
        make_cyl("cp_l2",   (-12.2, 31.0, 34.0), 0.45, 4.2, 'X', 12, mat=mats["steel"]),
    ]
    out["cap"] = join_parts("INT_RBD4226_1000uF", cap_p)
    pins["cap_+"] = (-13.8, 31.0, 39.0)
    pins["cap_-"] = (-13.8, 31.0, 34.0)

    # 16) RBD-2307 3W 8Ω Enclosed Speaker seated FLUSH against inner roof (Z=71.5) between Spk_Stop_F/R with acoustic gasket
    spk_p = [
        make_rrect_prism("sp_gsk", 'Z', (0.0, 23.0, ROOF_IN_Z - 0.45), 68.0, 28.6, 0.9, 2.8, 10, mat=mats["sensor_dark"]),
        make_rrect_prism("sp_box", 'Z', (0.0, 23.0, ROOF_IN_Z - 8.5),  70.0, 30.0, 15.2, 3.2, 12, mat=mats["spk_body"]),
        make_cyl("sp_r1", (-17.5, 23.0, ROOF_IN_Z - 0.8), 11.8, 1.0, 'Z', 40, mat=mats["steel"]),
        make_cyl("sp_c1", (-17.5, 23.0, ROOF_IN_Z - 0.55), 10.2, 1.0, 'Z', 40, mat=mats["spk_cone"]),
        make_cyl("sp_d1", (-17.5, 23.0, ROOF_IN_Z - 0.20), 3.8, 1.0, 'Z', 28, mat=mats["ic_epoxy"]),
        make_cyl("sp_r2", ( 17.5, 23.0, ROOF_IN_Z - 0.8), 11.8, 1.0, 'Z', 40, mat=mats["steel"]),
        make_cyl("sp_c2", ( 17.5, 23.0, ROOF_IN_Z - 0.55), 10.2, 1.0, 'Z', 40, mat=mats["spk_cone"]),
        make_cyl("sp_d2", ( 17.5, 23.0, ROOF_IN_Z - 0.20), 3.8, 1.0, 'Z', 28, mat=mats["ic_epoxy"]),
        make_box("sp_jst", (-34.2, 16.0, ROOF_IN_Z - 12.0), (4.0, 5.8, 3.6), mat=mats["led_pkg"]),
    ]
    out["spk"] = join_parts("INT_RBD2307_Speaker", spk_p)
    pins["spk_+"] = (-35.8, 14.5, ROOF_IN_Z - 12.0)
    pins["spk_-"] = (-35.8, 17.5, ROOF_IN_Z - 12.0)

    # 17) RBD-3973 INMP441 Mic seated FLUSH against inner roof (Z=71.5) via acoustic gasket ring
    mic_p = [
        make_cyl("mc_gsk",  (0.0, -4.0, ROOF_IN_Z - 0.45), 6.4, 0.9, 'Z', 28, mat=mats["sensor_dark"]),
        make_cyl("mc_pcb",  (0.0, -4.0, ROOF_IN_Z - 1.7),  7.0, 1.6, 'Z', 32, mat=mats["pcb_black"]),
        make_box("mc_can",  (0.0, -4.0, ROOF_IN_Z - 0.6),  (4.7, 3.7, 1.1), mat=mats["gold"]),
        make_cyl("mc_port", (0.0, -4.0, ROOF_IN_Z - 0.1),  0.72, 0.3, 'Z', 16, mat=mats["sensor_dark"]),
    ]
    for sx_m in (-5.2, 5.2):
        for dy_m in (-2.54, 0.0, 2.54):
            mic_p.append(make_cyl(f"mc_p_{sx_m}_{dy_m}", (sx_m, -4.0 + dy_m, ROOF_IN_Z - 1.7), 0.65, 1.8, 'Z', 12, mat=mats["gold"]))
    out["mic"] = join_parts("INT_RBD3973_INMP441", mic_p)
    pins["mic_SD"]  = (-5.2, -4.0 + 2.54, ROOF_IN_Z - 2.6)
    pins["mic_SCK"] = ( 5.2, -4.0 - 2.54, ROOF_IN_Z - 2.6)
    pins["mic_WS"]  = ( 5.2, -4.0,        ROOF_IN_Z - 2.6)

    # 18) RBD-1347 TTP223 Touch seated FLUSH against inner roof (Z=71.5) via VHB adhesive pad
    ttp_p = [
        make_box("tt_pad0", (25.0, -8.0, ROOF_IN_Z - 0.35), (14.0, 10.0, 0.7), mat=mats["sensor_dark"]),
        make_box("tt_pcb",  (25.0, -8.0, ROOF_IN_Z - 1.5),  (15.0, 11.0, 1.6), mat=mats["pcb_red"], bevel_mm=0.3),
        make_cyl("tt_pad",  (25.0, -6.5, ROOF_IN_Z - 0.65), 4.2, 0.3, 'Z', 24, mat=mats["gold"]),
        make_box("tt_ic",   (25.0, -11.5, ROOF_IN_Z - 2.6), (2.8, 2.8, 1.0), mat=mats["ic_epoxy"]),
    ]
    for i in range(3):
        ttp_p.append(make_cyl(f"tt_p{i}", (22.5 + i * 2.54, -12.6, ROOF_IN_Z - 1.5), 0.65, 1.8, 'Z', 12, mat=mats["gold"]))
    out["ttp"] = join_parts("INT_RBD1347_TTP223", ttp_p)
    pins["ttp_IO"] = (25.04, -12.6, ROOF_IN_Z - 2.4)

    # 19) 2x RBD-2323 NeoPixel WS2812B LEDs seated FLUSH against diffuser flange under roof (Z=70.9)
    led_p = [
        make_box("ws_mnt",  ( 0.0, -20.0, ROOF_IN_Z - 0.8), (27.0, 11.0, 1.6), mat=mats["sensor_dark"]),
        make_box("ws_pcb1", (-7.0, -20.0, ROOF_IN_Z - 3.6), (13.4, 11.6, 1.6), mat=mats["pcb_black"], bevel_mm=0.3),
        make_box("ws_pcb2", ( 7.0, -20.0, ROOF_IN_Z - 3.6), (13.4, 11.6, 1.6), mat=mats["pcb_black"], bevel_mm=0.3),
        make_box("ws_d1",   (-7.0, -20.0, ROOF_IN_Z - 2.2), (5.0, 5.0, 1.6), mat=mats["led_pkg"]),
        make_box("ws_d2",   ( 7.0, -20.0, ROOF_IN_Z - 2.2), (5.0, 5.0, 1.6), mat=mats["led_pkg"]),
        make_cyl("ws_c1",   (-7.0, -20.0, ROOF_IN_Z - 1.35), 1.9, 0.25, 'Z', 20, mat=mats["cyan"]),
        make_cyl("ws_c2",   ( 7.0, -20.0, ROOF_IN_Z - 1.35), 1.9, 0.25, 'Z', 20, mat=mats["cyan"]),
    ]
    out["leds"] = join_parts("INT_2x_RBD2323_LEDs", led_p)
    pins["led_DIN"] = (12.0, -20.0, ROOF_IN_Z - 4.4)

    # 20-21) 2x RBD-0693 TCRT5000 Cliff IRs seated FLUSH in bottom 10.8 mm printed channels
    out["cliffs"] = []
    for side in (-1, 1):
        lbl = "L" if side < 0 else "R"
        cx = side * 6.2
        cl_p = [
            make_box(f"cl_pcb_{lbl}",  (cx, -16.5, 16.6), (9.8, 41.6, 1.6), mat=mats["pcb_blue"], bevel_mm=0.2),
            make_box(f"cl_pot_{lbl}",  (cx, -11.5, 19.8), (6.6, 6.6, 5.2), mat=mats["pcb_blue"]),
            make_cyl(f"cl_ps_{lbl}",   (cx, -11.5, 22.5), 1.8, 0.5, 'Z', 16, mat=mats["steel"]),
            make_box(f"cl_blk_{lbl}",  (cx, -32.5, 14.8), (8.2, 6.4, 3.6), mat=mats["sensor_dark"]),
            make_cyl(f"cl_rx_{lbl}",   (cx - 2.0, -32.5, 13.0), 2.1, 4.2, 'Z', 18, mat=mats["ir_rx"]),
            make_cyl(f"cl_tx_{lbl}",   (cx + 2.0, -32.5, 13.0), 2.1, 4.2, 'Z', 18, mat=mats["ir_tx"]),
            make_box(f"cl_led1_{lbl}", (cx - 2.2, -3.5, 17.8), (1.6, 1.0, 0.7), mat=mats["chg_led"]),
        ]
        cl_p += make_soic_ic(f"cl_ic_{lbl}", (cx, -20.8, 18.2), (3.8, 5.0, 1.3), pins_per_side=4, axis='Y', mats=mats)
        cl_p += make_pin_header(f"cl_hd_{lbl}", (cx, 2.2, 17.6), 3, 2.54, 'X', pin_dir=1, mats=mats)
        out["cliffs"].append((side, join_parts(f"INT_RBD0693_Cliff_{lbl}", cl_p)))
        pins[f"cliff_{lbl}_DO"] = (cx, 2.2, 20.2)

    # 22) RBD-3162 2S 8.4V Type-C 2A Charger seated between real USBC_Stop_L/R of 02_upper_shell
    usbc_collar = make_rrect_prism("ch_usbc", 'Y', (-26.0, 60.2, 49.5), 9.0, 3.3, 4.2, 1.55, 18, mat=mats["steel"])
    bool_op(usbc_collar, make_rrect_prism("ch_usbc_cav", 'Y', (-26.0, 60.9, 49.5), 8.2, 2.5, 4.4, 1.15, 18), 'DIFFERENCE', True)
    chg_p = [
        make_box("ch_pcb", (-26.0, 39.2, 48.0), (18.0, 38.6, 1.6), mat=mats["tex_chg"], bevel_mm=0.3, uv_axis='Z'),
        make_box("ch_ind", (-26.0, 32.5, 50.8), (7.2, 7.2, 3.8), mat=mats["ic_epoxy"], bevel_mm=0.4),
        usbc_collar,
        make_rrect_prism("ch_tng", 'Y', (-26.0, 60.5, 49.5), 6.6, 0.65, 2.4, 0.18, 10, mat=mats["trim"]),
        make_box("ch_gld", (-26.0, 60.8, 49.5), (5.6, 1.2, 0.78), mat=mats["gold"]),
        make_cyl("ch_led", (-18.5, 58.6, 49.5), 0.9, 1.2, 'Y', 16, mat=mats["chg_led"]),
    ]
    chg_p += make_soic_ic("ch_ic", (-26.0, 42.5, 49.5), (4.2, 5.4, 1.2), pins_per_side=4, axis='Y', mats=mats)
    chg_p += make_smd_cap("ch_c1", (-21.0, 48.5, 49.6), (3.0, 1.8, 1.4), mats)
    chg_p += make_smd_cap("ch_c2", (-31.0, 48.5, 49.6), (3.0, 1.8, 1.4), mats)
    out["chg"] = join_parts("INT_RBD3162_Charger", chg_p)
    pins["chg_B+"] = (-20.0, 22.0, 48.0)
    pins["chg_B-"] = (-32.0, 22.0, 48.0)

    # 23) RBD-4501 SPDT Slide Switch seated between real SW_Stop_L/R of 02_upper_shell
    sw_knob = make_box("sw_knb", (16.4, 62.0, 49.5), (2.8, 3.4, 2.8), mat=mats["trim"])
    for rx_g in (-0.7, 0.0, 0.7):
        bool_op(sw_knob, make_box(f"sw_g_{rx_g}", (16.4 + rx_g, 63.7, 49.5), (0.28, 0.5, 2.9)), 'DIFFERENCE', True)
    sw_p = [
        make_box("sw_bdy", (18.0, 57.6, 49.5), (10.6, 5.4, 4.8), mat=mats["steel"], bevel_mm=0.2),
        make_box("sw_trk", (18.0, 60.4, 49.5), (7.6, 0.6, 3.0), mat=mats["sensor_dark"]),
        sw_knob,
        make_box("sw_p1",  (15.0, 53.8, 49.5), (0.8, 3.2, 1.2), mat=mats["gold"]),
        make_box("sw_p2",  (18.0, 53.8, 49.5), (0.8, 3.2, 1.2), mat=mats["gold"]),
        make_box("sw_p3",  (21.0, 53.8, 49.5), (0.8, 3.2, 1.2), mat=mats["gold"]),
    ]
    out["sw"] = join_parts("INT_RBD4501_Switch", sw_p)
    pins["sw_IN"]  = (18.0, 52.6, 49.5)
    pins["sw_OUT"] = (21.0, 52.6, 49.5)

    # 24) 7x 1/4W Axial Resistors soldered onto perfboard carrier strip on rear-right deck bay
    #     3x 15kΩ VBAT 1/3 divider (-> GPIO 1), 3x 15kΩ Cliff IR ladder (15k L + 30k R -> GPIO 2), 1x 220Ω LED data (-> GPIO 48)
    res_p = [
        make_box("res_pad", (24.5, 20.5, 29.55), (17.6, 14.6, 0.5), mat=mats["sensor_dark"]),
        make_box("res_pcb", (24.5, 20.5, 30.25), (18.2, 15.2, 1.0), mat=mats["pcb_green"], bevel_mm=0.2),
        make_resistor_14w("r_vb1", (17.3, 20.5, 31.8), 'Y', ("band_brown", "band_green", "band_orange", "gold"), mats),
        make_resistor_14w("r_vb2", (19.7, 20.5, 31.8), 'Y', ("band_brown", "band_green", "band_orange", "gold"), mats),
        make_resistor_14w("r_vb3", (22.1, 20.5, 31.8), 'Y', ("band_brown", "band_green", "band_orange", "gold"), mats),
        make_resistor_14w("r_cl1", (24.5, 20.5, 31.8), 'Y', ("band_brown", "band_green", "band_orange", "gold"), mats),
        make_resistor_14w("r_cl2", (26.9, 20.5, 31.8), 'Y', ("band_brown", "band_green", "band_orange", "gold"), mats),
        make_resistor_14w("r_cl3", (29.3, 20.5, 31.8), 'Y', ("band_brown", "band_green", "band_orange", "gold"), mats),
        make_resistor_14w("r_led", (31.7, 20.5, 31.8), 'Y', ("band_red", "band_red", "band_brown", "gold"), mats),
    ]
    # 90-degree vertical bent lead drops + solder fillets into perfboard pads (ZERO floating leads!)
    for rx in (17.3, 19.7, 22.1, 24.5, 26.9, 29.3, 31.7):
        for ry in (14.7, 26.3):
            res_p.append(make_cyl(f"r_leg_{rx}_{ry}", (rx, ry, 31.25), 0.28, 1.3, 'Z', 10, mat=mats["steel"]))
            res_p.append(make_cyl(f"r_sld_{rx}_{ry}", (rx, ry, 30.85), 0.72, 0.7, 'Z', 12, mat=mats["steel"]))
    out["resistors"] = join_parts("INT_Resistors_15k_220", res_p)
    pins["r_vb1_f"] = (17.3, 14.7, 31.8); pins["r_vb1_r"] = (17.3, 26.3, 31.8)
    pins["r_vb2_f"] = (19.7, 14.7, 31.8); pins["r_vb2_r"] = (19.7, 26.3, 31.8)
    pins["r_vb3_f"] = (22.1, 14.7, 31.8); pins["r_vb3_r"] = (22.1, 26.3, 31.8)
    pins["r_cl1_f"] = (24.5, 14.7, 31.8); pins["r_cl1_r"] = (24.5, 26.3, 31.8)
    pins["r_cl2_f"] = (26.9, 14.7, 31.8); pins["r_cl2_r"] = (26.9, 26.3, 31.8)
    pins["r_cl3_f"] = (29.3, 14.7, 31.8); pins["r_cl3_r"] = (29.3, 26.3, 31.8)
    pins["r_led_f"] = (31.7, 14.7, 31.8); pins["r_led_r"] = (31.7, 26.3, 31.8)

    # 25) ALL 13 REAL FULL-SHANK PHILLIPS SCREWS
    out["bottom_screws"] = []
    for sx in (-36.8, 36.8):
        for sy in (2.0, 54.0):
            out["bottom_screws"].append(make_full_phillips_screw(
                f"Bottom_M25_Screw_{sx}_{sy}", (sx, sy, 9.4),
                head_r_mm=2.2, head_h_mm=1.0, shank_r_mm=1.22, shank_l_mm=7.5,
                axis='Z', sign=-1, mat_head=mats["steel"], mat_shank=mats["steel"],
            ))

    out["deck_screws"] = []
    for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
        for side in (-1, 1):
            for dy_m in (-8.2, 8.2):
                out["deck_screws"].append(make_full_phillips_screw(
                    f"INT_Deck_M2_Screw_{axle_tag}_{side}_{dy_m}", (side * 26.0, ay + dy_m, 28.8),
                    head_r_mm=1.7, head_h_mm=0.9, shank_r_mm=0.95, shank_l_mm=5.5,
                    axis='Z', sign=1, mat_head=mats["screw_blk"], mat_shank=mats["steel"],
                ))

    out["door_screw"] = make_full_phillips_screw(
        "Door_M2_Screw", (0.0, 62.0, 45.8),
        head_r_mm=1.8, head_h_mm=0.9, shank_r_mm=0.95, shank_l_mm=5.2,
        axis='Y', sign=1, mat_head=mats["steel"], mat_shank=mats["steel"],
    )

    out["pins"] = pins
    return out


def build_morph_wires(cfg, mats, deltas_mm, pins):
    """Routes EVERY wire strictly from exact pin A to exact pin B along collision-free corridors with Shape Key morphing!"""
    cam_y, cam_z = cfg["cam_y"], cfg["cam_z"]
    ny, nz = cfg["ny"], cfg["nz"]
    AXLE_F_Y, AXLE_R_Y = cfg["AXLE_F_Y"], cfg["AXLE_R_Y"]

    def d(key):
        return Vector(deltas_mm[key])

    def exp_path(pts, key_a, key_b):
        da, db = d(key_a), d(key_b)
        n = len(pts)
        res = []
        for i, p in enumerate(pts):
            # Keep the first leg (i=0,1 when n>=4) anchored to part A so wires exit sockets cleanly
            # without slicing back through PCBs, RF shields, or Dupont housings during Explode!
            if i == 0 or (n >= 4 and i == 1):
                s = 0.0
            elif i == n - 1:
                s = 1.0
            else:
                t = (i - 1) / max(1, n - 2) if n >= 4 else i / max(1, n - 1)
                s = t * t * (3.0 - 2.0 * t)
            res.append(tuple(Vector(p) + da.lerp(db, s)))
        return res

    wires = []

    def add_w(name, pts_c, key_a, key_b, r_mm, mkey, pts_e=None):
        wires.append(make_morph_wire_tube(name, pts_c, pts_e if pts_e is not None else exp_path(pts_c, key_a, key_b), r_mm, mats[mkey]))

    # 1) 20 mm Kapton FPC Camera Ribbon: OV2640 Camera -> ESP32-S3-CAM FPC latch (clean open front cavity!)
    fpc_c = [(0.0, cam_y - 6.5 * ny, cam_z - 6.5 * nz), (0.0, -30.5, 56.0), (0.0, -25.5, 48.0), (0.0, -19.5, 44.3)]
    wires.append(make_morph_flat_ribbon("INT_Wire_OV2640_FPC", fpc_c, exp_path(fpc_c, "cam", "esp32"), 6.6, 0.24, mats["kapton"]))

    # 2) LiPo <-> BMS (all inside rear battery bay Y = 46..54, ZERO wall clash!)
    add_w("INT_W_LiPo_P",  [pins["lipo_B+"], (17.0, 47.6, 36.5), pins["bms_B+"]], "lipo", "bms", 0.65, "wire_red")
    add_w("INT_W_LiPo_BM", [pins["lipo_BM"], (17.5, 50.2, 31.5), pins["bms_BM"]], "lipo", "bms", 0.50, "wire_yel")
    add_w("INT_W_LiPo_N",  [pins["lipo_B-"], (17.5, 52.6, 26.0), pins["bms_B-"]], "lipo", "bms", 0.65, "wire_blk")

    # 3) BMS P+/P- -> SPDT Switch, USB-C Charger, AND Battery Ground Return to MP1584EN IN-!
    add_w("INT_W_BMS_Sw",   [pins["bms_P+"], (23.0, 50.5, 42.5), (19.0, 52.0, 46.5), pins["sw_IN"]], "bms", "sw", 0.65, "wire_red")
    add_w("INT_W_BMS_ChgP", [pins["bms_P+"], (20.0, 44.5, 43.2), (-17.0, 44.5, 43.2), (-20.0, 26.0, 46.0), pins["chg_B+"]], "bms", "chg", 0.58, "wire_red")
    add_w("INT_W_BMS_ChgN", [pins["bms_P-"], (22.0, 43.0, 26.5), (16.5, 42.0, 35.0), (-35.5, 42.0, 36.5), (-35.5, 22.0, 46.0), pins["chg_B-"]], "bms", "chg", 0.58, "wire_blk")
    add_w("INT_W_BMS_Gnd",  [pins["bms_P-"], (16.0, 41.5, 34.8), (16.0, 12.2, 34.8), pins["mp_IN-"]], "bms", "mp", 0.62, "wire_blk")

    # 4) SPDT Switch OUT -> MP1584EN IN+ -> DRV8833 VM (routed OVER ESP32 USB-C at Z=51.8, cleanly below Speaker Z=55.8!)
    add_w("INT_W_Sw_Buck",  [pins["sw_OUT"], (34.8, 48.0, 46.5), (34.8, 14.0, 35.0), pins["mp_IN+"]], "sw", "mp", 0.65, "wire_red")
    add_w("INT_W_Buck_Drv", [pins["mp_IN+"], (31.0, 18.0, 34.0), (17.0, 27.5, 34.0), (17.0, 27.5, 51.8), (-17.0, 27.5, 51.8), (-31.0, 16.0, 36.0), pins["drv_VM"]], "mp", "drv", 0.62, "wire_red")

    # 5) 5V Buck OUT+ -> 1000uF Cap+ -> ESP32 5V (right J1 +X, cleanly behind Cap at Y=39.2!) & MPU6050 VCC & MAX98357A VIN
    p_5v = esp_pin_xyz("5V")
    add_w("INT_W_5V_Cap", [pins["mp_OUT+"], (34.2, -7.2, 34.5), (34.2, 39.2, 38.8), (-14.5, 39.2, 39.0), (-14.5, 31.0, 39.0), pins["cap_+"]], "mp", "cap", 0.62, "wire_red")
    add_w("INT_W_5V_ESP", [pins["cap_+"], (-14.5, 39.2, 39.8), (16.8, 39.2, 41.0), (16.8, p_5v[1], 52.0), p_5v], "cap", "esp32", 0.56, "wire_red")
    add_w("INT_W_5V_IMU", [pins["mp_OUT+"], (31.0, -9.8, 34.2), (18.2, -9.8, 34.2), pins["imu_VCC"]], "mp", "imu", 0.46, "wire_red")
    add_w("INT_W_5V_Amp", [p_5v, (p_5v[0], p_5v[1], 52.4), (-17.2, p_5v[1], 52.4), (-17.2, -9.5, 49.0), (-17.2, -10.5, 36.0), pins["amp_VIN"]], "esp32", "amp", 0.46, "wire_red")

    # 6) Star Ground (MP1584EN OUT- -> 1000uF Cap- -> DRV8833 GND -> ESP32 GND_R cleanly behind Cap at Y=39.2!)
    p_gndr = esp_pin_xyz("GND_R")
    add_w("INT_W_GND_Cap", [pins["mp_OUT-"], (16.0, -7.2, 34.2), (16.0, 39.2, 34.2), (-14.5, 39.2, 34.0), (-14.5, 31.0, 34.0), pins["cap_-"]], "mp", "cap", 0.62, "wire_blk")
    add_w("INT_W_GND_Drv", [pins["cap_-"], (-17.2, 26.8, 34.5), (-32.0, 15.0, 35.0), pins["drv_GND"]], "cap", "drv", 0.58, "wire_blk")
    add_w("INT_W_GND_ESP", [pins["cap_-"], (-14.5, 39.2, 35.2), (16.4, 39.2, 39.5), (16.4, p_gndr[1], 52.2), p_gndr], "cap", "esp32", 0.56, "wire_blk")

    # Helper: route neatly UP from ESP32 top pin -> ARCH cleanly OVER ESP_Clip (Z=52.2) -> DOWN outside wall -> target pin!
    def esp_over_wall(pin_name, target_pin, target_key, r_mm, mkey, side_x, z_arch=52.4):
        p0 = esp_pin_xyz(pin_name)
        p1 = (p0[0], p0[1], z_arch)
        p2 = (side_x, p0[1], z_arch)
        p3 = (side_x, target_pin[1], 49.0)
        p4 = (side_x, target_pin[1], max(36.0, target_pin[2] + 2.0))
        add_w(f"INT_W_{pin_name}_{target_key}", [p0, p1, p2, p3, p4, target_pin], "esp32", target_key, r_mm, mkey)

    # 7) Exact DRV8833 Control Signals + Mandatory 3V3 -> EEP Enable!
    esp_over_wall("GPIO45", pins["drv_AIN1"], "drv", 0.42, "wire_yel", -17.2, 52.2)
    esp_over_wall("GPIO46", pins["drv_AIN2"], "drv", 0.42, "wire_org", -17.2, 52.6)
    esp_over_wall("GPIO41", pins["drv_BIN1"], "drv", 0.42, "wire_blu", -17.2, 52.2)
    esp_over_wall("GPIO42", pins["drv_BIN2"], "drv", 0.42, "wire_grn", -17.2, 52.2)
    esp_over_wall("3V3",    pins["drv_EEP"],  "drv", 0.42, "wire_org", -17.4, 53.0)

    # 8) Shared Wire1 I2C Bus (EXACT GPIO 20 SCL yellow + GPIO 19 SDA green -> OVER ESP32 -> MPU6050 & VL53L0X!)
    esp_over_wall("GPIO20", pins["imu_SCL"], "imu", 0.44, "wire_yel", 17.5, 52.8)
    esp_over_wall("GPIO19", pins["imu_SDA"], "imu", 0.44, "wire_grn", 18.6, 52.4)
    p_scl, p_sda = esp_pin_xyz("GPIO20"), esp_pin_xyz("GPIO19")
    add_w("INT_W_I2C_SCL_ToF", [p_scl, (p_scl[0], p_scl[1], 53.4), (p_scl[0], -27.5, 53.4), (11.0, -27.5, 53.4), pins["tof_SCL"]], "esp32", "tof", 0.44, "wire_yel")
    add_w("INT_W_I2C_SDA_ToF", [p_sda, (p_sda[0], p_sda[1], 53.0), (p_sda[0], -27.5, 53.0), (13.0, -27.5, 53.0), pins["tof_SDA"]], "esp32", "tof", 0.44, "wire_grn")

    # 9) ST7789V2 IPS Display SPI Bus + Mandatory CS->GND & BLK->3.3V straps!
    for gname, tpin, x_lane, col in (
        ("GPIO39", "tft_SCL",  4.5, "wire_blu"),
        ("GPIO38", "tft_SDA",  1.5, "wire_org"),
        ("GPIO0",  "tft_DC",   7.5, "wire_wht"),
        ("RST",    "tft_RES", -4.5, "wire_prp"),
        ("3V3",    "tft_BLK",  9.5, "wire_red"),
    ):
        p0 = esp_pin_xyz(gname)
        tp = pins[tpin]
        add_w(f"INT_W_{gname}_tft", [p0, (p0[0], p0[1], 53.5), (p0[0], -28.5, 53.5), (x_lane, -29.5, 48.0), (x_lane, -31.0, 38.0), tp], "esp32", "disp", 0.42, col)
    add_w("INT_W_TFT_CS_GND", [pins["tft_CS"], (2.5, pins["tft_CS"][1] + 2.2, pins["tft_CS"][2] - 1.2), pins["tft_GND"]], "disp", "disp", 0.36, "wire_blk")

    # 10) Full-Duplex I2S Audio (GPIO 21 LRC, GPIO 47 BCLK, GPIO 40 DIN -> left wing MAX98357A!)
    for gname, apin, z_arch, col in (
        ("GPIO21", "amp_LRC",  52.8, "wire_prp"),
        ("GPIO47", "amp_BCLK", 52.2, "wire_yel"),
        ("GPIO40", "amp_DIN",  51.6, "wire_blu"),
    ):
        p0 = esp_pin_xyz(gname)
        tp = pins[apin]
        add_w(f"INT_W_{gname}_amp", [p0, (p0[0], p0[1], z_arch), (-17.5, p0[1], z_arch), (-17.5, -10.5, 49.0), (-17.5, -10.5, 36.5), tp], "esp32", "amp", 0.42, col)

    # 11) Speaker Twisted Pair (exits STRAIGHT OUT FRONT of green screw terminal Y=-28.8 -> outer left wall X=-35.8 -> Speaker JST!)
    add_w("INT_W_Spk_R", [pins["amp_SPK+"], (-26.4, -31.2, 34.0), (-35.8, -30.0, 35.0), (-35.8, 12.0, 51.0), pins["spk_+"]], "amp", "spk", 0.54, "wire_red")
    add_w("INT_W_Spk_B", [pins["amp_SPK-"], (-22.6, -31.8, 34.0), (-34.6, -30.8, 34.5), (-34.6, 14.0, 50.5), pins["spk_-"]], "amp", "spk", 0.54, "wire_blk")

    # 12) 4x N20 Motor Leads (explicit exploded waypoints pass strictly OUTSIDE deck X=-38 and BELOW deck plate Z=48.0!)
    def pt_exp(p, key):
        return tuple(Vector(p) + d(key))

    add_w("INT_W_MFL", [pins["drv_AOUT1"], (-34.8, -4.5, 34.4), (-34.8, -14.0, 25.0), (-11.5, -14.0, 23.4), pins["n20_F_L_+"]], "drv", "n20_L", 0.48, "wire_red",
          pts_e=[pt_exp(pins["drv_AOUT1"], "drv"), (-39.5, -4.5, 86.0), (-41.5, -14.0, 50.0), (-44.0, -14.0, 38.0), pt_exp(pins["n20_F_L_+"], "n20_L")])
    add_w("INT_W_MRL", [pins["drv_AOUT2"], (-34.8, -2.0, 34.4), (-34.8,  16.0, 25.0), (-11.5,  16.0, 23.4), pins["n20_R_L_-"]], "drv", "n20_L", 0.48, "wire_blk",
          pts_e=[pt_exp(pins["drv_AOUT2"], "drv"), (-39.5, -2.0, 86.0), (-41.5,  16.0, 50.0), (-44.0,  16.0, 38.0), pt_exp(pins["n20_R_L_-"], "n20_L")])
    add_w("INT_W_MFR", [pins["drv_BOUT1"], (-34.8,  3.1, 34.4), (-34.8, -15.5, 24.5), ( 10.5, -15.5, 23.4), pins["n20_F_R_+"]], "drv", "n20_R", 0.48, "wire_red",
          pts_e=[pt_exp(pins["drv_BOUT1"], "drv"), (-39.5,  3.1, 86.0), (-39.5, -15.5, 48.0), ( 40.0, -15.5, 48.0), pt_exp(pins["n20_F_R_+"], "n20_R")])
    add_w("INT_W_MRR", [pins["drv_BOUT2"], (-34.8,  0.5, 34.4), (-34.8,  17.5, 24.5), ( 10.5,  17.5, 23.4), pins["n20_R_R_-"]], "drv", "n20_R", 0.48, "wire_blk",
          pts_e=[pt_exp(pins["drv_BOUT2"], "drv"), (-39.5,  0.5, 86.0), (-39.5,  17.5, 48.0), ( 40.0,  17.5, 48.0), pt_exp(pins["n20_R_R_-"], "n20_R")])

    # 13) Roof Sensor Harness (INMP441 SD + WS + SCK clocks, TTP223 I/O, WS2812B DIN via 220Ω resistor!)
    p_g3, p_g14, p_g48, p_g1, p_g2 = esp_pin_xyz("GPIO3"), esp_pin_xyz("GPIO14"), esp_pin_xyz("GPIO48"), esp_pin_xyz("GPIO1"), esp_pin_xyz("GPIO2")
    p_g21, p_g47 = esp_pin_xyz("GPIO21"), esp_pin_xyz("GPIO47")
    add_w("INT_W_Mic_SD",  [p_g3,  (p_g3[0],  p_g3[1],  53.2), ( 2.0, -4.0, 62.0), pins["mic_SD"]],  "esp32", "roof", 0.42, "wire_blu")
    add_w("INT_W_Mic_WS",  [p_g21, (p_g21[0], p_g21[1], 53.2), (p_g21[0], 4.0, 53.2), ( 6.0, -4.0, 61.5), pins["mic_WS"]],  "esp32", "roof", 0.40, "wire_prp")
    add_w("INT_W_Mic_SCK", [p_g47, (p_g47[0], p_g47[1], 53.0), (p_g47[0], 4.0, 53.0), ( 6.5, -6.5, 61.5), pins["mic_SCK"]], "esp32", "roof", 0.40, "wire_yel")
    add_w("INT_W_TTP_IO",  [p_g14, (p_g14[0], p_g14[1], 53.2), (p_g14[0], 4.0, 53.2), (20.0, -12.6, 58.0), pins["ttp_IO"]], "esp32", "roof", 0.42, "wire_org")

    # 13b) 7-Resistor Perfboard Carrier Wiring (ZERO detached leads, ZERO MP1584/resistor clipping!):
    #      3x 15kΩ VBAT divider: MP1584 IN+ -> r_vb1 -> r_vb2 -> tap to GPIO 1 & r_vb3 -> Star GND
    add_w("INT_W_VBAT_R1", [pins["mp_IN+"], (24.0, 12.6, 33.4), (17.3, 13.6, 32.6), pins["r_vb1_f"]], "mp", "res", 0.42, "wire_red")
    add_w("INT_W_R1_R2",   [pins["r_vb1_r"], (18.5, 27.0, 32.2), pins["r_vb2_r"]], "res", "res", 0.36, "wire_org")
    add_w("INT_W_R2_R3",   [pins["r_vb2_f"], (20.9, 14.0, 32.2), pins["r_vb3_f"]], "res", "res", 0.36, "wire_yel")
    add_w("INT_W_VBAT_G1", [p_g1, (p_g1[0], p_g1[1], 53.2), (19.7, p_g1[1], 53.2), (19.7, 14.7, 46.0), pins["r_vb2_f"]], "esp32", "res", 0.40, "wire_yel")
    add_w("INT_W_R3_GND",  [pins["r_vb3_r"], (22.1, 34.0, 34.2), (16.0, 34.0, 34.2), (16.0, -7.2, 34.2), pins["mp_OUT-"]], "res", "mp", 0.42, "wire_blk")
    #      1x 220Ω LED data guard: ESP32 GPIO 48 -> r_led -> roof WS2812B DIN
    add_w("INT_W_G48_RLED", [p_g48, (p_g48[0], p_g48[1], 53.0), (31.7, p_g48[1], 53.0), (31.7, 14.7, 45.0), pins["r_led_f"]], "esp32", "res", 0.42, "wire_grn")
    add_w("INT_W_RLED_LED", [pins["r_led_r"], (31.7, 26.3, 44.0), (31.7, -16.0, 56.0), (14.0, -20.0, 62.0), pins["led_DIN"]], "res", "roof", 0.44, "wire_grn")

    # 14) 2x TCRT5000 Cliff IR Ladder THROUGH 3x 15kΩ (r_cl1 = 15k L, r_cl2+r_cl3 = 30k R -> GPIO 2! NO GND pull-down!)
    add_w("INT_W_CLL", [pins["cliff_L_DO"], (-4.5, 2.2, 26.0), (-4.5, -30.8, 36.0), (17.5, -30.8, 44.0), (17.5, 13.0, 42.0), (24.5, 13.0, 35.0), pins["r_cl1_f"]], "cliff_L", "res", 0.42, "wire_org",
          pts_e=[pt_exp(pins["cliff_L_DO"], "cliff_L"), (-12.0, -46.0, 42.0), (-12.0, -44.0, 74.0), (24.5, -42.0, 88.0), (24.5, 12.0, 88.0), pt_exp(pins["r_cl1_f"], "res")])
    add_w("INT_W_CLR", [pins["cliff_R_DO"], ( 4.5, 2.2, 26.0), ( 4.5, -29.5, 36.0), (18.0, -29.5, 44.0), (18.0, 13.0, 42.0), (26.9, 13.0, 35.0), pins["r_cl2_f"]], "cliff_R", "res", 0.42, "wire_blu",
          pts_e=[pt_exp(pins["cliff_R_DO"], "cliff_R"), ( 12.0, -46.0, 42.0), ( 12.0, -44.0, 74.0), (26.9, -42.0, 88.0), (26.9, 12.0, 88.0), pt_exp(pins["r_cl2_f"], "res")])
    add_w("INT_W_CL2_CL3", [pins["r_cl2_r"], (28.1, 27.0, 32.2), pins["r_cl3_r"]], "res", "res", 0.36, "wire_blu")
    add_w("INT_W_CL_SUM",  [pins["r_cl1_r"], (26.9, 27.4, 33.0), pins["r_cl3_f"]], "res", "res", 0.36, "wire_prp")
    add_w("INT_W_CL_G2",   [p_g2, (p_g2[0], p_g2[1], 53.4), (24.5, p_g2[1], 53.4), (24.5, 26.3, 46.0), pins["r_cl1_r"]], "esp32", "res", 0.40, "wire_prp")

    return wires


def audit_wire_clearances(wires, deltas_mm=None):
    """Mathematically verifies ZERO wire vertices penetrate solid walls/USB-C/deck/speaker/cap at BOTH Basis (t=0) AND Exploded (t=1)!"""
    # Forbidden solid boxes in mm at t=0: (name, dkey, xmin, xmax, ymin, ymax, zmin, zmax)
    boxes = [
        ("ESP_Wall_L",  "deck",  -14.8, -11.2, -25.8,  25.8, 29.4, 44.5),
        ("ESP_Wall_R",  "deck",   11.2,  14.8, -25.8,  25.8, 29.4, 44.5),
        ("ESP_Clip_L",  "deck",  -15.8, -14.6, -25.8,  25.8, 44.2, 46.8),
        ("ESP_Clip_R",  "deck",   14.6,  15.8, -25.8,  25.8, 44.2, 46.8),
        ("ESP_RF_Core", "esp32",  -9.0,   9.0, -17.5,  17.0, 44.8, 49.6),
        ("ESP_USBC_L",  "esp32", -10.8,  -2.2,  22.0,  28.8, 46.3, 49.1),
        ("ESP_USBC_R",  "esp32",   2.2,  10.8,  22.0,  28.8, 46.3, 49.1),
        ("Speaker",     "spk",   -34.5,  34.5,   8.5,  37.5, 55.8, 70.8),
        ("Cap_1000uF",  "cap",   -10.0,  10.0,  25.0,  37.0, 30.5, 42.5),
    ]
    hits = []
    states = [("Basis", False)]
    if deltas_mm is not None:
        states.append(("Exploded", True))
    for sk_name, is_exp in states:
        for w in wires:
            sk = w.data.shape_keys.key_blocks[sk_name]
            for v in sk.data:
                x, y, z = v.co.x / MM, v.co.y / MM, v.co.z / MM
                for bname, dkey, x0, x1, y0, y1, z0, z1 in boxes:
                    dx, dy, dz = deltas_mm[dkey] if (is_exp and deltas_mm) else (0.0, 0.0, 0.0)
                    if (x0 + dx) < x < (x1 + dx) and (y0 + dy) < y < (y1 + dy) and (z0 + dz) < z < (z1 + dz):
                        hits.append((sk_name, w.name, bname, round(x, 1), round(y, 1), round(z, 1)))
                        break
    return hits
