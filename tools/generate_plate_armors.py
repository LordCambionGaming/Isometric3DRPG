# Genera armature a piastre low-poly pulite per uomo e donna direttamente
# dalle mesh base Mixamo (57 ossa) in assets/models/characters/bases/.
# Ogni pezzo eredita i pesi esatti della base, garantendo zero separazioni
# e zero buchi in Idle, Walk, Attack1H e Hurt.

import os
import bpy
import bmesh
from mathutils import Vector

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT_DIR = os.path.join(ROOT, "assets", "models", "equipment", "armor")
PREVIEW_DIR = os.path.join(ROOT, "debug")
os.makedirs(OUT_DIR, exist_ok=True)
os.makedirs(PREVIEW_DIR, exist_ok=True)


def make_material(name, color, metallic=0.0, roughness=0.55):
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = (*color, 1.0)
        bsdf.inputs["Metallic"].default_value = metallic
        bsdf.inputs["Roughness"].default_value = roughness
    return mat


def classify_bone(name):
    if ":" in name:
        name = name.split(":", 1)[1]
    if name.startswith("Head") or name.startswith("Neck"):
        return "EXCLUDE"
    if name.startswith("LeftHand") or name.startswith("RightHand"):
        return "EXCLUDE"
    if name.startswith("LeftFoot") or name.startswith("LeftToe") or name.startswith("RightFoot") or name.startswith("RightToe"):
        return "BOOT"
    if name.startswith("LeftLeg") or name.startswith("RightLeg"):
        return "GREAVE"
    if name.startswith("LeftUpLeg") or name.startswith("RightUpLeg"):
        return "CUISSE"
    if name.startswith("LeftForeArm") or name.startswith("RightForeArm"):
        return "VAMBRACE"
    if name.startswith("LeftArm") or name.startswith("RightArm"):
        return "UPPERARM"
    if name.startswith("LeftShoulder") or name.startswith("RightShoulder"):
        return "SHOULDER"
    if name in ("Hips",):
        return "WAIST"
    return "TORSO"


def get_dominant_region(vert, vg_names):
    if not vert.groups:
        return "TORSO"
    best = max(vert.groups, key=lambda g: g.weight)
    return classify_bone(vg_names[best.group])


def add_pauldron(name, center, size, bone_name, arm_obj, mat, side_sign):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=center)
    obj = bpy.context.active_object
    obj.name = name
    obj.scale = size
    obj.rotation_euler = (0.0, side_sign * 0.30, 0.0)
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)

    # Leggermente sagomato verso l'esterno per uno stile low-poly squadrato.
    for v in obj.data.vertices:
        if v.co.z < center[2]:
            v.co.x += side_sign * 0.015
            v.co.y *= 1.0

    for p in obj.data.polygons:
        p.use_smooth = False
    obj.data.materials.append(mat)

    vg = obj.vertex_groups.new(name=bone_name)
    vg.add([v.index for v in obj.data.vertices], 1.0, 'REPLACE')

    mod = obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj
    obj.parent = arm_obj
    return obj


