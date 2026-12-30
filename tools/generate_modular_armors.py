# Genera armature medievali low-poly cozy molto dettagliate e TEXTURIZZATE
# per uomo e donna, adattate allo scheletro Mixamo 57 ossa:
#   Head  -> helmet_male/female.glb
#   Body  -> chest_male/female.glb
#   Legs  -> legs_male/female.glb
#   Feet  -> boots_male/female.glb

import os
import math
import random
import bpy
import bmesh
from mathutils import Vector

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT_DIR = os.path.join(ROOT, "assets", "models", "equipment", "armor")
TEX_DIR = os.path.join(OUT_DIR, "textures")
PREVIEW_DIR = os.path.join(ROOT, "debug")
os.makedirs(OUT_DIR, exist_ok=True)
os.makedirs(TEX_DIR, exist_ok=True)
os.makedirs(PREVIEW_DIR, exist_ok=True)


def clamp01(v):
    return max(0.0, min(1.0, v))


def generate_textures():
    """Genera 5 texture PNG 256x256 procedurali in stile cozy-medievale."""
    size = 256
    rng = random.Random(42)
    paths = {}

    def save_img(name, fn):
        path = os.path.join(TEX_DIR, f"{name}.png")
        img = bpy.data.images.new(name=name, width=size, height=size, alpha=False)
        px = [0.0] * (size * size * 4)
        for y in range(size):
            for x in range(size):
                r, g, b = fn(x, y, size)
                idx = (y * size + x) * 4
                px[idx] = clamp01(r)
                px[idx + 1] = clamp01(g)
                px[idx + 2] = clamp01(b)
                px[idx + 3] = 1.0
        img.pixels[:] = px
        img.filepath_raw = path
        img.file_format = 'PNG'
        img.save()
        bpy.data.images.remove(img)
        paths[name] = path

    # 1. Acciaio martellato con bordi leggermente piu' chiari e rivetti
    def steel_fn(x, y, s):
        u, v = x / s, y / s
        brush = 0.03 * math.sin(y * 0.45) + 0.02 * math.sin((x + y) * 0.14)
        hammer = 0.025 * math.sin(x * 0.35) * math.cos(y * 0.35)
        edge = 0.08 if (x < 10 or x > s - 10 or y < 10 or y > s - 10) else 0.0
        grad = 0.06 * (v - 0.5)
        noise = (rng.random() - 0.5) * 0.03
        # Rivetti agli angoli interni del bordo
        rivet = 0.0
        for rx in (18, s - 18, s // 2):
            for ry in (18, s - 18):
                if (x - rx) ** 2 + (y - ry) ** 2 < 18:
                    rivet = 0.18
        base = 0.62 + brush + hammer + edge + grad + noise + rivet
        return (base * 0.96, base * 0.99, base * 1.06)

    # 2. Ferro scuro brunito
    def steel_dark_fn(x, y, s):
        u, v = x / s, y / s
        brush = 0.025 * math.sin(y * 0.5) + 0.02 * math.cos(x * 0.22)
        edge = 0.06 if (x < 8 or x > s - 8 or y < 8 or y > s - 8) else 0.0
        noise = (rng.random() - 0.5) * 0.025
        base = 0.30 + brush + edge + noise + 0.04 * (v - 0.5)
        return (base * 0.92, base * 0.96, base * 1.08)

    # 3. Cotta di maglia a losanghe
    def mail_fn(x, y, s):
        px = (x + (y // 16) * 8) % 16
        py = y % 16
        d = abs(px - 8) + abs(py - 8)
        ring = 0.16 if (5 <= d <= 8) else -0.05
        noise = (rng.random() - 0.5) * 0.02
        base = 0.18 + ring + noise
        return (base * 0.96, base * 0.98, base * 1.06)

    # 4. Cuoio caldo con cuciture chiare sui bordi
    def leather_fn(x, y, s):
        grain = 0.025 * math.sin(x * 0.25 + math.sin(y * 0.12)) + (rng.random() - 0.5) * 0.035
        stitch = 0.0
        if (12 <= x <= 15 or s - 15 <= x <= s - 12) and (y % 18 < 10):
            stitch = 0.26
        if (12 <= y <= 15 or s - 15 <= y <= s - 12) and (x % 18 < 10):
            stitch = 0.26
        base = 0.32 + grain
        return (base * 1.12 + stitch, base * 0.68 + stitch * 0.85, base * 0.42 + stitch * 0.55)

    # 5. Oro antico spazzolato
    def gold_fn(x, y, s):
        sheen = 0.05 * math.sin((x + y) * 0.08) + 0.025 * math.sin(y * 0.4)
        noise = (rng.random() - 0.5) * 0.02
        return (0.86 + sheen + noise, 0.67 + sheen * 0.85 + noise, 0.22 + sheen * 0.4 + noise)

    # 6. Stoffa cremisi per pennacchio/tabarro
    def crimson_fn(x, y, s):
        weave = 0.04 * math.sin(x * 0.7) * math.sin(y * 0.7)
        noise = (rng.random() - 0.5) * 0.02
        return (0.68 + weave + noise, 0.14 + weave * 0.4, 0.14 + weave * 0.4)

    save_img("tex_steel", steel_fn)
    save_img("tex_steel_dark", steel_dark_fn)
    save_img("tex_mail", mail_fn)
    save_img("tex_leather", leather_fn)
    save_img("tex_gold", gold_fn)
    save_img("tex_crimson", crimson_fn)
    return paths


def make_textured_material(name, tex_path, metallic=0.0, roughness=0.55):
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes.get("Principled BSDF")
    tex = nt.nodes.new(type="ShaderNodeTexImage")
    img = bpy.data.images.load(tex_path, check_existing=True)
    img.pack()
    tex.image = img
    if bsdf:
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
        bsdf.inputs["Metallic"].default_value = metallic
        bsdf.inputs["Roughness"].default_value = roughness
    return mat


def apply_box_uv(obj, scale=2.2):
    mesh = obj.data
    if not mesh.uv_layers:
        mesh.uv_layers.new(name="UVMap")
    bm = bmesh.new()
    bm.from_mesh(mesh)
    uv_layer = bm.loops.layers.uv.verify()
    for f in bm.faces:
        n = f.normal
        ax, ay, az = abs(n.x), abs(n.y), abs(n.z)
        for loop in f.loops:
            co = loop.vert.co
            if az >= ax and az >= ay:
                u, v = co.x * scale, co.y * scale
            elif ax >= ay:
                u, v = co.y * scale, co.z * scale
            else:
                u, v = co.x * scale, co.z * scale
            loop[uv_layer].uv = (u, v)
    bm.to_mesh(mesh)
    bm.free()


def flat_shade(obj):
    for p in obj.data.polygons:
        p.use_smooth = False


def bind_to_bone(obj, arm_obj, bone_name):
    vg = obj.vertex_groups.get(bone_name) or obj.vertex_groups.new(name=bone_name)
    vg.add([v.index for v in obj.data.vertices], 1.0, 'REPLACE')
    mod = obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj
    obj.parent = arm_obj


def add_box(name, center, size, rot_euler, mat, arm_obj, bone_name, taper_bottom=1.0, taper_top=1.0, uv_scale=2.5):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0, 0, 0))
    obj = bpy.context.active_object
    obj.name = name
    for v in obj.data.vertices:
        if v.co.z < 0:
            v.co.x *= taper_bottom
            v.co.y *= taper_bottom
        else:
            v.co.x *= taper_top
            v.co.y *= taper_top
    obj.scale = size
    obj.rotation_euler = rot_euler
    obj.location = center
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    flat_shade(obj)
    apply_box_uv(obj, uv_scale)
    obj.data.materials.append(mat)
    bind_to_bone(obj, arm_obj, bone_name)
    return obj


def add_cylinder_plate(name, center, r1, r2, depth, segs, rot_euler, mat, arm_obj, bone_name, sx=1.0, sy=1.0, uv_scale=2.2):
    bpy.ops.mesh.primitive_cone_add(vertices=segs, radius1=r1, radius2=r2, depth=depth, location=(0, 0, 0))
    obj = bpy.context.active_object
    obj.name = name
    for v in obj.data.vertices:
        v.co.x *= sx
        v.co.y *= sy
    obj.rotation_euler = rot_euler
    obj.location = center
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    flat_shade(obj)
    apply_box_uv(obj, uv_scale)
    obj.data.materials.append(mat)
    bind_to_bone(obj, arm_obj, bone_name)
    return obj


def add_limb_armor(name, a, b, r_start, r_end, segs, mat, arm_obj, bone_name, sx=1.0, sy=1.0):
    vec = b - a
    length = vec.length
    if length < 0.01:
        return None
    mid = (a + b) * 0.5
    quat = Vector((0, 0, 1)).rotation_difference(vec.normalized())
    return add_cylinder_plate(name, mid, r_start, r_end, length, segs, quat.to_euler(), mat, arm_obj, bone_name, sx, sy, uv_scale=3.0)


def dominant_bone(v, deform_layer, vg_names):
    if deform_layer is None:
        return "mixamorig:Spine2"
    dvert = v[deform_layer]
    if len(dvert) == 0:
        return "mixamorig:Spine2"
    best_g = max(dvert.items(), key=lambda item: item[1])[0]
    return vg_names[best_g] if 0 <= best_g < len(vg_names) else "mixamorig:Spine2"


def bone_slot(name):
    if ":" in name:
        name = name.split(":", 1)[1]
    if name.startswith("Head"):
        return "HEAD"
    if name.startswith("Neck"):
        return "BODY"
    if name.startswith("LeftHand") or name.startswith("RightHand"):
        return "HAND"
    if name.startswith("LeftFoot") or name.startswith("LeftToe") or name.startswith("RightFoot") or name.startswith("RightToe"):
        return "FEET"
    if name.startswith("LeftLeg") or name.startswith("RightLeg") or name.startswith("LeftUpLeg") or name.startswith("RightUpLeg") or name == "Hips":
        return "LEGS"
    return "BODY"


def extract_undersuit(body_obj, arm_obj, allowed_slots, obj_name, mat, offset):
    mesh_obj = body_obj.copy()
    mesh_obj.data = body_obj.data.copy()
    mesh_obj.name = obj_name
    bpy.context.collection.objects.link(mesh_obj)

    vg_names = [g.name for g in mesh_obj.vertex_groups]
    mesh_obj.data.materials.clear()
    mesh_obj.data.materials.append(mat)

    bm = bmesh.new()
    bm.from_mesh(mesh_obj.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.0005)
    bm.verts.ensure_lookup_table()
    bm.faces.ensure_lookup_table()
    bm.normal_update()
    deform_layer = bm.verts.layers.deform.active

    faces_to_del = []
    for f in bm.faces:
        slots = [bone_slot(dominant_bone(v, deform_layer, vg_names)) for v in f.verts]
        if not any(s in allowed_slots for s in slots):
            faces_to_del.append(f)
            continue
        f.material_index = 0
        f.smooth = False

    bmesh.ops.delete(bm, geom=faces_to_del, context='FACES')
    bm.verts.ensure_lookup_table()
    bm.normal_update()
    for v in bm.verts:
        v.co += v.normal * offset

    bm.to_mesh(mesh_obj.data)
    bm.free()
    apply_box_uv(mesh_obj, scale=4.5)
    mesh_obj.data.update()

    mesh_obj.modifiers.clear()
    mod = mesh_obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj
    mesh_obj.parent = arm_obj
    return mesh_obj


def export_parts(arm_obj, parts, out_glb):
    parts = [p for p in parts if p is not None]
    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    for p in parts:
        p.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.export_scene.gltf(
        filepath=out_glb,
        export_format='GLB',
        use_selection=True,
        export_apply=False,
        export_yup=True,
        export_materials='EXPORT',
        export_skins=True,
        export_animations=False,
    )
    print(f"ESPORTATO: {out_glb} ({len(parts)} parti)")


def build_modular_set(base_glb, suffix, is_female, tex_paths):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=base_glb)

    arm_obj = next((o for o in bpy.data.objects if o.type == 'ARMATURE'), None)
    body_obj = max(
        (o for o in bpy.data.objects if o.type == 'MESH' and len(o.vertex_groups) > 0),
        key=lambda o: len(o.data.vertices),
    )

    for act in list(bpy.data.actions):
        bpy.data.actions.remove(act)

    arm_obj.data.pose_position = 'REST'
    bpy.context.view_layer.update()

    mat_steel = make_textured_material("Armor_Steel", tex_paths["tex_steel"], metallic=0.78, roughness=0.34)
    mat_steel_dark = make_textured_material("Armor_SteelDark", tex_paths["tex_steel_dark"], metallic=0.72, roughness=0.46)
    mat_mail = make_textured_material("Armor_DarkMail", tex_paths["tex_mail"], metallic=0.40, roughness=0.68)
    mat_leather = make_textured_material("Armor_Leather", tex_paths["tex_leather"], metallic=0.05, roughness=0.72)
    mat_gold = make_textured_material("Armor_Gold", tex_paths["tex_gold"], metallic=0.88, roughness=0.28)
    mat_crimson = make_textured_material("Armor_Crimson", tex_paths["tex_crimson"], metallic=0.02, roughness=0.82)

    def bh(bname):
        b = arm_obj.data.bones.get(bname)
        return arm_obj.matrix_world @ b.head_local if b else Vector((0, 0, 1.4))

    hips = bh("mixamorig:Hips")
    spine = bh("mixamorig:Spine")
    spine1 = bh("mixamorig:Spine1")
    spine2 = bh("mixamorig:Spine2")
    neck = bh("mixamorig:Neck")
    head = bh("mixamorig:Head")
    head_top = bh("mixamorig:HeadTop_End")

    l_arm = bh("mixamorig:LeftArm")
    l_fore = bh("mixamorig:LeftForeArm")
    l_hand = bh("mixamorig:LeftHand")
    r_arm = bh("mixamorig:RightArm")
    r_fore = bh("mixamorig:RightForeArm")
    r_hand = bh("mixamorig:RightHand")

    l_up = bh("mixamorig:LeftUpLeg")
    l_leg = bh("mixamorig:LeftLeg")
    l_foot = bh("mixamorig:LeftFoot")
    l_toe = bh("mixamorig:LeftToeBase")
    r_up = bh("mixamorig:RightUpLeg")
    r_leg = bh("mixamorig:RightLeg")
    r_foot = bh("mixamorig:RightFoot")
    r_toe = bh("mixamorig:RightToeBase")

    s = 0.88 if is_female else 1.0

    # ELMO (Head): calotta squadrata, cresta dorata + pennacchio cremisi, visiera alta, paraguance, paranuca.
    hc = (head + head_top) * 0.5 + Vector((0, 0, 0.044))
    helm_parts = [
        add_cylinder_plate(f"HelmDome_{suffix}", hc + Vector((0, 0.024, 0.056)), 0.136 * s, 0.110 * s, 0.16, 8, (0, 0, 0), mat_steel, arm_obj, "mixamorig:Head", 1.00, 1.15),
        add_box(f"HelmCrest_{suffix}", hc + Vector((0, 0.015, 0.145)), (0.032, 0.21, 0.052), (0, 0, 0), mat_gold, arm_obj, "mixamorig:Head"),
        # Pennacchio cremisi reale sulla cresta dell'elmo
        add_box(f"HelmPlume_{suffix}", hc + Vector((0, 0.085, 0.195)), (0.048, 0.23, 0.085), (-0.25, 0, 0), mat_crimson, arm_obj, "mixamorig:Head", taper_bottom=0.75, taper_top=1.18),
        # Visiera sopraccigliare rialzata (occhi e viso sempre ben visibili)
        add_box(f"HelmBrow_{suffix}", hc + Vector((0, -0.116, 0.020)), (0.208 * s, 0.052, 0.028), (0.10, 0, 0), mat_gold, arm_obj, "mixamorig:Head"),
        # Paranuca svasato + spina dorata
        add_box(f"HelmNeckGuard_{suffix}", hc + Vector((0, 0.105, -0.095)), (0.22 * s, 0.088, 0.15), (-0.32, 0, 0), mat_steel_dark, arm_obj, "mixamorig:Head", taper_bottom=1.28, taper_top=0.92),
        add_box(f"HelmSpine_{suffix}", hc + Vector((0, 0.128, -0.02)), (0.028, 0.046, 0.16), (-0.18, 0, 0), mat_gold, arm_obj, "mixamorig:Head"),
        # Paraguance laterali con bordatura oro
        add_box(f"HelmCheekL_{suffix}", hc + Vector((0.112 * s, -0.032, -0.058)), (0.036, 0.098, 0.12), (0, 0.10, -0.16), mat_steel, arm_obj, "mixamorig:Head"),
        add_box(f"HelmCheekR_{suffix}", hc + Vector((-0.112 * s, -0.032, -0.058)), (0.036, 0.098, 0.12), (0, -0.10, 0.16), mat_steel, arm_obj, "mixamorig:Head"),
    ]

    # BUSTO (Body): maglia + corazza + tracolla in cuoio + placca dorsale + gorgetto + spallacci a 3 strati.
    chest_under = extract_undersuit(body_obj, arm_obj, {"BODY"}, f"ChestMail_{suffix}", mat_mail, 0.013)
    chest_c = (spine1 + spine2) * 0.5 + Vector((0, -0.018, 0.02))
    r_bot = (0.145 if is_female else 0.172) * s
    r_top = (0.205 if is_female else 0.212) * s
    chest_parts = [
        chest_under,
        add_cylinder_plate(f"Cuirass_{suffix}", chest_c, r_bot, r_top, 0.40, 8, (0, 0, 0), mat_steel, arm_obj, "mixamorig:Spine2", 1.28, 1.18),
        # Cresta pettorale a scudo + bordino orizzontale
        add_box(f"ChestCrest_{suffix}", chest_c + Vector((0, -0.216 * s, 0.045)), (0.155 * s, 0.044, 0.23), (0.08, 0, 0), mat_gold, arm_obj, "mixamorig:Spine2", taper_bottom=0.52, taper_top=1.12),
        add_box(f"ChestCollarBand_{suffix}", chest_c + Vector((0, -0.205 * s, 0.16)), (0.28 * s, 0.045, 0.032), (0, 0, 0), mat_gold, arm_obj, "mixamorig:Spine2"),
        # Tracolla diagonale in cuoio cucito con fibbia oro
        add_box(f"BaldricFront_{suffix}", chest_c + Vector((0.0, -0.222 * s, 0.0)), (0.055, 0.028, 0.44), (0.06, 0.55, 0.0), mat_leather, arm_obj, "mixamorig:Spine2"),
        add_box(f"BaldricBuckle_{suffix}", chest_c + Vector((-0.07, -0.232 * s, 0.10)), (0.075, 0.032, 0.065), (0.06, 0.55, 0.0), mat_gold, arm_obj, "mixamorig:Spine2"),
        # Placca dorsale + cresta dorata + tracolla posteriore
        add_box(f"BackPlate_{suffix}", chest_c + Vector((0, 0.178 * s, 0.02)), (0.26 * s, 0.050, 0.33), (-0.06, 0, 0), mat_steel_dark, arm_obj, "mixamorig:Spine2", taper_bottom=0.76, taper_top=1.10),
        add_box(f"BackSpine_{suffix}", chest_c + Vector((0, 0.205 * s, 0.02)), (0.042, 0.032, 0.30), (-0.06, 0, 0), mat_gold, arm_obj, "mixamorig:Spine2"),
        add_box(f"BaldricBack_{suffix}", chest_c + Vector((0.0, 0.198 * s, 0.0)), (0.055, 0.028, 0.44), (-0.06, -0.55, 0.0), mat_leather, arm_obj, "mixamorig:Spine2"),
        # Gorgetto oro
        add_cylinder_plate(f"Gorget_{suffix}", neck + Vector((0, 0, 0.01)), 0.150 * s, 0.114 * s, 0.088, 8, (0, 0, 0), mat_gold, arm_obj, "mixamorig:Spine2", 1.16, 1.02),
        # Faldina vita svasata
        add_cylinder_plate(f"Fauld_{suffix}", spine + Vector((0, -0.008, -0.028)), 0.196 * s, 0.174 * s, 0.18, 8, (0, 0, 0), mat_steel_dark, arm_obj, "mixamorig:Spine", 1.22, 1.06),
    ]

    for side, arm_b, sign in (("L", l_arm, 1.0), ("R", r_arm, -1.0)):
        bname_arm = f"mixamorig:{'Left' if side == 'L' else 'Right'}Arm"
        bname_fore = f"mixamorig:{'Left' if side == 'L' else 'Right'}ForeArm"
        fore_b = l_fore if side == "L" else r_fore
        hand_b = l_hand if side == "L" else r_hand

        # Spallaccio a 3 livelli con bordo dorato e rivetto laterale
        chest_parts.append(add_box(
            f"PauldronTop_{side}_{suffix}",
            arm_b + Vector((sign * 0.04, 0.0, 0.050)),
            (0.18 * s, 0.20 * s, 0.11 * s), (0.0, sign * 0.36, 0.0),
            mat_steel, arm_obj, bname_arm, taper_bottom=1.18, taper_top=0.80
        ))
        chest_parts.append(add_box(
            f"PauldronTrim_{side}_{suffix}",
            arm_b + Vector((sign * 0.056, 0.0, 0.018)),
            (0.19 * s, 0.21 * s, 0.026), (0.0, sign * 0.36, 0.0),
            mat_gold, arm_obj, bname_arm
        ))
        chest_parts.append(add_box(
            f"PauldronMid_{side}_{suffix}",
            arm_b + Vector((sign * 0.078, 0.0, -0.040)),
            (0.145 * s, 0.165 * s, 0.070), (0.0, sign * 0.44, 0.0),
            mat_steel_dark, arm_obj, bname_arm
        ))
        chest_parts.append(add_box(
            f"PauldronStrap_{side}_{suffix}",
            arm_b + Vector((sign * 0.088, 0.0, -0.080)),
            (0.125 * s, 0.145 * s, 0.032), (0.0, sign * 0.48, 0.0),
            mat_leather, arm_obj, bname_arm
        ))
        # Braccio superiore
        chest_parts.append(add_limb_armor(
            f"Rerebrace_{side}_{suffix}",
            arm_b.lerp(fore_b, 0.25), fore_b.lerp(arm_b, 0.15),
            0.070 * s, 0.064 * s, 6, mat_steel_dark, arm_obj, bname_arm
        ))
        # Gomitiera dorata
        chest_parts.append(add_box(
            f"Couter_{side}_{suffix}",
            fore_b + Vector((0, 0.026, 0.0)),
            (0.088 * s, 0.088 * s, 0.088 * s), (0.4, 0.3, 0.4),
            mat_gold, arm_obj, bname_fore
        ))
        # Parabraccio + polsino dorato
        chest_parts.append(add_limb_armor(
            f"Vambrace_{side}_{suffix}",
            fore_b.lerp(hand_b, 0.12), hand_b.lerp(fore_b, 0.08),
            0.067 * s, 0.054 * s, 6, mat_steel, arm_obj, bname_fore
        ))
        chest_parts.append(add_limb_armor(
            f"WristCuff_{side}_{suffix}",
            hand_b.lerp(fore_b, 0.22), hand_b.lerp(fore_b, 0.06),
            0.059 * s, 0.057 * s, 6, mat_gold, arm_obj, bname_fore
        ))

    # GAMBE (Legs): maglia completa + cinturone sporgente + scarselle con bordi oro + ginocchiere + schinieri + fasce oro.
    legs_under = extract_undersuit(body_obj, arm_obj, {"LEGS"}, f"LegsMail_{suffix}", mat_mail, 0.015)
    legs_parts = [
        legs_under,
        # Cinturone spesso in cuoio cucito sporgente fuori dalla faldina
        add_cylinder_plate(f"Belt_{suffix}", hips + Vector((0, -0.010, 0.060)), 0.212 * s, 0.206 * s, 0.090, 8, (0, 0, 0), mat_leather, arm_obj, "mixamorig:Hips", 1.24, 1.08),
        add_box(f"BeltBuckle_{suffix}", hips + Vector((0, -0.228 * s, 0.060)), (0.095, 0.048, 0.105), (0, 0, 0), mat_gold, arm_obj, "mixamorig:Hips"),
        # Piccola borsa da cintura in cuoio laterale
        add_box(f"BeltPouch_{suffix}", hips + Vector((0.225 * s, -0.04, 0.025)), (0.075, 0.105, 0.115), (0, 0.12, 0), mat_leather, arm_obj, "mixamorig:Hips"),
        # Scarselle anteriore/posteriore con striscia cremisi araldica
        add_box(f"TassetFront_{suffix}", hips + Vector((0, -0.20 * s, -0.095)), (0.20 * s, 0.042, 0.24), (0.14, 0, 0), mat_steel_dark, arm_obj, "mixamorig:Hips", taper_bottom=0.78, taper_top=1.06),
        add_box(f"TabardFront_{suffix}", hips + Vector((0, -0.222 * s, -0.10)), (0.095 * s, 0.020, 0.25), (0.14, 0, 0), mat_crimson, arm_obj, "mixamorig:Hips", taper_bottom=0.82, taper_top=1.0),
        add_box(f"TassetBack_{suffix}", hips + Vector((0, 0.185 * s, -0.095)), (0.23 * s, 0.044, 0.24), (-0.16, 0, 0), mat_steel_dark, arm_obj, "mixamorig:Hips", taper_bottom=0.84, taper_top=1.06),
    ]

    for side, up_b, leg_b, foot_b, sign in (("L", l_up, l_leg, l_foot, 1.0), ("R", r_up, r_leg, r_foot, -1.0)):
        bname_up = f"mixamorig:{'Left' if side == 'L' else 'Right'}UpLeg"
        bname_leg = f"mixamorig:{'Left' if side == 'L' else 'Right'}Leg"
        legs_parts.append(add_box(
            f"TassetSide_{side}_{suffix}",
            up_b + Vector((sign * 0.122 * s, 0.0, -0.05)),
            (0.045, 0.20 * s, 0.24), (0.0, sign * 0.16, 0.0),
            mat_steel, arm_obj, bname_up, taper_bottom=0.84, taper_top=1.06
        ))
        legs_parts.append(add_limb_armor(
            f"Cuisse_{side}_{suffix}",
            up_b.lerp(leg_b, 0.16), leg_b.lerp(up_b, 0.10),
            0.120 * s, 0.100 * s, 6, mat_steel_dark, arm_obj, bname_up, 0.98, 1.08
        ))
        legs_parts.append(add_box(
            f"Poleyn_{side}_{suffix}",
            leg_b + Vector((0, -0.086 * s, 0.0)),
            (0.124 * s, 0.074 * s, 0.128 * s), (0, 0, 0),
            mat_gold, arm_obj, bname_leg, taper_bottom=0.78, taper_top=1.06
        ))
        legs_parts.append(add_limb_armor(
            f"Greave_{side}_{suffix}",
            leg_b.lerp(foot_b, 0.06), foot_b.lerp(leg_b, 0.04),
            0.096 * s, 0.076 * s, 6, mat_steel, arm_obj, bname_leg, 0.98, 1.12
        ))
        # Fascia dorata a meta' schiniere
        mid_shin = leg_b.lerp(foot_b, 0.55)
        legs_parts.append(add_cylinder_plate(
            f"GreaveBand_{side}_{suffix}",
            mid_shin, 0.090 * s, 0.092 * s, 0.036, 6, (0, 0, 0),
            mat_gold, arm_obj, bname_leg, 1.02, 1.14
        ))

    # PIEDI (Feet): sabatons corazzati squadrati con polsino cuoio e fascia oro.
    boots_parts = []
    for side, foot_b, toe_b in (("L", l_foot, l_toe), ("R", r_foot, r_toe)):
        bname_foot = f"mixamorig:{'Left' if side == 'L' else 'Right'}Foot"
        foot_mid = foot_b.lerp(toe_b, 0.45)
        boots_parts.append(add_box(
            f"Sabaton_{side}_{suffix}",
            Vector((foot_mid.x, foot_mid.y - 0.015, 0.056)),
            (0.130 * s, 0.258 * s, 0.114), (0, 0, 0),
            mat_steel_dark, arm_obj, bname_foot, taper_bottom=1.06, taper_top=0.88
        ))
        boots_parts.append(add_box(
            f"SabatonToe_{side}_{suffix}",
            Vector((toe_b.x, toe_b.y - 0.035, 0.048)),
            (0.126 * s, 0.112, 0.090), (0.12, 0, 0),
            mat_steel, arm_obj, bname_foot, taper_bottom=1.05, taper_top=0.80
        ))
        boots_parts.append(add_cylinder_plate(
            f"BootCuff_{side}_{suffix}",
            foot_b + Vector((0, 0.01, 0.078)),
            0.088 * s, 0.096 * s, 0.118, 6, (0, 0, 0),
            mat_leather, arm_obj, bname_foot
        ))
        boots_parts.append(add_cylinder_plate(
            f"BootTrim_{side}_{suffix}",
            foot_b + Vector((0, 0.01, 0.122)),
            0.094 * s, 0.098 * s, 0.026, 6, (0, 0, 0),
            mat_gold, arm_obj, bname_foot
        ))

    # Render anteprima 380x380 fronte-lato
    scene = bpy.context.scene
    scene.render.engine = 'BLENDER_EEVEE'
    scene.render.resolution_x = 380
    scene.render.resolution_y = 380
    scene.render.image_settings.file_format = 'PNG'
    if scene.world is None:
        scene.world = bpy.data.worlds.new("World")
    scene.world.use_nodes = True
    bg = scene.world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs[0].default_value = (0.16, 0.16, 0.21, 1.0)
        bg.inputs[1].default_value = 0.90
    bpy.ops.object.light_add(type='SUN', location=(2.5, -2.5, 4.0))
    bpy.context.active_object.data.energy = 3.2
    bpy.ops.object.light_add(type='SUN', location=(-2.0, 2.5, 3.0))
    bpy.context.active_object.data.energy = 1.6

    bpy.ops.object.camera_add(location=(1.85, -2.90, 1.50), rotation=(1.32, 0.0, 0.58))
    scene.camera = bpy.context.active_object
    scene.render.filepath = os.path.join(PREVIEW_DIR, f"modular_preview_{suffix}.png")
    bpy.ops.render.render(write_still=True)

    # Anteprima retro 3/4 per verificare dettagli dorsali
    scene.camera.location = (-1.85, 2.90, 1.55)
    scene.camera.rotation_euler = (1.32, 0.0, -2.56)
    scene.render.filepath = os.path.join(PREVIEW_DIR, f"modular_preview_{suffix}_back.png")
    bpy.ops.render.render(write_still=True)

    export_parts(arm_obj, helm_parts, os.path.join(OUT_DIR, f"helmet_{suffix}.glb"))
    export_parts(arm_obj, chest_parts, os.path.join(OUT_DIR, f"chest_{suffix}.glb"))
    export_parts(arm_obj, legs_parts, os.path.join(OUT_DIR, f"legs_{suffix}.glb"))
    export_parts(arm_obj, boots_parts, os.path.join(OUT_DIR, f"boots_{suffix}.glb"))


tex_paths = generate_textures()
build_modular_set(os.path.join(ROOT, "assets", "models", "characters", "bases", "human_male_base.glb"), "male", False, tex_paths)
build_modular_set(os.path.join(ROOT, "assets", "models", "characters", "bases", "human_female_base.glb"), "female", True, tex_paths)
