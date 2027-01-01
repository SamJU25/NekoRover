import bpy, bmesh, math, os, random
from mathutils import Matrix

MM = 0.001

bpy.ops.wm.read_factory_settings(use_empty=True)

# ===================== PROCEDURAL SEAMLESS NORMAL-MAP TEXTURES (PACKED INTO .GLB) =====================
def make_seamless_normal_img(name, size=256, grain_amp=0.35, layer_amp=0.18, layer_freq=48, seed=42):
    """Generates a seamless tangent-space normal map (packed PNG) for real matte PLA+ & rubber texture."""
    rng = random.Random(seed)
    # Heightfield: fine micro-grain + subtle horizontal FDM layer ribs (when layer_amp > 0)
    h = [[0.0] * size for _ in range(size)]
    for y in range(size):
        rib = layer_amp * math.sin((2.0 * math.pi * layer_freq * y) / size) if layer_amp > 0.0 else 0.0
        row = h[y]
        for x in range(size):
            row[x] = rib + grain_amp * (rng.random() - 0.5)
    # 1-pass box blur on grain for natural polymer micro-pebble (not harsh pixel static)
    hb = [[0.0] * size for _ in range(size)]
    for y in range(size):
        ym, yp = (y - 1) % size, (y + 1) % size
        for x in range(size):
            xm, xp = (x - 1) % size, (x + 1) % size
            hb[y][x] = (
                h[y][x] * 0.40
                + (h[y][xm] + h[y][xp] + h[ym][x] + h[yp][x]) * 0.15
            )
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

tex_pla_normal    = make_seamless_normal_img("PLA_Matte_Normal",    size=256, grain_amp=0.24, layer_amp=0.0,  layer_freq=0,  seed=11)
tex_rubber_normal = make_seamless_normal_img("Rubber_Grain_Normal", size=256, grain_amp=0.75, layer_amp=0.0,  layer_freq=0,  seed=29)

# ===================== CLEAN MODERN BLACK & WHITE MATERIALS =====================
def make_pbr_mat(name, rgba, rough=0.30, metallic=0.0, coat=0.0, emission=None, em_str=0.0, spec=0.5, normal_img=None, norm_str=0.22):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.inputs["Base Color"].default_value = rgba
    bsdf.inputs["Roughness"].default_value = rough
    bsdf.inputs["Metallic"].default_value = metallic
    if "Specular IOR Level" in bsdf.inputs: bsdf.inputs["Specular IOR Level"].default_value = spec
    if "Coat Weight" in bsdf.inputs: bsdf.inputs["Coat Weight"].default_value = coat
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

mat_white     = make_pbr_mat("Matte_Pure_White",  (0.68, 0.68, 0.67, 1.0), rough=0.72, coat=0.0, spec=0.16, normal_img=tex_pla_normal,    norm_str=0.12)
mat_charcoal  = make_pbr_mat("Matte_Charcoal",    (0.032, 0.034, 0.038, 1.0), rough=0.58, coat=0.0, spec=0.24, normal_img=tex_pla_normal, norm_str=0.12)
mat_tire      = make_pbr_mat("Satin_Rubber_Tire", (0.020, 0.021, 0.023, 1.0), rough=0.76, coat=0.0, spec=0.16, normal_img=tex_rubber_normal, norm_str=0.38)
mat_visor     = make_pbr_mat("Obsidian_Visor",    (0.002, 0.0025, 0.004, 1.0), rough=0.10, coat=0.25, spec=0.20)
mat_trim      = make_pbr_mat("Anodized_Dark",     (0.022, 0.024, 0.028, 1.0), rough=0.36, coat=0.08, spec=0.32)
mat_steel     = make_pbr_mat("Brushed_Steel",     (0.62, 0.65, 0.68, 1.0), rough=0.26, metallic=0.90)
mat_gold      = make_pbr_mat("USB_Gold_Pins",     (0.85, 0.66, 0.22, 1.0), rough=0.22, metallic=0.94)
mat_lens_blue = make_pbr_mat("Camera_AR_Glass",   (0.02, 0.06, 0.14, 1.0), rough=0.05, coat=0.45, spec=0.80)
mat_cyan      = make_pbr_mat("IPS_Cyan_Glow",     (0.10, 0.88, 1.0, 1.0), rough=0.05, emission=(0.12, 0.88, 1.0, 1.0), em_str=4.2)
mat_led_bar   = make_pbr_mat("Status_White_Diffuser", (0.86, 0.86, 0.85, 1.0), rough=0.42, coat=0.0, spec=0.22, emission=(0.96, 0.97, 0.98, 1.0), em_str=0.45)

