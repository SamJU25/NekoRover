import bpy, bmesh, math, os, sys, json, random
from mathutils import Matrix, Vector

# NekoRover 4WD v6.2 — High-Detail Full-BOM Assembly Showcase Builder
# - Natural (Neutral squircle) cyan eyes on front IPS display
# - High-detail RoboticsBD hardware with crisp packed PCB silkscreen, IC gull-wing legs, toothed N20 gears, LiPo & 1000uF labels
# - Morph-target (Shape Key) animated wires & 20mm Kapton FPC ribbon: BOTH endpoints stay 100% attached at every Explode frame!
# - Exports `cad/part_callouts.json` with exact closed & exploded 3D coordinates for numbered 1..24 assembly guide pins

MM = 0.001
BASE_DIR  = os.path.dirname(os.path.dirname(os.path.abspath(__file__))) if "__file__" in globals() else r"D:\Projects\NekoRover"
CAD_DIR   = os.path.join(BASE_DIR, "cad")
TEX_DIR   = os.path.join(CAD_DIR, "textures")
OUT_DIR   = os.path.join(BASE_DIR, "renders")
ASM_BLEND = os.path.join(CAD_DIR, "neko_rover_assembly.blend")
os.makedirs(CAD_DIR, exist_ok=True)
os.makedirs(OUT_DIR, exist_ok=True)
if CAD_DIR not in sys.path:
    sys.path.insert(0, CAD_DIR)

import hw_parts_realistic as hwp
from hw_parts_realistic import (
    assign_mat, shade_smooth, apply_sharp_flats, bool_op,
    make_box, make_cyl, make_rrect_prism,
)

bpy.ops.wm.read_factory_settings(use_empty=True)

# ===================== PROCEDURAL NORMAL MAPS + PACKED HARDWARE TEXTURES =====================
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
            nx, ny_, nz_ = -dx, -dy, 1.0
            inv = 1.0 / math.sqrt(nx * nx + ny_ * ny_ + nz_ * nz_)
            pixels[idx]     = 0.5 + 0.5 * nx * inv
            pixels[idx + 1] = 0.5 + 0.5 * ny_ * inv
            pixels[idx + 2] = 0.5 + 0.5 * nz_ * inv
            pixels[idx + 3] = 1.0
            idx += 4
    img.pixels.foreach_set(pixels)
    img.pack()
    return img

tex_pla_normal    = make_seamless_normal_img("PLA_Matte_Normal",    size=256, grain_amp=0.24, seed=11)
tex_rubber_normal = make_seamless_normal_img("Rubber_Grain_Normal", size=256, grain_amp=0.75, seed=29)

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

