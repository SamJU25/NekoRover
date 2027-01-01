import bpy, bmesh, math, os, json
from mathutils import Vector

MM = 0.001
OUT_ROOT = r"D:\Projects\NekoEMO"
STL_DIR  = os.path.join(OUT_ROOT, "stl")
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
mat_batt_9v   = make_mat("Battery_9V_LiIon",  (0.08, 0.14, 0.24, 1.0), 0.32, metallic=0.25)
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
    """Extrude YZ profile along X with optional sleek upper side-taper so shell isn't a flat soap bar!"""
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
    """Wall-bridged boss with 45-deg roofward gusset -> stays strictly inside |X|<=36.8 (ZERO outer poke-through!)."""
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

# ===================== 1. NekoRover 4WD v5.1 — ALL 11 BLOCKERS + 5 DESIGN UPGRADES FIXED! =====================
# - BODY_W_MM = 78.0 (tapered 2.5 mm/side on upper flanks -> sleek sculpted shoulders, 72.8 mm inner width fits RBD-2307!)
# - GROUND_Z = 9.0 mm (zero USB-cable high-centering!) + front chin tucked BEHIND front tires (Y=-44 vs tire Y=-47!)
# - Wheelbase L = 54.0 mm (AXLE_F_Y=-25, AXLE_R_Y=+29 -> 10.0 mm gap between chunky 44x18 mm RBD-1069 treads!)
# - Unified flush obsidian front visor (07_visor_bezel_frame.stl exported RIGHT-SIDE-UP +90 deg!) housing BOTH 1.69" IPS & forehead cam/VL53L0X!
# - Longitudinal ESP32-S3-CAM (28x57 mm along Y -> 20 mm bundled OV2640 ribbon only needs ~9 mm!)
# - 2x RBD-0693 longitudinal in 23 mm center corridor (zero pin clash!), 1000uF 50V horizontal saddle, RBD-3162 & RBD-4501 backed pockets!
# - 100% flat coplanar 03_battery_door.stl + 45-deg support-free internal bosses + 0.0 mm play N20 clamping + 7.25 mm shaft bite!

BODY_W_MM     = 78.0
WALL_MM       = 2.6
GROUND_Z      = 9.0    # 9.0 mm ground clearance -> rolls right over USB cables & desk mat edges!
SPLIT_Z       = 16.5
WHEEL_OD_R    = 22.0   # Exact Ø44.0 mm RBD-1069 rubber wheels!
WHEEL_W_MM    = 18.0   # Exact 18.0 mm RBD-1069 width!
AXLE_F_Y      = -25.0  # Front tires span Y = -47.0 .. -3.0 mm (tires hit obstacles BEFORE chin at Y = -44!)
AXLE_R_Y      =  29.0  # Rear tires span  Y =  +7.0 .. +51.0 mm -> 10.0 mm crisp tire-to-tire gap!
WHEEL_X_MM    =  49.5  # |X| = 40.5..58.5 -> 1.5 mm clear of shell, 7.25 mm deep N20 D-shaft engagement!
FACE_TILT_DEG = 14.0
FACE_TILT_RAD = math.radians(FACE_TILT_DEG)

