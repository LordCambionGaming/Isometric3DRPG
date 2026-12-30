# Genera armatura gotica a piastre d'acciaio lucido per donna (da reference:
# corsetto a V scolpito, spallacci a lamelle sovrapposte, scarselle a ventaglio
# con placca centrale a punta, braccia e cosce scoperte, stivali alti d'acciaio)
# e armatura possente coordinata per uomo.

import os
import math
import bpy
import bmesh
from mathutils import Vector

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT_DIR = os.path.join(ROOT, "assets", "models", "equipment", "armor")
TEX_DIR = os.path.join(OUT_DIR, "textures")
PREVIEW_DIR = os.path.join(ROOT, "debug")
os.makedirs(OUT_DIR, exist_ok=True)
os.makedirs(PREVIEW_DIR, exist_ok=True)


def make_tex_mat(name, filename, metallic=0.0, roughness=0.5, tint=None):
    path = os.path.join(TEX_DIR, filename)
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes.get("Principled BSDF")
    if tint is not None and bsdf:
        bsdf.inputs["Base Color"].default_value = (*tint, 1.0)
    else:
        tex = nt.nodes.new(type="ShaderNodeTexImage")
        img = bpy.data.images.load(path, check_existing=True)
        img.pack()
        tex.image = img
        if bsdf:
            nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    if bsdf:
        bsdf.inputs["Metallic"].default_value = metallic
        bsdf.inputs["Roughness"].default_value = roughness
    return mat


def apply_box_uv(obj, scale=2.6):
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


def add_plate(name, center, size, rot_euler, mat, arm_obj, bone_name, tb=1.0, tt=1.0, bevel=0.006):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0, 0, 0))
    obj = bpy.context.active_object
    obj.name = name
    for v in obj.data.vertices:
        if v.co.z < 0:
            v.co.x *= tb
            v.co.y *= tb
        else:
            v.co.x *= tt
            v.co.y *= tt
    obj.scale = size
    obj.rotation_euler = rot_euler
    obj.location = center
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    if bevel > 0.0:
        bm = bmesh.new()
        bm.from_mesh(obj.data)
        bmesh.ops.bevel(bm, geom=bm.edges[:], offset=bevel, segments=1, affect='EDGES', clamp_overlap=True)
        bm.to_mesh(obj.data)
        bm.free()
    flat_shade(obj)
    apply_box_uv(obj, 2.8)
    obj.data.materials.append(mat)
    bind_to_bone(obj, arm_obj, bone_name)
    return obj


def dominant_bone(v, deform_layer, vg_names):
    if deform_layer is None:
        return "mixamorig:Spine2"
    dvert = v[deform_layer]
    if len(dvert) == 0:
        return "mixamorig:Spine2"
    best_g = max(dvert.items(), key=lambda item: item[1])[0]
    return vg_names[best_g] if 0 <= best_g < len(vg_names) else "mixamorig:Spine2"


def extract_region_shell(body_obj, arm_obj, name, materials, filter_fn, offset_fn, solidify_t=0.008):
    obj = body_obj.copy()
    obj.data = body_obj.data.copy()
    obj.name = name
    bpy.context.collection.objects.link(obj)

    vg_names = [g.name for g in obj.vertex_groups]
    obj.data.materials.clear()
    for m in materials:
        obj.data.materials.append(m)

    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.0005)
    bm.verts.ensure_lookup_table()
    bm.faces.ensure_lookup_table()
    bm.normal_update()
    deform = bm.verts.layers.deform.active

    to_del = []
    for f in bm.faces:
        c = f.calc_center_median()
        bnames = [dominant_bone(v, deform, vg_names) for v in f.verts]
        mi = filter_fn(f, c, bnames)
        if mi < 0:
            to_del.append(f)
        else:
            f.material_index = mi
            f.smooth = False

    bmesh.ops.delete(bm, geom=to_del, context='FACES')
    bm.verts.ensure_lookup_table()
    bm.normal_update()
    for v in bm.verts:
        v.co += v.normal * offset_fn(v)

    bm.to_mesh(obj.data)
    bm.free()
    apply_box_uv(obj, scale=3.2)
    obj.data.update()

    obj.modifiers.clear()
    sol = obj.modifiers.new(name="Solidify", type='SOLIDIFY')
    sol.thickness = solidify_t
    sol.offset = 1.0
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.modifier_apply(modifier="Solidify")

    mod = obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj
    obj.parent = arm_obj
    return obj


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