def make_phillips_screw(name, loc_mm, head_r_mm=1.8, head_h_mm=0.9, axis='Y', sign=1):
    """Real stainless-steel Phillips pan-head screw with actual recessed '+' cross slot!"""
    sc = make_cyl(name, loc_mm, head_r_mm, head_h_mm, axis, 28, mat=mat_steel)
    bev = sc.modifiers.new("ScrewBevel", "BEVEL"); bev.width = 0.25 * MM; bev.segments = 2; bev.use_clamp_overlap = True
    bpy.ops.object.select_all(action='DESELECT'); sc.select_set(True); bpy.context.view_layer.objects.active = sc
    bpy.ops.object.modifier_apply(modifier="ScrewBevel")
    sx, sy, sz = loc_mm
    slot_w = head_r_mm * 0.28
    slot_l = head_r_mm * 1.22
    slot_d = head_h_mm * 0.45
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

# ===================== 1. NekoRover 4WD v5.1 SHOWCASE (SCULPTED TAPERED SHELL + UNIFIED FLUSH VISOR!) =====================
BODY_W_MM     = 78.0
GROUND_Z      = 9.0
SPLIT_Z       = 16.5
WHEEL_OD_R    = 22.0
WHEEL_W_MM    = 18.0
AXLE_F_Y      = -25.0
AXLE_R_Y      =  29.0
WHEEL_X_MM    =  49.5
FACE_TILT_DEG = 14.0
FACE_TILT_RAD = math.radians(FACE_TILT_DEG)

body_profile_yz = [
    (-43.5,  GROUND_Z),
    ( 56.0,  GROUND_Z),
    ( 62.0, 15.5),
    ( 62.0, 62.0),
    ( 53.5, 71.5),
    (-34.0, 71.5),
    (-47.0, 19.5),
]
shell_white = make_profile_extrude_x("Rover_White_Shell", body_profile_yz, BODY_W_MM, bevel_mm=4.2, mat=mat_white, taper_top_mm=2.4)
chassis_black = shell_white.copy(); chassis_black.data = shell_white.data.copy()
bpy.context.collection.objects.link(chassis_black)
chassis_black.name = "Rover_Black_Chassis"
assign_mat(chassis_black, mat_charcoal)

bool_op(shell_white,   make_box("Cut_Lo", (0, 0, SPLIT_Z - 50.0), (190, 190, 100)), 'DIFFERENCE', True)
bool_op(chassis_black, make_box("Cut_Hi", (0, 0, SPLIT_Z + 50.0), (190, 190, 100)), 'DIFFERENCE', True)

# ===================== 2. REAL-LIFE 04_visor_bezel_BLACK + 1.69" IPS + OV2640 CAMERA + VL53L0X ToF =====================
ny, nz = -0.9701, 0.2425
s_face = 27.5
face_y = -47.0 + 0.2425 * s_face
face_z =  19.5 + 0.9701 * s_face