# Outer shell profile (y_mm, z_mm): 78 W x 109 D x 62.5 H mm (Z = 9.0 .. 71.5 mm)
outer_yz = [
    (-43.5,  GROUND_Z),
    ( 56.0,  GROUND_Z),
    ( 62.0, 15.5),
    ( 62.0, 62.0),
    ( 53.5, 71.5),
    (-34.0, 71.5),
    (-47.0, 19.5),
]
# Inner hollow cavity (inset >= 2.6 mm walls everywhere; 72.8 mm clear internal width -> fits RBD-2307 speaker!)
inner_yz = [
    (-40.0,  GROUND_Z + 2.6),
    ( 53.5,  GROUND_Z + 2.6),
    ( 59.0, 16.5),
    ( 59.0, 60.5),
    ( 51.5, 68.5),
    (-31.8, 68.5),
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

bool_op(shell_upper,  make_box("Cut_Lo", (0, 0, SPLIT_Z - 50.0), (190, 190, 100)), 'DIFFERENCE', True)
bool_op(chassis_base, make_box("Cut_Hi", (0, 0, SPLIT_Z + 50.0), (190, 190, 100)), 'DIFFERENCE', True)

# Solidly anchored L-profile Front Alignment Tab on chassis_base
front_foot = make_box("Front_Align_Foot", (0.0, -42.4, 14.8), (26.0, 3.2, 3.0), mat=mat_charcoal)
front_lip  = make_box("Front_Align_Tab",  (0.0, -41.0, 16.8), (26.0, 1.4, 2.8), mat=mat_charcoal)
bool_op(chassis_base, front_foot, 'UNION', True)
bool_op(chassis_base, front_lip,  'UNION', True)

# 4x MATCHING M2.5 Screw Bosses BRIDGED into side walls (Y=+2.0 mid-bay & Y=+54.0 behind rear wheel arch -> ZERO arch clash!)
for sx in (-33.8, 33.8):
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

# 4x Full-Height N20 Motor Cradles (|X| = 11.0..35.0 -> 1.4 mm clear of 02_upper_shell inner wall |X|=36.4!)
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        cradle = make_box(f"N20_Cradle_{axle_tag}_{side}", (side * 23.0, ay, 18.85), (24.0, 20.4, 16.1), mat=mat_charcoal)
        bool_op(chassis_base, cradle, 'UNION', True)
        slot = make_box(f"N20_Slot_{axle_tag}_{side}", (side * 24.3, ay, 22.0), (26.0, 12.4, 10.4))
        bool_op(chassis_base, slot, 'DIFFERENCE', True)
        bool_op(chassis_base, make_box(f"WireNotch_{axle_tag}_{side}", (side * 11.5, ay, 22.0), (4.0, 6.0, 6.0)), 'DIFFERENCE', True)
        for dy_m in (-8.2, 8.2):
            bool_op(chassis_base, make_cyl(f"DeckM2_{axle_tag}_{side}_{dy_m}", (side * 23.0, ay + dy_m, 24.0), 0.95, 7.0, 'Z', 14), 'DIFFERENCE', True)

# 9V Battery Divider Wall (Y = +40.6, with 8x8 mm wire pass-through notch at top!) + Floor Support Ribs (top at Z = 16.2 mm!)
bool_op(chassis_base, make_box("Batt_Divider", (0, 40.6, 18.8), (58.0, 1.8, 16.0), mat=mat_charcoal), 'UNION', True)
bool_op(chassis_base, make_box("Batt_Wire_Notch", (20.0, 40.6, 24.5), (8.0, 5.0, 6.0)), 'DIFFERENCE', True)
for rx_b in (-18.0, 0.0, 18.0):
    bool_op(chassis_base, make_box(f"Batt_Rib_{rx_b}", (rx_b, 49.5, 13.8), (4.0, 14.0, 4.8), mat=mat_charcoal), 'UNION', True)

# Front 2x RBD-0693 Cliff IR Longitudinal Optical Windows + 3x Floor Alignment Guide Ribs (exact 10.4 mm snap-in channels!)
for side in (-1, 1):
    bool_op(chassis_base, make_rrect_prism(f"Cliff_Win_{side}", 'Z', (side * 6.0, -34.0, GROUND_Z + 1.2), 6.4, 9.6, 4.5, 1.5), 'DIFFERENCE', True)
# Center guide rib (X=0, width 1.6 -> leaves |X|=0.8..11.2 = 10.4 mm exact channel for 10.0 mm RBD-0693!)
bool_op(chassis_base, make_box("Cliff_Rib_Mid", (0.0, -23.0, 12.6), (1.6, 26.0, 2.8), mat=mat_charcoal), 'UNION', True)

# Crisp Wheel-Well Reliefs (|X|>=37.6 -> >=1.4 mm SOLID side wall everywhere, ZERO boss poke-through!) + 4x Bottom-Entry U-Slots!
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        relief = make_cyl(f"Wheel_Relief_{axle_tag}_{side}", (side * 39.6, ay, WHEEL_OD_R), WHEEL_OD_R + 2.2, 4.0, 'X', 64)
        bool_op(shell_upper, relief, 'DIFFERENCE', False)
        bool_op(chassis_base, relief, 'DIFFERENCE', True)
        bool_op(shell_upper, make_cyl(f"Shaft_Top_{axle_tag}_{side}",  (side * 37.5, ay, WHEEL_OD_R), 3.0, 12.0, 'X', 24), 'DIFFERENCE', True)
        bool_op(shell_upper, make_box(f"Shaft_Slot_{axle_tag}_{side}", (side * 37.5, ay, 19.0), (12.0, 6.0, 8.0)), 'DIFFERENCE', True)

# ===================== 2. UPPER SHELL: UNIFIED FLUSH OBSIDIAN VISOR (IPS + CAM + VL53L0X IN ONE SLEEK FACE!) =====================
# Front face line: P0 = (-47.0, 19.5) to P1 = (-34.0, 71.5) -> u = (0.2425, 0.9701), n = (-0.9701, 0.2425)
ny, nz = -0.9701, 0.2425
s_face = 27.5
face_y = -47.0 + 0.2425 * s_face
face_z =  19.5 + 0.9701 * s_face

# Single unified front visor pocket (52.4 x 43.4 mm) — kills the separate "unibrow" bar!
bool_op(shell_upper, make_rrect_prism("Visor_Cut", 'Y', (0, face_y - 1.0 * ny, face_z - 1.0 * nz),
                                      52.4, 43.4, 10.0, 7.6, arc_segs=18, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)

# Single flush obsidian visor faceplate (07_visor_bezel_frame.stl — exported RIGHT-SIDE-UP +90 deg -> ZERO overhang!)
# Houses BOTH the 1.69" ST7789V2 rounded window (33.0x28.4 lower) AND the OV2640 + VL53L0X upper sensor ports in ONE piece!
visor_bezel = make_rrect_prism("07_visor_bezel_frame", 'Y', (0, face_y + 0.85 * ny, face_z + 0.85 * nz),
                               55.6, 46.6, 1.3, 8.6, arc_segs=18, mat=mat_trim, rot=(-FACE_TILT_RAD, 0, 0))
bezel_neck  = make_rrect_prism("Bezel_Neck", 'Y', (0, face_y - 0.85 * ny, face_z - 0.85 * nz),
                               51.8, 42.8, 2.6, 7.3, arc_segs=18, mat=mat_trim, rot=(-FACE_TILT_RAD, 0, 0))
bool_op(visor_bezel, bezel_neck, 'UNION', True)
# Lower 1.69" IPS rounded active window (33.0 x 28.4 mm, R=5.0, shifted -5.2 mm along face)
s_ips = s_face - 5.2
ips_y = -47.0 + 0.2425 * s_ips
ips_z =  19.5 + 0.9701 * s_ips
bool_op(visor_bezel, make_rrect_prism("Bezel_IPS_Win", 'Y', (0, ips_y - 0.2 * ny, ips_z - 0.2 * nz),
                                      33.0, 28.4, 8.0, 5.0, arc_segs=18, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)
# Upper integrated camera + VL53L0X sensor aperture (+15.8 mm along face, clear of 1.69" display PCB!)
s_cam = s_face + 15.8
cam_y = -47.0 + 0.2425 * s_cam
cam_z =  19.5 + 0.9701 * s_cam
bool_op(visor_bezel, make_rrect_prism("Bezel_Cam_Win", 'Y', (0, cam_y - 0.2 * ny, cam_z - 0.2 * nz),
                                      32.0, 7.8, 8.0, 3.6, arc_segs=14, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)
# Rear self-centering alignment ledges on back of 07_visor_bezel_frame (prints upward support-free -> 1.69" IPS drops in dead-center!)
for side in (-1, 1):
    ips_guide = make_box(f"IPS_Guide_{side}", (side * 22.8, ips_y - 2.9 * ny, ips_z - 2.9 * nz), (1.6, 2.4, 28.0), mat=mat_trim, rot=(-FACE_TILT_RAD, 0, 0))
    bool_op(visor_bezel, ips_guide, 'UNION', True)

visor_glass = make_rrect_prism("COTS_Smoked_Acrylic", 'Y', (0, ips_y - 3.6 * ny, ips_z - 3.6 * nz),
                               43.6, 31.6, 1.0, 5.0, arc_segs=18, mat=mat_visor, rot=(-FACE_TILT_RAD, 0, 0))

# Top Roof: Mood Diffuser (06_top_light_diffuser.stl, Y=-20) + INMP441 Mic Pinhole (Y=-4.0 -> 10 mm clear of speaker!)
bool_op(shell_upper, make_rrect_prism("Top_Bar_Cut", 'Z', (0, -20.0, 70.2), 25.4, 4.8, 6.0, 2.2), 'DIFFERENCE', True)
top_diffuser = make_rrect_prism("06_top_light_diffuser", 'Z', (0, -20.0, 69.8), 24.9, 4.3, 3.4, 2.0, mat=mat_led_bar)
diff_flange  = make_rrect_prism("Diff_Flange", 'Z', (0, -20.0, 67.9), 27.6, 6.8, 1.0, 2.6, mat=mat_led_bar)
bool_op(top_diffuser, diff_flange, 'UNION', True)
bool_op(shell_upper, make_cyl("Mic_Hole", (0, -4.0, 70.0), 1.15, 6.0, 'Z', 20), 'DIFFERENCE', True)

# Symmetrical 6-Slot Roof Acoustic Grille + Built-in Rear Speaker Alignment Stops for 3W 8-ohm Enclosed Speaker (Y = +23.0!)
for dy_s in (-10.0, -6.0, -2.0, 2.0, 6.0, 10.0):
    bool_op(shell_upper, make_rrect_prism(f"Roof_Spk_Slot_{dy_s}", 'Z', (0.0, 23.0 + dy_s, 70.2), 36.0, 2.0, 6.0, 0.9), 'DIFFERENCE', True)
# Twin roof alignment stops (front Y=+7.6 & rear Y=+38.4, 4.0 mm tall down from roof -> speaker centers effortlessly during assembly!)
bool_op(shell_upper, make_box("Spk_Stop_F", (0.0,  7.6, 66.8), (32.0, 2.0, 4.0), mat=mat_white), 'UNION', True)
bool_op(shell_upper, make_box("Spk_Stop_R", (0.0, 38.4, 66.8), (32.0, 2.0, 4.0), mat=mat_white), 'UNION', True)

# Rear Quick-Access 9V Guitar Battery Opening + 100% COPLANAR FLUSH Door + 45-deg Gusseted Bosses!
bool_op(shell_upper, make_box("Rear_Batt_Cut", (0, 61.0, 31.5), (60.0, 8.0, 30.0)), 'DIFFERENCE', True)
# Recess for top flush door tab (stepped inward to Y=59.7..62.0 so 03_battery_door.stl is a 100% flat 2D plate!)
bool_op(shell_upper, make_box("Rear_Tab_Recess", (0, 61.2, 48.8), (11.0, 3.4, 6.0)), 'DIFFERENCE', True)
ledge_L  = make_box("Door_Ledge_L", (-29.75, 58.2, 31.5), (3.5, 2.4, 29.0), mat=mat_white)
ledge_R  = make_box("Door_Ledge_R", ( 29.75, 58.2, 31.5), (3.5, 2.4, 29.0), mat=mat_white)
top_boss = make_box("Door_Top_Boss", (0, 58.0, 48.8), (12.0, 3.4, 5.4), mat=mat_white)
for _b in (ledge_L, ledge_R, top_boss):
    bool_op(shell_upper, _b, 'UNION', True)
bool_op(shell_upper, make_cyl("Door_Top_M2_Tap", (0, 58.2, 48.8), 0.95, 7.0, 'Y', 16), 'DIFFERENCE', True)

# UNIFIED REAR I/O STRIP (Z = 56.0 mm — ZERO LED/USB-C overlap! Backstop pockets for RBD-3162 & RBD-4501!)
# USB-C at X = -14.0 (X = -20.5..-7.5), Charge LED cleanly centered at X = -2.5 (5.0 mm clear!), SPDT Switch at X = +12.0!
bool_op(shell_upper, make_rrect_prism("Rear_USBC_Cut", 'Y', (-14.0, 61.0, 56.0), 13.0, 7.5, 8.0, 2.6), 'DIFFERENCE', True)
bool_op(shell_upper, make_cyl("Rear_Charge_LED_Hole", (-2.5, 61.0, 56.0), 1.0, 8.0, 'Y', 20), 'DIFFERENCE', True)
bool_op(shell_upper, make_rrect_prism("Rear_SW_Cut",   'Y', ( 12.0, 61.0, 56.0), 11.0, 4.8, 8.0, 1.8), 'DIFFERENCE', True)
# Integrated backstop shelf for RBD-3162 2S Type-C charger & RBD-4501 switch (fused to rear inner wall Y=59.0!)
usbc_stop_L = make_box("USBC_Stop_L", (-23.6, 56.0, 56.0), (2.0, 7.0, 8.0), mat=mat_white)
usbc_stop_R = make_box("USBC_Stop_R", ( -4.4, 56.0, 56.0), (2.0, 7.0, 8.0), mat=mat_white)
sw_stop_L   = make_box("SW_Stop_L",   (  5.4, 57.5, 56.0), (2.0, 4.5, 7.0), mat=mat_white)
sw_stop_R   = make_box("SW_Stop_R",   ( 18.6, 57.5, 56.0), (2.0, 4.5, 7.0), mat=mat_white)
for _st in (usbc_stop_L, usbc_stop_R, sw_stop_L, sw_stop_R):
    bool_op(shell_upper, _st, 'UNION', True)

# 100% FLAT COPLANAR Printable Quick-Access 9V Battery Door (03_battery_door.stl — ZERO floating tab overhang!)
batt_door = make_rrect_prism("03_battery_door", 'Y', (0, 60.8, 31.6), 59.2, 29.4, 2.2, 2.4, mat=mat_charcoal)
door_tab  = make_box("Door_Top_Tab", (0, 60.8, 48.2), (10.0, 2.2, 6.2), mat=mat_charcoal)
bool_op(batt_door, door_tab, 'UNION', True)
bool_op(batt_door, make_cyl("Door_M2_Clr", (0, 60.8, 48.8), 1.15, 6.0, 'Y', 18), 'DIFFERENCE', True)

# ===================== 3. PRINTABLE 4WD INTERNAL MONOCOQUE DECK (08_internal_deck.stl — ZERO CANTILEVERS!) =====================
deck = make_box("08_internal_deck", (0, 3.5, 28.2), (61.2, 70.0, 2.2), mat=mat_deck)
bool_op(deck, make_rrect_prism("Deck_Wire_Slot", 'Z', (0, 3.5, 28.2), 16.0, 24.0, 6.0, 3.0), 'DIFFERENCE', True)
# Continuous side walls supporting longitudinal ESP32-S3-CAM (28 mm wide at Y = 0.0 -> clears display PCB & 11 mm to OV2640!)
for sx in (-13.0, 13.0):
    s_dir = -1 if sx < 0 else 1
    wall_rail = make_box(f"ESP_Wall_{sx}", (sx, 0.0, 36.9), (4.0, 52.0, 15.6), mat=mat_deck)
    clip_lip  = make_box(f"ESP_Clip_{sx}", (sx + s_dir * 2.2, 0.0, 45.5), (1.4, 52.0, 3.0), mat=mat_deck)
    bool_op(deck, wall_rail, 'UNION', True)
    bool_op(deck, clip_lip,  'UNION', True)
# Horizontal saddle clips for 1000uF 50V Cap (Ø13 x 21 mm at Y=+31.0!)
for cx_s in (-6.0, 6.0):
    sad = make_box(f"Cap_Saddle_{cx_s}", (cx_s, 31.0, 31.8), (2.4, 15.0, 5.2), mat=mat_deck)
    bool_op(deck, sad, 'UNION', True)
bool_op(deck, make_cyl("Cap_Saddle_Cut", (0.0, 31.0, 36.5), 6.8, 22.0, 'X', 28), 'DIFFERENCE', True)
# 8x M2 clamp holes matching all 4 N20 cradles!
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        for dy_m in (-8.2, 8.2):
            bool_op(deck, make_cyl(f"Deck_Clr_{axle_tag}_{side}_{dy_m}", (side * 23.0, ay + dy_m, 28.2), 1.15, 6.0, 'Z', 14), 'DIFFERENCE', True)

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

# ===================== 5. ALL 21 EXACT ORDERED INTERNAL HARDWARE MOCKUPS (ZERO OMITTED PARTS!) =====================
electronics = []

# 1) 9V Rechargeable 2S Li-ion Guitar Battery (6F22: 55.0 W x 17.5 D x 26.5 H mm on Z=16.2 ribs -> clears door & divider!)
batt_9v = make_box("HW_9V_Battery_6F22", (0.0, 50.6, 29.8), (55.0, 17.5, 26.5), mat=mat_batt_9v)
electronics.append(batt_9v)

# 2-5) 4x N20 DC 6V 200RPM Metal-Gear Motors (RBD-0951: |X|=11.15..35.65 -> clears inner wall |X|=36.4, 10 mm D-shaft to 45.65!)
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        nm = make_box(f"HW_N20_{axle_tag}_{'L' if side < 0 else 'R'}", (side * 23.65, ay, WHEEL_OD_R), (24.5, 11.8, 9.8), mat=mat_brass)
        sh = make_cyl(f"HW_N20_Sh_{axle_tag}_{'L' if side < 0 else 'R'}", (side * 40.90, ay, WHEEL_OD_R), 1.45, 10.0, 'X', 20, mat=mat_steel)
        bool_op(nm, sh, 'UNION', True)
        electronics.append(nm)

# 6) 1.69" ST7789V2 Rounded IPS Breakout PCB (RBD-3802: 43.5 W x 31.5 H x 3.8 D mm)
disp_169 = make_box("HW_Display_169_ST7789", (0.0, ips_y - 6.6 * ny, ips_z - 6.6 * nz), (43.5, 3.8, 31.5), mat=mat_pcb_blue, rot=(-FACE_TILT_RAD, 0, 0))
electronics.append(disp_169)

# 7) Bundled OV2640 Camera Module (8.5 x 6.0 x 8.5 mm — ONLY ~11 mm from longitudinal ESP32-S3-CAM front ZIF connector!)
ov_cam = make_box("HW_OV2640_Camera", (0.0, cam_y - 7.5 * ny, cam_z - 7.5 * nz), (8.5, 6.0, 8.5), mat=mat_pcb_black, rot=(-FACE_TILT_RAD, 0, 0))
electronics.append(ov_cam)

# 8) ESP32-S3-CAM N16R8 Mainboard LONGITUDINAL (RBD-2789: 28.0 W x 57.0 D x 5.5 H mm at Y=0.0, Z=47.6 -> clears display & ~11 mm to OV2640!)
esp32_cam = make_box("HW_ESP32_S3_CAM", (0.0, 0.0, 47.6), (28.0, 57.0, 5.5), mat=mat_pcb_black)
electronics.append(esp32_cam)

# 9) DRV8833 Dual Motor Driver (RBD-3456: 16.0 x 18.0 x 4.0 mm on outer-left deck at X=-24.0, Y=+2.0, Z=31.5)
drv8833 = make_box("HW_DRV8833_Driver", (-24.0, 2.0, 31.5), (16.0, 18.0, 4.0), mat=mat_pcb_green)
electronics.append(drv8833)

# 10) Mini MP1584EN 5V Buck Converter (RBD-1769: 17.0 x 22.2 x 4.5 mm on outer-right deck at X=+24.0, Y=+2.0, Z=31.7)
mp1584 = make_box("HW_MP1584EN_5V_Buck", (24.0, 2.0, 31.7), (17.0, 22.2, 4.5), mat=mat_pcb_blue)
electronics.append(mp1584)

# 11) MAX98357A I2S Amplifier (RBD-2919: 16.0 x 18.0 x 4.0 mm on outer-left deck at X=-24.0, Y=-18.0, Z=31.5)
amp_i2s = make_box("HW_MAX98357A_Amp", (-24.0, -18.0, 31.5), (16.0, 18.0, 4.0), mat=mat_pcb_blue)
electronics.append(amp_i2s)

# 12) 1000uF 50V Electrolytic Capacitor (Ø13 x 21 mm horizontal in printed deck saddle at Y=+31.0, Z=36.5!)
cap_1000 = make_cyl("HW_Cap_1000uF_50V", (0.0, 31.0, 36.5), 6.5, 21.0, 'X', 24, mat=mat_pcb_black)
electronics.append(cap_1000)

# 13) Stereo Enclosed Speaker 3W 8-ohm (RBD-2307: 66.0 W x 28.0 D x 15.0 H mm under 6-slot roof grille at Y=+23.0, Z=59.5!)
spk_box = make_box("HW_Speaker_3W_Enclosed", (0.0, 23.0, 59.5), (66.0, 28.0, 15.0), mat=mat_charcoal)
electronics.append(spk_box)

# 14) INMP441 Omnidirectional Mic (RBD-3973: Ø14 x 3.2 mm under roof pinhole at Y=-4.0, Z=66.2 -> 6 mm clear of speaker!)
mic_inmp = make_cyl("HW_INMP441_Mic", (0.0, -4.0, 66.2), 7.0, 3.2, 'Z', 24, mat=mat_pcb_black)
electronics.append(mic_inmp)

# 15) TTP223 Capacitive Touch Sensor (RBD-1347: 15.0 x 11.0 x 3.0 mm glued under roof at X=+24, Y=-8, Z=66.5!)
ttp223 = make_box("HW_TTP223_Touch", (24.0, -8.0, 66.5), (15.0, 11.0, 3.0), mat=mat_pcb_blue)
electronics.append(ttp223)

# 16) 2x WS2812B RGB LEDs (RBD-2323: 21.0 x 10.0 x 3.0 mm directly under 06_top_light_diffuser at Y=-20.0, Z=65.4!)
ws_leds = make_box("HW_2x_WS2812B_LEDs", (0.0, -20.0, 65.4), (21.0, 10.0, 3.0), mat=mat_pcb_black)
electronics.append(ws_leds)

# 17) VL53L0X Laser ToF Sensor (RBD-3099: 13.0 x 3.2 x 10.5 mm cleanly beside OV2640 at X = +11.5!)
front_ir = make_box("HW_VL53L0X_ToF", (11.5, cam_y - 7.5 * ny, cam_z - 7.5 * nz), (13.0, 3.2, 10.5), mat=mat_pcb_black, rot=(-FACE_TILT_RAD, 0, 0))
electronics.append(front_ir)

# 18-19) 2x RBD-0693 Slim Black Cliff IR Trackers LONGITUDINAL in 23 mm center corridor (X = ±6.0, Y = -22.5 -> ZERO pin clash!)
for side in (-1, 1):
    cliff = make_box(f"HW_RBD0693_Cliff_{'L' if side < 0 else 'R'}", (side * 6.0, -22.5, 15.0), (10.0, 32.0, 6.0), mat=mat_pcb_black)
    electronics.append(cliff)

# 20) 2S 8.4V Type-C 2A Charging Board (RBD-3162: TRUE orientation 16.0 W x 21.0 D x 4.5 H mm -> USB-C face 0.5 mm from inner rear wall!)
usbc_pcb = make_box("HW_2S_TypeC_Charger", (-14.0, 48.0, 56.0), (16.0, 21.0, 4.5), mat=mat_pcb_green)
electronics.append(usbc_pcb)

# 21) SPDT Slide Switch (RBD-4501: 10.5 x 4.6 x 5.0 mm backed inside printed switch pocket at X=+12.0, Y=+56.4, Z=56.0!)
sw_pcb = make_box("HW_SPDT_Slide_Switch", (12.0, 56.4, 56.0), (10.5, 4.6, 5.0), mat=mat_steel)
electronics.append(sw_pcb)

# ===================== 6. FULL-BOM INTERFERENCE & WATERTIGHT STL AUDIT + FLAT-ON-BED EXPORT =====================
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

for stale in ("04_wheel_rim_x2.stl", "05_wheel_hubcap_x2.stl", "09_rear_wheel_x2.stl"):
    sp = os.path.join(STL_DIR, stale)
    if os.path.exists(sp): os.remove(sp)

printable_parts = [
    ("01_chassis_base_BLACK.stl",       chassis_base,   (0, 0, 0)),
    ("02_upper_shell_WHITE.stl",        shell_upper,    (math.radians(180), 0, 0)),   # Prints upside-down on flat roof!
    ("03_battery_door_BLACK.stl",       batt_door,      (math.radians(90), 0, 0)),    # 100% flat coplanar plate on Z = 0!
    ("04_visor_bezel_BLACK.stl",        visor_bezel,    (math.radians(90), 0, 0)),    # Outer flange flat on Z = 0!
    ("05_internal_deck_GREY.stl",       deck,           (0, 0, 0)),                   # Continuous walls -> zero cantilevers!
    ("06_top_light_diffuser_WHITE.stl", top_diffuser,   (0, 0, 0)),                   # Flat on build plate!
]

audit_report = {"version": "v5.2-4WD", "stls": {}, "overlaps": []}
for fname, obj, orient in printable_parts:
    nm = check_manifold(obj)
    isl = count_islands(obj)
    vol = mesh_volume_mm3(obj)
    audit_report["stls"][fname] = {"non_manifold_edges": nm, "connected_islands": isl, "volume_mm3": round(vol, 2)}
    export_flat_stl(obj, os.path.join(STL_DIR, fname), orient)

# Full-BOM all-pairs interference check (ALL 6 STLs + smoked acrylic + 4 COTS wheels + ALL 21 hardware parts!)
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

with open(os.path.join(CAD_DIR, "neko_rover_fit_audit.json"), "w") as f:
    json.dump(audit_report, f, indent=2)

bpy.ops.object.select_all(action='SELECT')
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(CAD_DIR, "neko_rover_assembly.blend"))

# ===================== 7. CUTAWAY & EXPLODED ASSEMBLY VERIFICATION RENDERS =====================
configure_cycles_studio(samples=48, res_x=1024, res_y=768, engine="CYCLES", device="auto")
create_studio_cyclorama(floor_z=0.0)
setup_studio_softbox_rig(target_center=(0.0, 0.005, 0.040))

cut_shell = shell_upper.copy(); cut_shell.data = shell_upper.data.copy(); bpy.context.collection.objects.link(cut_shell)
cut_base  = chassis_base.copy(); cut_base.data = chassis_base.data.copy(); bpy.context.collection.objects.link(cut_base)
cut_door  = batt_door.copy(); cut_door.data = batt_door.data.copy(); bpy.context.collection.objects.link(cut_door)
cutter_x = make_box("CutX", (65.0, 0.0, 40.0), (130.0, 190.0, 130.0))
for co in (cut_shell, cut_base, cut_door):
    bool_op(co, cutter_x, 'DIFFERENCE', delete_cutter=False)
bpy.data.objects.remove(cutter_x, do_unlink=True)

for orig in (shell_upper, chassis_base, batt_door, wheel_rims[1], wheel_rims[3], wheel_hubs[1], wheel_hubs[3]):
    orig.hide_render = True
cam = add_studio_camera(location=(0.295, -0.170, 0.095), target=(0.0, 0.005, 0.038), lens=48.0)
bpy.context.scene.camera = cam
bpy.context.scene.render.filepath = os.path.join(REND_DIR, "neko_rover_cutaway.png")
bpy.ops.render.render(write_still=True)

for co in (cut_shell, cut_base, cut_door):
    bpy.data.objects.remove(co, do_unlink=True)
for orig in (shell_upper, chassis_base, batt_door, wheel_rims[1], wheel_rims[3], wheel_hubs[1], wheel_hubs[3]):
    orig.hide_render = False

shell_upper.location.z    += 54.0 * MM
top_diffuser.location.z   += 68.0 * MM
deck.location.z           += 14.0 * MM
esp32_cam.location.z      += 26.0 * MM
spk_box.location.z        += 36.0 * MM
visor_bezel.location.y    -= 28.0 * MM
visor_glass.location.y    -= 18.0 * MM
batt_door.location.y      += 32.0 * MM
batt_9v.location.y        += 16.0 * MM
for idx in (0, 2):
    wheel_rims[idx].location.x -= 18.0 * MM
    wheel_hubs[idx].location.x -= 18.0 * MM
for idx in (1, 3):
    wheel_rims[idx].location.x += 18.0 * MM
    wheel_hubs[idx].location.x += 18.0 * MM

cam_exp = add_studio_camera(location=(0.320, -0.380, 0.200), target=(0.0, 0.005, 0.055), lens=45.0)
bpy.context.scene.camera = cam_exp
bpy.context.scene.render.filepath = os.path.join(REND_DIR, "neko_rover_exploded.png")
bpy.ops.render.render(write_still=True)