def make_tex_mat(name, png_name, rough=0.36, metallic=0.0, coat=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.inputs["Roughness"].default_value = rough
    bsdf.inputs["Metallic"].default_value = metallic
    if "Coat Weight" in bsdf.inputs:
        bsdf.inputs["Coat Weight"].default_value = coat
    img_path = os.path.join(TEX_DIR, png_name)
    img = bpy.data.images.load(img_path, check_existing=True)
    img.pack()
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = img
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    return m

# Dedicated exterior shell materials (cleanly ghosted in X-Ray mode)
mat_white       = make_pbr_mat("Matte_Pure_White",      (0.68, 0.68, 0.67, 1.0), rough=0.72, spec=0.16, normal_img=tex_pla_normal,    norm_str=0.12)
mat_charcoal    = make_pbr_mat("Matte_Charcoal",        (0.032, 0.034, 0.038, 1.0), rough=0.58, spec=0.24, normal_img=tex_pla_normal, norm_str=0.12)
mat_bezel_pla   = make_pbr_mat("Matte_Black_PLA",       (0.026, 0.028, 0.032, 1.0), rough=0.56, spec=0.24, normal_img=tex_pla_normal, norm_str=0.12)
mat_door_pla    = make_pbr_mat("Door_Charcoal_PLA",     (0.032, 0.034, 0.038, 1.0), rough=0.58, spec=0.24, normal_img=tex_pla_normal, norm_str=0.12)
mat_rim_white   = make_pbr_mat("Rim_Satin_White",       (0.78, 0.78, 0.79, 1.0), rough=0.46, spec=0.28)
mat_tire        = make_pbr_mat("Satin_Rubber_Tire",     (0.020, 0.021, 0.023, 1.0), rough=0.76, spec=0.16, normal_img=tex_rubber_normal, norm_str=0.38)
mat_visor       = make_pbr_mat("Obsidian_Visor",        (0.002, 0.0025, 0.004, 1.0), rough=0.10, coat=0.25, spec=0.20)
mat_sensor_dark = make_pbr_mat("Sensor_Chamber_Black",  (0.008, 0.009, 0.011, 1.0), rough=0.68, spec=0.14)
mat_trim        = make_pbr_mat("Anodized_Dark",         (0.022, 0.024, 0.028, 1.0), rough=0.36, coat=0.08, spec=0.32)
mat_steel       = make_pbr_mat("Brushed_Steel",         (0.62, 0.65, 0.68, 1.0), rough=0.26, metallic=0.90)
mat_screw_blk   = make_pbr_mat("Screw_Black_Oxide",     (0.08, 0.085, 0.095, 1.0), rough=0.32, metallic=0.85)
mat_gold        = make_pbr_mat("USB_Gold_Pins",         (0.85, 0.66, 0.22, 1.0), rough=0.22, metallic=0.94)
mat_lens_blue   = make_pbr_mat("Camera_AR_Glass",       (0.02, 0.06, 0.14, 1.0), rough=0.05, coat=0.45, spec=0.80)
mat_cyan        = make_pbr_mat("IPS_Cyan_Glow",         (0.10, 0.88, 1.0, 1.0),  rough=0.05, emission=(0.12, 0.88, 1.0, 1.0), em_str=4.2)
mat_led_bar     = make_pbr_mat("Status_White_Diffuser", (0.86, 0.86, 0.85, 1.0), rough=0.42, spec=0.22, emission=(0.96, 0.97, 0.98, 1.0), em_str=0.45)
mat_chg_led     = make_pbr_mat("Charge_LED_Green",      (0.10, 1.0, 0.35, 1.0),  rough=0.08, emission=(0.10, 1.0, 0.35, 1.0), em_str=5.5)

mats = {
    "deck":        make_pbr_mat("Deck_Slate",        (0.14, 0.155, 0.18, 1.0),  rough=0.56, spec=0.22, normal_img=tex_pla_normal, norm_str=0.10),
    "pcb_black":   make_pbr_mat("PCB_Matte_Black",   (0.032, 0.036, 0.044, 1.0), rough=0.42, spec=0.35),
    "pcb_green":   make_pbr_mat("PCB_Emerald",       (0.022, 0.28, 0.13, 1.0),  rough=0.38, spec=0.40),
    "pcb_blue":    make_pbr_mat("PCB_Royal_Blue",    (0.032, 0.17, 0.46, 1.0),  rough=0.38, spec=0.40),
    "pcb_red":     make_pbr_mat("PCB_Crimson",       (0.46, 0.045, 0.055, 1.0), rough=0.38, spec=0.40),
    "pcb_purple":  make_pbr_mat("PCB_Violet",        (0.18, 0.055, 0.34, 1.0),  rough=0.38, spec=0.40),
    "term_green":  make_pbr_mat("Terminal_Green",    (0.06, 0.48, 0.16, 1.0),   rough=0.44, spec=0.30),
    "ic_epoxy":    make_pbr_mat("IC_Epoxy",          (0.018, 0.019, 0.022, 1.0), rough=0.46, spec=0.30),
    "brass":       make_pbr_mat("N20_Brass",         (0.76, 0.58, 0.20, 1.0),   rough=0.26, metallic=0.92),
    "steel":       mat_steel,
    "screw_blk":   mat_screw_blk,
    "gold":        mat_gold,
    "trim":        mat_trim,
    "sensor_dark": mat_sensor_dark,
    "lens_blue":   mat_lens_blue,
    "cyan":        mat_cyan,
    "chg_led":     mat_chg_led,
    "lipo_foil":   make_pbr_mat("LiPo_Foil",         (0.68, 0.71, 0.75, 1.0),   rough=0.26, metallic=0.88),
    "kapton":      make_pbr_mat("Kapton_Amber",      (0.76, 0.45, 0.06, 1.0),   rough=0.26, coat=0.35, spec=0.55),
    "spk_body":    make_pbr_mat("Speaker_ABS",       (0.042, 0.045, 0.052, 1.0), rough=0.52, spec=0.25),
    "spk_cone":    make_pbr_mat("Speaker_Cone",      (0.11, 0.115, 0.125, 1.0), rough=0.72, spec=0.14),
    "ir_rx":       make_pbr_mat("IR_Blue_Diode",     (0.10, 0.24, 0.58, 1.0),   rough=0.12, coat=0.45),
    "ir_tx":       make_pbr_mat("IR_Clear_Diode",    (0.72, 0.78, 0.85, 1.0),   rough=0.10, coat=0.55),
    "led_pkg":     make_pbr_mat("LED_5050_White",    (0.88, 0.89, 0.90, 1.0),   rough=0.30, spec=0.35),
    "tft_back":    make_pbr_mat("TFT_Backplate",     (0.58, 0.62, 0.66, 1.0),   rough=0.34, metallic=0.82),
    # Crisp silkscreen & component label textured materials (packed into .glb!)
    "tex_esp_pcb": make_tex_mat("Tex_ESP32_PCB",     "pcb_esp32_top.png", rough=0.40),
    "tex_esp_rf":  make_tex_mat("Tex_ESP32_RF",      "esp32_rf.png",     rough=0.28, metallic=0.78),
    "tex_lipo":    make_tex_mat("Tex_LiPo_Label",    "lipo_label.png",   rough=0.30, metallic=0.65),
    "tex_cap":     make_tex_mat("Tex_Cap_1000uF",    "cap_sleeve.png",   rough=0.24, coat=0.25),
    "tex_mpu":     make_tex_mat("Tex_PCB_MPU6050",   "pcb_mpu6050.png",  rough=0.38),
    "tex_drv":     make_tex_mat("Tex_PCB_DRV8833",   "pcb_drv8833.png",  rough=0.38),
    "tex_mp":      make_tex_mat("Tex_PCB_MP1584",    "pcb_mp1584.png",   rough=0.38),
    "tex_amp":     make_tex_mat("Tex_PCB_MAX98357",  "pcb_max98357.png", rough=0.38),
    "tex_chg":     make_tex_mat("Tex_PCB_Charger",   "pcb_charger.png",  rough=0.38),
    "tex_bms":     make_tex_mat("Tex_PCB_BMS",       "pcb_bms.png",      rough=0.38),
    "tex_tft":     make_tex_mat("Tex_PCB_TFT",       "pcb_tft.png",      rough=0.38),
    # Wire insulation & resistor bands
    "wire_red":    make_pbr_mat("Wire_Red",          (0.62, 0.06, 0.06, 1.0),   rough=0.52),
    "wire_blk":    make_pbr_mat("Wire_Black",        (0.02, 0.022, 0.025, 1.0), rough=0.52),
    "wire_yel":    make_pbr_mat("Wire_Yellow",       (0.78, 0.62, 0.06, 1.0),   rough=0.50),
    "wire_grn":    make_pbr_mat("Wire_Green",        (0.08, 0.45, 0.18, 1.0),   rough=0.50),
    "wire_blu":    make_pbr_mat("Wire_Blue",         (0.08, 0.28, 0.68, 1.0),   rough=0.50),
    "wire_org":    make_pbr_mat("Wire_Orange",       (0.78, 0.30, 0.05, 1.0),   rough=0.50),
    "wire_wht":    make_pbr_mat("Wire_White",        (0.82, 0.83, 0.85, 1.0),   rough=0.50),
    "wire_prp":    make_pbr_mat("Wire_Purple",       (0.36, 0.14, 0.56, 1.0),   rough=0.50),
    "res_blue":    make_pbr_mat("Resistor_Film_Blue", (0.14, 0.42, 0.64, 1.0),  rough=0.34),
    "band_brown":  make_pbr_mat("Band_Brown",        (0.28, 0.12, 0.04, 1.0),   rough=0.40),
    "band_red":    make_pbr_mat("Band_Red",          (0.68, 0.06, 0.06, 1.0),   rough=0.40),
    "band_orange": make_pbr_mat("Band_Orange",       (0.82, 0.34, 0.04, 1.0),   rough=0.40),
    "band_green":  make_pbr_mat("Band_Green",        (0.08, 0.46, 0.16, 1.0),   rough=0.40),
}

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

# ===================== 1. EXACT v6.0 ENCLOSURE PARAMETERS =====================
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

# Append ALL 6 REAL 3D-printed STL parts directly from v6.0 assembly (100% 1:1 with printed supports, stops, bosses & ledges!)
chassis_black = append_from_assembly("01_chassis_base",       "Rover_Black_Chassis", mat_charcoal)
shell_white   = append_from_assembly("02_upper_shell",        "Rover_White_Shell",   mat_white)
batt_door     = append_from_assembly("03_battery_door",       "Rear_Battery_Door",   mat_door_pla)
visor_bezel   = append_from_assembly("04_visor_bezel_frame",  "Front_Visor_Bezel",   mat_bezel_pla)
int_deck      = append_from_assembly("05_internal_deck",      "INT_Internal_Deck",   mats["deck"])
top_diffuser  = append_from_assembly("06_top_light_diffuser", "Top_Bar_Diffuser",    mat_led_bar)

# Glossy black active IPS LCD glass + Natural rounded squircle eyes seated 100% FLUSH on #8 IPS panel (dp_can front = -4.5 mm!)
visor_glass = make_rrect_prism("IPS_169_Glass", 'Y', (0, ips_y - 4.15 * ny, ips_z - 4.15 * nz),
                               34.2, 27.2, 0.8, 3.6, arc_segs=20, mat=mat_visor, rot=(-FACE_TILT_RAD, 0, 0))
apply_sharp_flats(visor_glass, angle_deg=30.0)

eye_rig = bpy.data.objects.new("Eye_Rig", None)
bpy.context.collection.objects.link(eye_rig)
eye_rig.location = (0, (ips_y - 3.68 * ny) * MM, (ips_z - 3.68 * nz) * MM)
eye_rig.rotation_euler = (-FACE_TILT_RAD, 0, 0)
eye_objs = []
for side in (-1, 1):
    eo = make_rrect_prism(f"Eye_Arc_{side}", 'Y', (side * 6.9, 0.0, -0.4), 9.6, 10.6, 0.24, 3.2, arc_segs=16, mat=mat_cyan)
    eo.parent = eye_rig
    eye_objs.append(eo)

# ===================== 4. 4x REAL 44x18 mm RBD-1069 RUBBER WHEELS =====================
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

wheel_groups = {}
for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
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

        wheel_groups[(axle_tag, side)] = (side, [tire_o, treads_o, rim_o, vent_o, spokes_o])

apply_sharp_flats(shell_white, angle_deg=30.0)

# ===================== 5. BUILD ALL 23 DETAILED PARTS + 13 SCREWS + MORPH-ATTACHED WIRES =====================
cfg = dict(
    ips_y=ips_y, ips_z=ips_z, cam_y=cam_y, cam_z=cam_z,
    ny=ny, nz=nz, FACE_TILT_RAD=FACE_TILT_RAD,
    ROOF_IN_Z=ROOF_IN_Z, AXLE_F_Y=AXLE_F_Y, AXLE_R_Y=AXLE_R_Y, WHEEL_OD_R=WHEEL_OD_R,
)
hw = hwp.build_all_realistic_hardware(cfg, mats)

# Master explode delta dictionary (mm) — strictly non-overlapping vertical/radial strata!
# Every adjacent pair has >= +4.5 mm clearance at t=1.0, and bottom M2.5 screws stay >= +2.9 mm above floor Z=0!
D = {
    "diffuser": (  0.0,   0.0, 202.0),
    "shell":    (  0.0,   0.0, 176.0),
    "roof":     (  0.0,   0.0, 104.0),
    "spk":      (  0.0,   0.0,  82.0),
    "door_sc":  (  0.0,  82.0,  14.0),
    "door":     (  0.0,  64.0,  14.0),
    "lipo":     ( -6.0,  34.0,  18.0),
    "bms":      ( 14.0,  38.0,  18.0),
    "chg":      (-16.0,  44.0,  42.0),
    "sw":       ( 16.0,  44.0,  42.0),
    "bezel":    (  0.0, -76.0,  22.0),
    "disp":     (  0.0, -48.0,  18.0),
    "cam":      (  0.0, -30.0,  48.0),
    "tof":      (  0.0, -30.0,  48.0),
    "esp32":    (  0.0,   0.0,  68.0),
    "drv":      (  0.0,   0.0,  56.0),
    "mp":       (  0.0,   0.0,  56.0),
    "amp":      (  0.0,   0.0,  56.0),
    "imu":      (  0.0,   0.0,  56.0),
    "cap":      (  0.0,   0.0,  56.0),
    "res":      (  0.0,   0.0,  56.0),
    "deck_sc":  (  0.0,   0.0,  42.0),
    "deck":     (  0.0,   0.0,  32.0),
    "chassis":  (  0.0,   0.0,  14.0),
    "bot_sc":   (  0.0,   0.0,  -6.0),
    "cliff_L":  ( -8.0, -56.0,   8.0),
    "cliff_R":  (  8.0, -56.0,   8.0),
    "n20_L":    (-36.0,   0.0,  14.0),
    "n20_R":    ( 36.0,   0.0,  14.0),
    "wheel_L":  (-62.0,   0.0,  14.0),
    "wheel_R":  ( 62.0,   0.0,  14.0),
}

# Build ALL morph-target animated wires from EXACT top-facing pin coordinates along collision-free corridors!
morph_wires = hwp.build_morph_wires(cfg, mats, D, hw["pins"])
wire_hits = hwp.audit_wire_clearances(morph_wires, D)
with open(os.path.join(CAD_DIR, "wire_audit.json"), "w", encoding="utf-8") as f:
    json.dump({"wire_count": len(morph_wires), "wall_collisions": len(wire_hits), "hits": wire_hits[:20]}, f, indent=2)
print(f"WIRE CLEARANCE AUDIT (Basis + Exploded): {len(morph_wires)} wires, {len(wire_hits)} wall collisions")

# ===================== 6. FLATTEN HIERARCHY, APPLY TRANSFORMS & PRESERVE SILKSCREEN UVs =====================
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
# Apply transforms ONLY to non-shape-key meshes (morph wires are already at world origin (0,0,0)!)
bpy.ops.object.select_all(action='DESELECT')
for _o in bpy.data.objects:
    if _o.type == 'MESH' and not _o.data.shape_keys:
        _o.select_set(True)
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

def apply_box_uvs_missing_only(obj, scale_per_m=32.0):
    """Adds seamless box UVs ONLY to meshes that don't already carry custom PCB/label UVs."""
    if obj.data.uv_layers and len(obj.data.uv_layers) > 0:
        # Preserve custom silkscreen/label UVs on textured hardware!
        for mat in obj.data.materials:
            if mat and mat.name.startswith("Tex_"):
                return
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
    if _o.type == 'MESH' and not _o.data.shape_keys:
        apply_box_uvs_missing_only(_o, scale_per_m=32.0)

# ===================== 7. KEYFRAME RIGID PARTS + MORPH-TARGET WIRES TOGETHER =====================
explode_map = {}
def reg_explode(objs, key):
    delta_mm = D[key]
    for o in objs:
        explode_map[o.name] = Vector((delta_mm[0] * MM, delta_mm[1] * MM, delta_mm[2] * MM))

reg_explode([top_diffuser], "diffuser")
reg_explode([shell_white],  "shell")
reg_explode([hw["mic"], hw["ttp"], hw["leds"]], "roof")
reg_explode([hw["spk"]],    "spk")
reg_explode([hw["door_screw"]], "door_sc")
reg_explode([batt_door],    "door")
reg_explode([hw["lipo"]],   "lipo")
reg_explode([hw["bms"]],    "bms")
reg_explode([hw["chg"]],    "chg")
reg_explode([hw["sw"]],     "sw")
reg_explode([visor_bezel], "bezel")
reg_explode([hw["disp"], visor_glass] + eye_objs, "disp")
reg_explode([hw["cam"]],    "cam")
reg_explode([hw["tof"]],    "tof")
reg_explode([hw["esp32"]],  "esp32")
reg_explode(hw["deck_screws"], "deck_sc")
reg_explode([hw["drv"]],    "drv")
reg_explode([hw["mp"]],     "mp")
reg_explode([hw["amp"]],    "amp")
reg_explode([hw["imu"]],    "imu")
reg_explode([hw["cap"]],    "cap")
reg_explode([hw["resistors"]], "res")
reg_explode([int_deck],     "deck")
reg_explode([chassis_black], "chassis")
reg_explode(hw["bottom_screws"], "bot_sc")
for side, cl in hw["cliffs"]:
    reg_explode([cl], "cliff_L" if side < 0 else "cliff_R")
for side, nm in hw["n20s"]:
    reg_explode([nm], "n20_L" if side < 0 else "n20_R")
for (_, side), (_, w_objs) in wheel_groups.items():
    reg_explode(w_objs, "wheel_L" if side < 0 else "wheel_R")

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
    for w in morph_wires:
        sk = w.data.shape_keys.key_blocks["Exploded"]
        sk.value = ease
        sk.keyframe_insert(data_path="value", frame=frame)

scene.frame_set(61)
bpy.context.view_layer.update()

# Automated Exploded (Frame 61) AABB Part-to-Part Collision Audit!
def audit_exploded_aabbs():
    part_groups = [
        ("01_chassis_base", [chassis_black]),
        ("02_upper_shell",  [shell_white]),
        ("03_battery_door", [batt_door]),
        ("04_visor_bezel",  [visor_bezel]),
        ("05_internal_deck",[int_deck]),
        ("06_top_diffuser", [top_diffuser]),
        ("ESP32_S3_CAM",    [hw["esp32"]]),
        ("IPS_Display",     [hw["disp"], visor_glass] + eye_objs),
        ("OV2640_Camera",   [hw["cam"]]),
        ("VL53L0X_ToF",     [hw["tof"]]),
        ("DRV8833",         [hw["drv"]]),
        ("MP1584EN",        [hw["mp"]]),
        ("MAX98357A",       [hw["amp"]]),
        ("MPU6050",         [hw["imu"]]),
        ("Cap_1000uF",      [hw["cap"]]),
        ("Resistors",       [hw["resistors"]]),
        ("Speaker",         [hw["spk"]]),
        ("INMP441_Mic",     [hw["mic"]]),
        ("TTP223_Touch",    [hw["ttp"]]),
        ("WS2812B_LEDs",    [hw["leds"]]),
        ("LiPo_2S",         [hw["lipo"]]),
        ("BMS_5A",          [hw["bms"]]),
        ("Charger_2S",      [hw["chg"]]),
        ("SPDT_Switch",     [hw["sw"]]),
        ("Cliff_L",         [hw["cliffs"][0][1]]),
        ("Cliff_R",         [hw["cliffs"][1][1]]),
        ("N20_L",           [nm for s, nm in hw["n20s"] if s < 0]),
        ("N20_R",           [nm for s, nm in hw["n20s"] if s > 0]),
        ("Wheels_L",        [o for (_, s), (_, objs) in wheel_groups.items() if s < 0 for o in objs]),
        ("Wheels_R",        [o for (_, s), (_, objs) in wheel_groups.items() if s > 0 for o in objs]),
        ("Deck_Screws",     hw["deck_screws"]),
        ("Bottom_Screws",   hw["bottom_screws"]),
        ("Door_Screw",      [hw["door_screw"]]),
    ]
    aabbs = []
    floor_clips = []
    for label, objs in part_groups:
        xs, ys, zs = [], [], []
        for o in objs:
            for c in o.bound_box:
                w = o.matrix_world @ Vector(c)
                xs.append(w.x / MM); ys.append(w.y / MM); zs.append(w.z / MM)
        bb = (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs))
        aabbs.append((label, bb))
        if bb[4] < 0.0:
            floor_clips.append({"part": label, "z_min_mm": round(bb[4], 2)})
    overlaps = []
    for i in range(len(aabbs)):
        la, a = aabbs[i]
        for j in range(i + 1, len(aabbs)):
            lb, b = aabbs[j]
            ox = min(a[1], b[1]) - max(a[0], b[0])
            oy = min(a[3], b[3]) - max(a[2], b[2])
            oz = min(a[5], b[5]) - max(a[4], b[4])
            if ox > 0.2 and oy > 0.2 and oz > 0.2:
                overlaps.append({"a": la, "b": lb, "overlap_mm": [round(ox, 2), round(oy, 2), round(oz, 2)]})
    return {"part_groups": len(aabbs), "exploded_overlaps": len(overlaps), "floor_clips": len(floor_clips), "overlaps": overlaps, "floor_clip_list": floor_clips}

