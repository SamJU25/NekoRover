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

chassis_black = append_from_assembly("01_chassis_base", "Rover_Black_Chassis", mat_charcoal)
int_deck      = append_from_assembly("05_internal_deck", "INT_Internal_Deck", mats["deck"])

outer_yz = [(-43.5, GROUND_Z), (56.0, GROUND_Z), (62.0, 15.5), (62.0, 65.0), (53.5, ROOF_Z), (-34.0, ROOF_Z), (-47.0, 19.5)]
inner_yz = [(-40.0, GROUND_Z + 2.6), (53.5, GROUND_Z + 2.6), (59.0, 16.5), (59.0, 63.5), (51.5, ROOF_IN_Z), (-31.8, ROOF_IN_Z), (-43.6, 20.5)]
shell_white = make_profile_extrude_x("Rover_White_Shell", outer_yz, BODY_W_MM, bevel_mm=4.2, mat=mat_white, taper_top_mm=2.4)
bool_op(shell_white, make_profile_extrude_x("Inner_Cav", inner_yz, BODY_W_MM - 2 * WALL_MM, bevel_mm=2.0, taper_top_mm=1.8), 'DIFFERENCE', True)
bool_op(shell_white, make_box("Cut_Lo", (0, 0, SPLIT_Z - 50.0), (200, 200, 100)), 'DIFFERENCE', True)

# ===================== 2. FRONT VISOR BEZEL + NATURAL ROUNDED SQUIRCLE CYAN EYES =====================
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

# Natural / Neutral rounded squircle eyes (matching exact 72x80 firmware proportion, NOT happy arcs!)
eye_rig = bpy.data.objects.new("Eye_Rig", None)
bpy.context.collection.objects.link(eye_rig)
eye_rig.location = (0, (ips_y + 0.05 * ny) * MM, (ips_z + 0.05 * nz) * MM)
eye_rig.rotation_euler = (-FACE_TILT_RAD, 0, 0)
eye_objs = []
for side in (-1, 1):
    # 9.6 mm W x 10.6 mm H squircle with 3.2 mm corner radius, 13.8 mm center-to-center IPD
    eo = make_rrect_prism(f"Eye_Arc_{side}", 'Y', (side * 6.9, 0.0, -0.4), 9.6, 10.6, 0.42, 3.2, arc_segs=16, mat=mat_cyan)
    eo.parent = eye_rig
    eye_objs.append(eo)

# ===================== 3. TOP ROOF & REAR PANEL CUTOUTS =====================
bool_op(shell_white, make_rrect_prism("Top_Bar_Cut", 'Z', (0, -20.0, ROOF_Z - 1.3), 29.0, 4.8, 6.0, 2.2), 'DIFFERENCE', True)
top_diffuser = make_rrect_prism("Top_Bar_Diffuser", 'Z', (0, -20.0, ROOF_Z - 0.95), 28.5, 4.3, 1.2, 2.0, mat=mat_led_bar)
apply_sharp_flats(top_diffuser, angle_deg=30.0)

bool_op(shell_white, make_cyl("Mic_Hole", (0, -4.0, ROOF_Z - 1.5), 1.15, 6.0, 'Z', 20), 'DIFFERENCE', True)
for dy_s in (-10.0, -6.0, -2.0, 2.0, 6.0, 10.0):
    bool_op(shell_white, make_rrect_prism(f"Roof_Spk_Slot_{dy_s}", 'Z', (0.0, 23.0 + dy_s, ROOF_Z - 1.3), 40.0, 2.0, 6.0, 0.9), 'DIFFERENCE', True)

bool_op(shell_white, make_box("Rear_Batt_Cut", (0, 61.0, 30.0), (60.0, 8.0, 27.0)), 'DIFFERENCE', True)
bool_op(shell_white, make_box("Rear_Tab_Recess", (0, 61.2, 45.8), (11.0, 3.4, 5.8)), 'DIFFERENCE', True)
bool_op(shell_white, make_rrect_prism("Rear_USBC_Cut", 'Y', (-26.0, 61.0, 49.5), 14.0, 8.2, 8.0, 2.6), 'DIFFERENCE', True)
bool_op(shell_white, make_cyl("Rear_Charge_LED_Hole", (-18.5, 61.0, 49.5), 1.15, 8.0, 'Y', 24), 'DIFFERENCE', True)
bool_op(shell_white, make_rrect_prism("Rear_SW_Cut", 'Y', (18.0, 61.0, 49.5), 11.0, 4.8, 8.0, 1.8), 'DIFFERENCE', True)