bool_op(shell_white, make_rrect_prism("Visor_Cut", 'Y', (0, face_y - 1.0 * ny, face_z - 1.0 * nz),
                                      52.4, 43.4, 8.0, 7.6, arc_segs=18, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)

# Exact 1:1 04_visor_bezel_BLACK faceplate with TWO crisp real windows (lower 1.69" IPS + upper OV2640/VL53L0X bar!)
s_ips = s_face - 5.2
ips_y = -47.0 + 0.2425 * s_ips
ips_z =  19.5 + 0.9701 * s_ips
s_cam = s_face + 15.8
cam_y = -47.0 + 0.2425 * s_cam
cam_z =  19.5 + 0.9701 * s_cam

mat_bezel_pla   = make_pbr_mat("Matte_Black_PLA",      (0.026, 0.028, 0.032, 1.0), rough=0.56, coat=0.0, spec=0.24, normal_img=tex_pla_normal, norm_str=0.12)
mat_sensor_dark = make_pbr_mat("Sensor_Chamber_Black", (0.008, 0.009, 0.011, 1.0), rough=0.68, coat=0.0, spec=0.14)

visor_bezel = make_rrect_prism("Front_Visor_Bezel", 'Y', (0, face_y + 0.70 * ny, face_z + 0.70 * nz),
                               55.6, 46.6, 1.4, 8.6, arc_segs=20, mat=mat_bezel_pla, rot=(-FACE_TILT_RAD, 0, 0))
bool_op(visor_bezel, make_rrect_prism("Bezel_IPS_Win", 'Y', (0, ips_y + 0.5 * ny, ips_z + 0.5 * nz),
                                      33.0, 28.4, 6.0, 5.0, arc_segs=20, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)
bool_op(visor_bezel, make_rrect_prism("Bezel_Cam_Win", 'Y', (0, cam_y + 0.5 * ny, cam_z + 0.5 * nz),
                                      32.0, 7.8, 6.0, 3.6, arc_segs=16, rot=(-FACE_TILT_RAD, 0, 0)), 'DIFFERENCE', True)

# Real 1.69" ST7789V2 glossy glass screen seated directly behind the lower 33.0x28.4 mm window!
visor_glass = make_rrect_prism("IPS_169_Glass", 'Y', (0, ips_y - 0.65 * ny, ips_z - 0.65 * nz),
                               34.6, 30.0, 1.0, 5.2, arc_segs=20, mat=mat_visor, rot=(-FACE_TILT_RAD, 0, 0))

# Upper recessed dark sensor chamber behind the 32.0x7.8 mm upper window
cam_back = make_rrect_prism("Cam_Chamber_Back", 'Y', (0, cam_y - 2.0 * ny, cam_z - 2.0 * nz),
                            33.5, 9.2, 1.0, 3.8, arc_segs=16, mat=mat_sensor_dark, rot=(-FACE_TILT_RAD, 0, 0))

eye_rig = bpy.data.objects.new("Eye_Rig", None)
bpy.context.collection.objects.link(eye_rig)
eye_rig.location = (0, (ips_y + 0.05 * ny) * MM, (ips_z + 0.05 * nz) * MM)
eye_rig.rotation_euler = (-FACE_TILT_RAD, 0, 0)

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

for side in (-1, 1):
    eo = make_flat_eye_arc(f"Eye_Arc_{side}", side * 8.6, -1.0, r_mm=5.6, thick_mm=2.5, mat=mat_cyan)
    eo.parent = eye_rig

# Real OV2640 Camera Module (8.5x8.5 mm black square housing + stepped barrel + AR blue-tinted glass lens!)
cam_rig = bpy.data.objects.new("OV2640_Cam_Rig", None)
bpy.context.collection.objects.link(cam_rig)
cam_rig.location = (0, (cam_y - 0.5 * ny) * MM, (cam_z - 0.5 * nz) * MM)
cam_rig.rotation_euler = (-FACE_TILT_RAD, 0, 0)
c_sq   = make_box("OV2640_Housing",    (0, 0.9, 0), (7.4, 1.8, 6.8), mat=mat_sensor_dark); c_sq.parent = cam_rig
c_ring = make_cyl("OV2640_Bezel_Ring", (0, -0.3, 0), 3.1, 1.4, 'Y', 32, mat_steel); c_ring.parent = cam_rig
c_body = make_cyl("OV2640_Barrel",     (0, -0.5, 0), 2.5, 1.5, 'Y', 28, mat_trim); c_body.parent = cam_rig
c_lens = make_cyl("OV2640_Glass_Lens", (0, -0.7, 0), 1.4, 1.5, 'Y', 28, mat_lens_blue); c_lens.parent = cam_rig

# Real VL53L0X Laser ToF Emitter/Receiver Dual-Eye Optical Window at X = +10.2 mm (+ subtle symmetry accent at X = -10.2 mm)
tof_rig = bpy.data.objects.new("VL53L0X_Rig", None)
bpy.context.collection.objects.link(tof_rig)
tof_rig.location = (10.2 * MM, (cam_y - 0.6 * ny) * MM, (cam_z - 0.6 * nz) * MM)
tof_rig.rotation_euler = (-FACE_TILT_RAD, 0, 0)
t_pkg = make_box("VL53L0X_Pkg", (0, 0.5, 0), (5.0, 1.4, 2.8), mat=mat_sensor_dark); t_pkg.parent = tof_rig
t_e1  = make_cyl("VL53L0X_Eye1", (-1.1, -0.3, 0), 0.75, 0.8, 'Y', 20, mat_lens_blue); t_e1.parent = tof_rig
t_e2  = make_cyl("VL53L0X_Eye2", ( 1.1, -0.3, 0), 0.75, 0.8, 'Y', 20, mat_lens_blue); t_e2.parent = tof_rig

# ===================== 3. TOP ROOF (WHITE DIFFUSER MOOD BAR + INMP441 MIC DOT + 6-SLOT 3W SPEAKER GRILLE) =====================
bool_op(shell_white, make_rrect_prism("Top_Bar_Cut", 'Z', (0, -22.0, 71.5), 25.4, 4.8, 4.0, 2.2), 'DIFFERENCE', True)
top_diffuser = make_rrect_prism("Top_Bar_Diffuser", 'Z', (0, -22.0, 70.95), 25.0, 4.4, 1.1, 2.0, mat=mat_white)
apply_sharp_flats(top_diffuser, angle_deg=30.0)
bool_op(shell_white, make_cyl("Mic_Hole", (0, -4.0, 70.5), 1.15, 6.0, 'Z', 20), 'DIFFERENCE', True)
make_cyl("Mic_Hole_Back", (0, -4.0, 70.3), 1.25, 0.6, 'Z', 20, mat=mat_sensor_dark)

for dy_s in (-10.0, -6.0, -2.0, 2.0, 6.0, 10.0):
    bool_op(shell_white, make_rrect_prism(f"Roof_Spk_Slot_{dy_s}", 'Z', (0.0, 27.0 + dy_s, 71.5), 36.0, 2.0, 4.0, 0.9), 'DIFFERENCE', True)
make_box("Roof_Spk_Back", (0.0, 27.0, 70.2), (37.5, 24.5, 0.8), mat=mat_sensor_dark)

# ===================== 4. 4x REAL 44x18 mm RBD-1069 RUBBER WHEELS + DEEP SHADOW WHEEL ARCHES =====================
mat_rim_white = make_pbr_mat("Rim_Satin_White", (0.78, 0.78, 0.79, 1.0), rough=0.46, coat=0.0, spec=0.28)

def make_lathe_x(name, wx_mm, ay_mm, az_mm, profile_xr, segs=96, mat=None):
    """Pure quad revolved solid around X-axis: 100% circular, zero boolean N-gons."""
    bm = bmesh.new()
    rings = []
    m = len(profile_xr)
    for s in range(segs):
        ang = (2.0 * math.pi * s) / segs
        ca, sa = math.cos(ang), math.sin(ang)
        ring = []
        for dx_mm, r_mm in profile_xr:
            ring.append(bm.verts.new(((wx_mm + dx_mm) * MM, (ay_mm + r_mm * ca) * MM, (az_mm + r_mm * sa) * MM)))
        rings.append(ring)
    for s in range(segs):
        s_next = (s + 1) % segs
        for i in range(m):
            i_next = (i + 1) % m
            bm.faces.new((rings[s][i], rings[s_next][i], rings[s_next][i_next], rings[s][i_next]))
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_m")
    bm.to_mesh(mesh); bm.free()
    o = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(o)
    if mat: assign_mat(o, mat)
    shade_smooth(o)
    apply_sharp_flats(o, angle_deg=35.0)
    return o

for axle_tag, ay in (("F", AXLE_F_Y), ("R", AXLE_R_Y)):
    for side in (-1, 1):
        relief = make_cyl(f"Wheel_Relief_{axle_tag}_{side}", (side * 39.2, ay, WHEEL_OD_R), WHEEL_OD_R + 2.2, 4.4, 'X', 72)
        bool_op(shell_white, relief, 'DIFFERENCE', False)
        bool_op(chassis_black, relief, 'DIFFERENCE', True)

        wx = side * WHEEL_X_MM
        # 1) 96-segment perfectly circular rubber tire carcass with smooth rounded sidewall shoulders (OD 40.6 mm core, ID 29.8 mm bore, W 18.0 mm)
        tire_prof = [
            (-9.0, 14.9),
            (-9.0, 18.6),
            (-8.6, 19.6),
            (-7.8, 20.3),
            ( 7.8, 20.3),
            ( 8.6, 19.6),
            ( 9.0, 18.6),
            ( 9.0, 14.9),
        ]
        make_lathe_x(f"Wheel_Tire_{axle_tag}_{side}", wx, ay, WHEEL_OD_R, tire_prof, segs=96, mat=mat_tire)

        # 2 staggered rows of 18 crisp off-road rubber tread lugs reaching exact Ø44.0 mm (R = 22.0 mm)
        bm_t = bmesh.new()
        n_lugs = 18
        for x_off, phase in ((-4.3, 0.0), (4.3, math.pi / n_lugs)):
            for k in range(n_lugs):
                ang = (2.0 * math.pi * k) / n_lugs + phase
                r_mid = 20.9
                ly = ay + r_mid * math.cos(ang)
                lz = WHEEL_OD_R + r_mid * math.sin(ang)
                mat_loc = Matrix.Translation(((wx + x_off) * MM, ly * MM, lz * MM)) @ Matrix.Rotation(ang, 4, 'X')
                mat_scl = Matrix.Diagonal((7.2 * MM, 2.2 * MM, 4.2 * MM, 1.0))
                bmesh.ops.create_cube(bm_t, size=1.0, matrix=mat_loc @ mat_scl)
        bmesh.ops.recalc_face_normals(bm_t, faces=bm_t.faces)
        m_t = bpy.data.meshes.new(f"Wheel_Treads_{axle_tag}_{side}_m")
        bm_t.to_mesh(m_t); bm_t.free()
        treads_obj = bpy.data.objects.new(f"Wheel_Treads_{axle_tag}_{side}", m_t)
        bpy.context.collection.objects.link(treads_obj)
        assign_mat(treads_obj, mat_tire)

        # 2) 96-segment perfectly circular molded white rim barrel + recessed dish + raised central hub boss!
        s = float(side)
        rim_prof = [
            (-s * 8.0, 15.05),
            ( s * 7.6, 15.05),
            ( s * 8.2, 14.55),
            ( s * 8.2, 13.05),
            ( s * 7.6, 12.60),
            ( s * 2.8, 12.60),
            ( s * 2.8,  4.80),
            ( s * 7.2,  4.80),
            ( s * 7.5,  4.40),
            ( s * 7.5,  1.65),
            (-s * 6.5,  1.65),
            (-s * 6.5,  5.20),
            (-s * 2.0,  5.20),
            (-s * 2.0, 12.80),
            (-s * 8.0, 12.80),
        ]
        if side < 0:
            rim_prof = list(reversed(rim_prof))
        make_lathe_x(f"Wheel_Rim_{axle_tag}_{side}", wx, ay, WHEEL_OD_R, rim_prof, segs=96, mat=mat_rim_white)

        # Dark recessed vent ring behind the 10 spokes (gives crisp real depth to the spoke cutouts!)
        vent_prof = [
            (s * 2.75,  5.0),
            (s * 3.15,  5.0),
            (s * 3.15, 12.55),
            (s * 2.75, 12.55),
        ]
        if side < 0:
            vent_prof = list(reversed(vent_prof))
        make_lathe_x(f"Wheel_VentBack_{axle_tag}_{side}", wx, ay, WHEEL_OD_R, vent_prof, segs=64, mat=mat_sensor_dark)

        # 10 cleanly recessed radial spokes seated strictly inside the white rim lip (dx = 3.0..6.0 mm, r = 4.6..12.8 mm)
        bm_sp = bmesh.new()
        for k in range(10):
            ang = (2.0 * math.pi * k) / 10.0
            sy = ay + 8.7 * math.cos(ang)
            sz = WHEEL_OD_R + 8.7 * math.sin(ang)
            mat_loc = Matrix.Translation(((wx + s * 4.6) * MM, sy * MM, sz * MM)) @ Matrix.Rotation(ang, 4, 'X')
            mat_scl = Matrix.Diagonal((2.8 * MM, 8.2 * MM, 1.7 * MM, 1.0))
            bmesh.ops.create_cube(bm_sp, size=1.0, matrix=mat_loc @ mat_scl)
        bmesh.ops.recalc_face_normals(bm_sp, faces=bm_sp.faces)
        m_sp = bpy.data.meshes.new(f"Wheel_Spokes_{axle_tag}_{side}_m")
        bm_sp.to_mesh(m_sp); bm_sp.free()
        spokes_obj = bpy.data.objects.new(f"Wheel_Spokes_{axle_tag}_{side}", m_sp)
        bpy.context.collection.objects.link(spokes_obj)
        assign_mat(spokes_obj, mat_rim_white)

        # 3) Brass N20 3 mm D-shaft extending from chassis into the wheel hub!
        make_cyl(f"N20_Shaft_{axle_tag}_{side}", (side * 42.5, ay, WHEEL_OD_R), 1.5, 16.0, 'X', 24, mat=mat_gold)

# ===================== 5. REAL-LIFE REAR PANEL (FLUSH DOOR + REAL M2 PHILLIPS SCREW + REAL USB-C + REAL SPDT SWITCH + LED!) =====================
bool_op(shell_white, make_box("Rear_Batt_Cut", (0, 61.0, 31.5), (60.0, 6.0, 30.0)), 'DIFFERENCE', True)
bool_op(shell_white, make_box("Rear_Tab_Recess", (0, 61.2, 48.8), (11.0, 3.4, 6.0)), 'DIFFERENCE', True)
batt_door = make_rrect_prism("Rear_9V_Battery_Door", 'Y', (0, 60.8, 31.6), 59.2, 29.4, 2.2, 2.4, mat=mat_charcoal)
bool_op(batt_door, make_box("Door_Top_Tab", (0, 60.8, 48.2), (10.0, 2.2, 6.2), mat=mat_charcoal), 'UNION', True)
# Real stainless-steel M2 Phillips screw on battery door tab + 4x real M2.5 Phillips screws on bottom chassis!
make_phillips_screw("Door_M2_Screw", (0, 62.1, 48.8), head_r_mm=1.8, head_h_mm=0.9, axis='Y', sign=1)
for sx in (-33.8, 33.8):
    for sy in (2.0, 54.0):
        make_phillips_screw(f"Bottom_M25_Screw_{sx}_{sy}", (sx, sy, 9.2), head_r_mm=2.2, head_h_mm=0.8, axis='Z', sign=-1)

# 1) REAL USB-C RECEPTACLE (8.94 x 3.26 mm thin brushed-steel oval rim + deep dark hollow cavity + tongue + gold pins!) at X = -14.0, Z = 56.0
bool_op(shell_white, make_rrect_prism("Rear_USBC_Cut", 'Y', (-14.0, 61.0, 56.0), 13.0, 7.5, 6.0, 2.6), 'DIFFERENCE', True)
usbc_back = make_rrect_prism("USBC_Backplate", 'Y', (-14.0, 59.3, 56.0), 13.4, 7.8, 0.8, 2.4, mat=mat_sensor_dark)
usbc_shell = make_rrect_prism("USBC_Steel_Collar", 'Y', (-14.0, 60.8, 56.0), 9.0, 3.3, 2.4, 1.55, arc_segs=20, mat=mat_steel)
bool_op(usbc_shell, make_rrect_prism("USBC_Cavity", 'Y', (-14.0, 60.8, 56.0), 8.2, 2.5, 4.0, 1.15, arc_segs=20), 'DIFFERENCE', True)
usbc_inner = make_rrect_prism("USBC_Inner_Dark", 'Y', (-14.0, 59.8, 56.0), 8.1, 2.4, 0.4, 1.1, arc_segs=16, mat=mat_sensor_dark)
usbc_tongue = make_rrect_prism("USBC_Tongue", 'Y', (-14.0, 60.7, 56.0), 6.6, 0.65, 1.8, 0.18, mat=mat_trim)
make_box("USBC_Gold_Contacts", (-14.0, 60.95, 56.0), (5.6, 1.1, 0.78), mat=mat_gold)

# 2) REAL CHARGE STATUS LED INDICATOR (Ø2.4 mm dark anodized bezel ring + bright recessed Ø1.6 mm green LED lens!) at X = -2.5, Z = 56.0
bool_op(shell_white, make_cyl("Rear_Charge_LED_Hole", (-2.5, 61.0, 56.0), 1.15, 6.0, 'Y', 24), 'DIFFERENCE', True)
led_bezel = make_cyl("Charge_LED_Bezel", (-2.5, 61.7, 56.0), 1.35, 0.9, 'Y', 24, mat=mat_trim)
bool_op(led_bezel, make_cyl("Charge_LED_Bore", (-2.5, 61.7, 56.0), 0.90, 2.0, 'Y', 20), 'DIFFERENCE', True)
mat_chg_led = make_pbr_mat("Charge_LED_Green", (0.10, 1.0, 0.35, 1.0), rough=0.08, emission=(0.10, 1.0, 0.35, 1.0), em_str=5.5)
make_cyl("Rear_Charge_LED_Lens", (-2.5, 61.6, 56.0), 0.85, 0.8, 'Y', 20, mat=mat_chg_led)

# 3) REAL RBD-4501 SPDT MINI SLIDE SWITCH (brushed steel housing + recessed black track + proud ridged black slider knob!) at X = +12.0, Z = 56.0
SW_Z = 56.0
bool_op(shell_white, make_rrect_prism("Rear_SW_Cut", 'Y', (12.0, 61.0, SW_Z), 11.0, 4.8, 6.0, 1.6), 'DIFFERENCE', True)
make_box("SW_Steel_Body", (12.0, 59.6, SW_Z), (10.6, 2.6, 4.6), mat=mat_steel)
make_box("SW_Track_Slot", (12.0, 60.95, SW_Z), (7.6, 0.6, 3.0), mat=mat_sensor_dark)
sw_knob = make_box("SW_Black_Slider", (10.4, 62.2, SW_Z), (2.8, 3.0, 2.8), mat=mat_trim)
for rx_g in (-0.7, 0.0, 0.7):
    bool_op(sw_knob, make_box(f"SW_Grip_{rx_g}", (10.4 + rx_g, 63.7, SW_Z), (0.28, 0.5, 2.9)), 'DIFFERENCE', True)

for _o in (shell_white, chassis_black, batt_door, visor_bezel, visor_glass, cam_back,
           usbc_back, usbc_shell, usbc_inner, usbc_tongue, led_bezel, sw_knob):
    apply_sharp_flats(_o, angle_deg=30.0)

# ===================== 6. CLEAN .blend & .glb EXPORT (FLAT HIERARCHY, ZERO NODE TRANSFORMS, ZERO CYCLORAMA!) =====================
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

# Generate clean box-projected UVs (world meters -> seamless tile) so packed PLA+/rubber normal maps render crisp in WebGL & Cycles!
def apply_box_uvs(obj, scale_per_m=32.0):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    uv_layer = bm.loops.layers.uv.verify()
    for f in bm.faces:
        nx, ny, nz = abs(f.normal.x), abs(f.normal.y), abs(f.normal.z)
        for loop in f.loops:
            co = loop.vert.co
            if nz >= nx and nz >= ny:
                u, v = co.x * scale_per_m, co.y * scale_per_m
            elif nx >= ny:
                u, v = co.y * scale_per_m, co.z * scale_per_m
            else:
                u, v = co.x * scale_per_m, co.z * scale_per_m
            loop[uv_layer].uv = (u, v)
    bm.to_mesh(obj.data)
    bm.free()

for _o in bpy.data.objects:
    if _o.type == 'MESH':
        apply_box_uvs(_o, scale_per_m=32.0)

BASE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__))) if "__file__" in globals() else r"D:\Projects\NekoRover"
CAD_DIR  = os.path.join(BASE_DIR, "cad")
out_dir  = os.path.join(BASE_DIR, "renders")
os.makedirs(CAD_DIR, exist_ok=True)
os.makedirs(out_dir, exist_ok=True)

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(CAD_DIR, "neko_rover_showcase.blend"))

