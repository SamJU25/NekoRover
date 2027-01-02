import bpy, bmesh, math, os, random, json
from mathutils import Matrix, Vector

# NekoRover 4WD v6.0 — Studio Showcase Builder
# - Exact RoboticsBD v6.0 dimensions (84.0 x 109.0 x 74.5 mm, 123 mm tire-to-tire)
# - Real internal chassis/deck appended directly from cad/neko_rover_assembly.blend
# - All 23 internal hardware components dressed in clean studio PBR multi-material meshes
# - Flat-hierarchy glTF export with smooth 2.4s `Explode` animation for index.html showcase
# - Keeps exact mesh names required by simulator.html (Eye_Arc_*, Top_Bar_Diffuser, Wheel_*_F_1...)

MM = 0.001
BASE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__))) if "__file__" in globals() else r"D:\Projects\NekoRover"
CAD_DIR  = os.path.join(BASE_DIR, "cad")
OUT_DIR  = os.path.join(BASE_DIR, "renders")
ASM_BLEND = os.path.join(CAD_DIR, "neko_rover_assembly.blend")
os.makedirs(CAD_DIR, exist_ok=True)
os.makedirs(OUT_DIR, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)

# ===================== PROCEDURAL SEAMLESS NORMAL MAPS (PACKED INTO .GLB) =====================
def make_seamless_normal_img(name, size=256, grain_amp=0.35, seed=42):
    rng = random.Random(seed)
    h = [[grain_amp * (rng.random() - 0.5) for _ in range(size)] for _ in range(size)]
    hb = [[0.0] * size for _ in range(size)]
    for y in range(size):
        ym, yp = (y - 1) % size, (y + 1) % size
        for x in range(size):
            xm, xp = (x - 1) % size, (x + 1) % size
            hb[y][x] = h[y][x] * 0.40 + (h[y][xm] + h[y][xp] + h[ym][x] + h[yp][x]) * 0.15
    img = bpy.data.images.new(name, width=size, height=size, alpha=False)
    img.colorspace_settings.name = 'Non-Color'
    pixels = [0.0] * (size * size * 4)
    idx = 0
    for y in range(size):
        ym, yp = (y - 1) % size, (y + 1) % size
        for x in range(size):
            xm, xp = (x - 1) % size, (x + 1) % size
            dx = (hb[y][xp] - hb[y][xm]) * 1.4
            dy = (hb[yp][x] - hb[ym][x]) * 1.4
            nx, ny, nz = -dx, -dy, 1.0
            inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
            pixels[idx]     = 0.5 + 0.5 * nx * inv
            pixels[idx + 1] = 0.5 + 0.5 * ny * inv
            pixels[idx + 2] = 0.5 + 0.5 * nz * inv
            pixels[idx + 3] = 1.0
            idx += 4
    img.pixels.foreach_set(pixels)
    img.pack()
    return img

tex_pla_normal    = make_seamless_normal_img("PLA_Matte_Normal",    size=256, grain_amp=0.24, seed=11)
tex_rubber_normal = make_seamless_normal_img("Rubber_Grain_Normal", size=256, grain_amp=0.75, seed=29)

# ===================== STUDIO PBR MATERIALS =====================
def make_pbr_mat(name, rgba, rough=0.35, metallic=0.0, coat=0.0, emission=None, em_str=0.0,
                 spec=0.5, normal_img=None, norm_str=0.14):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.inputs["Base Color"].default_value = rgba
    bsdf.inputs["Roughness"].default_value = rough
    bsdf.inputs["Metallic"].default_value = metallic
    if "Specular IOR Level" in bsdf.inputs:
        bsdf.inputs["Specular IOR Level"].default_value = spec
    if "Coat Weight" in bsdf.inputs:
        bsdf.inputs["Coat Weight"].default_value = coat
    if emission is not None:
        bsdf.inputs["Emission Color"].default_value = emission
        bsdf.inputs["Emission Strength"].default_value = em_str
    if normal_img is not None:
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.image = normal_img
        nmap = nt.nodes.new("ShaderNodeNormalMap")
        nmap.inputs["Strength"].default_value = norm_str
        nt.links.new(tex.outputs["Color"], nmap.inputs["Color"])
        nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    return m

# Exterior shell materials (Matte_Pure_White is reserved EXCLUSIVELY for the upper shell X-ray toggle!)
mat_white       = make_pbr_mat("Matte_Pure_White",      (0.68, 0.68, 0.67, 1.0), rough=0.72, spec=0.16, normal_img=tex_pla_normal,    norm_str=0.12)
mat_charcoal    = make_pbr_mat("Matte_Charcoal",        (0.032, 0.034, 0.038, 1.0), rough=0.58, spec=0.24, normal_img=tex_pla_normal, norm_str=0.12)
mat_bezel_pla   = make_pbr_mat("Matte_Black_PLA",       (0.026, 0.028, 0.032, 1.0), rough=0.56, spec=0.24, normal_img=tex_pla_normal, norm_str=0.12)
mat_rim_white   = make_pbr_mat("Rim_Satin_White",       (0.78, 0.78, 0.79, 1.0), rough=0.46, spec=0.28)
mat_tire        = make_pbr_mat("Satin_Rubber_Tire",     (0.020, 0.021, 0.023, 1.0), rough=0.76, spec=0.16, normal_img=tex_rubber_normal, norm_str=0.38)
mat_visor       = make_pbr_mat("Obsidian_Visor",        (0.002, 0.0025, 0.004, 1.0), rough=0.10, coat=0.25, spec=0.20)
mat_sensor_dark = make_pbr_mat("Sensor_Chamber_Black",  (0.008, 0.009, 0.011, 1.0), rough=0.68, spec=0.14)
mat_trim        = make_pbr_mat("Anodized_Dark",         (0.022, 0.024, 0.028, 1.0), rough=0.36, coat=0.08, spec=0.32)
mat_steel       = make_pbr_mat("Brushed_Steel",         (0.62, 0.65, 0.68, 1.0), rough=0.26, metallic=0.90)
mat_gold        = make_pbr_mat("USB_Gold_Pins",         (0.85, 0.66, 0.22, 1.0), rough=0.22, metallic=0.94)
mat_lens_blue   = make_pbr_mat("Camera_AR_Glass",       (0.02, 0.06, 0.14, 1.0), rough=0.05, coat=0.45, spec=0.80)
mat_cyan        = make_pbr_mat("IPS_Cyan_Glow",         (0.10, 0.88, 1.0, 1.0),  rough=0.05, emission=(0.12, 0.88, 1.0, 1.0), em_str=4.2)
mat_led_bar     = make_pbr_mat("Status_White_Diffuser", (0.86, 0.86, 0.85, 1.0), rough=0.42, spec=0.22, emission=(0.96, 0.97, 0.98, 1.0), em_str=0.45)
mat_chg_led     = make_pbr_mat("Charge_LED_Green",      (0.10, 1.0, 0.35, 1.0),  rough=0.08, emission=(0.10, 1.0, 0.35, 1.0), em_str=5.5)