batt_door = make_rrect_prism("Rear_Battery_Door", 'Y', (0, 60.8, 30.1), 59.2, 26.4, 2.2, 2.4, mat=mat_door_pla)
bool_op(batt_door, make_box("Door_Top_Tab", (0, 60.8, 45.2), (10.0, 2.2, 6.0), mat=mat_door_pla), 'UNION', True)
bool_op(batt_door, make_cyl("Door_M2_Hole", (0, 60.8, 45.8), 1.15, 6.0, 'Y', 18), 'DIFFERENCE', True)
apply_sharp_flats(batt_door, angle_deg=30.0)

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

        wheel_groups[(axle_tag, side)] = (side, [tire_o, treads_o, rim_o, vent_o, spokes_o])

apply_sharp_flats(shell_white, angle_deg=30.0)

# ===================== 5. BUILD ALL 23 DETAILED PARTS + 13 SCREWS + MORPH-ATTACHED WIRES =====================
cfg = dict(
    ips_y=ips_y, ips_z=ips_z, cam_y=cam_y, cam_z=cam_z,
    ny=ny, nz=nz, FACE_TILT_RAD=FACE_TILT_RAD,
    ROOF_IN_Z=ROOF_IN_Z, AXLE_F_Y=AXLE_F_Y, AXLE_R_Y=AXLE_R_Y, WHEEL_OD_R=WHEEL_OD_R,
)
hw = hwp.build_all_realistic_hardware(cfg, mats)

# Master explode delta dictionary (mm) — shared by rigid parts AND morph-animated wires!
D = {
    "diffuser": (  0.0,   0.0, 142.0),
    "shell":    (  0.0,   0.0, 114.0),
    "roof":     (  0.0,   0.0,  78.0),
    "spk":      (  0.0,   0.0,  52.0),
    "door_sc":  (  0.0,  68.0,   0.0),
    "door":     (  0.0,  52.0,   0.0),
    "lipo":     ( -4.0,  28.0,   2.0),
    "bms":      ( 12.0,  32.0,   2.0),
    "chg":      (-14.0,  36.0,  30.0),
    "sw":       ( 14.0,  36.0,  30.0),
    "bezel":    (  0.0, -58.0,   4.0),
    "disp":     (  0.0, -36.0,   2.0),
    "cam":      (  0.0, -24.0,   8.0),
    "tof":      (  0.0, -24.0,   8.0),
    "esp32":    (  0.0,   0.0,  30.0),
    "deck_sc":  (  0.0,   0.0,  23.0),
    "drv":      (  0.0,   0.0,  15.0),
    "mp":       (  0.0,   0.0,  15.0),
    "amp":      (  0.0,   0.0,  15.0),
    "imu":      (  0.0,   0.0,  15.0),
    "cap":      (  0.0,   0.0,  15.0),
    "res":      (  0.0,   0.0,  15.0),
    "deck":     (  0.0,   0.0,   6.0),
    "chassis":  (  0.0,   0.0,   0.0),
    "bot_sc":   (  0.0,   0.0, -16.0),
    "cliff_L":  ( -4.0, -16.0, -10.0),
    "cliff_R":  (  4.0, -16.0, -10.0),
    "n20_L":    (-14.0,   0.0,   0.0),
    "n20_R":    ( 14.0,   0.0,   0.0),
    "wheel_L":  (-38.0,   0.0,   0.0),
    "wheel_R":  ( 38.0,   0.0,   0.0),
}