exp_audit = audit_exploded_aabbs()
with open(os.path.join(CAD_DIR, "exploded_audit.json"), "w", encoding="utf-8") as f:
    json.dump(exp_audit, f, indent=2)
print(f"EXPLODED AABB AUDIT: {exp_audit['part_groups']} groups, {exp_audit['exploded_overlaps']} overlaps, {exp_audit['floor_clips']} floor clips")

scene.frame_set(1)
bpy.context.view_layer.update()

# ===================== 8. EXPORT EXACT 1..24 NUMBERED ASSEMBLY CALLOUTS JSON =====================
# Blender (X, Y, Z) -> glTF Y-up (X, Z, -Y) in meters!
def bl_to_gltf(v_mm):
    return [round(v_mm[0] * MM, 5), round(v_mm[2] * MM, 5), round(-v_mm[1] * MM, 5)]

def obj_center_mm(obj):
    pts = [obj.matrix_world @ Vector(c) for c in obj.bound_box]
    c = sum(pts, Vector((0, 0, 0))) / 8.0
    return (c.x / MM, c.y / MM, c.z / MM)

callout_specs = [
    ( 1, "01_chassis_base",    "STL #1",   "Chassis Base (Black PLA+)",         "Mount 4× N20 motors & slide 2× cliff IRs into 10.8 mm channels",       "Fasteners: 4× M2.5×8 bottom screws to upper shell", chassis_black, "chassis"),
    ( 2, "02_upper_shell",     "STL #2",   "Upper Shell (White PLA+)",          "Houses speaker stops, rear USB-C/switch stops & M2.5 bosses",         "Fasteners: 4× M2.5×8 from underside", shell_white,   "shell"),
    ( 3, "03_battery_door",    "STL #3",   "Rear Battery Door (Black PLA+)",    "Closes rear 2S LiPo bay flush with upper shell",                      "Fastener: 1× M2×6 screw into top tab boss", batt_door,     "door"),
    ( 4, "04_visor_bezel",     "STL #4",   "Front Visor Bezel (Black PLA+)",    "Rear 48.6 mm IPS guide rails + upper OV2640/VL53L0X bay",             "Press-fits flush into front upper shell pocket", visor_bezel,   "bezel"),
    ( 5, "05_internal_deck",   "STL #5",   "Internal Deck (Grey PLA+)",         "Center 16×24 mm wire slot, ESP32 rails & 1000µF saddle",              "Fasteners: 8× M2×6 screws into N20 cradles", int_deck,      "deck"),
    ( 6, "06_top_diffuser",    "STL #6",   "Top Light Diffuser (White 10%)",    "Snap-fits into roof slot above 2× WS2812B LEDs",                      "Print in WHITE PLA+ at 10% infill", top_diffuser,  "diffuser"),
    ( 7, "RBD-2789",           "RBD-2789", "ESP32-S3-CAM N16R8",                "Seats flush in deck rails, dual USB-C facing rear",                   "5V←Buck · GND←Star · Flash via UART USB-C (SW OFF)", hw["esp32"],   "esp32"),
    ( 8, "RBD-3802",           "RBD-3802", "1.69\" ST7789V2 IPS Display",       "Slides into rear bezel guide rails (48.6 mm gap)",                    "VCC/BLK→3.3V · GND/CS→GND · SCL→G39 · SDA→G38 · DC→G0 · RES→RST", hw["disp"],    "disp"),
    ( 9, "OV2640",             "Bundled",  "OV2640 Camera + 20 mm FPC",         "Centers in upper visor window behind glass",                          "24-pin Kapton FPC ribbon → ESP32-S3 FPC latch", hw["cam"],     "cam"),
    (10, "RBD-3099",           "RBD-3099", "VL53L0X Laser ToF Sensor",          "Mounts beside OV2640 in upper optical bay",                           "VIN→3.3V · GND→GND · SCL→GPIO 20 · SDA→GPIO 19 (0x29)", hw["tof"],     "tof"),
    (11, "RBD-0951",           "RBD-0951", "4× N20 6V 200RPM Motors",           "Seat in chassis cradles; leads route around left deck edge to DRV8833", "Left pair→DRV AOUT1/2 · Right pair→DRV BOUT1/2", hw["n20s"][1][1], "n20_R"),
    (12, "RBD-1069",           "RBD-1069", "4× 44×18 mm Rubber Wheels",         "Press onto N20 3 mm D-shafts after closing upper shell",              "3PI miniQ 44×18 mm rubber tires", wheel_groups[("F", 1)][1][0], "wheel_R"),
    (13, "RBD-3456",           "RBD-3456", "DRV8833 Dual Motor Driver",         "Left-rear deck wing on foam pad",                                     "VM→2S VBAT+ · EEP→3.3V · AIN1/2→G45/46 · BIN1/2→G41/42", hw["drv"],     "drv"),
    (14, "RBD-1769",           "RBD-1769", "Mini MP1584EN 5V Buck",             "Right-rear deck wing; trim to 5.00 V BEFORE wiring ESP32!",           "IN+←SPDT Switch · OUT+ (5.00V)→1000µF/ESP32/Amp/IMU", hw["mp"],      "mp"),
    (15, "RBD-2919",           "RBD-2919", "MAX98357A I2S 3W Amp",              "Left-front deck wing on foam pad; GAIN floating (9 dB)",              "VIN→5V · LRC→G21 · BCLK→G47 · DIN→G40 · SPK±→Speaker", hw["amp"],     "amp"),
    (16, "RBD-0104",           "RBD-0104", "GY-521 MPU-6050 6-DOF IMU",         "Right-front deck wing on 1.5 mm foam tape (no pin headers!)",         "VCC→5V · GND→GND · SCL→GPIO 20 · SDA→GPIO 19 (0x68)", hw["imu"],     "imu"),
    (17, "RBD-4226",           "RBD-4226", "1000µF 50V Buffer Capacitor",       "Horizontal in rear deck saddle; white stripe = negative (-)",         "+ lead→5V Rail · - lead (stripe)→Star GND", hw["cap"],     "cap"),
    (18, "RBD-2307",           "RBD-2307", "3W 8Ω Enclosed Speaker",            "Seats flush on inner roof between Spk_Stop_F/R ribs",                 "Red/Black wire along left wall → MAX98357A green terminal", hw["spk"],     "spk"),
    (19, "RBD-3973",           "RBD-3973", "INMP441 I2S MEMS Mic",              "Adheres flush under roof pinhole with acoustic gasket",               "VDD→3.3V · GND/L/R→GND · SD→G3 · WS→G21 · SCK→G47", hw["mic"],     "roof"),
    (20, "RBD-1347",           "RBD-1347", "TTP223 Capacitive Touch",           "Adheres flush under inner roof right side",                           "VCC→3.3V · GND→GND · I/O→GPIO 14 (active HIGH)", hw["ttp"],     "roof"),
    (21, "RBD-2323",           "RBD-2323", "2× WS2812B RGB LEDs",               "Mounted side-by-side under white roof diffuser",                      "5V→5V · GND→GND · DIN→GPIO 48 via 220 Ω resistor", hw["leds"],    "roof"),
    (22, "RBD-0693",           "RBD-0693", "2× TCRT5000 Cliff IR Sensors",      "Slide into 10.8 mm bottom channels; wires via center deck slot",      "VCC→3.3V ONLY · L DOUT (15kΩ) + R DOUT (30kΩ) → GPIO 2", hw["cliffs"][0][1], "cliff_L"),
    (23, "RBD-1073",           "RBD-1073", "2× 600mAh 25C LiPo + 5A BMS",       "Seated on rear floor ribs; round BMS at 55° in right pocket",         "Cells→BMS B+/BM/B- · P+/P-→Charger & SPDT Switch", hw["lipo"],    "lipo"),
    (24, "RBD-3162",           "RBD-3162", "2S Type-C Charger + SPDT Switch",   "Seated between rear shell stops at Z=49.5 mm below speaker",          "Charger B+/B-←BMS P+/P- · Switch inline on VBAT+", hw["chg"],     "chg"),
]