# Internal hardware materials (muted industrial-design palette so internals look like an Apple/Teenage Eng teardown)
mat_deck        = make_pbr_mat("Deck_Slate",      (0.14, 0.155, 0.18, 1.0),  rough=0.56, spec=0.22, normal_img=tex_pla_normal, norm_str=0.10)
mat_pcb_black   = make_pbr_mat("PCB_Matte_Black", (0.035, 0.040, 0.048, 1.0), rough=0.42, spec=0.35)
mat_pcb_green   = make_pbr_mat("PCB_Emerald",     (0.025, 0.28, 0.13, 1.0),  rough=0.38, spec=0.40)
mat_pcb_blue    = make_pbr_mat("PCB_Royal_Blue",  (0.035, 0.17, 0.44, 1.0),  rough=0.38, spec=0.40)
mat_ic_epoxy    = make_pbr_mat("IC_Epoxy",        (0.018, 0.019, 0.022, 1.0), rough=0.46, spec=0.30)
mat_brass       = make_pbr_mat("N20_Brass",       (0.74, 0.56, 0.20, 1.0),   rough=0.28, metallic=0.90)
mat_lipo_foil   = make_pbr_mat("LiPo_Foil",       (0.68, 0.71, 0.75, 1.0),   rough=0.28, metallic=0.88)
mat_kapton      = make_pbr_mat("Kapton_Amber",    (0.72, 0.44, 0.06, 1.0),   rough=0.28, coat=0.35, spec=0.55)
mat_spk_body    = make_pbr_mat("Speaker_ABS",     (0.045, 0.048, 0.055, 1.0), rough=0.52, spec=0.25)
mat_spk_cone    = make_pbr_mat("Speaker_Cone",    (0.11, 0.115, 0.125, 1.0), rough=0.72, spec=0.14)
mat_cap_sleeve  = make_pbr_mat("Cap_Navy_Sleeve", (0.03, 0.06, 0.12, 1.0),   rough=0.24, coat=0.25, spec=0.45)
mat_cap_stripe  = make_pbr_mat("Cap_Stripe",      (0.76, 0.78, 0.80, 1.0),   rough=0.34, spec=0.35)
mat_ir_rx       = make_pbr_mat("IR_Blue_Diode",   (0.10, 0.24, 0.58, 1.0),   rough=0.12, coat=0.45)
mat_ir_tx       = make_pbr_mat("IR_Clear_Diode",  (0.72, 0.78, 0.85, 1.0),   rough=0.10, coat=0.55)
mat_led_pkg     = make_pbr_mat("LED_5050_White",  (0.88, 0.89, 0.90, 1.0),   rough=0.30, spec=0.35)
mat_wire_red    = make_pbr_mat("Wire_Red",        (0.58, 0.06, 0.06, 1.0),   rough=0.55)
mat_wire_blk    = make_pbr_mat("Wire_Black",      (0.02, 0.02, 0.022, 1.0),  rough=0.55)
mat_tft_back    = make_pbr_mat("TFT_Backplate",   (0.58, 0.62, 0.66, 1.0),   rough=0.34, metallic=0.82)

# ===================== GEOMETRY HELPERS =====================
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
    o = bpy.context.active_object; o.name = name
    o.scale = tuple(v * MM for v in size_mm)
    bpy.ops.object.transform_apply(scale=True)
    if bevel_mm > 0:
        bev = o.modifiers.new("Bev", "BEVEL")
        bev.width = bevel_mm * MM
        bev.segments = 2
        bev.use_clamp_overlap = True
        bpy.ops.object.modifier_apply(modifier="Bev")
    if mat: assign_mat(o, mat)
    return o

def make_cyl(name, loc_mm, r_mm, d_mm, axis='Z', segs=32, mat=None, rot=None):
    if rot is None:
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

def make_profile_extrude_x(name, pts_yz, width_x_mm, bevel_mm=4.2, mat=None, taper_top_mm=2.4):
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

def make_phillips_screw(name, loc_mm, head_r_mm=1.8, head_h_mm=0.9, axis='Y', sign=1):
    sc = make_cyl(name, loc_mm, head_r_mm, head_h_mm, axis, 28, mat=mat_steel)
    bev = sc.modifiers.new("ScrewBevel", "BEVEL")
    bev.width = 0.25 * MM; bev.segments = 2; bev.use_clamp_overlap = True
    bpy.ops.object.select_all(action='DESELECT'); sc.select_set(True); bpy.context.view_layer.objects.active = sc
    bpy.ops.object.modifier_apply(modifier="ScrewBevel")
    sx, sy, sz = loc_mm
    slot_w, slot_l, slot_d = head_r_mm * 0.28, head_r_mm * 1.22, head_h_mm * 0.45
    if axis == 'Y':
        s1 = make_box(name + "_s1", (sx, sy + sign * (head_h_mm * 0.5), sz), (slot_l, slot_d * 2.0, slot_w))
        s2 = make_box(name + "_s2", (sx, sy + sign * (head_h_mm * 0.52), sz), (slot_w, slot_d * 2.0, slot_l))
    else:
        s1 = make_box(name + "_s1", (sx, sy, sz + sign * (head_h_mm * 0.5)), (slot_l, slot_w, slot_d * 2.0))
        s2 = make_box(name + "_s2", (sx, sy, sz + sign * (head_h_mm * 0.52)), (slot_w, slot_l, slot_d * 2.0))
    bool_op(s1, s2, 'UNION', True)
    bool_op(sc, s1, 'DIFFERENCE', True)
    apply_sharp_flats(sc, angle_deg=32.0)
    return sc

def join_parts(name, objs, angle_deg=32.0):
    """Joins multiple styled sub-meshes into a single multi-material object preserving exact world coords."""
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.join()
    out = bpy.context.active_object
    out.name = name
    apply_sharp_flats(out, angle_deg=angle_deg)
    return out

def append_from_assembly(obj_name, new_name, mat):
    with bpy.data.libraries.load(ASM_BLEND, link=False) as (data_from, data_to):
        if obj_name not in data_from.objects:
            raise RuntimeError(f"Missing '{obj_name}' in {ASM_BLEND}")
        data_to.objects = [obj_name]
    obj = data_to.objects[0]
    bpy.context.collection.objects.link(obj)
    obj.name = new_name
    assign_mat(obj, mat)
    shade_smooth(obj)
    apply_sharp_flats(obj, angle_deg=30.0)
    return obj

# ===================== 1. EXACT v6.0 BODY PARAMETERS =====================
BODY_W_MM  = 84.0
WALL_MM    = 2.6
GROUND_Z   = 9.0
SPLIT_Z    = 16.5
ROOF_Z     = 74.5
ROOF_IN_Z  = 71.5
WHEEL_OD_R = 22.0
WHEEL_W_MM = 18.0
AXLE_F_Y   = -25.0
AXLE_R_Y   =  29.0
WHEEL_X_MM =  52.5

# Exact tilted front face plane (from build_printable_stls.py)
dx_f = (-34.0) - (-47.0)
dz_f = ROOF_Z - 19.5
len_f = math.hypot(dx_f, dz_f)
uy_f, uz_f = dx_f / len_f, dz_f / len_f
ny, nz = -uz_f, uy_f
FACE_TILT_RAD = math.atan2(dx_f, dz_f)

s_face = 28.5
face_y = -47.0 + uy_f * s_face
face_z =  19.5 + uz_f * s_face
s_ips  = s_face - 5.4
ips_y  = -47.0 + uy_f * s_ips
ips_z  =  19.5 + uz_f * s_ips
s_cam  = s_face + 16.0
cam_y  = -47.0 + uy_f * s_cam
cam_z  =  19.5 + uz_f * s_cam

# Real printed 01_chassis_base (with cradles, cliff channels, battery divider!) & 05_internal_deck (with ESP rails & cap saddle!)
chassis_black = append_from_assembly("01_chassis_base", "Rover_Black_Chassis", mat_charcoal)
int_deck      = append_from_assembly("05_internal_deck", "INT_Internal_Deck", mat_deck)

# Smooth studio upper shell (matches exact v6.0 outer_yz/inner_yz + clean cutouts)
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
shell_white = make_profile_extrude_x("Rover_White_Shell", outer_yz, BODY_W_MM, bevel_mm=4.2, mat=mat_white, taper_top_mm=2.4)
bool_op(shell_white, make_profile_extrude_x("Inner_Cav", inner_yz, BODY_W_MM - 2 * WALL_MM, bevel_mm=2.0, taper_top_mm=1.8), 'DIFFERENCE', True)
bool_op(shell_white, make_box("Cut_Lo", (0, 0, SPLIT_Z - 50.0), (200, 200, 100)), 'DIFFERENCE', True)