# Build ALL 29 morph-target animated wires & FPC ribbon (0% detached at any explode factor!)
morph_wires = hwp.build_morph_wires(cfg, mats, D)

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
reg_explode([visor_bezel, visor_glass] + eye_objs, "bezel")
reg_explode([hw["disp"]],   "disp")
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
    ( 1, "01_chassis_base",    "STL #1",   "Chassis Base (Black PLA+)",         "Mount 4× N20 motors & slide 2× cliff IRs into 10.8 mm channels", chassis_black, "chassis"),
    ( 2, "02_upper_shell",     "STL #2",   "Upper Shell (White PLA+)",          "Lowers onto chassis; fastened from below with 4× M2.5×8 screws", shell_white,   "shell"),
    ( 3, "03_battery_door",    "STL #3",   "Rear Battery Door (Black PLA+)",    "Closes rear LiPo bay with 1× M2×6 screw",                        batt_door,     "door"),
    ( 4, "04_visor_bezel",     "STL #4",   "Front Visor Bezel (Black PLA+)",    "Holds 1.69\" IPS display, OV2640 camera & VL53L0X ToF",          visor_bezel,   "bezel"),
    ( 5, "05_internal_deck",   "STL #5",   "Internal Deck (Grey PLA+)",         "Clamps N20 cradles with 8× M2×6 screws; carries main boards",    int_deck,      "deck"),
    ( 6, "06_top_diffuser",    "STL #6",   "Top Light Diffuser (White 10%)",    "Diffuses 2× WS2812B RGB LEDs cleanly through roof slot",         top_diffuser,  "diffuser"),
    ( 7, "RBD-2789",           "RBD-2789", "ESP32-S3-CAM N16R8",                "Slides lengthwise in deck rails, dual USB-C facing rear",        hw["esp32"],   "esp32"),
    ( 8, "RBD-3802",           "RBD-3802", "1.69\" ST7789V2 IPS Display",       "Seats into rear bezel guide rails (48.6 mm gap), 8-pin SPI",     hw["disp"],    "disp"),
    ( 9, "OV2640",             "Bundled",  "OV2640 Camera + 20 mm FPC",         "Centers in upper visor window; Kapton ribbon to ESP32 FPC",      hw["cam"],     "cam"),
    (10, "RBD-3099",           "RBD-3099", "VL53L0X Laser ToF Sensor",          "Mounts beside OV2640 on shared Wire1 I2C (GPIO 19/20)",          hw["tof"],     "tof"),
    (11, "RBD-0951",           "RBD-0951", "4× N20 6V 200RPM Motors",           "Drop into chassis cradles; left/right pairs wired in parallel",  hw["n20s"][1][1], "n20_R"),
    (12, "RBD-1069",           "RBD-1069", "4× 44×18 mm Rubber Wheels",         "Press onto N20 3 mm D-shafts after closing upper shell",         wheel_groups[("F", 1)][1][0], "wheel_R"),
    (13, "RBD-3456",           "RBD-3456", "DRV8833 Dual Motor Driver",         "Left-rear deck wing; VM powered directly from 2S VBAT+",         hw["drv"],     "drv"),
    (14, "RBD-1769",           "RBD-1769", "Mini MP1584EN 5V Buck",             "Right-rear deck wing; trim to exact 5.00 V BEFORE wiring ESP32", hw["mp"],      "mp"),
    (15, "RBD-2919",           "RBD-2919", "MAX98357A I2S 3W Amp",              "Left-front deck wing; green screw terminal to 3W speaker",       hw["amp"],     "amp"),
    (16, "RBD-0104",           "RBD-0104", "GY-521 MPU-6050 6-DOF IMU",         "Right-front deck wing on 1–2 mm foam tape (no pin headers!)",    hw["imu"],     "imu"),
    (17, "RBD-4226",           "RBD-4226", "1000µF 50V Buffer Capacitor",       "Horizontal in rear deck saddle across 5V & GND rail",            hw["cap"],     "cap"),
    (18, "RBD-2307",           "RBD-2307", "3W 8Ω Enclosed Speaker",            "Seats between roof stops under 6-slot acoustic grille",          hw["spk"],     "spk"),
    (19, "RBD-3973",           "RBD-3973", "INMP441 I2S MEMS Mic",              "Adheres under roof acoustic pinhole (tie L/R to GND)",           hw["mic"],     "roof"),
    (20, "RBD-1347",           "RBD-1347", "TTP223 Capacitive Touch",           "Adheres under inner roof right side (GPIO 14 active HIGH)",      hw["ttp"],     "roof"),
    (21, "RBD-2323",           "RBD-2323", "2× WS2812B RGB LEDs",               "Side-by-side under diffuser; GPIO 48 via 220 Ω resistor",        hw["leds"],    "roof"),
    (22, "RBD-0693",           "RBD-0693", "2× TCRT5000 Cliff IR Sensors",      "Slide into 10.8 mm bottom channels; power from 3.3 V ONLY",      hw["cliffs"][0][1], "cliff_L"),
    (23, "RBD-1073",           "RBD-1073", "2× 600mAh 25C LiPo + 5A BMS",       "2S pack + RBD-3448 round BMS (55°) in rear battery bay",         hw["lipo"],    "lipo"),
    (24, "RBD-3162",           "RBD-3162", "2S Type-C Charger + SPDT Switch",   "Rear upper I/O strip (Z=49.5 mm) below speaker, zero clash",     hw["chg"],     "chg"),
]

callouts = []
for num, pid, sku, title, note, obj, dkey in callout_specs:
    c_mm = obj_center_mm(obj)
    d_mm = D[dkey]
    e_mm = (c_mm[0] + d_mm[0], c_mm[1] + d_mm[1], c_mm[2] + d_mm[2])
    callouts.append({
        "num": num, "id": pid, "sku": sku, "title": title, "note": note,
        "closed": bl_to_gltf(c_mm),
        "exploded": bl_to_gltf(e_mm),
    })

with open(os.path.join(CAD_DIR, "part_callouts.json"), "w", encoding="utf-8") as f:
    json.dump({"version": "v6.2", "parts": callouts}, f, indent=2)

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
cam_ex = add_studio_camera(location=(0.410, -0.545, 0.275), target=(0.0, 0.002, 0.095), lens=42.0)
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