def render_previews(suffix):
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
        bg.inputs[0].default_value = (0.14, 0.14, 0.17, 1.0)
        bg.inputs[1].default_value = 0.90
    bpy.ops.object.light_add(type='SUN', location=(2.2, -2.8, 3.8))
    bpy.context.active_object.data.energy = 3.5
    bpy.ops.object.light_add(type='SUN', location=(-2.2, 2.5, 3.0))
    bpy.context.active_object.data.energy = 1.8

    bpy.ops.object.camera_add(location=(1.65, -2.65, 1.48), rotation=(1.32, 0.0, 0.56))
    scene.camera = bpy.context.active_object
    scene.render.filepath = os.path.join(PREVIEW_DIR, f"gothic_preview_{suffix}.png")
    bpy.ops.render.render(write_still=True)

    scene.camera.location = (-1.65, 2.65, 1.52)
    scene.camera.rotation_euler = (1.32, 0.0, -2.58)
    scene.render.filepath = os.path.join(PREVIEW_DIR, f"gothic_preview_{suffix}_back.png")
    bpy.ops.render.render(write_still=True)


def build_female_gothic():
    base_glb = os.path.join(ROOT, "assets", "models", "characters", "bases", "human_female_base.glb")
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=base_glb)

    arm_obj = next((o for o in bpy.data.objects if o.type == 'ARMATURE'), None)
    body_obj = max((o for o in bpy.data.objects if o.type == 'MESH' and len(o.vertex_groups) > 0), key=lambda o: len(o.data.vertices))
    for act in list(bpy.data.actions):
        bpy.data.actions.remove(act)
    arm_obj.data.pose_position = 'REST'
    bpy.context.view_layer.update()

    # Palette identica alla reference: acciaio argento a specchio + nero opaco + bordatura chiara
    mat_mirror = make_tex_mat("Gothic_MirrorSteel", "tex_steel.png", metallic=0.95, roughness=0.20)
    mat_trim = make_tex_mat("Gothic_SteelTrim", "tex_steel.png", metallic=0.96, roughness=0.14, tint=(0.86, 0.88, 0.92))
    mat_black = make_tex_mat("Gothic_BlackCloth", "tex_steel_dark.png", metallic=0.05, roughness=0.82, tint=(0.06, 0.06, 0.08))
    mats = [mat_mirror, mat_trim, mat_black]

    def bh(n):
        b = arm_obj.data.bones.get(n)
        return arm_obj.matrix_world @ b.head_local if b else Vector((0, 0, 1.4))

    hips = bh("mixamorig:Hips")
    spine1 = bh("mixamorig:Spine1")
    spine2 = bh("mixamorig:Spine2")
    l_arm = bh("mixamorig:LeftArm")
    r_arm = bh("mixamorig:RightArm")
    l_leg = bh("mixamorig:LeftLeg")
    r_leg = bh("mixamorig:RightLeg")
    head = bh("mixamorig:Head")
    head_top = bh("mixamorig:HeadTop_End")
    hc = (head + head_top) * 0.5

    # ELMO: diadema gotico d'acciaio aderente alla fronte (viso e capelli valorizzati)
    helm_parts = [
        add_plate("GothicTiara_Band", hc + Vector((0, 0.012, 0.042)), (0.172, 0.180, 0.022), (0.08, 0, 0), mat_mirror, arm_obj, "mixamorig:Head", bevel=0.004),
        add_plate("GothicTiara_SpikeC", hc + Vector((0, -0.078, 0.078)), (0.026, 0.016, 0.072), (0.12, 0, 0), mat_trim, arm_obj, "mixamorig:Head", tb=1.4, tt=0.18, bevel=0.003),
        add_plate("GothicTiara_SpikeL", hc + Vector((0.062, -0.056, 0.068)), (0.022, 0.015, 0.056), (0.12, 0.16, -0.20), mat_trim, arm_obj, "mixamorig:Head", tb=1.35, tt=0.18, bevel=0.003),
        add_plate("GothicTiara_SpikeR", hc + Vector((-0.062, -0.056, 0.068)), (0.022, 0.015, 0.056), (0.12, -0.16, 0.20), mat_trim, arm_obj, "mixamorig:Head", tb=1.35, tt=0.18, bevel=0.003),
    ]

    # BUSTO: corsetto a V in acciaio a specchio aderente + sottostrato nero solo sopra + spallacci a 3 lamelle (braccia scoperte!)
    def chest_filter(f, c, bnames):
        if any(k in b for b in bnames for k in ("Head", "Hand", "ForeArm", "UpLeg", "Leg", "Foot", "Toe")):
            return -1
        # Braccia scoperte! Solo spalle/busto
        if any("Arm" in b for b in bnames) and abs(c.x) > 0.20:
            return -1
        if any("Neck" in b for b in bnames) and c.z > 1.50:
            return -1
        if c.z < 1.00:
            return -1
        # Decollete nero elegante sopra il seno, coppe + corsetto in acciaio lucido sotto
        if c.z > 1.38 and c.y < -0.01:
            return 2  # nero opaco
        return 0  # acciaio a specchio scolpito sulle curve!

    def chest_off(v):
        if 1.00 <= v.co.z <= 1.15:
            return 0.010  # vita strettissima!
        if 1.18 <= v.co.z <= 1.38 and v.co.y < 0:
            return 0.020  # coppe pettorali scolpite
        return 0.015

    l_hand = bh("mixamorig:LeftHand")
    r_hand = bh("mixamorig:RightHand")
    neck = bh("mixamorig:Neck")

    chest_shell = extract_region_shell(body_obj, arm_obj, "GothicCorset_Female", mats, chest_filter, chest_off, solidify_t=0.007)
    chest_parts = [
        chest_shell,
        # Collare/choker in cuoio scuro con borchia centrale d'acciaio lucido
        add_plate("GothicChoker", neck + Vector((0, 0.0, 0.025)), (0.125, 0.130, 0.032), (0, 0, 0), mat_black, arm_obj, "mixamorig:Neck", bevel=0.004),
        add_plate("GothicChoker_Gem", neck + Vector((0, -0.068, 0.025)), (0.026, 0.018, 0.026), (0, 0, 0), mat_trim, arm_obj, "mixamorig:Neck", bevel=0.003),
        # Placca centrale a punta V sul corsetto (dettaglio firma della reference!)
        add_plate("CorsetV_Center", spine1 + Vector((0, -0.145, 0.055)), (0.105, 0.028, 0.23), (0.10, 0, 0), mat_trim, arm_obj, "mixamorig:Spine1", tb=0.22, tt=1.18, bevel=0.005),
        add_plate("CorsetV_TrimL", spine1 + Vector((0.068, -0.132, 0.085)), (0.022, 0.024, 0.20), (0.08, -0.45, 0.12), mat_trim, arm_obj, "mixamorig:Spine1", bevel=0.003),
        add_plate("CorsetV_TrimR", spine1 + Vector((-0.068, -0.132, 0.085)), (0.022, 0.024, 0.20), (0.08, 0.45, -0.12), mat_trim, arm_obj, "mixamorig:Spine1", bevel=0.003),
    ]
    # Bracciali ai polsi (stile guerriera fantasy)
    for side, hb, bn in (("L", l_hand, "mixamorig:LeftForeArm"), ("R", r_hand, "mixamorig:RightForeArm")):
        chest_parts.append(add_plate(f"WristCuff_{side}", hb + Vector((-0.03 if side == "L" else 0.03, 0.0, 0.0)), (0.058, 0.072, 0.068), (0, 0, 0), mat_black, arm_obj, bn, bevel=0.004))
        chest_parts.append(add_plate(f"WristStud_{side}", hb + Vector((-0.03 if side == "L" else 0.03, -0.038, 0.0)), (0.022, 0.014, 0.022), (0, 0, 0), mat_trim, arm_obj, bn, bevel=0.003))

    # Spallacci gotici a 3 lamelle sovrapposte che scendono sul bicipite
    for side, arm_b, sign in (("L", l_arm, 1.0), ("R", r_arm, -1.0)):
        bname = f"mixamorig:{'Left' if side == 'L' else 'Right'}Arm"
        for idx, (dx, dz, ang, sx, sy, sz) in enumerate([
            (0.025, 0.048, 0.32, 0.125, 0.155, 0.042),
            (0.072, 0.005, 0.56, 0.105, 0.145, 0.036),
            (0.118, -0.042, 0.72, 0.090, 0.132, 0.032),
        ]):
            m = mat_mirror if idx % 2 == 0 else mat_trim
            chest_parts.append(add_plate(
                f"GothicPauldron_{side}_{idx}",
                arm_b + Vector((sign * dx, 0.0, dz)),
                (sx, sy, sz), (0.0, sign * ang, 0.0),
                m, arm_obj, bname, tb=1.18, tt=0.82, bevel=0.005
            ))

    # GAMBE: shorts neri aderenti + gonna di scarselle gotiche a ventaglio con placca centrale a punta + cosce scoperte + stivali alti d'acciaio
    def legs_filter(f, c, bnames):
        if any(k in b for b in bnames for k in ("Foot", "Toe")):
            return -1
        if not any(k in b for b in bnames for k in ("Hips", "UpLeg", "Leg")):
            return -1
        # Shorts neri sui fianchi (cosce scoperte sotto fino al ginocchio!)
        if c.z >= 0.80:
            return 2  # nero opaco
        # Stivali alti in acciaio lucido sotto il ginocchio
        if c.z <= 0.48:
            return 0  # acciaio lucido
        return -1  # cosce scoperte!

    def legs_off(v):
        return 0.012 if v.co.z >= 0.78 else 0.016

    legs_shell = extract_region_shell(body_obj, arm_obj, "GothicLegs_Female", mats, legs_filter, legs_off, solidify_t=0.006)
    legs_parts = [
        legs_shell,
        # Placca centrale a punta sul davanti (come nella reference!)
        add_plate("FrontSpade", hips + Vector((0, -0.145, -0.075)), (0.092, 0.026, 0.21), (0.14, 0, 0), mat_mirror, arm_obj, "mixamorig:Hips", tb=0.25, tt=1.08, bevel=0.005),
        # Scarselle posteriori coprenti
        add_plate("BackTasset_L", hips + Vector((0.095, 0.142, -0.085)), (0.125, 0.026, 0.24), (-0.18, 0.0, -0.14), mat_mirror, arm_obj, "mixamorig:Hips", tb=1.18, tt=0.78, bevel=0.005),
        add_plate("BackTasset_R", hips + Vector((-0.095, 0.142, -0.085)), (0.125, 0.026, 0.24), (-0.18, 0.0, 0.14), mat_mirror, arm_obj, "mixamorig:Hips", tb=1.18, tt=0.78, bevel=0.005),
    ]

    # Lamelle a ventaglio laterali svasate sui fianchi (2 per lato, proprio come la foto!)
    for side, sign in (("L", 1.0), ("R", -1.0)):
        bname_up = f"mixamorig:{'Left' if side == 'L' else 'Right'}UpLeg"
        legs_parts.append(add_plate(
            f"HipFanFront_{side}", hips + Vector((sign * 0.142, -0.090, -0.105)),
            (0.095, 0.024, 0.25), (0.16, sign * 0.34, sign * 0.18),
            mat_mirror, arm_obj, bname_up, tb=1.22, tt=0.72, bevel=0.005
        ))
        legs_parts.append(add_plate(
            f"HipFanSide_{side}", hips + Vector((sign * 0.188, -0.010, -0.115)),
            (0.028, 0.175, 0.28), (0.0, sign * 0.32, 0.0),
            mat_trim, arm_obj, bname_up, tb=1.28, tt=0.74, bevel=0.005
        ))

    # Ginocchiere gotiche a punta
    for side, leg_b in (("L", l_leg), ("R", r_leg)):
        bname_leg = f"mixamorig:{'Left' if side == 'L' else 'Right'}Leg"
        legs_parts.append(add_plate(
            f"GothicKnee_{side}", leg_b + Vector((0, -0.068, 0.02)),
            (0.085, 0.042, 0.095), (0.08, 0, 0),
            mat_trim, arm_obj, bname_leg, tb=0.55, tt=0.65, bevel=0.005
        ))

    # PIEDI: sabatons gotici lucidi
    boots_shell = extract_region_shell(
        body_obj, arm_obj, "GothicBoots_Female", mats,
        lambda f, c, bn: 0 if any("Foot" in b or "Toe" in b for b in bn) else -1,
        lambda v: 0.016, solidify_t=0.007
    )
    boots_parts = [boots_shell]

    render_previews("female")
    export_parts(arm_obj, helm_parts, os.path.join(OUT_DIR, "helmet_female.glb"))
    export_parts(arm_obj, chest_parts, os.path.join(OUT_DIR, "chest_female.glb"))
    export_parts(arm_obj, legs_parts, os.path.join(OUT_DIR, "legs_female.glb"))
    export_parts(arm_obj, boots_parts, os.path.join(OUT_DIR, "boots_female.glb"))