# ===================== 2. FRONT VISOR BEZEL + 1.69" IPS + OV2640 + VL53L0X =====================
bool_op(shell_white, make_rrect_prism("Visor_Cut", 'Y', (0, face_y - 1.0 * ny, face_z - 1.0 * nz),
                                      57.0, 45.4, 10.0, 7.6, arc_segs=18, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)

visor_bezel = make_rrect_prism("Front_Visor_Bezel", 'Y', (0, face_y + 0.85 * ny, face_z + 0.85 * nz),
                               60.2, 48.6, 1.3, 8.6, arc_segs=20, mat=mat_bezel_pla, rot=(-FACE_TILT_RAD, 0, 0))
bool_op(visor_bezel, make_rrect_prism("Bezel_IPS_Win", 'Y', (0, ips_y + 0.5 * ny, ips_z + 0.5 * nz),
                                      33.0, 28.4, 8.0, 5.0, arc_segs=20, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)
bool_op(visor_bezel, make_rrect_prism("Bezel_Cam_Win", 'Y', (0, cam_y + 0.5 * ny, cam_z + 0.5 * nz),
                                      32.0, 7.8, 8.0, 3.6, arc_segs=16, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)
apply_sharp_flats(visor_bezel, angle_deg=30.0)

visor_glass = make_rrect_prism("IPS_169_Glass", 'Y', (0, ips_y - 0.65 * ny, ips_z - 0.65 * nz),
                               34.6, 30.0, 1.0, 5.2, arc_segs=20, mat=mat_visor, rot=(-FACE_TILT_RAD, 0, 0))
apply_sharp_flats(visor_glass, angle_deg=30.0)

cam_back = make_rrect_prism("Cam_Chamber_Back", 'Y', (0, cam_y - 2.0 * ny, cam_z - 2.0 * nz),
                            33.5, 9.2, 1.0, 3.8, arc_segs=16, mat=mat_sensor_dark, rot=(-FACE_TILT_RAD, 0, 0))
apply_sharp_flats(cam_back, angle_deg=30.0)

# Log exact screenMesh coordinate for simulator.html (Blender X,Y,Z -> Three.js X,Z,-Y)
scr_y_bl = ips_y - 0.07 * ny  # +0.08 mm proud of glass front face (-0.15 -> +0.07? Wait: glass center -0.65, half 0.50 -> front at -0.15*ny; +0.08mm out is +0.08*ny from front!)
# Outward normal is (0, ny, nz) with ny < 0.
scr_y_bl = ips_y + (-0.15 + 0.08) * ny
scr_z_bl = ips_z + (-0.15 + 0.08) * nz
print(f"SIM_SCREEN_THREEJS pos=({0.0:.5f}, {scr_z_bl*MM:.5f}, {-scr_y_bl*MM:.5f}) rot_x={-FACE_TILT_RAD:.5f}")

# Glowing cyan happy eye arcs (hidden by simulator.html and replaced by live 16-expression canvas)
def make_flat_eye_arc(name, cx_mm, cz_mm, r_mm=5.6, thick_mm=2.5, depth_mm=0.45, segs=28, mat=None):
    bm = bmesh.new()
    ir, or_ = r_mm - thick_mm * 0.5, r_mm + thick_mm * 0.5
    pts = []
    for i in range(segs + 1):
        ang = math.radians(10.0 + 160.0 * (i / segs))
        pts.append((cx_mm + or_ * math.cos(ang), cz_mm + or_ * math.sin(ang)))
    lx, lz = cx_mm + r_mm * math.cos(math.radians(170.0)), cz_mm + r_mm * math.sin(math.radians(170.0))
    for k in range(1, 8):
        ang = math.radians(170.0 + 180.0 * (k / 8.0))
        pts.append((lx + (thick_mm * 0.5) * math.cos(ang), lz + (thick_mm * 0.5) * math.sin(ang)))
    for i in range(segs, -1, -1):
        ang = math.radians(10.0 + 160.0 * (i / segs))
        pts.append((cx_mm + ir * math.cos(ang), cz_mm + ir * math.sin(ang)))
    rx, rz = cx_mm + r_mm * math.cos(math.radians(10.0)), cz_mm + r_mm * math.sin(math.radians(10.0))
    for k in range(1, 8):
        ang = math.radians(190.0 + 180.0 * (k / 8.0))
        pts.append((rx + (thick_mm * 0.5) * math.cos(ang), rz + (thick_mm * 0.5) * math.sin(ang)))
    hy = (depth_mm * 0.5) * MM
    vf = [bm.verts.new((px * MM, -hy, pz * MM)) for px, pz in pts]
    vb = [bm.verts.new((px * MM,  hy, pz * MM)) for px, pz in pts]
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
    if mat: assign_mat(o, mat)
    return o

eye_rig = bpy.data.objects.new("Eye_Rig", None)
bpy.context.collection.objects.link(eye_rig)
eye_rig.location = (0, (ips_y + 0.05 * ny) * MM, (ips_z + 0.05 * nz) * MM)
eye_rig.rotation_euler = (-FACE_TILT_RAD, 0, 0)
eye_objs = []
for side in (-1, 1):
    eo = make_flat_eye_arc(f"Eye_Arc_{side}", side * 8.6, -1.0, r_mm=5.6, thick_mm=2.5, mat=mat_cyan)
    eo.parent = eye_rig
    eye_objs.append(eo)

# Front OV2640 lens detail + VL53L0X dual eyes on visor
cam_rig = bpy.data.objects.new("OV2640_Cam_Rig", None)
bpy.context.collection.objects.link(cam_rig)
cam_rig.location = (0, (cam_y - 0.5 * ny) * MM, (cam_z - 0.5 * nz) * MM)
cam_rig.rotation_euler = (-FACE_TILT_RAD, 0, 0)
c_parts = [
    make_box("OV2640_Housing",    (0, 0.9, 0), (7.4, 1.8, 6.8), mat=mat_sensor_dark),
    make_cyl("OV2640_Bezel_Ring", (0, -0.3, 0), 3.1, 1.4, 'Y', 32, mat=mat_steel),
    make_cyl("OV2640_Barrel",     (0, -0.5, 0), 2.5, 1.5, 'Y', 28, mat=mat_trim),
    make_cyl("OV2640_Glass_Lens", (0, -0.7, 0), 1.4, 1.5, 'Y', 28, mat=mat_lens_blue),
]
for p in c_parts: p.parent = cam_rig

tof_rig = bpy.data.objects.new("VL53L0X_Rig", None)
bpy.context.collection.objects.link(tof_rig)
tof_rig.location = (10.2 * MM, (cam_y - 0.6 * ny) * MM, (cam_z - 0.6 * nz) * MM)
tof_rig.rotation_euler = (-FACE_TILT_RAD, 0, 0)
t_parts = [
    make_box("VL53L0X_Pkg",  (0, 0.5, 0), (5.0, 1.4, 2.8), mat=mat_sensor_dark),
    make_cyl("VL53L0X_Eye1", (-1.1, -0.3, 0), 0.75, 0.8, 'Y', 20, mat=mat_lens_blue),
    make_cyl("VL53L0X_Eye2", ( 1.1, -0.3, 0), 0.75, 0.8, 'Y', 20, mat=mat_lens_blue),
]
for p in t_parts: p.parent = tof_rig
print(f"SIM_TOF_THREEJS pos=({0.0102:.5f}, {((cam_z - 0.6 * nz)*MM):.5f}, {-((cam_y - 0.6 * ny)*MM):.5f})")

# ===================== 3. TOP ROOF (WIDENED 31.2mm DIFFUSER + MIC DOT + 6-SLOT SPEAKER GRILLE) =====================
bool_op(shell_white, make_rrect_prism("Top_Bar_Cut", 'Z', (0, -20.0, ROOF_Z - 1.3), 29.0, 4.8, 6.0, 2.2), 'DIFFERENCE', True)
top_diffuser = make_rrect_prism("Top_Bar_Diffuser", 'Z', (0, -20.0, ROOF_Z - 0.95), 28.5, 4.3, 1.2, 2.0, mat=mat_led_bar)
apply_sharp_flats(top_diffuser, angle_deg=30.0)

bool_op(shell_white, make_cyl("Mic_Hole", (0, -4.0, ROOF_Z - 1.5), 1.15, 6.0, 'Z', 20), 'DIFFERENCE', True)
mic_back = make_cyl("Mic_Hole_Back", (0, -4.0, ROOF_Z - 1.9), 1.25, 0.6, 'Z', 20, mat=mat_sensor_dark)

for dy_s in (-10.0, -6.0, -2.0, 2.0, 6.0, 10.0):
    bool_op(shell_white, make_rrect_prism(f"Roof_Spk_Slot_{dy_s}", 'Z', (0.0, 23.0 + dy_s, ROOF_Z - 1.3), 40.0, 2.0, 6.0, 0.9), 'DIFFERENCE', True)
spk_back = make_box("Roof_Spk_Back", (0.0, 23.0, ROOF_Z - 2.6), (41.5, 24.5, 0.8), mat=mat_sensor_dark)

# ===================== 4. 4x REAL 44x18 mm RBD-1069 RUBBER WHEELS + WHEEL-WELL RELIEFS =====================
def make_lathe_x(name, wx_mm, ay_mm, az_mm, profile_xr, segs=96, mat=None):
    bm = bmesh.new()
    rings = []
    m = len(profile_xr)
    for s in range(segs):
        ang = (2.0 * math.pi * s) / segs
        ca, sa = math.cos(ang), math.sin(ang)
        rings.append([bm.verts.new(((wx_mm + dx_mm) * MM, (ay_mm + r_mm * ca) * MM, (az_mm + r_mm * sa) * MM))
                      for dx_mm, r_mm in profile_xr])
    for s in range(segs):
        sn = (s + 1) % segs
        for i in range(m):
            inn = (i + 1) % m
            bm.faces.new((rings[s][i], rings[sn][i], rings[sn][inn], rings[s][inn]))
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_m")
    bm.to_mesh(mesh); bm.free()
    o = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(o)
    if mat: assign_mat(o, mat)
    shade_smooth(o)
    apply_sharp_flats(o, angle_deg=35.0)
    return o

wheel_groups = {}  # key -> list of objects
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        relief = make_cyl(f"Wheel_Relief_{axle_tag}_{side}", (side * 42.6, ay, WHEEL_OD_R), WHEEL_OD_R + 2.2, 4.0, 'X', 64)
        bool_op(shell_white, relief, 'DIFFERENCE', True)

        wx = side * WHEEL_X_MM
        s = float(side)
        tire_prof = [(-9.0,14.9),(-9.0,18.6),(-8.6,19.6),(-7.8,20.3),(7.8,20.3),(8.6,19.6),(9.0,18.6),(9.0,14.9)]
        tire_o = make_lathe_x(f"Wheel_Tire_{axle_tag}_{side}", wx, ay, WHEEL_OD_R, tire_prof, segs=96, mat=mat_tire)

        bm_t = bmesh.new()
        n_lugs = 18
        for x_off, phase in ((-4.3, 0.0), (4.3, math.pi / n_lugs)):
            for k in range(n_lugs):
                ang = (2.0 * math.pi * k) / n_lugs + phase
                r_mid = 20.9
                mat_loc = Matrix.Translation(((wx + x_off) * MM, (ay + r_mid * math.cos(ang)) * MM, (WHEEL_OD_R + r_mid * math.sin(ang)) * MM)) @ Matrix.Rotation(ang, 4, 'X')
                mat_scl = Matrix.Diagonal((7.2 * MM, 2.2 * MM, 4.2 * MM, 1.0))
                bmesh.ops.create_cube(bm_t, size=1.0, matrix=mat_loc @ mat_scl)
        bmesh.ops.recalc_face_normals(bm_t, faces=bm_t.faces)
        m_t = bpy.data.meshes.new(f"Wheel_Treads_{axle_tag}_{side}_m"); bm_t.to_mesh(m_t); bm_t.free()
        treads_o = bpy.data.objects.new(f"Wheel_Treads_{axle_tag}_{side}", m_t)
        bpy.context.collection.objects.link(treads_o); assign_mat(treads_o, mat_tire)

        rim_prof = [
            (-s*8.0,15.05),(s*7.6,15.05),(s*8.2,14.55),(s*8.2,13.05),(s*7.6,12.60),(s*2.8,12.60),
            (s*2.8,4.80),(s*7.2,4.80),(s*7.5,4.40),(s*7.5,1.65),(-s*6.5,1.65),(-s*6.5,5.20),
            (-s*2.0,5.20),(-s*2.0,12.80),(-s*8.0,12.80),
        ]
        if side < 0: rim_prof = list(reversed(rim_prof))
        rim_o = make_lathe_x(f"Wheel_Rim_{axle_tag}_{side}", wx, ay, WHEEL_OD_R, rim_prof, segs=96, mat=mat_rim_white)

        vent_prof = [(s*2.75,5.0),(s*3.15,5.0),(s*3.15,12.55),(s*2.75,12.55)]
        if side < 0: vent_prof = list(reversed(vent_prof))
        vent_o = make_lathe_x(f"Wheel_VentBack_{axle_tag}_{side}", wx, ay, WHEEL_OD_R, vent_prof, segs=64, mat=mat_sensor_dark)

        bm_sp = bmesh.new()
        for k in range(10):
            ang = (2.0 * math.pi * k) / 10.0
            mat_loc = Matrix.Translation(((wx + s * 4.6) * MM, (ay + 8.7 * math.cos(ang)) * MM, (WHEEL_OD_R + 8.7 * math.sin(ang)) * MM)) @ Matrix.Rotation(ang, 4, 'X')
            mat_scl = Matrix.Diagonal((2.8 * MM, 8.2 * MM, 1.7 * MM, 1.0))
            bmesh.ops.create_cube(bm_sp, size=1.0, matrix=mat_loc @ mat_scl)
        bmesh.ops.recalc_face_normals(bm_sp, faces=bm_sp.faces)
        m_sp = bpy.data.meshes.new(f"Wheel_Spokes_{axle_tag}_{side}_m"); bm_sp.to_mesh(m_sp); bm_sp.free()
        spokes_o = bpy.data.objects.new(f"Wheel_Spokes_{axle_tag}_{side}", m_sp)
        bpy.context.collection.objects.link(spokes_o); assign_mat(spokes_o, mat_rim_white)

        shaft_o = make_cyl(f"N20_Shaft_{axle_tag}_{side}", (side * 45.0, ay, WHEEL_OD_R), 1.5, 16.0, 'X', 24, mat=mat_gold)
        wheel_groups[(axle_tag, side)] = (side, [tire_o, treads_o, rim_o, vent_o, spokes_o, shaft_o])

# ===================== 5. EXACT v6.0 REAR PANEL (BATTERY DOOR + RELOCATED USB-C X=-26, LED X=-13.5, SWITCH X=+18, Z=49.5) =====================
bool_op(shell_white, make_box("Rear_Batt_Cut", (0, 61.0, 30.0), (60.0, 8.0, 27.0)), 'DIFFERENCE', True)
bool_op(shell_white, make_box("Rear_Tab_Recess", (0, 61.2, 45.8), (11.0, 3.4, 5.8)), 'DIFFERENCE', True)
batt_door = make_rrect_prism("Rear_Battery_Door", 'Y', (0, 60.8, 30.1), 59.2, 26.4, 2.2, 2.4, mat=mat_charcoal)
bool_op(batt_door, make_box("Door_Top_Tab", (0, 60.8, 45.2), (10.0, 2.2, 6.0), mat=mat_charcoal), 'UNION', True)
door_screw = make_phillips_screw("Door_M2_Screw", (0, 62.1, 45.8), head_r_mm=1.8, head_h_mm=0.9, axis='Y', sign=1)

bottom_screws = []
for sx in (-36.8, 36.8):
    for sy in (2.0, 54.0):
        bottom_screws.append(make_phillips_screw(f"Bottom_M25_Screw_{sx}_{sy}", (sx, sy, 9.2), head_r_mm=2.2, head_h_mm=0.8, axis='Z', sign=-1))

# Relocated USB-C receptacle at X=-26.0, Z=49.5
bool_op(shell_white, make_rrect_prism("Rear_USBC_Cut", 'Y', (-26.0, 61.0, 49.5), 14.0, 8.2, 8.0, 2.6), 'DIFFERENCE', True)
usbc_back   = make_rrect_prism("USBC_Backplate", 'Y', (-26.0, 59.3, 49.5), 14.2, 8.4, 0.8, 2.4, mat=mat_sensor_dark)
usbc_shell  = make_rrect_prism("USBC_Steel_Collar", 'Y', (-26.0, 60.8, 49.5), 9.0, 3.3, 2.4, 1.55, arc_segs=20, mat=mat_steel)
bool_op(usbc_shell, make_rrect_prism("USBC_Cavity", 'Y', (-26.0, 60.8, 49.5), 8.2, 2.5, 4.0, 1.15, arc_segs=20), 'DIFFERENCE', True)
usbc_inner  = make_rrect_prism("USBC_Inner_Dark", 'Y', (-26.0, 59.8, 49.5), 8.1, 2.4, 0.4, 1.1, arc_segs=16, mat=mat_sensor_dark)
usbc_tongue = make_rrect_prism("USBC_Tongue", 'Y', (-26.0, 60.7, 49.5), 6.6, 0.65, 1.8, 0.18, mat=mat_trim)
usbc_pins   = make_box("USBC_Gold_Contacts", (-26.0, 60.95, 49.5), (5.6, 1.1, 0.78), mat=mat_gold)

# Charge status LED at X=-13.5, Z=49.5
bool_op(shell_white, make_cyl("Rear_Charge_LED_Hole", (-13.5, 61.0, 49.5), 1.15, 6.0, 'Y', 24), 'DIFFERENCE', True)
led_bezel = make_cyl("Charge_LED_Bezel", (-13.5, 61.7, 49.5), 1.35, 0.9, 'Y', 24, mat=mat_trim)
bool_op(led_bezel, make_cyl("Charge_LED_Bore", (-13.5, 61.7, 49.5), 0.90, 2.0, 'Y', 20), 'DIFFERENCE', True)
led_lens  = make_cyl("Rear_Charge_LED_Lens", (-13.5, 61.6, 49.5), 0.85, 0.8, 'Y', 20, mat=mat_chg_led)

# SPDT Slide Switch at X=+18.0, Z=49.5
SW_Z = 49.5
bool_op(shell_white, make_rrect_prism("Rear_SW_Cut", 'Y', (18.0, 61.0, SW_Z), 11.0, 4.8, 8.0, 1.8), 'DIFFERENCE', True)
sw_body  = make_box("SW_Steel_Body", (18.0, 59.6, SW_Z), (10.6, 2.6, 4.6), mat=mat_steel)
sw_track = make_box("SW_Track_Slot", (18.0, 60.95, SW_Z), (7.6, 0.6, 3.0), mat=mat_sensor_dark)
sw_knob  = make_box("SW_Black_Slider", (16.4, 62.2, SW_Z), (2.8, 3.0, 2.8), mat=mat_trim)
for rx_g in (-0.7, 0.0, 0.7):
    bool_op(sw_knob, make_box(f"SW_Grip_{rx_g}", (16.4 + rx_g, 63.7, SW_Z), (0.28, 0.5, 2.9)), 'DIFFERENCE', True)

for _o in (shell_white, batt_door, usbc_back, usbc_shell, usbc_inner, usbc_tongue, led_bezel, sw_knob):
    apply_sharp_flats(_o, angle_deg=30.0)

rear_io_shell_parts = [usbc_back, usbc_shell, usbc_inner, usbc_tongue, usbc_pins, led_bezel, led_lens, sw_body, sw_track, sw_knob]

# ===================== 6. ALL 23 STUDIO PBR INTERNAL HARDWARE COMPONENTS =====================
def make_pin_row(name, loc_mm, count, pitch=2.54, axis='Y', mat_hdr=mat_ic_epoxy, mat_pin=mat_gold):
    objs = []
    half = (count - 1) * pitch * 0.5
    if axis == 'Y':
        objs.append(make_box(name + "_hdr", loc_mm, (2.2, count * pitch, 2.2), mat=mat_hdr))
        for i in range(count):
            objs.append(make_box(f"{name}_p{i}", (loc_mm[0], loc_mm[1] - half + i * pitch, loc_mm[2] + 0.9), (0.65, 0.65, 2.2), mat=mat_pin))
    else:
        objs.append(make_box(name + "_hdr", loc_mm, (count * pitch, 2.2, 2.2), mat=mat_hdr))
        for i in range(count):
            objs.append(make_box(f"{name}_p{i}", (loc_mm[0] - half + i * pitch, loc_mm[1], loc_mm[2] + 0.9), (0.65, 0.65, 2.2), mat=mat_pin))
    return objs

# 1) 2x RBD-1073 3.7V 600mAh 25C LiPo (802540 back-to-back at (-7.5, 50.2, 29.0))
lipo_parts = [
    make_box("lp1", (-7.5, 46.1, 29.0), (39.6, 7.6, 24.4), mat=mat_lipo_foil, bevel_mm=1.2),
    make_box("lp2", (-7.5, 54.3, 29.0), (39.6, 7.6, 24.4), mat=mat_lipo_foil, bevel_mm=1.2),
    make_box("lp_kt", (-7.5, 50.2, 41.0), (38.8, 15.6, 2.2), mat=mat_kapton, bevel_mm=0.4),
    make_cyl("lp_wr", (13.0, 48.0, 39.2), 0.7, 5.0, 'X', 12, mat=mat_wire_red),
    make_cyl("lp_wb", (13.0, 52.0, 39.2), 0.7, 5.0, 'X', 12, mat=mat_wire_blk),
]
int_lipo = join_parts("INT_2x_RBD1073_LiPo", lipo_parts)

# 2) RBD-3448 2S 5A Round BMS (Ø18 x 2.8 mm upright at 55°)
bms_parts = [
    make_cyl("bms_pcb", (22.0, 50.2, 29.0), 9.0, 1.6, 'Z', 36, mat=mat_pcb_blue, rot=(math.radians(90), 0, math.radians(55))),
    make_box("bms_ic1", (21.5, 49.4, 30.8), (4.2, 1.6, 3.6), mat=mat_ic_epoxy, rot=(0, 0, math.radians(55))),
    make_box("bms_ic2", (22.5, 51.0, 26.8), (4.2, 1.6, 3.6), mat=mat_ic_epoxy, rot=(0, 0, math.radians(55))),
    make_cyl("bms_pad1", (20.2, 47.4, 33.8), 1.4, 1.8, 'Z', 16, mat=mat_gold, rot=(math.radians(90), 0, math.radians(55))),
    make_cyl("bms_pad2", (23.8, 53.0, 24.2), 1.4, 1.8, 'Z', 16, mat=mat_gold, rot=(math.radians(90), 0, math.radians(55))),
]
int_bms = join_parts("INT_RBD3448_BMS", bms_parts)

# 3-6) 4x RBD-0951 N20 6V 200RPM Metal-Gear Motors
int_n20s = []
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        s = float(side)
        # Motor body spans X = side*14.4 .. side*38.9 (gearbox outward toward wheels!)
        np_parts = [
            make_cyl(f"n20_can_{axle_tag}_{side}", (s * 19.6, ay, WHEEL_OD_R), 5.0, 11.2, 'X', 28, mat=mat_steel),
            make_box(f"n20_cap_{axle_tag}_{side}", (s * 14.3, ay, WHEEL_OD_R), (1.0, 9.6, 8.8), mat=mat_ic_epoxy),
            make_box(f"n20_gb_{axle_tag}_{side}",  (s * 30.8, ay, WHEEL_OD_R), (12.2, 11.6, 9.6), mat=mat_brass, bevel_mm=0.4),
            make_cyl(f"n20_sh_{axle_tag}_{side}",  (s * 41.0, ay, WHEEL_OD_R), 1.45, 9.0, 'X', 20, mat=mat_steel),
        ]
        lbl = "L" if side < 0 else "R"
        int_n20s.append((side, join_parts(f"INT_N20_{axle_tag}_{lbl}", np_parts)))

# 7) RBD-3802 1.69" ST7789V TFT PCB (48.0 x 31.0 x 2.8 mm behind visor)
disp_parts = [
    make_box("disp_pcb", (0.0, ips_y - 6.4 * ny, ips_z - 6.4 * nz), (48.0, 1.8, 31.0), mat=mat_pcb_blue, rot=(-FACE_TILT_RAD, 0, 0), bevel_mm=0.4),
    make_box("disp_can", (0.0, ips_y - 5.2 * ny, ips_z - 5.2 * nz), (34.0, 1.2, 26.0), mat=mat_tft_back, rot=(-FACE_TILT_RAD, 0, 0)),
    make_box("disp_hdr", (0.0, ips_y - 7.6 * ny, (ips_z - 6.4 * nz) - 12.2), (20.4, 2.0, 2.2), mat=mat_gold, rot=(-FACE_TILT_RAD, 0, 0)),
]
int_disp = join_parts("INT_RBD3802_Display", disp_parts)

# 8) Bundled OV2640 Camera Module
cam_parts = [
    make_box("cm_pcb", (0.0, cam_y - 7.5 * ny, cam_z - 7.5 * nz), (8.5, 5.2, 8.5), mat=mat_pcb_black, rot=(-FACE_TILT_RAD, 0, 0), bevel_mm=0.3),
    make_cyl("cm_lens", (0.0, cam_y - 4.4 * ny, cam_z - 4.4 * nz), 2.8, 2.2, 'Y', 24, mat=mat_lens_blue, rot=(math.radians(90) - FACE_TILT_RAD, 0, 0)),
]
int_cam = join_parts("INT_OV2640_Camera", cam_parts)

# 9) RBD-3099 VL53L0X ToF Sensor
tof_parts = [
    make_box("tf_pcb", (11.5, cam_y - 7.5 * ny, cam_z - 7.5 * nz), (13.3, 1.8, 10.5), mat=mat_pcb_black, rot=(-FACE_TILT_RAD, 0, 0), bevel_mm=0.3),
    make_box("tf_mod", (11.5, cam_y - 6.0 * ny, cam_z - 6.0 * nz), (4.8, 1.6, 2.8), mat=mat_ic_epoxy, rot=(-FACE_TILT_RAD, 0, 0)),
    make_box("tf_hdr", (11.5, cam_y - 8.2 * ny, (cam_z - 7.5 * nz) - 4.0), (11.0, 1.4, 1.8), mat=mat_gold, rot=(-FACE_TILT_RAD, 0, 0)),
]
int_tof = join_parts("INT_RBD3099_VL53L0X", tof_parts)

# 10) RBD-2789 ESP32-S3-CAM N16R8 (28.0 x 57.0 x 5.5 mm longitudinal @ (0, 0, 47.6))
esp_parts = [
    make_box("e_pcb", (0.0, 0.0, 46.2), (28.0, 57.0, 1.8), mat=mat_pcb_black, bevel_mm=0.4),
    make_box("e_rf",  (0.0, -5.0, 48.6), (16.5, 19.0, 3.0), mat=mat_steel, bevel_mm=0.4),
    make_box("e_ant", (0.0, -21.0, 47.3), (15.5, 6.5, 0.5), mat=mat_gold),
    make_box("e_u1",  (-6.2, 24.5, 48.2), (8.8, 7.2, 2.8), mat=mat_steel, bevel_mm=0.5),
    make_box("e_u2",  ( 6.2, 24.5, 48.2), (8.8, 7.2, 2.8), mat=mat_steel, bevel_mm=0.5),
    make_box("e_fpc", (0.0, -14.8, 47.6), (11.0, 4.0, 1.6), mat=mat_ic_epoxy),
    make_box("e_cam_ic", (8.0, 10.0, 47.6), (5.0, 5.0, 1.4), mat=mat_ic_epoxy),
]
esp_parts += make_pin_row("e_pl", (-11.8, 0.0, 45.2), 18, 2.54, 'Y')
esp_parts += make_pin_row("e_pr", ( 11.8, 0.0, 45.2), 18, 2.54, 'Y')
int_esp32 = join_parts("INT_RBD2789_ESP32_S3", esp_parts)

# 11) RBD-3456 DRV8833 (left-rear deck wing (-24.5, 2.0, 31.5))
drv_parts = [
    make_box("dv_pcb", (-24.5, 2.0, 30.2), (16.0, 18.5, 1.6), mat=mat_pcb_green, bevel_mm=0.3),
    make_box("dv_ic",  (-24.5, 2.0, 31.6), (5.4, 6.4, 1.4), mat=mat_ic_epoxy),
    make_box("dv_cap", (-28.0, -4.0, 31.8), (3.0, 3.0, 2.2), mat=mat_gold),
]
drv_parts += make_pin_row("dv_p1", (-30.8, 2.0, 31.2), 6, 2.54, 'Y')
drv_parts += make_pin_row("dv_p2", (-18.2, 2.0, 31.2), 6, 2.54, 'Y')
int_drv = join_parts("INT_RBD3456_DRV8833", drv_parts)

# 12) RBD-1769 Mini MP1584EN (right-rear deck wing (24.5, 2.0, 31.7))
mp_parts = [
    make_box("mp_pcb", (24.5, 2.0, 30.2), (17.0, 22.2, 1.6), mat=mat_pcb_green, bevel_mm=0.3),
    make_box("mp_ind", (24.5, 6.8, 32.5), (7.0, 7.0, 3.2), mat=mat_ic_epoxy, bevel_mm=0.4),
    make_box("mp_pot", (21.0, -4.8, 32.2), (4.6, 4.6, 2.4), mat=mat_steel),
    make_cyl("mp_scr", (21.0, -4.8, 33.5), 1.4, 0.5, 'Z', 16, mat=mat_brass),
    make_box("mp_ic",  (28.0, -1.5, 31.6), (4.2, 5.2, 1.2), mat=mat_ic_epoxy),
]
int_mp = join_parts("INT_RBD1769_MP1584EN", mp_parts)

# 13) RBD-2919 MAX98357A (left-front deck wing (-24.5, -19.5, 31.5))
amp_parts = [
    make_box("am_pcb", (-24.5, -19.5, 30.2), (18.0, 19.0, 1.6), mat=mat_pcb_blue, bevel_mm=0.3),
    make_box("am_ic",  (-24.5, -19.5, 31.5), (3.8, 3.8, 1.0), mat=mat_ic_epoxy),
    make_box("am_spk", (-24.5, -26.0, 32.4), (7.6, 4.8, 3.2), mat=mat_pcb_green),
]
amp_parts += make_pin_row("am_p", (-24.5, -11.8, 31.2), 7, 2.2, 'X')
int_amp = join_parts("INT_RBD2919_MAX98357A", amp_parts)

# 14) RBD-0104 GY-521 MPU6050 (right-front deck wing (24.5, -21.0, 32.0))
imu_parts = [
    make_box("im_pcb", (24.5, -21.0, 31.0), (16.0, 21.0, 1.6), mat=mat_pcb_blue, bevel_mm=0.3),
    make_box("im_ic",  (24.5, -20.5, 32.2), (4.2, 4.2, 1.0), mat=mat_ic_epoxy),
    make_box("im_led", (20.2, -26.0, 32.2), (1.8, 1.0, 0.8), mat=mat_chg_led),
    make_box("im_pads", (24.5, -12.0, 31.9), (14.0, 2.2, 0.3), mat=mat_gold),
]
int_imu = join_parts("INT_RBD0104_MPU6050", imu_parts)

# 15) RBD-4226 1000uF 50V Electrolytic Capacitor (Ø13 x 21 mm horizontal @ (0, 31.0, 36.5))
cap_parts = [
    make_cyl("cp_body", (0.0, 31.0, 36.5), 6.5, 20.6, 'X', 36, mat=mat_cap_sleeve),
    make_cyl("cp_cap",  (10.35, 31.0, 36.5), 5.6, 0.4, 'X', 32, mat=mat_steel),
    make_box("cp_str",  (0.0, 24.75, 36.5), (18.8, 0.6, 3.2), mat=mat_cap_stripe),
    make_cyl("cp_l1",   (-12.0, 31.0, 39.0), 0.45, 3.8, 'X', 12, mat=mat_steel),
    make_cyl("cp_l2",   (-12.0, 31.0, 34.0), 0.45, 3.8, 'X', 12, mat=mat_steel),
]
int_cap = join_parts("INT_RBD4226_1000uF", cap_parts)

# 16) RBD-2307 3W 8Ω Enclosed Speaker (70.0 x 30.0 x 16.0 mm @ (0, 23.0, 63.0))
spk_parts = [
    make_box("sp_box", (0.0, 23.0, ROOF_IN_Z - 8.5), (70.0, 30.0, 15.6), mat=mat_spk_body, bevel_mm=1.6),
    make_cyl("sp_r1",  (-17.5, 23.0, ROOF_IN_Z - 0.5), 11.2, 1.0, 'Z', 40, mat=mat_steel),
    make_cyl("sp_c1",  (-17.5, 23.0, ROOF_IN_Z - 0.35), 9.6, 1.0, 'Z', 40, mat=mat_spk_cone),
    make_cyl("sp_d1",  (-17.5, 23.0, ROOF_IN_Z - 0.05), 3.6, 1.0, 'Z', 28, mat=mat_ic_epoxy),
    make_cyl("sp_r2",  ( 17.5, 23.0, ROOF_IN_Z - 0.5), 11.2, 1.0, 'Z', 40, mat=mat_steel),
    make_cyl("sp_c2",  ( 17.5, 23.0, ROOF_IN_Z - 0.35), 9.6, 1.0, 'Z', 40, mat=mat_spk_cone),
    make_cyl("sp_d2",  ( 17.5, 23.0, ROOF_IN_Z - 0.05), 3.6, 1.0, 'Z', 28, mat=mat_ic_epoxy),
]
int_spk = join_parts("INT_RBD2307_Speaker", spk_parts)

# 17) RBD-3973 INMP441 Mic (Ø14 x 3.2 mm under roof pinhole)
mic_parts = [
    make_cyl("mc_pcb", (0.0, -4.0, ROOF_IN_Z - 2.3), 7.0, 1.6, 'Z', 32, mat=mat_pcb_black),
    make_box("mc_can", (0.0, -4.0, ROOF_IN_Z - 1.1), (4.6, 3.6, 1.2), mat=mat_gold),
    make_cyl("mc_port", (0.0, -4.0, ROOF_IN_Z - 0.45), 0.7, 0.3, 'Z', 16, mat=mat_sensor_dark),
]
int_mic = join_parts("INT_RBD3973_INMP441", mic_parts)

# 18) RBD-1347 TTP223 Touch (15.0 x 11.0 x 3.0 mm under roof)
ttp_parts = [
    make_box("tt_pcb", (25.0, -8.0, ROOF_IN_Z - 2.0), (15.0, 11.0, 1.6), mat=mat_pcb_blue, bevel_mm=0.3),
    make_cyl("tt_pad", (25.0, -8.0, ROOF_IN_Z - 1.1), 4.2, 0.3, 'Z', 24, mat=mat_gold),
    make_box("tt_ic",  (25.0, -11.5, ROOF_IN_Z - 2.9), (3.0, 3.0, 1.0), mat=mat_ic_epoxy),
]
int_ttp = join_parts("INT_RBD1347_TTP223", ttp_parts)

# 19) 2x RBD-2323 WS2812B LEDs (28.0 x 12.0 x 3.0 mm pair under diffuser)
led_parts = [
    make_box("ws_pcb1", (-7.0, -20.0, ROOF_IN_Z - 4.0), (13.4, 11.6, 1.6), mat=mat_pcb_black, bevel_mm=0.3),
    make_box("ws_pcb2", ( 7.0, -20.0, ROOF_IN_Z - 4.0), (13.4, 11.6, 1.6), mat=mat_pcb_black, bevel_mm=0.3),
    make_box("ws_d1",   (-7.0, -20.0, ROOF_IN_Z - 2.6), (5.0, 5.0, 1.6), mat=mat_led_pkg),
    make_box("ws_d2",   ( 7.0, -20.0, ROOF_IN_Z - 2.6), (5.0, 5.0, 1.6), mat=mat_led_pkg),
    make_cyl("ws_c1",   (-7.0, -20.0, ROOF_IN_Z - 1.75), 1.9, 0.25, 'Z', 20, mat=mat_cyan),
    make_cyl("ws_c2",   ( 7.0, -20.0, ROOF_IN_Z - 1.75), 1.9, 0.25, 'Z', 20, mat=mat_cyan),
]
int_leds = join_parts("INT_2x_RBD2323_LEDs", led_parts)

# 20-21) 2x RBD-0693 TCRT5000 Cliff IR Trackers (10.0 x 42.0 x 10.0 mm in 10.8 mm channels)
int_cliffs = []
for side in (-1, 1):
    lbl = "L" if side < 0 else "R"
    cl_parts = [
        make_box(f"cl_pcb_{lbl}", (side * 6.2, -16.5, 16.6), (9.8, 41.6, 1.6), mat=mat_pcb_blue, bevel_mm=0.2),
        make_box(f"cl_pot_{lbl}", (side * 6.2, -12.0, 19.6), (6.4, 6.4, 5.2), mat=mat_pcb_blue),
        make_cyl(f"cl_ps_{lbl}",  (side * 6.2, -12.0, 22.3), 1.8, 0.5, 'Z', 16, mat=mat_steel),
        make_box(f"cl_ic_{lbl}",  (side * 6.2, -21.0, 18.2), (4.2, 5.2, 1.6), mat=mat_ic_epoxy),
        make_cyl(f"cl_rx_{lbl}",  (side * 6.2 - 2.0, -32.5, 13.6), 2.1, 4.6, 'Z', 18, mat=mat_ir_rx),
        make_cyl(f"cl_tx_{lbl}",  (side * 6.2 + 2.0, -32.5, 13.6), 2.1, 4.6, 'Z', 18, mat=mat_ir_tx),
    ]
    int_cliffs.append((side, join_parts(f"INT_RBD0693_Cliff_{lbl}", cl_parts)))

# 22) RBD-3162 2S 8.4V Type-C 2A Charger (18.0 x 39.0 x 6.3 mm @ (-26.0, 39.2, 49.5))
chg_parts = [
    make_box("ch_pcb", (-26.0, 39.2, 48.2), (18.0, 38.6, 1.6), mat=mat_pcb_green, bevel_mm=0.3),
    make_box("ch_ind", (-26.0, 34.0, 50.8), (7.0, 7.0, 3.6), mat=mat_ic_epoxy, bevel_mm=0.4),
    make_box("ch_ic",  (-26.0, 44.0, 49.7), (4.6, 5.6, 1.4), mat=mat_ic_epoxy),
    make_box("ch_usb", (-26.0, 56.0, 50.2), (9.0, 7.2, 3.2), mat=mat_steel, bevel_mm=0.5),
]
int_chg = join_parts("INT_RBD3162_Charger", chg_parts)

# 23) RBD-4501 SPDT Slide Switch (10.5 x 4.6 x 5.0 mm @ (18.0, 56.4, 49.5))
sw_parts = [
    make_box("swi_b", (18.0, 56.4, 49.5), (10.5, 4.6, 4.8), mat=mat_steel, bevel_mm=0.2),
    make_box("swi_p", (18.0, 53.6, 49.5), (7.0, 2.2, 1.2), mat=mat_gold),
]
int_sw = join_parts("INT_RBD4501_Switch", sw_parts)

# ===================== 7. FLATTEN HIERARCHY, APPLY TRANSFORMS & SEAMLESS BOX UVs =====================
bpy.context.view_layer.update()
for _o in list(bpy.data.objects):
    if _o.parent is not None:
        _mw = _o.matrix_world.copy()
        _o.parent = None
        _o.matrix_world = _mw
for _o in list(bpy.data.objects):
    if _o.type == 'EMPTY':
        bpy.data.objects.remove(_o, do_unlink=True)

bpy.context.view_layer.update()
bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

def apply_box_uvs(obj, scale_per_m=32.0):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    uv_layer = bm.loops.layers.uv.verify()
    for f in bm.faces:
        nx, ny_, nz_ = abs(f.normal.x), abs(f.normal.y), abs(f.normal.z)
        for loop in f.loops:
            co = loop.vert.co
            if nz_ >= nx and nz_ >= ny_:
                u, v = co.x * scale_per_m, co.y * scale_per_m
            elif nx >= ny_:
                u, v = co.y * scale_per_m, co.z * scale_per_m
            else:
                u, v = co.x * scale_per_m, co.z * scale_per_m
            loop[uv_layer].uv = (u, v)
    bm.to_mesh(obj.data)
    bm.free()

for _o in bpy.data.objects:
    if _o.type == 'MESH':
        apply_box_uvs(_o, scale_per_m=32.0)

# ===================== 8. AUTHOR CLEAN MUSEUM-GRADE `Explode` ANIMATION (meters, Z-up -> glTF Y-up) =====================
# Every offset is in Blender mm: (dx, dy, dz). Frame 1 = exact assembled closed state!
explode_map = {}
def reg_explode(objs, delta_mm):
    for o in objs:
        explode_map[o.name] = Vector((delta_mm[0] * MM, delta_mm[1] * MM, delta_mm[2] * MM))

# Upper shell & attached roof details lift high above ALL internals so nothing is occluded!
reg_explode([shell_white, mic_back, spk_back] + rear_io_shell_parts, (0.0, 0.0, 120.0))
reg_explode([top_diffuser], (0.0, 0.0, 146.0))
reg_explode([int_mic, int_ttp, int_leds], (0.0, 0.0, 82.0))
reg_explode([int_spk], (0.0, 0.0, 56.0))
reg_explode([int_chg], (-14.0, 26.0, 38.0))
reg_explode([int_sw],  ( 12.0, 24.0, 38.0))

# Front visor faceplate slides gracefully forward (-Y) along with its lens/display stack
reg_explode([visor_bezel, visor_glass, cam_back] + eye_objs + c_parts + t_parts, (0.0, -56.0, 4.0))
reg_explode([int_disp], (0.0, -34.0, 2.0))
reg_explode([int_cam, int_tof], (0.0, -26.0, 10.0))

# Rear battery door & 2S LiPo/BMS pack slide smoothly backward (+Y)
reg_explode([batt_door, door_screw], (0.0, 54.0, 0.0))
reg_explode([int_lipo], (-4.0, 30.0, 2.0))
reg_explode([int_bms],  (12.0, 32.0, 2.0))

# Core brain & internal electronics deck float neatly between shell & chassis
reg_explode([int_esp32], (0.0, 0.0, 30.0))
reg_explode([int_drv, int_mp, int_amp, int_imu, int_cap], (0.0, 0.0, 16.0))
reg_explode([int_deck], (0.0, 0.0, 6.0))

# Lower chassis anchors the stack near floor; cliff IRs & N20 motors gently expand outward
reg_explode([chassis_black], (0.0, 0.0, 0.0))
reg_explode(bottom_screws, (0.0, 0.0, -14.0))
for side, cl in int_cliffs:
    reg_explode([cl], (side * 4.0, -16.0, -8.0))
for side, nm in int_n20s:
    reg_explode([nm], (side * 12.0, 0.0, 0.0))
for (_, side), (_, w_objs) in wheel_groups.items():
    reg_explode(w_objs, (side * 34.0, 0.0, 0.0))

# Bake smooth cubic-eased keyframes on Frame 1..61 (step 3) — 100% Blender 5.3 Action-safe!
scene = bpy.context.scene
scene.frame_start = 1
scene.frame_end   = 61
scene.render.fps  = 25
base_locs = {name: bpy.data.objects[name].location.copy() for name in explode_map}

for frame in range(1, 62, 3):
    t = (frame - 1) / 60.0
    ease = t * t * (3.0 - 2.0 * t)
    for name, delta in explode_map.items():
        o = bpy.data.objects[name]
        o.location = base_locs[name] + delta * ease
        o.keyframe_insert(data_path="location", frame=frame)

scene.frame_set(1)
bpy.context.view_layer.update()

# Save animated studio showcase .blend
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(CAD_DIR, "neko_rover_showcase.blend"))

# Export web-standard animated glTF (meters, Y-up, with `Explode` animation!)
bpy.ops.object.select_all(action='SELECT')
bpy.ops.export_scene.gltf(
    filepath=os.path.join(CAD_DIR, "neko_rover_web.glb"),
    export_format='GLB',
    use_selection=True,
    export_apply=False,
    export_yup=True,
    export_normals=True,
    export_materials='EXPORT',
    export_animations=True,
    export_animation_mode='SCENE',
    export_anim_scene_split_object=False,
    export_nla_strips_merged_animation_name='Explode',
    export_anim_slide_to_zero=True,
    export_cameras=False,
    export_lights=False,
)

# ===================== 9. STUDIO TURNAROUND + EXPLODED + X-RAY RENDERS =====================
configure_cycles_studio(samples=64, res_x=1024, res_y=768, engine="CYCLES", device="auto")
create_studio_cyclorama(floor_z=0.0)
cyc_mat = bpy.data.materials.get("Cyclorama_Mat")
if cyc_mat and cyc_mat.use_nodes:
    for node in cyc_mat.node_tree.nodes:
        if node.type == 'BSDF_PRINCIPLED':
            node.inputs["Base Color"].default_value = (0.78, 0.78, 0.79, 1.0)
            node.inputs["Roughness"].default_value = 0.65
if scene.world and scene.world.use_nodes:
    for node in scene.world.node_tree.nodes:
        if node.type == 'BACKGROUND':
            node.inputs["Color"].default_value = (0.80, 0.80, 0.82, 1.0)
            node.inputs["Strength"].default_value = 0.68

setup_studio_softbox_rig(target_center=(0.0, 0.005, 0.040))

# Frame 1 — Closed Exterior Studio Views
scene.frame_set(1)
views = [
    ("front.png", ( 0.000, -0.390, 0.072), (0.0, 0.005, 0.040), 50.0),
    ("hero.png",  ( 0.228, -0.342, 0.148), (0.0, 0.005, 0.040), 50.0),
    ("side.png",  ( 0.415,  0.005, 0.046), (0.0, 0.005, 0.040), 50.0),
    ("top.png",   ( 0.000,  0.005, 0.395), (0.0, 0.005, 0.040), 50.0),
    ("rear.png",  ( 0.218,  0.362, 0.132), (0.0, 0.005, 0.040), 50.0),
]
for fn, loc, tgt, lens in views:
    cam = add_studio_camera(location=loc, target=tgt, lens=lens)
    scene.camera = cam
    scene.render.filepath = os.path.join(OUT_DIR, fn)
    bpy.ops.render.render(write_still=True)

# Frame 61 — Hero Exploded View showing ALL 23 internal components!
scene.frame_set(61)
cam_ex = add_studio_camera(location=(0.405, -0.530, 0.275), target=(0.0, 0.002, 0.098), lens=42.0)
scene.camera = cam_ex
scene.render.filepath = os.path.join(OUT_DIR, "exploded.png")
bpy.ops.render.render(write_still=True)

# Export static CAD-scale mm Z-up GLB (Frame 1, no animation)
scene.frame_set(1)
# Remove animation data before scaling to mm so cad.glb is pure static assembly
for _o in bpy.data.objects:
    if _o.animation_data:
        _o.animation_data_clear()
for _o in bpy.data.objects:
    if _o.type == 'MESH' and not _o.name.startswith("Cyclorama") and not _o.name.startswith("Studio"):
        _o.scale = (1000.0, 1000.0, 1000.0)
bpy.ops.object.select_all(action='DESELECT')
for _o in bpy.data.objects:
    if _o.type == 'MESH' and not _o.name.startswith("Cyclorama") and not _o.name.startswith("Studio"):
        _o.select_set(True)
bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
bpy.ops.export_scene.gltf(
    filepath=os.path.join(CAD_DIR, "neko_rover_cad.glb"),
    export_format='GLB',
    use_selection=True,
    export_apply=True,
    export_yup=False,
    export_normals=True,
    export_materials='EXPORT',
    export_animations=False,
    export_cameras=False,
    export_lights=False,
)
print("SHOWCASE BUILD COMPLETE:", os.path.getsize(os.path.join(CAD_DIR, "neko_rover_web.glb")), "bytes")