callouts = []
for num, pid, sku, title, note, wiring, obj, dkey in callout_specs:
    c_mm = obj_center_mm(obj)
    d_mm = D[dkey]
    e_mm = (c_mm[0] + d_mm[0], c_mm[1] + d_mm[1], c_mm[2] + d_mm[2])
    callouts.append({
        "num": num, "id": pid, "sku": sku, "title": title, "note": note, "wiring": wiring,
        "closed": bl_to_gltf(c_mm),
        "exploded": bl_to_gltf(e_mm),
    })

with open(os.path.join(CAD_DIR, "part_callouts.json"), "w", encoding="utf-8") as f:
    json.dump({"version": "v6.7", "parts": callouts}, f, indent=2)

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(CAD_DIR, "neko_rover_showcase.blend"))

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
    export_morph=True,
    export_morph_animation=True,
    export_cameras=False,
    export_lights=False,
)

# ===================== 9. STUDIO TURNAROUND + EXPLODED RENDERS =====================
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

scene.frame_set(61)
cam_ex = add_studio_camera(location=(0.520, -0.680, 0.340), target=(0.0, 0.002, 0.130), lens=42.0)
scene.camera = cam_ex
scene.render.filepath = os.path.join(OUT_DIR, "exploded.png")
bpy.ops.render.render(write_still=True)

# Export static CAD-scale mm Z-up GLB (Frame 1)
scene.frame_set(1)
for _o in bpy.data.objects:
    if _o.animation_data:
        _o.animation_data_clear()
    if _o.type == 'MESH' and _o.data.shape_keys:
        _o.shape_key_clear()
bpy.ops.object.select_all(action='DESELECT')
for _o in bpy.data.objects:
    if _o.type == 'MESH' and not _o.name.startswith("Cyclorama") and not _o.name.startswith("Studio"):
        _o.scale = (1000.0, 1000.0, 1000.0)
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
print("SHOWCASE v6.2 COMPLETE:", os.path.getsize(os.path.join(CAD_DIR, "neko_rover_web.glb")), "bytes")
