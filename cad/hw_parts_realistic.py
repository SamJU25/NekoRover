import bpy, bmesh, math
from mathutils import Vector, Matrix

MM = 0.001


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


def make_box(name, loc_mm, size_mm, mat=None, rot=(0, 0, 0), bevel_mm=0.0):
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
    return o


def make_cyl(name, loc_mm, r_mm, d_mm, axis='Z', segs=28, mat=None, rot=None):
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


def make_wire_tube(name, pts_mm, radius_mm=0.65, mat=None, segs=8):
    """Creates a smooth 3D routed round wire along Catmull-Rom-like poly-bevel curve."""
    curve_data = bpy.data.curves.new(name + "_c", type='CURVE')
    curve_data.dimensions = '3D'
    curve_data.resolution_u = 10
    curve_data.bevel_depth = radius_mm * MM
    curve_data.bevel_resolution = max(2, segs // 2)
    curve_data.use_fill_caps = True
    sp = curve_data.splines.new('NURBS')
    sp.points.add(len(pts_mm) - 1)
    for i, (x, y, z) in enumerate(pts_mm):
        sp.points[i].co = (x * MM, y * MM, z * MM, 1.0)
    sp.use_endpoint_u = True
    sp.order_u = min(4, len(pts_mm))
    obj = bpy.data.objects.new(name, curve_data)
    bpy.context.collection.objects.link(obj)
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.convert(target='MESH')
    mesh_obj = bpy.context.active_object
    mesh_obj.name = name
    if mat:
        assign_mat(mesh_obj, mat)
    shade_smooth(mesh_obj)
    return mesh_obj


def make_flat_ribbon(name, pts_mm, width_mm=6.5, thick_mm=0.22, mat=None):
    """Creates a realistic flat Kapton FPC camera ribbon cable swept along 3D centerline points."""
    # Sample smooth cubic-ish polyline
    dense = []
    for i in range(len(pts_mm) - 1):
        p0 = Vector(pts_mm[i])
        p1 = Vector(pts_mm[i + 1])
        steps = 6
        for s in range(steps):
            dense.append(p0.lerp(p1, s / steps))
    dense.append(Vector(pts_mm[-1]))

    bm = bmesh.new()
    rings = []
    hw = width_mm * 0.5
    ht = thick_mm * 0.5
    for idx, p in enumerate(dense):
        if idx == 0:
            tang = (dense[1] - dense[0]).normalized()
        elif idx == len(dense) - 1:
            tang = (dense[-1] - dense[-2]).normalized()
        else:
            tang = (dense[idx + 1] - dense[idx - 1]).normalized()
        right = Vector((1.0, 0.0, 0.0))
        norm = right.cross(tang).normalized()
        if norm.length < 1e-4:
            norm = Vector((0.0, 0.0, 1.0))
        c0 = (p - right * hw - norm * ht) * MM
        c1 = (p + right * hw - norm * ht) * MM
        c2 = (p + right * hw + norm * ht) * MM
        c3 = (p - right * hw + norm * ht) * MM
        rings.append([bm.verts.new(c0), bm.verts.new(c1), bm.verts.new(c2), bm.verts.new(c3)])

    for i in range(len(rings) - 1):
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
    return obj


def make_full_phillips_screw(name, head_loc_mm, head_r_mm=1.8, head_h_mm=1.0,
                             shank_r_mm=0.95, shank_l_mm=5.5, axis='Z', sign=1,
                             mat_head=None, mat_shank=None):
    """Real stainless/black-oxide Phillips pan-head screw WITH cylindrical threaded shank."""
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
        objs.append(make_box(name + "_h", loc_mm, (2.4, count * pitch + 0.4, 2.4), mat=mats["ic_epoxy"]))
        for i in range(count):
            objs.append(make_box(f"{name}_p{i}", (loc_mm[0], loc_mm[1] - half + i * pitch, loc_mm[2] + pin_dir * 1.4), (0.64, 0.64, 4.2), mat=mats["gold"]))
    else:
        objs.append(make_box(name + "_h", loc_mm, (count * pitch + 0.4, 2.4, 2.4), mat=mats["ic_epoxy"]))
        for i in range(count):
            objs.append(make_box(f"{name}_p{i}", (loc_mm[0] - half + i * pitch, loc_mm[1], loc_mm[2] + pin_dir * 1.4), (0.64, 0.64, 4.2), mat=mats["gold"]))
    return objs


def make_resistor_14w(name, loc_mm, axis='Y', bands=("band_brown", "band_green", "band_orange", "gold"), mats=None):
    """Real 1/4W blue metal-film axial resistor (6.5 x Ø2.3 mm) with 4 color bands + tinned leads."""
    x, y, z = loc_mm
    parts = [
        make_cyl(name + "_b", (x, y, z), 1.15, 6.2, axis, 18, mat=mats["res_blue"]),
        make_cyl(name + "_l", (x, y, z), 0.28, 12.0, axis, 10, mat=mats["steel"]),
    ]
    offs = (-1.9, -0.7, 0.5, 1.9)
    for idx, (off, bkey) in enumerate(zip(offs, bands)):
        pos = (x + off, y, z) if axis == 'X' else ((x, y + off, z) if axis == 'Y' else (x, y, z + off))
        parts.append(make_cyl(f"{name}_c{idx}", pos, 1.19, 0.55, axis, 18, mat=mats[bkey]))
    return join_parts(name, parts, angle_deg=35.0)


def build_all_realistic_hardware(cfg, mats):
    """Builds all 23 authentic RoboticsBD hardware modules + resistors + routed wires + 13 screws."""
    ips_y, ips_z = cfg["ips_y"], cfg["ips_z"]
    cam_y, cam_z = cfg["cam_y"], cfg["cam_z"]
    ny, nz = cfg["ny"], cfg["nz"]
    tilt = cfg["FACE_TILT_RAD"]
    ROOF_IN_Z = cfg["ROOF_IN_Z"]
    AXLE_F_Y, AXLE_R_Y = cfg["AXLE_F_Y"], cfg["AXLE_R_Y"]
    WHEEL_OD_R = cfg["WHEEL_OD_R"]

    out = {}

    # 1) 2x RBD-1073 3.7V 600mAh 25C LiPo Pouches (802540: 40 x 25 x 8 mm each, back-to-back)
    lipo_p = [
        make_box("lp1", (-7.5, 46.1, 29.0), (39.6, 7.6, 24.2), mat=mats["lipo_foil"], bevel_mm=1.3),
        make_box("lp2", (-7.5, 54.3, 29.0), (39.6, 7.6, 24.2), mat=mats["lipo_foil"], bevel_mm=1.3),
        make_box("lp_seal1", (-7.5, 46.1, 41.2), (38.8, 7.2, 1.8), mat=mats["kapton"], bevel_mm=0.3),
        make_box("lp_seal2", (-7.5, 54.3, 41.2), (38.8, 7.2, 1.8), mat=mats["kapton"], bevel_mm=0.3),
        make_box("lp_lbl",   (-7.5, 58.15, 29.0), (24.0, 0.25, 11.0), mat=mats["pcb_black"]),
        make_box("lp_jst",   (12.2, 50.2, 39.2), (4.2, 6.2, 3.6), mat=mats["led_pkg"], bevel_mm=0.3),
    ]
    out["lipo"] = join_parts("INT_2x_RBD1073_LiPo", lipo_p)

    # 2) RBD-3448 2S 5A Round BMS (Ø18 x 2.8 mm royal-blue circular PCB at 55°)
    r_bms = (math.radians(90), 0, math.radians(55))
    bms_p = [
        make_cyl("bms_pcb", (22.0, 50.2, 29.0), 9.0, 1.6, 'Z', 40, mat=mats["pcb_blue"], rot=r_bms),
        make_box("bms_m1",  (21.4, 49.4, 31.2), (4.6, 1.5, 3.8), mat=mats["ic_epoxy"], rot=(0, 0, math.radians(55))),
        make_box("bms_m2",  (22.6, 51.0, 26.8), (4.6, 1.5, 3.8), mat=mats["ic_epoxy"], rot=(0, 0, math.radians(55))),
        make_box("bms_ic",  (20.6, 48.2, 28.8), (2.4, 1.3, 2.4), mat=mats["ic_epoxy"], rot=(0, 0, math.radians(55))),
    ]
    for dz_pad, dxy in ((5.8, -2.0), (5.8, 2.0), (0.0, 5.2), (-5.8, -2.0), (-5.8, 2.0)):
        px = 22.0 + dxy * math.cos(math.radians(55))
        py = 50.2 + dxy * math.sin(math.radians(55))
        bms_p.append(make_cyl(f"bms_p_{dz_pad}_{dxy}", (px, py, 29.0 + dz_pad), 1.25, 1.85, 'Z', 16, mat=mats["gold"], rot=r_bms))
    out["bms"] = join_parts("INT_RBD3448_BMS", bms_p)

    # 3-6) 4x RBD-0951 N20 DC 6V 200RPM Metal Gear Motors (SINGLE real shaft — no duplicate!)
    out["n20s"] = []
    for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
        for side in (-1, 1):
            s = float(side)
            lbl = "L" if side < 0 else "R"
            np_p = [
                # Brushed steel motor can (inner)
                make_cyl(f"n20_can_{axle_tag}_{lbl}", (s * 20.0, ay, WHEEL_OD_R), 5.0, 12.6, 'X', 28, mat=mats["steel"]),
                # Black nylon rear endbell + 2 brass solder tabs
                make_box(f"n20_end_{axle_tag}_{lbl}", (s * 13.5, ay, WHEEL_OD_R), (1.4, 9.4, 8.6), mat=mats["ic_epoxy"], bevel_mm=0.3),
                make_box(f"n20_t1_{axle_tag}_{lbl}",  (s * 12.5, ay - 2.6, WHEEL_OD_R + 1.4), (1.8, 1.2, 2.2), mat=mats["brass"]),
                make_box(f"n20_t2_{axle_tag}_{lbl}",  (s * 12.5, ay + 2.6, WHEEL_OD_R + 1.4), (1.8, 1.2, 2.2), mat=mats["brass"]),
                # Solid brass gearbox plates + visible micro-gear stack!
                make_box(f"n20_gp1_{axle_tag}_{lbl}", (s * 26.8, ay, WHEEL_OD_R), (1.4, 11.8, 9.8), mat=mats["brass"], bevel_mm=0.2),
                make_box(f"n20_gp2_{axle_tag}_{lbl}", (s * 36.2, ay, WHEEL_OD_R), (1.6, 11.8, 9.8), mat=mats["brass"], bevel_mm=0.2),
                make_box(f"n20_gtop_{axle_tag}_{lbl}", (s * 31.5, ay, WHEEL_OD_R + 4.4), (8.2, 11.6, 1.0), mat=mats["brass"]),
                make_box(f"n20_gbot_{axle_tag}_{lbl}", (s * 31.5, ay, WHEEL_OD_R - 4.4), (8.2, 11.6, 1.0), mat=mats["brass"]),
                make_cyl(f"n20_gr1_{axle_tag}_{lbl}", (s * 29.5, ay - 2.0, WHEEL_OD_R + 1.2), 3.2, 2.2, 'X', 20, mat=mats["steel"]),
                make_cyl(f"n20_gr2_{axle_tag}_{lbl}", (s * 32.0, ay + 2.0, WHEEL_OD_R - 1.0), 3.6, 2.4, 'X', 20, mat=mats["brass"]),
                make_cyl(f"n20_gr3_{axle_tag}_{lbl}", (s * 34.0, ay,       WHEEL_OD_R),       4.0, 2.2, 'X', 20, mat=mats["steel"]),
                # Steel output bushing + 3 mm D-shaft extending cleanly into wheel hub!
                make_cyl(f"n20_bsh_{axle_tag}_{lbl}", (s * 38.0, ay, WHEEL_OD_R), 2.3, 2.2, 'X', 20, mat=mats["brass"]),
                make_cyl(f"n20_shf_{axle_tag}_{lbl}", (s * 44.5, ay, WHEEL_OD_R), 1.48, 12.8, 'X', 20, mat=mats["steel"]),
            ]
            out["n20s"].append((side, join_parts(f"INT_N20_{axle_tag}_{lbl}", np_p)))

    # 7) RBD-3802 1.69" ST7789V2 TFT IPS Module (48.0 x 31.0 x 2.8 mm)
    disp_p = [
        make_box("dp_pcb",  (0.0, ips_y - 6.4 * ny, ips_z - 6.4 * nz), (48.0, 1.6, 31.0), mat=mats["pcb_blue"], rot=(-tilt, 0, 0), bevel_mm=0.4),
        make_box("dp_can",  (0.0, ips_y - 5.1 * ny, ips_z - 5.1 * nz), (35.0, 1.2, 27.6), mat=mats["tft_back"], rot=(-tilt, 0, 0)),
        make_box("dp_fpc",  (0.0, ips_y - 7.5 * ny, (ips_z - 6.4 * nz) - 6.0), (14.0, 0.35, 11.0), mat=mats["kapton"], rot=(-tilt, 0, 0)),
        make_box("dp_ic",   (12.0, ips_y - 7.5 * ny, (ips_z - 6.4 * nz) + 4.0), (3.8, 1.0, 3.8), mat=mats["ic_epoxy"], rot=(-tilt, 0, 0)),
        make_box("dp_hdr",  (0.0, ips_y - 8.0 * ny, (ips_z - 6.4 * nz) - 12.4), (20.8, 2.4, 2.4), mat=mats["ic_epoxy"], rot=(-tilt, 0, 0)),
    ]
    for i in range(8):
        px = -8.89 + i * 2.54
        disp_p.append(make_box(f"dp_p{i}", (px, ips_y - 9.2 * ny, (ips_z - 6.4 * nz) - 12.4), (0.64, 3.4, 0.64), mat=mats["gold"], rot=(-tilt, 0, 0)))
    for sx_h in (-21.5, 21.5):
        for sz_h in (-12.5, 12.5):
            disp_p.append(make_cyl(f"dp_mh_{sx_h}_{sz_h}", (sx_h, ips_y - 6.4 * ny, (ips_z - 6.4 * nz) + sz_h), 1.5, 1.8, 'Y', 16, mat=mats["gold"], rot=(math.radians(90) - tilt, 0, 0)))
    out["disp"] = join_parts("INT_RBD3802_Display", disp_p)

    # 8) Bundled OV2640 Camera Module (SINGLE real unit seated directly behind Bezel_Cam_Win!)
    cam_rig_rot = (-tilt, 0, 0)
    cam_cyl_rot = (math.radians(90) - tilt, 0, 0)
    ov_p = [
        make_box("ov_body",  (0.0, cam_y - 4.2 * ny, cam_z - 4.2 * nz), (8.4, 5.2, 8.4), mat=mats["pcb_black"], rot=cam_rig_rot, bevel_mm=0.35),
        make_cyl("ov_ring",  (0.0, cam_y - 0.8 * ny, cam_z - 0.8 * nz), 3.2, 1.8, 'Y', 28, mat=mats["steel"], rot=cam_cyl_rot),
        make_cyl("ov_bar",   (0.0, cam_y - 0.4 * ny, cam_z - 0.4 * nz), 2.5, 1.6, 'Y', 24, mat=mats["trim"], rot=cam_cyl_rot),
        make_cyl("ov_lens",  (0.0, cam_y - 0.1 * ny, cam_z - 0.1 * nz), 1.45, 1.2, 'Y', 24, mat=mats["lens_blue"], rot=cam_cyl_rot),
    ]
    out["cam"] = join_parts("INT_OV2640_Camera", ov_p)

    # 9) RBD-3099 VL53L0X Laser ToF (SINGLE real unit seated directly behind Bezel_Cam_Win at X=+10.6!)
    tof_p = [
        make_box("tf_pcb",  (10.6, cam_y - 3.6 * ny, cam_z - 3.6 * nz), (13.2, 1.6, 10.4), mat=mats["pcb_purple"], rot=cam_rig_rot, bevel_mm=0.3),
        make_box("tf_mod",  (10.6, cam_y - 2.1 * ny, cam_z - 2.1 * nz), (4.6, 1.5, 2.6), mat=mats["sensor_dark"], rot=cam_rig_rot),
        make_cyl("tf_e1",   ( 9.5, cam_y - 1.2 * ny, cam_z - 1.2 * nz), 0.72, 0.8, 'Y', 18, mat=mats["lens_blue"], rot=cam_cyl_rot),
        make_cyl("tf_e2",   (11.7, cam_y - 1.2 * ny, cam_z - 1.2 * nz), 0.72, 0.8, 'Y', 18, mat=mats["lens_blue"], rot=cam_cyl_rot),
        make_box("tf_ldo",  (14.6, cam_y - 2.5 * ny, (cam_z - 3.6 * nz) + 2.2), (2.2, 0.9, 1.6), mat=mats["ic_epoxy"], rot=cam_rig_rot),
        make_box("tf_hdr",  (10.6, cam_y - 4.6 * ny, (cam_z - 3.6 * nz) - 3.8), (11.5, 1.4, 1.6), mat=mats["gold"], rot=cam_rig_rot),
    ]
    out["tof"] = join_parts("INT_RBD3099_VL53L0X", tof_p)

    # 10) RBD-2789 ESP32-S3-CAM N16R8 (57 x 28 mm black PCB, RF can, dual USB-C, FPC latch, SD slot, 2x22 headers)
    esp_p = [
        make_box("e_pcb",  (0.0, 0.0, 46.2), (28.0, 57.0, 1.6), mat=mats["pcb_black"], bevel_mm=0.4),
        # ESP32-S3-WROOM-1 silver RF shield + PCB meander antenna
        make_box("e_rf",   (0.0, -7.5, 48.6), (17.2, 18.8, 3.2), mat=mats["steel"], bevel_mm=0.4),
        make_box("e_ant",  (0.0, -21.8, 47.15), (16.0, 6.2, 0.3), mat=mats["gold"]),
        # 24-pin OV2640 FPC connector with black flip-latch
        make_box("e_fpc",  (0.0, -19.5, 45.0), (12.2, 4.6, 1.8), mat=mats["led_pkg"]),
        make_box("e_fpcl", (0.0, -17.8, 44.8), (12.4, 1.4, 1.6), mat=mats["ic_epoxy"]),
        # Dual silver USB-C ports (UART & OTG) at rear end
        make_rrect_prism("e_u1", 'Y', (-6.5, 25.4, 48.4), 8.9, 3.2, 7.2, 1.4, 12, mat=mats["steel"]),
        make_rrect_prism("e_u2", 'Y', ( 6.5, 25.4, 48.4), 8.9, 3.2, 7.2, 1.4, 12, mat=mats["steel"]),
        # RST & BOOT silver tactile buttons
        make_box("e_b1",   (-6.5, 16.5, 47.6), (3.4, 4.2, 1.4), mat=mats["steel"]),
        make_cyl("e_b1k",  (-6.5, 16.5, 48.4), 0.9, 0.7, 'Z', 14, mat=mats["ic_epoxy"]),
        make_box("e_b2",   ( 6.5, 16.5, 47.6), (3.4, 4.2, 1.4), mat=mats["steel"]),
        make_cyl("e_b2k",  ( 6.5, 16.5, 48.4), 0.9, 0.7, 'Z', 14, mat=mats["ic_epoxy"]),
        # Micro-SD card metal cage on top/rear middle + USB-UART IC + onboard RGB LED
        make_box("e_sd",   (0.0, 9.5, 48.0), (13.6, 14.2, 1.8), mat=mats["steel"], bevel_mm=0.2),
        make_box("e_uart", (-8.5, 8.0, 47.5), (4.4, 4.4, 1.0), mat=mats["ic_epoxy"]),
        make_box("e_rgb",  ( 8.5, 6.0, 47.5), (3.2, 3.2, 1.0), mat=mats["led_pkg"]),
    ]
    esp_p += make_pin_header("e_pl", (-12.0, -1.0, 44.5), 18, 2.54, 'Y', pin_dir=-1, mats=mats)
    esp_p += make_pin_header("e_pr", ( 12.0, -1.0, 44.5), 18, 2.54, 'Y', pin_dir=-1, mats=mats)
    out["esp32"] = join_parts("INT_RBD2789_ESP32_S3", esp_p)

    # 11) RBD-3456 DRV8833 Dual Motor Driver (16 x 18.5 mm matte-black/red breakout + HTSSOP-16 + 2x6 pins)
    drv_p = [
        make_box("dv_pcb", (-24.5, 2.0, 30.2), (16.0, 18.5, 1.6), mat=mats["pcb_red"], bevel_mm=0.3),
        make_box("dv_ic",  (-24.5, 2.0, 31.6), (5.0, 6.4, 1.3), mat=mats["ic_epoxy"]),
        make_box("dv_c1",  (-24.5, -3.5, 31.5), (3.2, 1.6, 1.4), mat=mats["kapton"]),
        make_box("dv_c2",  (-24.5,  7.5, 31.5), (3.2, 1.6, 1.4), mat=mats["kapton"]),
    ]
    drv_p += make_pin_header("dv_p1", (-31.0, 2.0, 31.2), 6, 2.54, 'Y', pin_dir=1, mats=mats)
    drv_p += make_pin_header("dv_p2", (-18.0, 2.0, 31.2), 6, 2.54, 'Y', pin_dir=1, mats=mats)
    out["drv"] = join_parts("INT_RBD3456_DRV8833", drv_p)

    # 12) RBD-1769 Mini MP1584EN 5V Buck (17 x 22.2 mm green PCB, 7x7 shielded inductor, silver trimmer pot, SS34 diode)
    mp_p = [
        make_box("mp_pcb", (24.5, 2.0, 30.2), (17.0, 22.2, 1.6), mat=mats["pcb_green"], bevel_mm=0.3),
        make_box("mp_ind", (24.5, 6.8, 32.6), (7.2, 7.2, 3.4), mat=mats["ic_epoxy"], bevel_mm=0.5),
        make_box("mp_pot", (21.2, -5.0, 32.2), (4.6, 4.6, 2.2), mat=mats["steel"]),
        make_cyl("mp_scr", (21.2, -5.0, 33.4), 1.4, 0.45, 'Z', 16, mat=mats["brass"]),
        make_box("mp_ic",  (28.2, -0.5, 31.6), (4.0, 5.2, 1.3), mat=mats["ic_epoxy"]),
        make_box("mp_dio", (19.6, 1.5, 31.8), (3.4, 5.0, 1.8), mat=mats["ic_epoxy"]),
        make_box("mp_c1",  (28.2, -7.2, 31.6), (3.2, 2.0, 1.6), mat=mats["kapton"]),
        make_box("mp_c2",  (28.2,  9.2, 31.6), (3.2, 2.0, 1.6), mat=mats["kapton"]),
    ]
    for dx_p in (-6.5, 6.5):
        for dy_p in (-9.2, 9.2):
            mp_p.append(make_cyl(f"mp_pd_{dx_p}_{dy_p}", (24.5 + dx_p, 2.0 + dy_p, 30.3), 1.5, 1.8, 'Z', 14, mat=mats["gold"]))
    out["mp"] = join_parts("INT_RBD1769_MP1584EN", mp_p)

    # 13) RBD-2919 MAX98357A I2S Amp (18 x 19 mm purple PCB, bright-green 2-pin screw terminal, 7-pin header)
    amp_p = [
        make_box("am_pcb", (-24.5, -19.5, 30.2), (18.0, 19.0, 1.6), mat=mats["pcb_purple"], bevel_mm=0.3),
        make_box("am_ic",  (-24.5, -19.0, 31.4), (3.6, 3.6, 0.9), mat=mats["ic_epoxy"]),
        # 2-pin green screw terminal block + twin silver slotted screws
        make_box("am_trm", (-24.5, -25.8, 33.4), (8.2, 6.4, 5.2), mat=mats["term_green"], bevel_mm=0.3),
        make_cyl("am_s1",  (-26.4, -25.8, 36.1), 1.4, 0.5, 'Z', 16, mat=mats["steel"]),
        make_cyl("am_s2",  (-22.6, -25.8, 36.1), 1.4, 0.5, 'Z', 16, mat=mats["steel"]),
    ]
    amp_p += make_pin_header("am_p", (-24.5, -11.6, 31.2), 7, 2.3, 'X', pin_dir=1, mats=mats)
    out["amp"] = join_parts("INT_RBD2919_MAX98357A", amp_p)

    # 14) RBD-0104 GY-521 MPU-6050 (16 x 21 mm royal-blue PCB, QFN-24 IC, 3.3V LDO, green LED, direct-solder pads — NO pin headers!)
    imu_p = [
        make_box("im_foam", (24.5, -21.0, 29.8), (14.5, 19.0, 1.2), mat=mats["sensor_dark"]),
        make_box("im_pcb",  (24.5, -21.0, 31.2), (16.0, 21.0, 1.6), mat=mats["pcb_blue"], bevel_mm=0.3),
        make_box("im_ic",   (24.5, -20.5, 32.4), (4.0, 4.0, 0.9), mat=mats["ic_epoxy"]),
        make_box("im_ldo",  (21.2, -16.0, 32.4), (2.8, 1.8, 1.0), mat=mats["ic_epoxy"]),
        make_box("im_led",  (20.0, -26.2, 32.4), (1.8, 1.0, 0.8), mat=mats["chg_led"]),
    ]
    for i in range(8):
        imu_p.append(make_cyl(f"im_pd{i}", (18.2 + i * 1.8, -11.8, 31.3), 0.75, 1.8, 'Z', 12, mat=mats["gold"]))
    for sx_i in (-6.0, 6.0):
        imu_p.append(make_cyl(f"im_mh_{sx_i}", (24.5 + sx_i, -29.0, 31.3), 1.4, 1.8, 'Z', 14, mat=mats["gold"]))
    out["imu"] = join_parts("INT_RBD0104_MPU6050", imu_p)

    # 15) RBD-4226 1000uF 50V Electrolytic Capacitor (Ø13 x 21 mm dark-navy sleeve, silver stripe, vented top, tinned leads)
    cap_p = [
        make_cyl("cp_body", (0.0, 31.0, 36.5), 6.5, 20.6, 'X', 36, mat=mats["cap_sleeve"]),
        make_cyl("cp_top",  (10.35, 31.0, 36.5), 5.6, 0.5, 'X', 32, mat=mats["steel"]),
        make_cyl("cp_bung", (-10.35, 31.0, 36.5), 5.8, 0.5, 'X', 28, mat=mats["ic_epoxy"]),
        make_box("cp_str",  (0.0, 24.72, 36.5), (18.8, 0.65, 3.4), mat=mats["cap_stripe"]),
        make_cyl("cp_l1",   (-12.2, 31.0, 39.0), 0.45, 4.2, 'X', 12, mat=mats["steel"]),
        make_cyl("cp_l2",   (-12.2, 31.0, 34.0), 0.45, 4.2, 'X', 12, mat=mats["steel"]),
    ]
    out["cap"] = join_parts("INT_RBD4226_1000uF", cap_p)

    # 16) RBD-2307 Stereo Enclosed Speaker 3W 8Ω (70 x 30 x 16 mm acoustic box + twin drivers + grille rings)
    spk_p = [
        make_rrect_prism("sp_box", 'Z', (0.0, 23.0, ROOF_IN_Z - 8.6), 70.0, 30.0, 15.2, 3.2, 12, mat=mats["spk_body"]),
        make_cyl("sp_r1", (-17.5, 23.0, ROOF_IN_Z - 0.8), 11.8, 1.0, 'Z', 40, mat=mats["steel"]),
        make_cyl("sp_c1", (-17.5, 23.0, ROOF_IN_Z - 0.55), 10.2, 1.0, 'Z', 40, mat=mats["spk_cone"]),
        make_cyl("sp_d1", (-17.5, 23.0, ROOF_IN_Z - 0.20), 3.8, 1.0, 'Z', 28, mat=mats["ic_epoxy"]),
        make_cyl("sp_r2", ( 17.5, 23.0, ROOF_IN_Z - 0.8), 11.8, 1.0, 'Z', 40, mat=mats["steel"]),
        make_cyl("sp_c2", ( 17.5, 23.0, ROOF_IN_Z - 0.55), 10.2, 1.0, 'Z', 40, mat=mats["spk_cone"]),
        make_cyl("sp_d2", ( 17.5, 23.0, ROOF_IN_Z - 0.20), 3.8, 1.0, 'Z', 28, mat=mats["ic_epoxy"]),
        make_box("sp_jst", (-34.0, 16.0, ROOF_IN_Z - 12.0), (4.0, 5.8, 3.6), mat=mats["led_pkg"]),
    ]
    out["spk"] = join_parts("INT_RBD2307_Speaker", spk_p)

    # 17) RBD-3973 INMP441 Omnidirectional MEMS Mic (Ø14 mm circular black PCB + gold MEMS can + acoustic port)
    mic_p = [
        make_cyl("mc_pcb",  (0.0, -4.0, ROOF_IN_Z - 2.3), 7.0, 1.6, 'Z', 32, mat=mats["pcb_black"]),
        make_box("mc_can",  (0.0, -4.0, ROOF_IN_Z - 1.0), (4.7, 3.7, 1.2), mat=mats["gold"]),
        make_cyl("mc_port", (0.0, -4.0, ROOF_IN_Z - 0.35), 0.72, 0.3, 'Z', 16, mat=mats["sensor_dark"]),
    ]
    for sx_m in (-5.2, 5.2):
        for dy_m in (-2.54, 0.0, 2.54):
            mic_p.append(make_cyl(f"mc_p_{sx_m}_{dy_m}", (sx_m, -4.0 + dy_m, ROOF_IN_Z - 2.3), 0.65, 1.8, 'Z', 12, mat=mats["gold"]))
    out["mic"] = join_parts("INT_RBD3973_INMP441", mic_p)

    # 18) RBD-1347 TTP223 Capacitive Touch (15 x 11 mm red PCB + circular gold touch pad + SOT-23 IC + 3 pins)
    ttp_p = [
        make_box("tt_pcb", (25.0, -8.0, ROOF_IN_Z - 2.0), (15.0, 11.0, 1.6), mat=mats["pcb_red"], bevel_mm=0.3),
        make_cyl("tt_pad", (25.0, -6.5, ROOF_IN_Z - 1.1), 4.2, 0.3, 'Z', 24, mat=mats["gold"]),
        make_box("tt_ic",  (25.0, -11.5, ROOF_IN_Z - 2.9), (2.8, 2.8, 1.0), mat=mats["ic_epoxy"]),
    ]
    for i in range(3):
        ttp_p.append(make_cyl(f"tt_p{i}", (22.5 + i * 2.54, -12.6, ROOF_IN_Z - 2.0), 0.65, 1.8, 'Z', 12, mat=mats["gold"]))
    out["ttp"] = join_parts("INT_RBD1347_TTP223", ttp_p)

    # 19) 2x RBD-2323 NeoPixel 5050 WS2812B 1Bit RGB LEDs (two 14x12 mm black PCBs + 5050 white packages + cyan die)
    led_p = [
        make_box("ws_pcb1", (-7.0, -20.0, ROOF_IN_Z - 4.0), (13.4, 11.6, 1.6), mat=mats["pcb_black"], bevel_mm=0.3),
        make_box("ws_pcb2", ( 7.0, -20.0, ROOF_IN_Z - 4.0), (13.4, 11.6, 1.6), mat=mats["pcb_black"], bevel_mm=0.3),
        make_box("ws_d1",   (-7.0, -20.0, ROOF_IN_Z - 2.6), (5.0, 5.0, 1.6), mat=mats["led_pkg"]),
        make_box("ws_d2",   ( 7.0, -20.0, ROOF_IN_Z - 2.6), (5.0, 5.0, 1.6), mat=mats["led_pkg"]),
        make_cyl("ws_c1",   (-7.0, -20.0, ROOF_IN_Z - 1.75), 1.9, 0.25, 'Z', 20, mat=mats["cyan"]),
        make_cyl("ws_c2",   ( 7.0, -20.0, ROOF_IN_Z - 1.75), 1.9, 0.25, 'Z', 20, mat=mats["cyan"]),
    ]
    out["leds"] = join_parts("INT_2x_RBD2323_LEDs", led_p)

    # 20-21) 2x RBD-0693 TCRT5000 Cliff IR Trackers (42 x 10 x 10 mm blue PCB + blue 10k trimmer + LM393 + TCRT5000 dual IR)
    out["cliffs"] = []
    for side in (-1, 1):
        lbl = "L" if side < 0 else "R"
        cx = side * 6.2
        cl_p = [
            make_box(f"cl_pcb_{lbl}",  (cx, -16.5, 16.6), (9.8, 41.6, 1.6), mat=mats["pcb_blue"], bevel_mm=0.2),
            make_box(f"cl_pot_{lbl}",  (cx, -11.5, 19.8), (6.6, 6.6, 5.2), mat=mats["pcb_blue"]),
            make_cyl(f"cl_ps_{lbl}",   (cx, -11.5, 22.5), 1.8, 0.5, 'Z', 16, mat=mats["steel"]),
            make_box(f"cl_ic_{lbl}",   (cx, -20.8, 18.2), (4.2, 5.2, 1.5), mat=mats["ic_epoxy"]),
            make_box(f"cl_blk_{lbl}",  (cx, -32.5, 14.8), (8.2, 6.4, 3.6), mat=mats["sensor_dark"]),
            make_cyl(f"cl_rx_{lbl}",   (cx - 2.0, -32.5, 13.0), 2.1, 4.2, 'Z', 18, mat=mats["ir_rx"]),
            make_cyl(f"cl_tx_{lbl}",   (cx + 2.0, -32.5, 13.0), 2.1, 4.2, 'Z', 18, mat=mats["ir_tx"]),
            make_box(f"cl_led1_{lbl}", (cx - 2.2, -3.5, 17.8), (1.6, 1.0, 0.7), mat=mats["chg_led"]),
        ]
        cl_p += make_pin_header(f"cl_hd_{lbl}", (cx, 2.2, 17.6), 3, 2.54, 'X', pin_dir=1, mats=mats)
        out["cliffs"].append((side, join_parts(f"INT_RBD0693_Cliff_{lbl}", cl_p)))

    # 22) RBD-3162 2S 8.4V Type-C 2A Charger (SINGLE real unit with hollow USB-C collar + gold contacts + charge LED!)
    usbc_collar = make_rrect_prism("ch_usbc", 'Y', (-26.0, 60.2, 49.5), 9.0, 3.3, 4.2, 1.55, 18, mat=mats["steel"])
    bool_op(usbc_collar, make_rrect_prism("ch_usbc_cav", 'Y', (-26.0, 60.9, 49.5), 8.2, 2.5, 4.4, 1.15, 18), 'DIFFERENCE', True)
    chg_p = [
        make_box("ch_pcb", (-26.0, 39.2, 48.0), (18.0, 38.6, 1.6), mat=mats["pcb_green"], bevel_mm=0.3),
        make_box("ch_ind", (-26.0, 32.5, 50.8), (7.2, 7.2, 3.8), mat=mats["ic_epoxy"], bevel_mm=0.4),
        make_box("ch_ic",  (-26.0, 42.5, 49.5), (4.8, 5.8, 1.4), mat=mats["ic_epoxy"]),
        make_box("ch_c1",  (-21.0, 48.5, 49.6), (3.2, 2.0, 1.6), mat=mats["kapton"]),
        make_box("ch_c2",  (-31.0, 48.5, 49.6), (3.2, 2.0, 1.6), mat=mats["kapton"]),
        usbc_collar,
        make_rrect_prism("ch_tng", 'Y', (-26.0, 60.5, 49.5), 6.6, 0.65, 2.4, 0.18, 10, mat=mats["trim"]),
        make_box("ch_gld", (-26.0, 60.8, 49.5), (5.6, 1.2, 0.78), mat=mats["gold"]),
        make_cyl("ch_led", (-18.5, 58.6, 49.5), 0.9, 1.2, 'Y', 16, mat=mats["chg_led"]),
    ]
    out["chg"] = join_parts("INT_RBD3162_Charger", chg_p)

    # 23) RBD-4501 SPDT Mini Slide Switch (SINGLE real unit protruding cleanly through Rear_SW_Cut!)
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

    # 24) REAL 1/4W Axial Resistors (RBD-0558 15kΩ VBAT divider + cliff ladder, RBD-0244 220Ω WS2812B data)
    res_p = [
        # 3x 15kΩ VBAT divider nestled cleanly beside MP1584EN / ESP32
        make_resistor_14w("r_vb1", (13.0, 18.0, 31.2), 'Y', ("band_brown", "band_green", "band_orange", "gold"), mats),
        make_resistor_14w("r_vb2", (15.8, 18.0, 31.2), 'Y', ("band_brown", "band_green", "band_orange", "gold"), mats),
        make_resistor_14w("r_vb3", (18.6, 18.0, 31.2), 'Y', ("band_brown", "band_green", "band_orange", "gold"), mats),
        # 1x 220Ω WS2812B data protection resistor
        make_resistor_14w("r_led", (-13.0, -18.0, 31.2), 'Y', ("band_red", "band_red", "band_brown", "gold"), mats),
    ]
    out["resistors"] = join_parts("INT_Resistors_15k_220", res_p)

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
                    f"INT_Deck_M2_Screw_{axle_tag}_{side}_{dy_m}", (side * 26.0, ay + dy_m, 29.7),
                    head_r_mm=1.7, head_h_mm=0.9, shank_r_mm=0.95, shank_l_mm=5.5,
                    axis='Z', sign=1, mat_head=mats["screw_blk"], mat_shank=mats["steel"],
                ))

    out["door_screw"] = make_full_phillips_screw(
        "Door_M2_Screw", (0.0, 62.0, 45.8),
        head_r_mm=1.8, head_h_mm=0.9, shank_r_mm=0.95, shank_l_mm=5.2,
        axis='Y', sign=1, mat_head=mats["steel"], mat_shank=mats["steel"],
    )

    # 26) REAL 3D ROUTED WIRE HARNESSES & 20 mm OV2640 KAPTON FPC RIBBON
    # A) 20 mm OV2640 Kapton FPC Ribbon Cable connecting Camera -> ESP32-S3-CAM FPC latch
    out["wire_fpc"] = make_flat_ribbon(
        "INT_Wire_OV2640_FPC",
        [(0.0, cam_y - 6.5 * ny, cam_z - 6.5 * nz), (0.0, -29.0, 56.0), (0.0, -24.5, 48.0), (0.0, -19.5, 45.0)],
        width_mm=6.6, thick_mm=0.22, mat=mats["kapton"],
    )

    # B) Battery & BMS 22 AWG Power Leads (moves cleanly with LiPo/BMS pack)
    wbatt_p = [
        make_wire_tube("wb_lp1", [(12.2, 48.2, 39.2), (16.5, 48.0, 38.0), (20.2, 47.4, 34.8)], 0.72, mats["wire_red"]),
        make_wire_tube("wb_lp2", [(12.2, 52.2, 39.2), (17.5, 52.0, 31.0), (23.8, 53.0, 23.2)], 0.72, mats["wire_blk"]),
        make_wire_tube("wb_bm",  [(12.2, 50.2, 39.2), (17.8, 50.2, 33.5), (22.0, 50.2, 29.0)], 0.55, mats["wire_yel"]),
    ]
    out["wire_batt"] = join_parts("INT_Wire_Battery_BMS", wbatt_p)

    # C) Rear Power Bus (BMS -> Switch -> Charger -> Buck/DRV8833) — moves with deck electronics
    wdeck_p = [
        # Main 2S VBAT+ red bus (Switch -> Buck IN+ & DRV8833 VM)
        make_wire_tube("wd_vbat1", [(18.0, 52.5, 48.0), (24.0, 42.0, 42.0), (31.0, 11.2, 31.0)], 0.75, mats["wire_red"]),
        make_wire_tube("wd_vbat2", [(31.0, 11.2, 31.0), (14.0, 22.0, 31.5), (-18.0, 10.5, 31.5)], 0.75, mats["wire_red"]),
        # 5V Buck OUT+ -> 1000uF Cap -> ESP32-S3 5V & MAX98357A VIN & MPU6050 VCC
        make_wire_tube("wd_5v1",   [(18.0, 11.2, 31.0), (6.0, 23.0, 34.0), (-12.2, 31.0, 39.0)], 0.72, mats["wire_red"]),
        make_wire_tube("wd_5v2",   [(-12.2, 31.0, 39.0), (-14.0, 18.0, 42.0), (-12.0, 12.0, 44.5)], 0.65, mats["wire_red"]),
        make_wire_tube("wd_5v3",   [(18.0, -7.2, 31.0), (20.0, -10.5, 32.0), (20.0, -11.8, 32.0)], 0.55, mats["wire_red"]),
        make_wire_tube("wd_5v4",   [(-12.0, -10.0, 44.5), (-17.5, -11.0, 37.0), (-21.0, -11.6, 32.5)], 0.55, mats["wire_red"]),
        # Star Ground (Black 22 AWG)
        make_wire_tube("wd_gnd1",  [(31.0, -7.2, 31.0), (8.0, 25.0, 32.5), (-12.2, 31.0, 34.0)], 0.72, mats["wire_blk"]),
        make_wire_tube("wd_gnd2",  [(-12.2, 31.0, 34.0), (-20.0, 18.0, 32.0), (-31.0, 10.0, 32.0)], 0.70, mats["wire_blk"]),
        # Shared I2C bus (Yellow SCL + Green SDA: ESP32 -> MPU6050 -> VL53L0X)
        make_wire_tube("wd_scl",   [(12.0, -8.0, 44.5), (19.0, -11.0, 38.0), (21.8, -11.8, 32.2)], 0.48, mats["wire_yel"]),
        make_wire_tube("wd_sda",   [(12.0, -10.5, 44.5), (20.5, -11.5, 38.0), (23.6, -11.8, 32.2)], 0.48, mats["wire_grn"]),
        # SPI Display signal bundle (Blue/Orange/White: ESP32 -> ST7789V2 header)
        make_wire_tube("wd_spi1",  [(-12.0, -16.0, 44.5), (-8.0, -28.0, 39.0), (-4.0, -34.0, 30.0)], 0.48, mats["wire_blu"]),
        make_wire_tube("wd_spi2",  [(-12.0, -18.5, 44.5), (-5.0, -28.5, 38.5), (-1.5, -34.0, 30.0)], 0.48, mats["wire_org"]),
        make_wire_tube("wd_spi3",  [(-12.0, -21.0, 44.5), (-2.0, -29.0, 38.0), ( 1.5, -34.0, 30.0)], 0.48, mats["wire_wht"]),
        # I2S Audio signals (Purple/Yellow: ESP32 -> MAX98357A)
        make_wire_tube("wd_i2s1",  [(-12.0, -5.0, 44.5), (-18.0, -8.5, 37.5), (-24.5, -11.6, 32.5)], 0.48, mats["wire_prp"]),
        make_wire_tube("wd_i2s2",  [(-12.0, -2.5, 44.5), (-19.5, -8.0, 37.0), (-26.8, -11.6, 32.5)], 0.48, mats["wire_yel"]),
        # Motor pair leads (DRV8833 -> 4x N20 rear tabs)
        make_wire_tube("wd_mfl",   [(-31.0, -4.0, 32.0), (-19.0, -14.0, 26.5), (-12.5, AXLE_F_Y, 23.4)], 0.52, mats["wire_red"]),
        make_wire_tube("wd_mrl",   [(-31.0,  6.0, 32.0), (-19.0,  18.0, 26.5), (-12.5, AXLE_R_Y, 23.4)], 0.52, mats["wire_blk"]),
        make_wire_tube("wd_mfr",   [(-18.0, -4.0, 32.0), (  2.0, -14.0, 26.5), ( 12.5, AXLE_F_Y, 23.4)], 0.52, mats["wire_red"]),
        make_wire_tube("wd_mrr",   [(-18.0,  6.0, 32.0), (  2.0,  18.0, 26.5), ( 12.5, AXLE_R_Y, 23.4)], 0.52, mats["wire_blk"]),
    ]
    out["wire_deck"] = join_parts("INT_Wire_Main_Harness", wdeck_p)

    # D) Speaker Twisted Pair (MAX98357A screw terminal -> RBD-2307 Speaker JST)
    wspk_p = [
        make_wire_tube("ws_r", [(-26.4, -25.8, 35.5), (-32.0, -6.0, 48.0), (-34.0, 16.0, ROOF_IN_Z - 12.0)], 0.55, mats["wire_red"]),
        make_wire_tube("ws_b", [(-22.6, -25.8, 35.5), (-30.5, -5.0, 48.0), (-33.0, 16.0, ROOF_IN_Z - 12.0)], 0.55, mats["wire_blk"]),
    ]
    out["wire_spk"] = join_parts("INT_Wire_Speaker", wspk_p)

    # E) Roof Sensor Harness (INMP441 + TTP223 + 2x WS2812B -> ESP32-S3)
    wroof_p = [
        make_wire_tube("wr_led", [(-7.0, -20.0, ROOF_IN_Z - 4.8), ( 7.0, -20.0, ROOF_IN_Z - 4.8)], 0.48, mats["wire_grn"]),
        make_wire_tube("wr_mic", [(0.0,  -4.0,  ROOF_IN_Z - 3.0), ( 4.0,  -6.0, 58.0), (10.0, -6.0, 48.0)], 0.45, mats["wire_blu"]),
        make_wire_tube("wr_ttp", [(25.0, -12.6, ROOF_IN_Z - 2.8), (19.0, -12.0, 58.0), (12.0, -12.0, 48.0)], 0.45, mats["wire_org"]),
    ]
    out["wire_roof"] = join_parts("INT_Wire_Roof_Sensors", wroof_p)

    return out