# Export GLB in true CAD millimeters (1000x) and Z-up with identity node transforms (zero viewport outline offset!)
for _o in bpy.data.objects:
    if _o.type == 'MESH':
        _o.scale = (1000.0, 1000.0, 1000.0)
bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
bpy.ops.export_scene.gltf(
    filepath=os.path.join(CAD_DIR, "neko_rover_cad.glb"),
    export_format='GLB',
    use_selection=True,
    export_apply=True,
    export_yup=False,
    export_normals=True,
    export_materials='EXPORT',
    export_cameras=False,
    export_lights=False,
)
# Restore meter scale and export web-standard glTF (meters, Y-up) for GitHub Pages <model-viewer> & mobile AR
for _o in bpy.data.objects:
    if _o.type == 'MESH':
        _o.scale = (0.001, 0.001, 0.001)
bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
bpy.ops.export_scene.gltf(
    filepath=os.path.join(CAD_DIR, "neko_rover_web.glb"),
    export_format='GLB',
    use_selection=True,
    export_apply=True,
    export_yup=True,
    export_normals=True,
    export_materials='EXPORT',
    export_cameras=False,
    export_lights=False,
)

# ===================== 7. STUDIO TURNAROUND RENDERS =====================

configure_cycles_studio(samples=64, res_x=1024, res_y=768, engine="CYCLES", device="auto")
create_studio_cyclorama(floor_z=0.0)
cyc_mat = bpy.data.materials.get("Cyclorama_Mat")
if cyc_mat and cyc_mat.use_nodes:
    for node in cyc_mat.node_tree.nodes:
        if node.type == 'BSDF_PRINCIPLED':
            node.inputs["Base Color"].default_value = (0.78, 0.78, 0.79, 1.0)
            node.inputs["Roughness"].default_value = 0.65
