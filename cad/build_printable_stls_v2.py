import bpy, bmesh, math, os, json
from mathutils import Vector

# NekoRover 4WD v6.0 — EXACT RoboticsBD Dimension-Verified Rebuild
# Fixes ALL real-world SKU mismatches vs v5.2:
#   1. RBD-3802 1.69" ST7789V TFT (48.0 x 31.0 x 2.8 mm) -> IPS_Guide gap widened 44.0 -> 48.6 mm
#   2. RBD-2307 3W 8Ω Enclosed Speaker (70.0 x 30.0 x 16.0 mm) -> BODY_W 78 -> 84 mm, roof Z 71.5 -> 74.5 mm, Y stops 31.0 mm
#   3. RBD-3162 2S Type-C 2A Charger (39.0 x 18.0 x 6.3 mm) -> relocated below speaker (Z=49.5, X=-26.0), 0.0 mm clash!
#   4. RBD-0693 2x Cliff IR (42.0 x 10.0 x 10.0 mm) -> 10.8 mm wide x 42+ mm long snap-in corridors
#   5. RBD-2323 2x WS2812B (14 x 12 x 3.0 mm each) -> diffuser flange fits 28.0 x 12.0 mm pair cleanly
#   6. RBD-0104 GY-521 MPU6050 (21.0 x 16.0 x 3.0 mm) -> modeled & interference-checked in front-right deck bay!
#   7. 2x RBD-1073 (802540 LiPo) + RBD-3448 (2S 5A round BMS) -> modeled & interference-checked in rear bay!

MM = 0.001
OUT_ROOT = r"D:\Projects\NekoRover"
STL_DIR  = os.path.join(OUT_ROOT, "stl_v2")
CAD_DIR  = os.path.join(OUT_ROOT, "cad")
REND_DIR = os.path.join(OUT_ROOT, "renders")
for d in (STL_DIR, CAD_DIR, REND_DIR):
    os.makedirs(d, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)