def build_male_gothic():
    base_glb = os.path.join(ROOT, "assets", "models", "characters", "bases", "human_male_base.glb")
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=base_glb)

    arm_obj = next((o for o in bpy.data.objects if o.type == 'ARMATURE'), None)
    body_obj = max((o for o in bpy.data.objects if o.type == 'MESH' and len(o.vertex_groups) > 0), key=lambda o: len(o.data.vertices))
    for act in list(bpy.data.actions):
        bpy.data.actions.remove(act)
    arm_obj.data.pose_position = 'REST'
    bpy.context.view_layer.update()

    mat_mirror = make_tex_mat("Gothic_MirrorSteel", "tex_steel.png", metallic=0.92, roughness=0.24)
    mat_trim = make_tex_mat("Gothic_SteelTrim", "tex_steel.png", metallic=0.96, roughness=0.16, tint=(0.82, 0.85, 0.90))
    mat_black = make_tex_mat("Gothic_BlackCloth", "tex_steel_dark.png", metallic=0.18, roughness=0.68, tint=(0.10, 0.11, 0.14))
    mats = [mat_mirror, mat_trim, mat_black]

    def bh(n):
        b = arm_obj.data.bones.get(n)
        return arm_obj.matrix_world @ b.head_local if b else Vector((0, 0, 1.4))

    hips = bh("mixamorig:Hips")
    spine1 = bh("mixamorig:Spine1")
    l_arm = bh("mixamorig:LeftArm")
    r_arm = bh("mixamorig:RightArm")
    l_leg = bh("mixamorig:LeftLeg")
    r_leg = bh("mixamorig:RightLeg")
    head = bh("mixamorig:Head")
    head_top = bh("mixamorig:HeadTop_End")
    hc = (head + head_top) * 0.5

    # ELMO possente gotico aperto sul viso
    helm_shell = extract_region_shell(
        body_obj, arm_obj, "GothicHelm_Male", mats,
        lambda f, c, bn: (0 if c.z > 1.74 else 1) if (any("Head" in b for b in bn) and (c.z > 1.72 or c.y > -0.02)) else -1,
        lambda v: 0.024, solidify_t=0.010
    )
    helm_parts = [
        helm_shell,
        add_plate("HelmCrest_Male", hc + Vector((0, 0.02, 0.145)), (0.036, 0.24, 0.068), (-0.12, 0, 0), mat_trim, arm_obj, "mixamorig:Head", tb=1.2, tt=0.45, bevel=0.005),
    ]

    # BUSTO possente a V con placca centrale + spallacci a 3 lamelle imponenti
    chest_shell = extract_region_shell(
        body_obj, arm_obj, "GothicChest_Male", mats,
        lambda f, c, bn: -1 if any(k in b for b in bn for k in ("Head", "Hand", "UpLeg", "Leg", "Foot", "Toe")) or (any("Neck" in b for b in bn) and c.z > 1.56) else (2 if c.z < 1.12 else 0),
        lambda v: 0.032 if v.co.z > 1.25 else 0.020, solidify_t=0.011
    )
    chest_parts = [
        chest_shell,
        add_plate("ChestV_Male", spine1 + Vector((0, -0.178, 0.08)), (0.145, 0.038, 0.28), (0.08, 0, 0), mat_trim, arm_obj, "mixamorig:Spine2", tb=0.30, tt=1.18, bevel=0.007),
    ]
    for side, arm_b, sign in (("L", l_arm, 1.0), ("R", r_arm, -1.0)):
        bname = f"mixamorig:{'Left' if side == 'L' else 'Right'}Arm"
        for idx, (dx, dz, ang, sx, sy, sz) in enumerate([
            (0.038, 0.062, 0.30, 0.185, 0.215, 0.056),
            (0.095, 0.010, 0.52, 0.155, 0.195, 0.048),
            (0.148, -0.044, 0.68, 0.130, 0.175, 0.040),
        ]):
            chest_parts.append(add_plate(
                f"PauldronMale_{side}_{idx}", arm_b + Vector((sign * dx, 0.0, dz)),
                (sx, sy, sz), (0.0, sign * ang, 0.0),
                mat_mirror if idx % 2 == 0 else mat_trim, arm_obj, bname, tb=1.22, tt=0.80, bevel=0.007
            ))

    # GAMBE possenti
    legs_shell = extract_region_shell(
        body_obj, arm_obj, "GothicLegs_Male", mats,
        lambda f, c, bn: -1 if any(k in b for b in bn for k in ("Foot", "Toe")) or not any(k in b for b in bn for k in ("Hips", "UpLeg", "Leg")) else (2 if c.z > 0.56 else 0),
        lambda v: 0.022 if v.co.z > 0.55 else 0.026, solidify_t=0.010
    )
    legs_parts = [
        legs_shell,
        add_plate("FrontPlate_Male", hips + Vector((0, -0.172, -0.09)), (0.13, 0.032, 0.25), (0.12, 0, 0), mat_mirror, arm_obj, "mixamorig:Hips", tb=0.45, tt=1.08, bevel=0.006),
        add_plate("TassetMale_L", hips + Vector((0.19, 0.0, -0.10)), (0.045, 0.22, 0.28), (0, 0.24, 0), mat_trim, arm_obj, "mixamorig:LeftUpLeg", tb=1.2, tt=0.8, bevel=0.007),
        add_plate("TassetMale_R", hips + Vector((-0.19, 0.0, -0.10)), (0.045, 0.22, 0.28), (0, -0.24, 0), mat_trim, arm_obj, "mixamorig:RightUpLeg", tb=1.2, tt=0.8, bevel=0.007),
    ]
    for side, leg_b in (("L", l_leg), ("R", r_leg)):
        bname_leg = f"mixamorig:{'Left' if side == 'L' else 'Right'}Leg"
        legs_parts.append(add_plate(f"KneeMale_{side}", leg_b + Vector((0, -0.075, 0.01)), (0.125, 0.056, 0.125), (0, 0, 0), mat_trim, arm_obj, bname_leg, tb=0.62, tt=0.95, bevel=0.007))

    boots_shell = extract_region_shell(
        body_obj, arm_obj, "GothicBoots_Male", mats,
        lambda f, c, bn: 0 if any("Foot" in b or "Toe" in b for b in bn) else -1,
        lambda v: 0.022, solidify_t=0.009
    )
    render_previews("male")
    export_parts(arm_obj, helm_parts, os.path.join(OUT_DIR, "helmet_male.glb"))
    export_parts(arm_obj, chest_parts, os.path.join(OUT_DIR, "chest_male.glb"))
    export_parts(arm_obj, legs_parts, os.path.join(OUT_DIR, "legs_male.glb"))
    export_parts(arm_obj, [boots_shell], os.path.join(OUT_DIR, "boots_male.glb"))


build_female_gothic()
build_male_gothic()