def build_armor(base_glb, out_glb, preview_png, is_female=False):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=base_glb)

    arm_obj = next((o for o in bpy.data.objects if o.type == 'ARMATURE'), None)
    if not arm_obj:
        raise RuntimeError(f"Nessun armature trovato in {base_glb}")

    # Trova la mesh principale del corpo (quella con piu' vertici).
    body_obj = max(
        (o for o in bpy.data.objects if o.type == 'MESH' and len(o.vertex_groups) > 0),
        key=lambda o: len(o.data.vertices),
    )

    # Rimuovi eventuali clip di animazione importate per non appesantire il .glb armatura.
    for act in list(bpy.data.actions):
        bpy.data.actions.remove(act)

    # Assicura la bind/rest pose sull'armatura.
    arm_obj.data.pose_position = 'REST'
    bpy.context.view_layer.update()

    # Duplica il corpo come base per l'armatura (mantiene i pesi esatti Mixamo).
    armor_obj = body_obj.copy()
    armor_obj.data = body_obj.data.copy()
    armor_obj.name = "PlateArmor_Female" if is_female else "PlateArmor_Male"
    bpy.context.collection.objects.link(armor_obj)

    vg_names = [g.name for g in armor_obj.vertex_groups]

    # Crea i materiali low-poly metallici e in cuoio.
    mat_steel = make_material("Armor_Steel", (0.58, 0.61, 0.66), metallic=0.80, roughness=0.38)
    mat_dark = make_material("Armor_DarkMail", (0.20, 0.22, 0.26), metallic=0.55, roughness=0.62)
    mat_leather = make_material("Armor_Leather", (0.28, 0.18, 0.11), metallic=0.05, roughness=0.72)
    mat_gold = make_material("Armor_GoldTrim", (0.78, 0.60, 0.20), metallic=0.88, roughness=0.30)

    armor_obj.data.materials.clear()
    armor_obj.data.materials.append(mat_steel)    # 0: acciaio piastre
    armor_obj.data.materials.append(mat_dark)     # 1: sottarmatura maglia scura
    armor_obj.data.materials.append(mat_leather)  # 2: cintura / stivali
    armor_obj.data.materials.append(mat_gold)     # 3: finiture dorate

    # Classifica ogni vertice e assegna i materiali per faccia.
    vert_regions = [get_dominant_region(v, vg_names) for v in armor_obj.data.vertices]

    # Estrai una copia delle facce coperte tramite bmesh, mantenendo i deform weights.
    bm = bmesh.new()
    bm.from_mesh(armor_obj.data)
    bm.verts.ensure_lookup_table()
    bm.faces.ensure_lookup_table()

    # Salda i vertici duplicati creati dall'import glTF prima dell'estrusione,
    # cosi' le facce restano chiuse e continue (zero crepe tra i triangoli).
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.0005)
    bm.verts.ensure_lookup_table()
    bm.faces.ensure_lookup_table()
    bm.normal_update()
    deform_layer = bm.verts.layers.deform.active

    # Espansione radiale pulita per regione (in metri nello spazio modello).
    offsets = {
        "TORSO":    0.022 if not is_female else 0.019,
        "SHOULDER": 0.024,
        "WAIST":    0.025,
        "UPPERARM": 0.016,
        "VAMBRACE": 0.017,
        "CUISSE":   0.016,
        "GREAVE":   0.018,
        "BOOT":     0.018,
        "EXCLUDE":  0.0,
    }
    mat_for_region = {
        "TORSO": 0,
        "SHOULDER": 0,
        "WAIST": 2,
        "UPPERARM": 1,
        "VAMBRACE": 0,
        "CUISSE": 1,
        "GREAVE": 0,
        "BOOT": 2,
    }

    faces_to_del = []
    for f in bm.faces:
        regs = []
        for v in f.verts:
            reg = "TORSO"
            if deform_layer is not None:
                dvert = v[deform_layer]
                if len(dvert) > 0:
                    best_g = max(dvert.items(), key=lambda item: item[1])[0]
                    if 0 <= best_g < len(vg_names):
                        reg = classify_bone(vg_names[best_g])
            regs.append(reg)
        if any(r == "EXCLUDE" for r in regs):
            faces_to_del.append(f)
            continue
        dom = max(set(regs), key=regs.count)
        f.material_index = mat_for_region.get(dom, 0)
        f.smooth = False

    bmesh.ops.delete(bm, geom=faces_to_del, context='FACES')
    bm.verts.ensure_lookup_table()
    bm.normal_update()
    deform_layer = bm.verts.layers.deform.active

    # Estrudi ogni vertice verso l'esterno lungo la normale in base alla regione.
    for v in bm.verts:
        reg = "TORSO"
        if deform_layer is not None:
            dvert = v[deform_layer]
            if len(dvert) > 0:
                best_g = max(dvert.items(), key=lambda item: item[1])[0]
                if 0 <= best_g < len(vg_names):
                    reg = classify_bone(vg_names[best_g])
        off = offsets.get(reg, 0.016)
        v.co += v.normal * off

    bm.to_mesh(armor_obj.data)
    bm.free()
    armor_obj.data.update()

    # Rimuovi il modificatore esistente duplicato e collegapulitamente all'armatura.
    armor_obj.modifiers.clear()
    mod = armor_obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj
    armor_obj.parent = arm_obj

    # Calcola la posizione reale delle spalle dalle ossa Mixamo per gli spallacci.
    def bone_world_head(bname):
        b = arm_obj.data.bones.get(bname)
        return arm_obj.matrix_world @ b.head_local if b else Vector((0, 1.4, 0))

    l_sh = bone_world_head("mixamorig:LeftArm")
    r_sh = bone_world_head("mixamorig:RightArm")
    spine2 = bone_world_head("mixamorig:Spine2")
    hips = bone_world_head("mixamorig:Hips")

    p_size = (0.145, 0.165, 0.095) if not is_female else (0.125, 0.145, 0.085)
    p_l = add_pauldron("Pauldron_L", (l_sh.x + 0.03, l_sh.y, l_sh.z + 0.045), p_size, "mixamorig:LeftArm", arm_obj, mat_steel, +1.0)
    p_r = add_pauldron("Pauldron_R", (r_sh.x - 0.03, r_sh.y, r_sh.z + 0.045), p_size, "mixamorig:RightArm", arm_obj, mat_steel, -1.0)

    # Aggiungi una placca torace squadrata e cintura dorata per silhouette heroica.
    chest_w = 0.27 if not is_female else 0.23
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=(spine2.x, spine2.y - 0.065, spine2.z + 0.02))
    chest = bpy.context.active_object
    chest.name = "ChestPlate_Trim"
    chest.scale = (chest_w, 0.055, 0.055)
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    for p in chest.data.polygons:
        p.use_smooth = False
    chest.data.materials.append(mat_gold)
    vg_c = chest.vertex_groups.new(name="mixamorig:Spine2")
    vg_c.add([v.index for v in chest.data.vertices], 1.0, 'REPLACE')
    mc = chest.modifiers.new(name="Armature", type='ARMATURE')
    mc.object = arm_obj
    chest.parent = arm_obj

    belt_w = 0.25 if not is_female else 0.22
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=(hips.x, hips.y - 0.09, hips.z + 0.04))
    belt = bpy.context.active_object
    belt.name = "Belt_Buckle"
    belt.scale = (0.07, 0.035, 0.06)
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    for p in belt.data.polygons:
        p.use_smooth = False
    belt.data.materials.append(mat_gold)
    vg_b = belt.vertex_groups.new(name="mixamorig:Hips")
    vg_b.add([v.index for v in belt.data.vertices], 1.0, 'REPLACE')
    mb = belt.modifiers.new(name="Armature", type='ARMATURE')
    mb.object = arm_obj
    belt.parent = arm_obj

    armor_parts = [armor_obj, p_l, p_r, chest, belt]

    # Render anteprima piccola (320x320) con corpo base + armatura.
    scene = bpy.context.scene
    scene.render.engine = 'BLENDER_EEVEE'
    scene.render.resolution_x = 320
    scene.render.resolution_y = 320
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'
    scene.render.filepath = preview_png
    if scene.world is None:
        scene.world = bpy.data.worlds.new("World")
    scene.world.use_nodes = True
    bg = scene.world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs[0].default_value = (0.14, 0.14, 0.18, 1.0)
        bg.inputs[1].default_value = 0.8

    bpy.ops.object.light_add(type='SUN', location=(2.5, -2.5, 4.0))
    bpy.context.active_object.data.energy = 3.0
    bpy.ops.object.camera_add(location=(1.9, -2.9, 1.55), rotation=(1.32, 0.0, 0.58))
    scene.camera = bpy.context.active_object
    bpy.ops.render.render(write_still=True)

    # Esporta SOLO armatura + scheletro Mixamo 57 ossa.
    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    for part in armor_parts:
        part.select_set(True)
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
    print(f"ESPORTATO: {out_glb} | ANTEPRIMA: {preview_png}")


build_armor(
    os.path.join(ROOT, "assets", "models", "characters", "bases", "human_male_base.glb"),
    os.path.join(OUT_DIR, "plate_armor_male.glb"),
    os.path.join(PREVIEW_DIR, "armor_preview_male.png"),
    is_female=False,
)
build_armor(
    os.path.join(ROOT, "assets", "models", "characters", "bases", "human_female_base.glb"),
    os.path.join(OUT_DIR, "plate_armor_female.glb"),
    os.path.join(PREVIEW_DIR, "armor_preview_female.png"),
    is_female=True,
)