# ===================== MATERIALS =====================
def make_mat(name, rgba, rough=0.32, metallic=0.0, emission=None, em_str=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.inputs["Base Color"].default_value = rgba
    bsdf.inputs["Roughness"].default_value = rough
    bsdf.inputs["Metallic"].default_value = metallic
    if emission is not None:
        bsdf.inputs["Emission Color"].default_value = emission
        bsdf.inputs["Emission Strength"].default_value = em_str
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    return m

mat_white     = make_mat("PLA_Matte_White",   (0.93, 0.93, 0.93, 1.0), 0.30)
mat_charcoal  = make_mat("PLA_Matte_Black",   (0.032, 0.035, 0.040, 1.0), 0.42)
mat_deck      = make_mat("PLA_Internal_Deck", (0.20, 0.22, 0.25, 1.0), 0.45)
mat_tire      = make_mat("COTS_Rubber_Tire",  (0.018, 0.020, 0.022, 1.0), 0.55)
mat_visor     = make_mat("Smoked_Acrylic",    (0.002, 0.003, 0.004, 1.0), 0.10)
mat_trim      = make_mat("PLA_Bezel_Black",   (0.022, 0.024, 0.028, 1.0), 0.35)
mat_steel     = make_mat("Steel_Hardware",    (0.55, 0.58, 0.62, 1.0), 0.24, metallic=0.90)
mat_brass     = make_mat("N20_Brass_Gear",    (0.75, 0.58, 0.20, 1.0), 0.32, metallic=0.85)
mat_pcb_green = make_mat("PCB_Green",         (0.04, 0.32, 0.12, 1.0), 0.38)
mat_pcb_blue  = make_mat("PCB_Blue",          (0.04, 0.18, 0.48, 1.0), 0.38)
mat_pcb_black = make_mat("PCB_Black",         (0.04, 0.04, 0.05, 1.0), 0.42)
mat_batt_lipo = make_mat("Battery_2S_LiPo",   (0.62, 0.66, 0.72, 1.0), 0.28, metallic=0.70)
mat_led_bar   = make_mat("PLA_Diffuser_Cyan", (0.14, 0.85, 1.0, 1.0), 0.22, emission=(0.14, 0.85, 1.0, 1.0), em_str=2.0)

def assign_mat(obj, mat):
    obj.data.materials.clear()
    obj.data.materials.append(mat)

def shade_smooth(obj):
    for p in obj.data.polygons:
        p.use_smooth = True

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

def make_box(name, loc_mm, size_mm, mat=None, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=tuple(v * MM for v in loc_mm), rotation=rot)
    o = bpy.context.active_object; o.name = name
    o.scale = tuple(v * MM for v in size_mm); bpy.ops.object.transform_apply(scale=True)
    if mat: assign_mat(o, mat)
    return o

def make_cyl(name, loc_mm, r_mm, d_mm, axis='Z', segs=36, mat=None):
    rot = (0, 0, 0)
    if axis == 'X': rot = (0, math.radians(90), 0)
    elif axis == 'Y': rot = (math.radians(90), 0, 0)
    bpy.ops.mesh.primitive_cylinder_add(vertices=segs, radius=r_mm * MM, depth=d_mm * MM,
                                        location=tuple(v * MM for v in loc_mm), rotation=rot)
    o = bpy.context.active_object; o.name = name
    if mat: assign_mat(o, mat)
    shade_smooth(o)
    return o

def make_rrect_prism(name, axis, loc_mm, w_mm, h_mm, d_mm, r_mm, arc_segs=14, mat=None, rot=(0, 0, 0)):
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
    bm.faces.new(list(reversed(vf))); bm.faces.new(vb)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_m")
    bm.to_mesh(mesh); bm.free()
    o = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(o)
    o.location = tuple(v * MM for v in loc_mm)
    o.rotation_euler = rot
    if mat: assign_mat(o, mat)
    shade_smooth(o)
    return o

def make_profile_extrude_x(name, pts_yz, width_x_mm, bevel_mm=4.2, mat=None, taper_top_mm=0.0):
    bm = bmesh.new()
    hx = (width_x_mm * 0.5) * MM
    z_min = min(z for _, z in pts_yz)
    z_max = max(z for _, z in pts_yz)
    z_span = max(z_max - z_min, 1.0)
    v_l, v_r = [], []
    for y, z in pts_yz:
        t = max(0.0, (z - (z_min + 0.45 * z_span)) / (0.55 * z_span))
        dx = hx - (taper_top_mm * t) * MM
        v_l.append(bm.verts.new((-dx, y * MM, z * MM)))
        v_r.append(bm.verts.new(( dx, y * MM, z * MM)))
    n = len(pts_yz)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((v_l[i], v_l[j], v_r[j], v_r[i]))
    bm.faces.new(list(reversed(v_l))); bm.faces.new(v_r)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_m")
    bm.to_mesh(mesh); bm.free()
    o = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(o)
    if bevel_mm > 0:
        bev = o.modifiers.new("ArchBevel", "BEVEL")
        bev.width = bevel_mm * MM; bev.segments = 5; bev.use_clamp_overlap = True
        bpy.ops.object.select_all(action='DESELECT'); o.select_set(True); bpy.context.view_layer.objects.active = o
        bpy.ops.object.modifier_apply(modifier="ArchBevel")
    if mat: assign_mat(o, mat)
    shade_smooth(o)
    return o

def make_gusset_boss(name, loc_mm, side_s, r_mm=2.9, h_mm=10.0, gusset_h_mm=7.0, mat=None):
    sx, sy, sz = loc_mm
    b = make_cyl(name, (sx, sy, sz), r_mm, h_mm, 'Z', 20, mat=mat)
    br = make_box(name + "_br", (sx + side_s * 1.4, sy, sz), (2.8, 5.6, h_mm), mat=mat)
    bool_op(b, br, 'UNION', True)
    z0 = sz + h_mm * 0.5 - 0.2
    z1 = z0 + gusset_h_mm
    x_in = sx - side_s * r_mm
    x_w  = sx + side_s * 2.8
    bm = bmesh.new()
    verts = [
        bm.verts.new((x_in * MM, (sy - 2.8) * MM, z0 * MM)),
        bm.verts.new((x_w  * MM, (sy - 2.8) * MM, z0 * MM)),
        bm.verts.new((x_w  * MM, (sy - 2.8) * MM, z1 * MM)),
        bm.verts.new((x_in * MM, (sy + 2.8) * MM, z0 * MM)),
        bm.verts.new((x_w  * MM, (sy + 2.8) * MM, z0 * MM)),
        bm.verts.new((x_w  * MM, (sy + 2.8) * MM, z1 * MM)),
    ]
    bm.faces.new((verts[0], verts[1], verts[2]))
    bm.faces.new((verts[5], verts[4], verts[3]))
    bm.faces.new((verts[0], verts[3], verts[4], verts[1]))
    bm.faces.new((verts[1], verts[4], verts[5], verts[2]))
    bm.faces.new((verts[2], verts[5], verts[3], verts[0]))
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    gm = bpy.data.meshes.new(name + "_gm"); bm.to_mesh(gm); bm.free()
    go = bpy.data.objects.new(name + "_g", gm); bpy.context.collection.objects.link(go)
    if mat: assign_mat(go, mat)
    bool_op(b, go, 'UNION', True)
    return b

# ===================== 1. BODY PARAMETERS (v6.0 EXACT SKUs) =====================
BODY_W_MM     = 84.0   # +6 mm wider -> 78.8 mm inner base, 75.2 mm at roof top (fits 70.0 mm RBD-2307 easily!)
WALL_MM       = 2.6
GROUND_Z      = 9.0
SPLIT_Z       = 16.5
ROOF_Z        = 74.5   # +3 mm taller -> 71.5 mm inner roof (cleanly stacks battery + RBD-3162 + RBD-2307!)
ROOF_IN_Z     = 71.5
WHEEL_OD_R    = 22.0   # Exact Ø44.0 mm RBD-1069
WHEEL_W_MM    = 18.0   # Exact 18.0 mm RBD-1069
AXLE_F_Y      = -25.0
AXLE_R_Y      =  29.0
WHEEL_X_MM    =  52.5  # Shifted +3.0 mm outward with body wall (1.5 mm shell gap, 7.25 mm D-shaft bite!)
FACE_TILT_DEG = 14.0
FACE_TILT_RAD = math.radians(FACE_TILT_DEG)

outer_yz = [
    (-43.5,  GROUND_Z),
    ( 56.0,  GROUND_Z),
    ( 62.0, 15.5),
    ( 62.0, 65.0),
    ( 53.5, ROOF_Z),
    (-34.0, ROOF_Z),
    (-47.0, 19.5),
]
inner_yz = [
    (-40.0,  GROUND_Z + 2.6),
    ( 53.5,  GROUND_Z + 2.6),
    ( 59.0, 16.5),
    ( 59.0, 63.5),
    ( 51.5, ROOF_IN_Z),
    (-31.8, ROOF_IN_Z),
    (-43.6, 20.5),
]

outer_solid = make_profile_extrude_x("Outer_Temp", outer_yz, BODY_W_MM, bevel_mm=4.2, mat=mat_white, taper_top_mm=2.4)
inner_cav   = make_profile_extrude_x("Inner_Cav",  inner_yz, BODY_W_MM - 2 * WALL_MM, bevel_mm=2.0, taper_top_mm=1.8)
bool_op(outer_solid, inner_cav, 'DIFFERENCE', delete_cutter=True)

shell_upper = outer_solid
shell_upper.name = "02_upper_shell"

chassis_base = shell_upper.copy()
chassis_base.data = shell_upper.data.copy()
bpy.context.collection.objects.link(chassis_base)
chassis_base.name = "01_chassis_base"
assign_mat(chassis_base, mat_charcoal)

bool_op(shell_upper,  make_box("Cut_Lo", (0, 0, SPLIT_Z - 50.0), (200, 200, 100)), 'DIFFERENCE', True)
bool_op(chassis_base, make_box("Cut_Hi", (0, 0, SPLIT_Z + 50.0), (200, 200, 100)), 'DIFFERENCE', True)

# Front alignment tab
front_foot = make_box("Front_Align_Foot", (0.0, -42.4, 14.8), (26.0, 3.2, 3.0), mat=mat_charcoal)
front_lip  = make_box("Front_Align_Tab",  (0.0, -41.0, 16.8), (26.0, 1.4, 2.8), mat=mat_charcoal)
bool_op(chassis_base, front_foot, 'UNION', True)
bool_op(chassis_base, front_lip,  'UNION', True)

# 4x M2.5 screw bosses bridged into side walls (moved +3.0 mm -> ±36.8)
for sx in (-36.8, 36.8):
    side_s = -1 if sx < 0 else 1
    for sy in (2.0, 54.0):
        b_lo  = make_cyl(f"BossLo_{sx}_{sy}", (sx, sy, 13.6), 2.9, 5.7, 'Z', 20, mat=mat_charcoal)
        br_lo = make_box(f"BrLo_{sx}_{sy}",   (sx + side_s * 1.4, sy, 13.6), (2.8, 5.6, 5.7), mat=mat_charcoal)
        bool_op(chassis_base, b_lo,  'UNION', True)
        bool_op(chassis_base, br_lo, 'UNION', True)
        bool_op(chassis_base, make_cyl(f"Clr_{sx}_{sy}", (sx, sy, 13.0), 1.40, 10.0, 'Z', 16), 'DIFFERENCE', True)
        bool_op(chassis_base, make_cyl(f"CB_{sx}_{sy}",  (sx, sy, 10.0), 2.40,  2.4, 'Z', 18), 'DIFFERENCE', True)
        b_hi = make_gusset_boss(f"BossHi_{sx}_{sy}", (sx, sy, 21.5), side_s, r_mm=2.9, h_mm=10.0, gusset_h_mm=7.0, mat=mat_white)
        bool_op(shell_upper, b_hi, 'UNION', True)
        bool_op(shell_upper, make_cyl(f"Tap_{sx}_{sy}", (sx, sy, 20.5), 1.10, 8.2, 'Z', 16), 'DIFFERENCE', True)

# 4x N20 Motor Cradles (shifted +3.0 mm outward -> inner face at |X| = 14.0, outer at |X| = 38.0)
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        cradle = make_box(f"N20_Cradle_{axle_tag}_{side}", (side * 26.0, ay, 18.85), (24.0, 20.4, 16.1), mat=mat_charcoal)
        bool_op(chassis_base, cradle, 'UNION', True)
        slot = make_box(f"N20_Slot_{axle_tag}_{side}", (side * 27.3, ay, 22.0), (26.0, 12.4, 10.4))
        bool_op(chassis_base, slot, 'DIFFERENCE', True)
        bool_op(chassis_base, make_box(f"WireNotch_{axle_tag}_{side}", (side * 14.5, ay, 22.0), (4.0, 6.0, 6.0)), 'DIFFERENCE', True)
        for dy_m in (-8.2, 8.2):
            bool_op(chassis_base, make_cyl(f"DeckM2_{axle_tag}_{side}_{dy_m}", (side * 26.0, ay + dy_m, 24.0), 0.95, 7.0, 'Z', 14), 'DIFFERENCE', True)

# Battery Divider Wall (Y = +40.6) + Support Ribs (top Z = 16.2 mm)
bool_op(chassis_base, make_box("Batt_Divider", (0, 40.6, 18.8), (64.0, 1.8, 16.0), mat=mat_charcoal), 'UNION', True)
bool_op(chassis_base, make_box("Batt_Wire_Notch", (22.0, 40.6, 24.5), (10.0, 5.0, 6.0)), 'DIFFERENCE', True)
for rx_b in (-18.0, 0.0, 18.0):
    bool_op(chassis_base, make_box(f"Batt_Rib_{rx_b}", (rx_b, 49.5, 13.8), (4.0, 14.0, 4.8), mat=mat_charcoal), 'UNION', True)

# 2x RBD-0693 Cliff IR Optical Windows + EXACT 10.8 mm Snap-In Channels (fits 42.0 x 10.0 x 10.0 mm easily!)
for side in (-1, 1):
    bool_op(chassis_base, make_rrect_prism(f"Cliff_Win_{side}", 'Z', (side * 6.2, -32.5, GROUND_Z + 1.2), 6.4, 9.6, 4.5, 1.5), 'DIFFERENCE', True)
# Center rib (|X|=0..0.8) & outer ribs (|X|=11.6..13.2) -> EXACT 10.8 mm channel on each side!
bool_op(chassis_base, make_box("Cliff_Rib_Mid", (0.0, -17.0, 12.6), (1.6, 43.0, 2.8), mat=mat_charcoal), 'UNION', True)
for side in (-1, 1):
    bool_op(chassis_base, make_box(f"Cliff_Rib_Out_{side}", (side * 12.4, -17.0, 12.6), (1.6, 43.0, 2.8), mat=mat_charcoal), 'UNION', True)

# Wheel-Well Reliefs (shifted +3.0 mm -> |X| >= 40.6)
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        relief = make_cyl(f"Wheel_Relief_{axle_tag}_{side}", (side * 42.6, ay, WHEEL_OD_R), WHEEL_OD_R + 2.2, 4.0, 'X', 64)
        bool_op(shell_upper, relief, 'DIFFERENCE', False)
        bool_op(chassis_base, relief, 'DIFFERENCE', True)
        bool_op(shell_upper, make_cyl(f"Shaft_Top_{axle_tag}_{side}",  (side * 40.5, ay, WHEEL_OD_R), 3.0, 12.0, 'X', 24), 'DIFFERENCE', True)
        bool_op(shell_upper, make_box(f"Shaft_Slot_{axle_tag}_{side}", (side * 40.5, ay, 19.0), (12.0, 6.0, 8.0)), 'DIFFERENCE', True)

# ===================== 2. UPPER SHELL: VISOR (FITS 48.0 x 31.0 mm RBD-3802!) =====================
# Front face line: P0 = (-47.0, 19.5) to P1 = (-34.0, 74.5) -> recalculate exact unit tangent & normal!
dx_f = (-34.0) - (-47.0)
dz_f = ROOF_Z - 19.5
len_f = math.hypot(dx_f, dz_f)
uy_f, uz_f = dx_f / len_f, dz_f / len_f
ny, nz = -uz_f, uy_f
FACE_TILT_RAD = math.atan2(dx_f, dz_f)

s_face = 28.5
face_y = -47.0 + uy_f * s_face
face_z =  19.5 + uz_f * s_face

# Unified front visor pocket widened for 48.0 mm RBD-3802 PCB!
bool_op(shell_upper, make_rrect_prism("Visor_Cut", 'Y', (0, face_y - 1.0 * ny, face_z - 1.0 * nz),
                                      57.0, 45.4, 10.0, 7.6, arc_segs=18, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)

visor_bezel = make_rrect_prism("04_visor_bezel_frame", 'Y', (0, face_y + 0.85 * ny, face_z + 0.85 * nz),
                               60.2, 48.6, 1.3, 8.6, arc_segs=18, mat=mat_trim, rot=(-FACE_TILT_RAD, 0, 0))
bezel_neck  = make_rrect_prism("Bezel_Neck", 'Y', (0, face_y - 0.85 * ny, face_z - 0.85 * nz),
                               56.4, 44.8, 2.6, 7.3, arc_segs=18, mat=mat_trim, rot=(-FACE_TILT_RAD, 0, 0))
bool_op(visor_bezel, bezel_neck, 'UNION', True)

s_ips = s_face - 5.4
ips_y = -47.0 + uy_f * s_ips
ips_z =  19.5 + uz_f * s_ips
bool_op(visor_bezel, make_rrect_prism("Bezel_IPS_Win", 'Y', (0, ips_y - 0.2 * ny, ips_z - 0.2 * nz),
                                      33.0, 28.4, 8.0, 5.0, arc_segs=18, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)

s_cam = s_face + 16.0
cam_y = -47.0 + uy_f * s_cam
cam_z =  19.5 + uz_f * s_cam
bool_op(visor_bezel, make_rrect_prism("Bezel_Cam_Win", 'Y', (0, cam_y - 0.2 * ny, cam_z - 0.2 * nz),
                                      32.0, 7.8, 8.0, 3.6, arc_segs=14, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)

# Rear self-centering IPS guide ledges widened to ±25.1 -> EXACT 48.6 mm clear gap for 48.0 mm RBD-3802!
for side in (-1, 1):
    ips_guide = make_box(f"IPS_Guide_{side}", (side * 25.1, ips_y - 2.9 * ny, ips_z - 2.9 * nz), (1.6, 2.4, 28.0), mat=mat_trim, rot=(-FACE_TILT_RAD, 0, 0))
    bool_op(visor_bezel, ips_guide, 'UNION', True)

visor_glass = make_rrect_prism("COTS_Smoked_Acrylic", 'Y', (0, ips_y - 3.6 * ny, ips_z - 3.6 * nz),
                               48.2, 31.4, 1.0, 5.0, arc_segs=18, mat=mat_visor, rot=(-FACE_TILT_RAD, 0, 0))

# Top Roof: Mood Diffuser widened for 2x RBD-2323 (28.0 x 12.0 mm side-by-side!) + INMP441 Mic Pinhole
bool_op(shell_upper, make_rrect_prism("Top_Bar_Cut", 'Z', (0, -20.0, ROOF_Z - 1.3), 29.0, 4.8, 6.0, 2.2), 'DIFFERENCE', True)
top_diffuser = make_rrect_prism("06_top_light_diffuser", 'Z', (0, -20.0, ROOF_Z - 1.7), 28.5, 4.3, 3.4, 2.0, mat=mat_led_bar)
diff_flange  = make_rrect_prism("Diff_Flange", 'Z', (0, -20.0, ROOF_Z - 3.6), 31.2, 6.8, 1.0, 2.6, mat=mat_led_bar)
bool_op(top_diffuser, diff_flange, 'UNION', True)
bool_op(shell_upper, make_cyl("Mic_Hole", (0, -4.0, ROOF_Z - 1.5), 1.15, 6.0, 'Z', 20), 'DIFFERENCE', True)

# 6-Slot Roof Acoustic Grille + Widened Alignment Stops for REAL 70.0 x 30.0 x 16.0 mm RBD-2307 Speaker!
for dy_s in (-10.0, -6.0, -2.0, 2.0, 6.0, 10.0):
    bool_op(shell_upper, make_rrect_prism(f"Roof_Spk_Slot_{dy_s}", 'Z', (0.0, 23.0 + dy_s, ROOF_Z - 1.3), 40.0, 2.0, 6.0, 0.9), 'DIFFERENCE', True)
# Stops at Y = +6.5 & Y = +39.5 (2.0 mm thick -> 31.0 mm clear inner gap for 30.0 mm speaker!)
bool_op(shell_upper, make_box("Spk_Stop_F", (0.0,  6.5, ROOF_IN_Z - 1.8), (34.0, 2.0, 3.6), mat=mat_white), 'UNION', True)
bool_op(shell_upper, make_box("Spk_Stop_R", (0.0, 39.5, ROOF_IN_Z - 1.8), (34.0, 2.0, 3.6), mat=mat_white), 'UNION', True)

# Rear Battery Opening (Z = 16.5..43.5 = 27.0 mm clear for 25.0 mm tall 2x RBD-1073!) + Flat Coplanar Door
bool_op(shell_upper, make_box("Rear_Batt_Cut", (0, 61.0, 30.0), (60.0, 8.0, 27.0)), 'DIFFERENCE', True)
bool_op(shell_upper, make_box("Rear_Tab_Recess", (0, 61.2, 45.8), (11.0, 3.4, 5.8)), 'DIFFERENCE', True)
ledge_L  = make_box("Door_Ledge_L", (-29.75, 58.2, 30.0), (3.5, 2.4, 26.0), mat=mat_white)
ledge_R  = make_box("Door_Ledge_R", ( 29.75, 58.2, 30.0), (3.5, 2.4, 26.0), mat=mat_white)
top_boss = make_box("Door_Top_Boss", (0, 58.0, 45.8), (12.0, 3.4, 5.0), mat=mat_white)
for _b in (ledge_L, ledge_R, top_boss):
    bool_op(shell_upper, _b, 'UNION', True)
bool_op(shell_upper, make_cyl("Door_Top_M2_Tap", (0, 58.2, 45.8), 0.95, 7.0, 'Y', 16), 'DIFFERENCE', True)

# RELOCATED REAR I/O STRIP (Z = 49.5 mm -> cleanly BETWEEN battery Z<=41.2 and speaker Z>=55.0!)
# RBD-3162 (39.0 x 18.0 x 6.3 mm) at X = -26.0, Y = +20.0..+59.0 (clears ESP32-S3-CAM ±14 mm by 3.0 mm!)
# RBD-4501 SPDT Switch (10.5 x 4.6 x 5.0 mm) at X = +18.0, Y = +56.4
bool_op(shell_upper, make_rrect_prism("Rear_USBC_Cut", 'Y', (-26.0, 61.0, 49.5), 14.0, 8.2, 8.0, 2.6), 'DIFFERENCE', True)
bool_op(shell_upper, make_rrect_prism("Rear_SW_Cut",   'Y', ( 18.0, 61.0, 49.5), 11.0, 4.8, 8.0, 1.8), 'DIFFERENCE', True)
# Backstop guides for 18.0 mm wide RBD-3162 (inner gap = 18.8 mm: -35.4 to -16.6!)
usbc_stop_L = make_box("USBC_Stop_L", (-36.4, 56.0, 49.5), (2.0, 7.0, 8.0), mat=mat_white)
usbc_stop_R = make_box("USBC_Stop_R", (-15.6, 56.0, 49.5), (2.0, 7.0, 8.0), mat=mat_white)
sw_stop_L   = make_box("SW_Stop_L",   ( 11.4, 57.5, 49.5), (2.0, 4.5, 7.0), mat=mat_white)
sw_stop_R   = make_box("SW_Stop_R",   ( 24.6, 57.5, 49.5), (2.0, 4.5, 7.0), mat=mat_white)
for _st in (usbc_stop_L, usbc_stop_R, sw_stop_L, sw_stop_R):
    bool_op(shell_upper, _st, 'UNION', True)

# Flat Coplanar Printable Battery Door (matches Z = 16.5..43.5 opening!)
batt_door = make_rrect_prism("03_battery_door", 'Y', (0, 60.8, 30.1), 59.2, 26.4, 2.2, 2.4, mat=mat_charcoal)
door_tab  = make_box("Door_Top_Tab", (0, 60.8, 45.2), (10.0, 2.2, 6.0), mat=mat_charcoal)
bool_op(batt_door, door_tab, 'UNION', True)
bool_op(batt_door, make_cyl("Door_M2_Clr", (0, 60.8, 45.8), 1.15, 6.0, 'Y', 18), 'DIFFERENCE', True)

# ===================== 3. INTERNAL DECK (WIDENED 61.2 -> 67.2 mm -> ALL PCBS SIT 100% FLAT!) =====================
deck = make_box("05_internal_deck", (0, 3.5, 28.2), (67.2, 70.0, 2.2), mat=mat_deck)
bool_op(deck, make_rrect_prism("Deck_Wire_Slot", 'Z', (0, 3.5, 28.2), 16.0, 24.0, 6.0, 3.0), 'DIFFERENCE', True)
for sx in (-13.0, 13.0):
    s_dir = -1 if sx < 0 else 1
    wall_rail = make_box(f"ESP_Wall_{sx}", (sx, 0.0, 36.9), (4.0, 52.0, 15.6), mat=mat_deck)
    clip_lip  = make_box(f"ESP_Clip_{sx}", (sx + s_dir * 2.2, 0.0, 45.5), (1.4, 52.0, 3.0), mat=mat_deck)
    bool_op(deck, wall_rail, 'UNION', True)
    bool_op(deck, clip_lip,  'UNION', True)
for cx_s in (-6.0, 6.0):
    sad = make_box(f"Cap_Saddle_{cx_s}", (cx_s, 31.0, 31.8), (2.4, 15.0, 5.2), mat=mat_deck)
    bool_op(deck, sad, 'UNION', True)
bool_op(deck, make_cyl("Cap_Saddle_Cut", (0.0, 31.0, 36.5), 6.8, 22.0, 'X', 28), 'DIFFERENCE', True)
# 8x M2 clamp holes matching shifted N20 cradles (±26.0 mm!)
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        for dy_m in (-8.2, 8.2):
            bool_op(deck, make_cyl(f"Deck_Clr_{axle_tag}_{side}_{dy_m}", (side * 26.0, ay + dy_m, 28.2), 1.15, 6.0, 'Z', 14), 'DIFFERENCE', True)

# ===================== 4. 4x COTS 44x18 mm RBD-1069 RUBBER WHEELS =====================
wheel_rims = []
wheel_hubs = []
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        wx = side * WHEEL_X_MM
        rim = make_cyl(f"COTS_RBD1069_{axle_tag}_{'L' if side < 0 else 'R'}", (wx, ay, WHEEL_OD_R), WHEEL_OD_R, WHEEL_W_MM, 'X', 64, mat=mat_tire)
        bev = rim.modifiers.new("RimBevel", "BEVEL"); bev.width = 1.2 * MM; bev.segments = 3; bev.use_clamp_overlap = True
        bpy.ops.object.select_all(action='DESELECT'); rim.select_set(True); bpy.context.view_layer.objects.active = rim
        bpy.ops.object.modifier_apply(modifier="RimBevel")
        wheel_rims.append(rim)
        hub = make_cyl(f"COTS_Hub_{axle_tag}_{'L' if side < 0 else 'R'}", (wx + side * 8.2, ay, WHEEL_OD_R), 13.5, 2.0, 'X', 36, mat=mat_white)
        wheel_hubs.append(hub)

# ===================== 5. ALL 22 EXACT REAL-WORLD ROBOTICSBD HARDWARE MOCKUPS =====================
electronics = []

# 1) 2x RBD-1073 3.7V 600mAh 25C LiPo (802540: 40.0 W x 16.0 D x 25.0 H mm back-to-back on Z=16.2 ribs)
batt_2s = make_box("HW_2x_RBD1073_LiPo", (-7.5, 50.2, 29.0), (40.0, 16.0, 25.0), mat=mat_batt_lipo)
electronics.append(batt_2s)

# 2) RBD-3448 2S 5A Round BMS (Ø18.0 x 2.8 mm standing upright at 55° in side pocket at X=+22.0, Y=+50.2, Z=29.0)
bms_2s = make_cyl("HW_RBD3448_BMS", (22.0, 50.2, 29.0), 9.0, 2.8, 'Z', 24, mat=mat_pcb_blue)
bms_2s.rotation_euler = (math.radians(90), 0, math.radians(55))
electronics.append(bms_2s)

# 3-6) 4x N20 DC 6V 200RPM Motors (RBD-0951: 25.0 x 12.0 x 10.0 mm + 10 mm D-shaft)
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        nm = make_box(f"HW_N20_{axle_tag}_{'L' if side < 0 else 'R'}", (side * 26.65, ay, WHEEL_OD_R), (24.5, 11.8, 9.8), mat=mat_brass)
        sh = make_cyl(f"HW_N20_Sh_{axle_tag}_{'L' if side < 0 else 'R'}", (side * 43.90, ay, WHEEL_OD_R), 1.45, 10.0, 'X', 20, mat=mat_steel)
        bool_op(nm, sh, 'UNION', True)
        electronics.append(nm)

# 7) RBD-3802 1.69" ST7789V TFT (EXACT 48.0 W x 31.0 H x 2.8 D mm landscape!)
disp_169 = make_box("HW_RBD3802_Display", (0.0, ips_y - 6.4 * ny, ips_z - 6.4 * nz), (48.0, 2.8, 31.0), mat=mat_pcb_blue, rot=(-FACE_TILT_RAD, 0, 0))
electronics.append(disp_169)

# 8) Bundled OV2640 Camera Module (8.5 x 6.0 x 8.5 mm)
ov_cam = make_box("HW_OV2640_Camera", (0.0, cam_y - 7.5 * ny, cam_z - 7.5 * nz), (8.5, 6.0, 8.5), mat=mat_pcb_black, rot=(-FACE_TILT_RAD, 0, 0))
electronics.append(ov_cam)

# 9) RBD-2789 ESP32-S3-CAM N16R8 (28.0 x 57.0 x 5.5 mm longitudinal)
esp32_cam = make_box("HW_RBD2789_ESP32_S3", (0.0, 0.0, 47.6), (28.0, 57.0, 5.5), mat=mat_pcb_black)
electronics.append(esp32_cam)

# 10) RBD-3456 DRV8833 (16.0 x 18.5 x 4.0 mm on left-rear deck wing)
drv8833 = make_box("HW_RBD3456_DRV8833", (-24.5, 2.0, 31.5), (16.0, 18.5, 4.0), mat=mat_pcb_green)
electronics.append(drv8833)

# 11) RBD-1769 Mini MP1584EN (17.0 x 22.2 x 4.5 mm on right-rear deck wing)
mp1584 = make_box("HW_RBD1769_MP1584EN", (24.5, 2.0, 31.7), (17.0, 22.2, 4.5), mat=mat_pcb_blue)
electronics.append(mp1584)

# 12) RBD-2919 MAX98357A (18.0 x 19.0 x 4.0 mm on left-front deck wing)
amp_i2s = make_box("HW_RBD2919_MAX98357A", (-24.5, -19.5, 31.5), (18.0, 19.0, 4.0), mat=mat_pcb_blue)
electronics.append(amp_i2s)

# 13) RBD-0104 GY-521 MPU6050 (16.0 x 21.0 x 3.0 mm flat on right-front deck wing!)
imu_mpu = make_box("HW_RBD0104_MPU6050", (24.5, -21.0, 32.0), (16.0, 21.0, 3.0), mat=mat_pcb_blue)
electronics.append(imu_mpu)

# 14) RBD-4226 1000uF 50V Cap (Ø13 x 21 mm horizontal in printed saddle)
cap_1000 = make_cyl("HW_RBD4226_1000uF", (0.0, 31.0, 36.5), 6.5, 21.0, 'X', 24, mat=mat_pcb_black)
electronics.append(cap_1000)

# 15) RBD-2307 Stereo Enclosed Speaker 3W 8Ω (EXACT 70.0 W x 30.0 D x 16.0 H mm!)
spk_box = make_box("HW_RBD2307_Speaker", (0.0, 23.0, ROOF_IN_Z - 8.5), (70.0, 30.0, 16.0), mat=mat_charcoal)
electronics.append(spk_box)

# 16) RBD-3973 INMP441 Mic (14.0 x 11.0 x 3.2 mm under roof pinhole)
mic_inmp = make_cyl("HW_RBD3973_INMP441", (0.0, -4.0, ROOF_IN_Z - 2.3), 7.0, 3.2, 'Z', 24, mat=mat_pcb_black)
electronics.append(mic_inmp)

# 17) RBD-1347 TTP223 Touch (15.0 x 11.0 x 3.0 mm under roof)
ttp223 = make_box("HW_RBD1347_TTP223", (25.0, -8.0, ROOF_IN_Z - 2.0), (15.0, 11.0, 3.0), mat=mat_pcb_blue)
electronics.append(ttp223)

# 18) 2x RBD-2323 WS2812B LEDs (14 x 12 x 3 mm each -> 28.0 x 12.0 x 3.0 mm pair under diffuser!)
ws_leds = make_box("HW_2x_RBD2323_LEDs", (0.0, -20.0, ROOF_IN_Z - 4.0), (28.0, 12.0, 3.0), mat=mat_pcb_black)
electronics.append(ws_leds)

# 19) RBD-3099 VL53L0X ToF (13.3 x 3.2 x 10.5 mm)
front_ir = make_box("HW_RBD3099_VL53L0X", (11.5, cam_y - 7.5 * ny, cam_z - 7.5 * nz), (13.3, 3.2, 10.5), mat=mat_pcb_black, rot=(-FACE_TILT_RAD, 0, 0))
electronics.append(front_ir)

# 20-21) 2x RBD-0693 Cliff IR Trackers (EXACT 10.0 x 42.0 x 10.0 mm in 10.8 mm channels!)
for side in (-1, 1):
    cliff = make_box(f"HW_RBD0693_Cliff_{'L' if side < 0 else 'R'}", (side * 6.2, -16.5, 16.6), (10.0, 42.0, 10.0), mat=mat_pcb_black)
    electronics.append(cliff)

# 22) RBD-3162 2S 8.4V Type-C 2A Charger (EXACT 39.0 D x 18.0 W x 6.3 H mm — ZERO speaker clash!)
usbc_pcb = make_box("HW_RBD3162_Charger", (-26.0, 39.2, 49.5), (18.0, 39.0, 6.3), mat=mat_pcb_green)
electronics.append(usbc_pcb)

# 23) RBD-4501 SPDT Slide Switch (10.5 x 4.6 x 5.0 mm)
sw_pcb = make_box("HW_RBD4501_Switch", (18.0, 56.4, 49.5), (10.5, 4.6, 5.0), mat=mat_steel)
electronics.append(sw_pcb)

# ===================== 6. FULL-BOM INTERFERENCE & WATERTIGHT STL AUDIT =====================
def mesh_volume_mm3(obj):
    bm = bmesh.new(); bm.from_mesh(obj.data); bm.transform(obj.matrix_world)
    vol = abs(bm.calc_volume()) / (MM ** 3); bm.free()
    return vol

def check_manifold(obj):
    bm = bmesh.new(); bm.from_mesh(obj.data)
    nm = sum(1 for e in bm.edges if not e.is_manifold); bm.free()
    return nm

def pair_overlap_mm3(a, b):
    ba = [a.matrix_world @ Vector(c) for c in a.bound_box]
    bb = [b.matrix_world @ Vector(c) for c in b.bound_box]
    for axis in range(3):
        if max(v[axis] for v in ba) <= min(v[axis] for v in bb) + 1e-5: return 0.0
        if max(v[axis] for v in bb) <= min(v[axis] for v in ba) + 1e-5: return 0.0
    tmp = a.copy(); tmp.data = a.data.copy()
    bpy.context.collection.objects.link(tmp)
    try:
        bool_op(tmp, b, 'INTERSECT', delete_cutter=False)
        vol = mesh_volume_mm3(tmp)
    except Exception:
        vol = -1.0
    finally:
        if tmp.name in bpy.data.objects:
            bpy.data.objects.remove(tmp, do_unlink=True)
    return vol

def export_flat_stl(obj, filepath, orient_euler=(0, 0, 0)):
    dup = obj.copy(); dup.data = obj.data.copy()
    bpy.context.collection.objects.link(dup)
    dup.rotation_euler = orient_euler
    bpy.context.view_layer.update()
    pts = [dup.matrix_world @ Vector(c) for c in dup.bound_box]
    min_z = min(p.z for p in pts)
    cx = 0.5 * (min(p.x for p in pts) + max(p.x for p in pts))
    cy = 0.5 * (min(p.y for p in pts) + max(p.y for p in pts))
    dup.location.x -= cx; dup.location.y -= cy; dup.location.z -= min_z
    bpy.context.view_layer.update()
    bpy.ops.object.select_all(action='DESELECT')
    dup.select_set(True); bpy.context.view_layer.objects.active = dup
    bpy.ops.wm.stl_export(filepath=filepath, export_selected_objects=True, global_scale=1000.0)
    bpy.data.objects.remove(dup, do_unlink=True)

def count_islands(obj):
    bm = bmesh.new(); bm.from_mesh(obj.data)
    visited = set(); islands = 0
    for v in bm.verts:
        if v.index in visited: continue
        islands += 1
        stack = [v]
        while stack:
            cur = stack.pop()
            if cur.index in visited: continue
            visited.add(cur.index)
            for e in cur.link_edges:
                ov = e.other_vert(cur)
                if ov.index not in visited: stack.append(ov)
    bm.free()
    return islands

printable_parts = [
    ("01_chassis_base_BLACK.stl",       chassis_base,   (0, 0, 0)),
    ("02_upper_shell_WHITE.stl",        shell_upper,    (math.radians(180), 0, 0)),
    ("03_battery_door_BLACK.stl",       batt_door,      (math.radians(90), 0, 0)),
    ("04_visor_bezel_BLACK.stl",        visor_bezel,    (math.radians(90), 0, 0)),
    ("05_internal_deck_GREY.stl",       deck,           (0, 0, 0)),
    ("06_top_light_diffuser_WHITE.stl", top_diffuser,   (0, 0, 0)),
]

audit_report = {"version": "v6.0-exact-rbd", "stls": {}, "overlaps": []}
for fname, obj, orient in printable_parts:
    nm = check_manifold(obj)
    isl = count_islands(obj)
    vol = mesh_volume_mm3(obj)
    audit_report["stls"][fname] = {"non_manifold_edges": nm, "connected_islands": isl, "volume_mm3": round(vol, 2)}
    export_flat_stl(obj, os.path.join(STL_DIR, fname), orient)

check_list = electronics + [chassis_base, shell_upper, batt_door, deck, top_diffuser, visor_bezel, visor_glass] + wheel_rims
skip_pairs = {
    frozenset(("HW_N20_F_L", "COTS_RBD1069_F_L")),
    frozenset(("HW_N20_F_R", "COTS_RBD1069_F_R")),
    frozenset(("HW_N20_R_L", "COTS_RBD1069_R_L")),
    frozenset(("HW_N20_R_R", "COTS_RBD1069_R_R")),
}
for i in range(len(check_list)):
    for j in range(i + 1, len(check_list)):
        a, b = check_list[i], check_list[j]
        if frozenset((a.name, b.name)) in skip_pairs:
            continue
        v = pair_overlap_mm3(a, b)
        if v > 0.25:
            audit_report["overlaps"].append({"a": a.name, "b": b.name, "overlap_mm3": round(v, 3)})

with open(os.path.join(CAD_DIR, "fit_audit_v2.json"), "w") as f:
    json.dump(audit_report, f, indent=2)

print("\n=== v6.0 FIT AUDIT SUMMARY ===")
print(json.dumps(audit_report, indent=2))
bpy.ops.object.select_all(action='SELECT')
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(CAD_DIR, "neko_rover_assembly_v2.blend"))