if bpy.context.scene.world and bpy.context.scene.world.use_nodes:
    for node in bpy.context.scene.world.node_tree.nodes:
        if node.type == 'BACKGROUND':
            node.inputs["Color"].default_value = (0.80, 0.80, 0.82, 1.0)
            node.inputs["Strength"].default_value = 0.68

setup_studio_softbox_rig(target_center=(0.0, 0.005, 0.038))

views = [
    ("front.png", ( 0.000, -0.370, 0.068), (0.0, 0.005, 0.038), 50.0),
    ("hero.png",  ( 0.215, -0.325, 0.140), (0.0, 0.005, 0.038), 50.0),
    ("side.png",  ( 0.395,  0.005, 0.044), (0.0, 0.005, 0.038), 50.0),
    ("top.png",   ( 0.000,  0.005, 0.375), (0.0, 0.005, 0.038), 50.0),
    ("rear.png",  ( 0.205,  0.345, 0.125), (0.0, 0.005, 0.038), 50.0),
]
for fn, loc, tgt, lens in views:
    cam = add_studio_camera(location=loc, target=tgt, lens=lens)
    bpy.context.scene.camera = cam
    bpy.context.scene.render.filepath = os.path.join(out_dir, fn)
    bpy.ops.render.render(write_still=True)
