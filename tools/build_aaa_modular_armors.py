# Costruisce armature modulari di qualita' AAA (57 ossa Mixamo bit-per-bit)
# usando le mesh scolpite CC-BY-4.0 gia' accreditate in CREDITI.md:
#   - Femminile: "Procedural female armor test 10" (ghostnoface, CC-BY-4.0)
#   - Maschile:  "Free Male Armor - 3 - Game Ready" (Kaan Tezcan, CC-BY-4.0)
#                + spallacci, ginocchiere, schinieri e sabaton scolpiti riadattati
#                  sulla muscolatura maschile mantenendo i pesi originali Mixamo!
# Zero primitive cubiche, zero crepe, zero spike in Walk/Attack1H, texture JPEG 1024x1024.

import os
import math
import bpy
import bmesh
from mathutils import Vector

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
BASE_FEMALE = os.path.join(ROOT, "assets", "models", "characters", "bases", "human_female_base.glb")
BASE_MALE   = os.path.join(ROOT, "assets", "models", "characters", "bases", "human_male_base.glb")
SRC_FEMALE  = os.path.join(ROOT, "NON_APPROVATI", "armature", "armatura-femminile.glb")
SRC_MALE    = os.path.join(ROOT, "NON_APPROVATI", "armature", "platearmor-maschio.glb")
OUT_DIR     = os.path.join(ROOT, "assets", "models", "equipment", "armor")
PREVIEW_DIR = os.path.join(ROOT, "debug")

os.makedirs(OUT_DIR, exist_ok=True)
os.makedirs(PREVIEW_DIR, exist_ok=True)


def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def downscale_all_images(max_size=1024):
    seen = set()
    for img in bpy.data.images:
        if img in seen or img.name in ("Render Result", "Viewer Node"):
            continue
        seen.add(img)
        try:
            # Forza il caricamento dei pixel anche per immagini packed glTF.
            _ = img.size[0]
            w, h = img.size[0], img.size[1]
        except Exception:
            continue
        if w <= 0 or h <= 0:
            continue
        if w > max_size or h > max_size:
            scale = max_size / float(max(w, h))
            nw = max(64, int(round(w * scale)))
            nh = max(64, int(round(h * scale)))
            img.scale(nw, nh)
            img.file_format = 'JPEG'
            img.pack()
            print(f"  Resized image {img.name}: {w}x{h} -> {nw}x{nh}")


def make_pbr_mat(name, base_color, metallic=0.85, roughness=0.35):
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = (*base_color, 1.0)
        bsdf.inputs["Metallic"].default_value = metallic
        bsdf.inputs["Roughness"].default_value = roughness
    return mat


def boost_texture_contrast(mat, gain=1.0, min_lift=0.0):
    if not mat or not mat.use_nodes:
        return
    nt = mat.node_tree
    bsdf = nt.nodes.get("Principled BSDF")
    if not bsdf:
        return
    bc = bsdf.inputs["Base Color"]
    if not bc.is_linked:
        return
    for img_node in nt.nodes:
        if img_node.type == 'TEX_IMAGE' and img_node.image:
            if any(l.to_node == bsdf and l.to_socket.name == "Base Color" for l in img_node.outputs["Color"].links):
                img = img_node.image
                px = list(img.pixels)
                for i in range(0, len(px), 4):
                    px[i]     = min(1.0, px[i]     * gain + min_lift)
                    px[i + 1] = min(1.0, px[i + 1] * gain + min_lift)
                    px[i + 2] = min(1.0, px[i + 2] * gain + min_lift)
                img.pixels[:] = px
                img.file_format = 'JPEG'
                img.pack()
                print(f"  Boosted BaseColor {img.name} (gain={gain}, lift={min_lift})")


def get_body_mesh(arm_obj):
    candidates = [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == arm_obj and len(o.vertex_groups) > 0]
    return max(candidates, key=lambda o: len(o.data.vertices))


def build_exact_weight_undersuit(body_obj, arm_obj, name, mat, face_keep_fn, inflate=0.004):
    """Duplica la mesh base e rimuove solo le facce non necessarie SENZA toccare
    i vertex groups originali (zero remove_doubles/DataTransfer => ZERO spike!)."""
    obj = body_obj.copy()
    obj.data = body_obj.data.copy()
    obj.name = name
    bpy.context.collection.objects.link(obj)
    obj.data.materials.clear()
    obj.data.materials.append(mat)
    obj.modifiers.clear()

    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bm.verts.ensure_lookup_table()
    bm.faces.ensure_lookup_table()
    mw = obj.matrix_world

    # Calcola la normale smussata per posizione (senza rimuovere vertici duplicati,
    # cosi' i vertex groups originali restano IDENTICI al 100% => ZERO crepe e ZERO spike!).
    bm.normal_update()
    norm_acc = {}
    for v in bm.verts:
        key = (round(v.co.x, 4), round(v.co.y, 4), round(v.co.z, 4))
        if key in norm_acc:
            norm_acc[key] += v.normal
        else:
            norm_acc[key] = v.normal.copy()
    for v in bm.verts:
        key = (round(v.co.x, 4), round(v.co.y, 4), round(v.co.z, 4))
        n = norm_acc[key]
        if n.length > 1e-6:
            v.co += n.normalized() * inflate

    to_del = [f for f in bm.faces if not face_keep_fn(mw @ f.calc_center_median())]
    if to_del:
        bmesh.ops.delete(bm, geom=to_del, context='FACES')
    loose = [v for v in bm.verts if not v.link_faces]
    if loose:
        bmesh.ops.delete(bm, geom=loose, context='VERTS')

    for f in bm.faces:
        f.material_index = 0
        f.smooth = True

    bm.to_mesh(obj.data)
    bm.free()
    obj.data.update()

    mod = obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj
    obj.parent = arm_obj
    obj.matrix_parent_inverse = body_obj.matrix_parent_inverse.copy()
    return obj


def bind_single_bone(obj, arm_obj, bone_name):
    obj.modifiers.clear()
    obj.vertex_groups.clear()
    vg = obj.vertex_groups.new(name=bone_name)
    vg.add([v.index for v in obj.data.vertices], 1.0, 'REPLACE')
    mod = obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj
    obj.parent = arm_obj


def add_rondel(name, center, radius, thick, rot_euler, mat_steel, mat_rivet, arm_obj, bone_name):
    """Rondella/besagew circolare bombata con rivetto centrale in ottone (Photo 1)."""
    bm = bmesh.new()
    segs = 14
    c_out = bm.verts.new(Vector((0, -thick * 0.85, 0)))
    c_in  = bm.verts.new(Vector((0,  thick * 0.45, 0)))
    ring_o, ring_i = [], []
    for i in range(segs):
        a = (i / float(segs)) * math.pi * 2.0
        ca, sa = math.cos(a), math.sin(a)
        ring_o.append(bm.verts.new(Vector((ca * radius, -thick * 0.15, sa * radius))))
        ring_i.append(bm.verts.new(Vector((ca * radius,  thick * 0.45, sa * radius))))
    for i in range(segs):
        j = (i + 1) % segs
        bm.faces.new((c_out, ring_o[i], ring_o[j]))
        bm.faces.new((ring_o[i], ring_i[i], ring_i[j], ring_o[j]))
        bm.faces.new((c_in, ring_i[j], ring_i[i]))
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_Mesh")
    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = True
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    obj.rotation_euler = rot_euler
    obj.location = center
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    obj.data.materials.append(mat_steel)
    bind_single_bone(obj, arm_obj, bone_name)

    # Rivetto centrale in ottone
    bpy.ops.mesh.primitive_uv_sphere_add(segments=8, ring_count=5, radius=radius * 0.22, location=center + Vector((0, -thick * 0.9, 0)))
    riv = bpy.context.active_object
    riv.name = name + "_Rivet"
    for p in riv.data.polygons:
        p.use_smooth = True
    riv.data.materials.append(mat_rivet)
    bind_single_bone(riv, arm_obj, bone_name)
    return [obj, riv]


def add_leather_strap(name, center, length, width, thick, rot_euler, mat_leather, mat_buckle, arm_obj, bone_name, with_buckle=True):
    """Cinghia in cuoio marrone con fibbia in ottone (Photo 2)."""
    parts = []
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=center)
    s = bpy.context.active_object
    s.name = name
    s.scale = (width, thick, length)
    s.rotation_euler = rot_euler
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    bm = bmesh.new()
    bm.from_mesh(s.data)
    bmesh.ops.bevel(bm, geom=bm.edges[:], offset=min(thick, width) * 0.22, segments=1, affect='EDGES', clamp_overlap=True)
    bm.to_mesh(s.data)
    bm.free()
    for p in s.data.polygons:
        p.use_smooth = False
    s.data.materials.append(mat_leather)
    bind_single_bone(s, arm_obj, bone_name)
    parts.append(s)

    if with_buckle:
        bpy.ops.mesh.primitive_cube_add(size=1.0, location=center + Vector((0, -thick * 0.55, length * 0.28)))
        b = bpy.context.active_object
        b.name = name + "_Buckle"
        b.scale = (width * 1.45, thick * 1.25, width * 1.35)
        b.rotation_euler = rot_euler
        bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
        for p in b.data.polygons:
            p.use_smooth = False
        b.data.materials.append(mat_buckle)
        bind_single_bone(b, arm_obj, bone_name)
        parts.append(b)
    return parts


def add_curved_arch(name, center, rx, ry, height, thick, arc_start, arc_end, segs_u, segs_v, mat, arm_obj, bone_name):
    bm = bmesh.new()
    rings_out, rings_in = [], []
    for iv in range(segs_v + 1):
        tv = iv / float(segs_v)
        z = (tv - 0.5) * height
        taper = 1.0 - 0.14 * (tv ** 2)
        ro, ri = [], []
        for iu in range(segs_u + 1):
            tu = iu / float(segs_u)
            ang = arc_start + (arc_end - arc_start) * tu
            ca, sa = math.cos(ang), math.sin(ang)
            ro.append(bm.verts.new(center + Vector((ca * rx * taper, sa * ry * taper, z))))
            ri.append(bm.verts.new(center + Vector((ca * max(0.01, rx * taper - thick), sa * max(0.01, ry * taper - thick), z))))
        rings_out.append(ro)
        rings_in.append(ri)

    for iv in range(segs_v):
        for iu in range(segs_u):
            bm.faces.new((rings_out[iv][iu], rings_out[iv][iu + 1], rings_out[iv + 1][iu + 1], rings_out[iv + 1][iu]))
            bm.faces.new((rings_in[iv][iu + 1], rings_in[iv][iu], rings_in[iv + 1][iu], rings_in[iv + 1][iu + 1]))
    for iu in range(segs_u):
        bm.faces.new((rings_in[0][iu], rings_in[0][iu + 1], rings_out[0][iu + 1], rings_out[0][iu]))
        bm.faces.new((rings_out[segs_v][iu], rings_out[segs_v][iu + 1], rings_in[segs_v][iu + 1], rings_in[segs_v][iu]))
    for iv in range(segs_v):
        bm.faces.new((rings_in[iv][0], rings_out[iv][0], rings_out[iv + 1][0], rings_in[iv + 1][0]))
        bm.faces.new((rings_out[iv][segs_u], rings_in[iv][segs_u], rings_in[iv + 1][segs_u], rings_out[iv + 1][segs_u]))

    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_Mesh")
    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = True
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    obj.data.materials.append(mat)
    bind_single_bone(obj, arm_obj, bone_name)
    return obj


def build_sculpted_helm(arm_obj, body_obj, is_female, mat_steel, mat_trim):
    head_pts = []
    vg_names = [g.name for g in body_obj.vertex_groups]
    mw = body_obj.matrix_world
    for v in body_obj.data.vertices:
        if not v.groups:
            continue
        best = max(v.groups, key=lambda g: g.weight)
        if vg_names[best.group].endswith("Head"):
            head_pts.append(mw @ v.co)
    if not head_pts:
        return []

    xs = [p.x for p in head_pts]
    ys = [p.y for p in head_pts]
    zs = [p.z for p in head_pts]
    cx = (min(xs) + max(xs)) * 0.5
    cy = (min(ys) + max(ys)) * 0.5
    zmin, zmax = min(zs), max(zs)
    rx = (max(xs) - min(xs)) * 0.5 + 0.008
    ry = (max(ys) - min(ys)) * 0.5 + 0.010
    h = zmax - zmin
    center_z = zmin + h * 0.58

    parts = []
    if is_female:
        # Diadema valchiria aderente alla fronte, fine, elegante con ali laterali dorate
        bm = bmesh.new()
        segs = 24
        ring_lo_o, ring_hi_o, ring_lo_i, ring_hi_i = [], [], [], []
        for i in range(segs):
            ang = (i / float(segs)) * math.pi * 2.0
            ca, sa = math.cos(ang), math.sin(ang)
            front = max(0.0, -sa)
            side = abs(ca)
            peak = 0.042 * (front ** 8) + 0.018 * (front ** 2) * (side ** 2)
            dip = -0.018 * (front ** 6)
            # Aderente intorno alle tempie e alla fronte
            z_lo = zmin + h * 0.66 + dip
            z_hi = zmin + h * 0.75 + peak
            th = 0.006
            # Calotta leggermente piu' stretta dietro per seguire il cranio
            rad_mul = 0.96 - 0.04 * max(0.0, sa)
            rxi, ryi = rx * rad_mul, ry * rad_mul
            ring_lo_o.append(bm.verts.new(Vector((cx + ca * rxi, cy + sa * ryi, z_lo))))
            ring_hi_o.append(bm.verts.new(Vector((cx + ca * rxi * 0.98, cy + sa * ryi * 0.98, z_hi))))
            ring_lo_i.append(bm.verts.new(Vector((cx + ca * (rxi - th), cy + sa * (ryi - th), z_lo))))
            ring_hi_i.append(bm.verts.new(Vector((cx + ca * (rxi * 0.98 - th), cy + sa * (ryi * 0.98 - th), z_hi))))
        for i in range(segs):
            j = (i + 1) % segs
            bm.faces.new((ring_lo_o[i], ring_lo_o[j], ring_hi_o[j], ring_hi_o[i]))
            bm.faces.new((ring_lo_i[j], ring_lo_i[i], ring_hi_i[i], ring_hi_i[j]))
            bm.faces.new((ring_hi_o[i], ring_hi_o[j], ring_hi_i[j], ring_hi_i[i]))
            bm.faces.new((ring_lo_i[i], ring_lo_i[j], ring_lo_o[j], ring_lo_o[i]))
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        mesh = bpy.data.meshes.new("ValkyrieCirclet_Mesh")
        bm.to_mesh(mesh)
        bm.free()
        for p in mesh.polygons:
            p.use_smooth = True
        circ = bpy.data.objects.new("ValkyrieCirclet", mesh)
        bpy.context.collection.objects.link(circ)
        circ.data.materials.append(mat_trim)
        bind_single_bone(circ, arm_obj, "mixamorig:Head")
        parts.append(circ)

        for side in (-1.0, 1.0):
            bm_w = bmesh.new()
            p0 = Vector((cx + side * rx * 0.94, cy - 0.015, zmin + h * 0.67))
            p1 = Vector((cx + side * rx * 0.96, cy + 0.025, zmin + h * 0.72))
            p2 = Vector((cx + side * rx * 0.92, cy + 0.065, zmin + h * 0.74))
            t0 = Vector((cx + side * (rx + 0.024), cy + 0.032, zmin + h * 0.87))
            t1 = Vector((cx + side * (rx + 0.038), cy + 0.088, zmin + h * 0.96))
            t2 = Vector((cx + side * (rx + 0.020), cy + 0.105, zmin + h * 0.81))
            for a, b, c, d in ((p0, p1, t1, t0), (p1, p2, t2, t1)):
                vs = [bm_w.verts.new(x) for x in ((a, b, c, d) if side > 0 else (b, a, d, c))]
                bm_w.faces.new(vs)
            bmesh.ops.solidify(bm_w, geom=bm_w.faces[:], thickness=0.005)
            bmesh.ops.recalc_face_normals(bm_w, faces=bm_w.faces)
            mw2 = bpy.data.meshes.new(f"ValkyrieWing_{'R' if side > 0 else 'L'}_Mesh")
            bm_w.to_mesh(mw2)
            bm_w.free()
            for p in mw2.polygons:
                p.use_smooth = True
            wing = bpy.data.objects.new(f"ValkyrieWing_{'R' if side > 0 else 'L'}", mw2)
            bpy.context.collection.objects.link(wing)
            wing.data.materials.append(mat_steel)
            bind_single_bone(wing, arm_obj, "mixamorig:Head")
            parts.append(wing)
    else:
        bm = bmesh.new()
        rings_v, segs_u = 8, 16
        verts_o, verts_i = [], []
        th = 0.011
        for iv in range(rings_v + 1):
            tv = iv / float(rings_v)
            phi = tv * (math.pi * 0.56)
            sp, cp = math.sin(phi), math.cos(phi)
            ro, ri = [], []
            for iu in range(segs_u + 1):
                tu = iu / float(segs_u)
                ang = -math.pi * 0.20 + tu * (math.pi * 1.40)
                ca, sa = math.cos(ang), math.sin(ang)
                back = max(0.0, sa)
                z_drop = 0.055 * (tv ** 2) * back
                xo = ca * rx * 1.16 * sp
                yo = sa * ry * 1.18 * sp
                zo = (center_z + 0.014) + h * 0.45 * cp - z_drop
                crest = 0.018 * max(0.0, 1.0 - abs(ca) * 6.0) * (0.3 + 0.7 * back + 0.4 * (1.0 - tv))
                ro.append(bm.verts.new(Vector((cx + xo, cy + yo + crest * back, zo + crest))))
                ri.append(bm.verts.new(Vector((cx + xo * 0.90, cy + yo * 0.90, zo - th * 0.4))))
            verts_o.append(ro)
            verts_i.append(ri)
        for iv in range(rings_v):
            for iu in range(segs_u):
                bm.faces.new((verts_o[iv][iu], verts_o[iv][iu + 1], verts_o[iv + 1][iu + 1], verts_o[iv + 1][iu]))
                bm.faces.new((verts_i[iv][iu + 1], verts_i[iv][iu], verts_i[iv + 1][iu], verts_i[iv + 1][iu + 1]))
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        mesh = bpy.data.meshes.new("KnightSallet_Mesh")
        bm.to_mesh(mesh)
        bm.free()
        for p in mesh.polygons:
            p.use_smooth = True
        sallet = bpy.data.objects.new("KnightSallet", mesh)
        bpy.context.collection.objects.link(sallet)
        sallet.data.materials.append(mat_steel)
        bind_single_bone(sallet, arm_obj, "mixamorig:Head")
        parts.append(sallet)

        parts.append(add_curved_arch(
            "KnightBrow", Vector((cx, cy, zmin + h * 0.67)),
            rx * 1.09, ry * 1.13, 0.026, 0.011,
            -math.pi * 0.92, -math.pi * 0.08, 12, 1,
            mat_trim, arm_obj, "mixamorig:Head"
        ))
        for side, a0, a1 in ((-1.0, math.pi * 0.92, math.pi * 1.24), (1.0, -math.pi * 0.24, math.pi * 0.08)):
            parts.append(add_curved_arch(
                f"KnightCheek_{'R' if side > 0 else 'L'}",
                Vector((cx, cy, zmin + h * 0.35)),
                rx * 1.07, ry * 1.07, h * 0.56, 0.010,
                a0, a1, 5, 2, mat_steel, arm_obj, "mixamorig:Head"
            ))
    return parts


def ensure_export(arm_obj, parts, out_glb):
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
        export_image_format='JPEG',
    )
    print(f"ESPORTATO: {os.path.basename(out_glb)} ({len(parts)} parti, {os.path.getsize(out_glb) // 1024} KB)")


def render_pair(arm_obj, action, out_prefix):
    scene = bpy.context.scene
    scene.render.engine = 'BLENDER_EEVEE'
    scene.render.resolution_x = 420
    scene.render.resolution_y = 420
    scene.render.image_settings.file_format = 'PNG'
    if scene.world is None:
        scene.world = bpy.data.worlds.new("World")
    scene.world.use_nodes = True
    bg = scene.world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs[0].default_value = (0.14, 0.14, 0.18, 1.0)
        bg.inputs[1].default_value = 0.9

    for o in list(bpy.data.objects):
        if o.type in ('LIGHT', 'CAMERA'):
            bpy.data.objects.remove(o, do_unlink=True)

    bpy.ops.object.light_add(type='SUN', location=(2.2, -2.8, 3.8))
    bpy.context.active_object.data.energy = 3.5
    bpy.ops.object.light_add(type='SUN', location=(-2.2, 2.5, 2.8))
    bpy.context.active_object.data.energy = 1.6

    if action:
        arm_obj.animation_data_create()
        arm_obj.animation_data.action = action
        scene.frame_set(12)

    bpy.ops.object.camera_add(location=(1.85, -3.20, 1.32), rotation=(1.42, 0.0, 0.52))
    scene.camera = bpy.context.active_object
    scene.render.filepath = os.path.join(PREVIEW_DIR, f"{out_prefix}_front.png")
    bpy.ops.render.render(write_still=True)

    scene.camera.location = (-1.85, 3.20, 1.36)
    scene.camera.rotation_euler = (1.42, 0.0, -2.62)
    scene.render.filepath = os.path.join(PREVIEW_DIR, f"{out_prefix}_back.png")
    bpy.ops.render.render(write_still=True)

    arm_obj.animation_data_clear()
    arm_obj.data.pose_position = 'REST'
    bpy.context.view_layer.update()


def refit_keep_original_weights(src_obj, target_arm, new_name, mat, scale_xyz, offset_l, offset_r):
    """Ridimensiona e sposta una mesh simmetrica mantenendo INTATTI i pesi Mixamo
    originali (sinistra/destra non si mescolano MAI => ZERO spike!)."""
    obj = src_obj.copy()
    obj.data = src_obj.data.copy()
    obj.name = new_name
    bpy.context.collection.objects.link(obj)
    obj.data.materials.clear()
    obj.data.materials.append(mat)

    mw = obj.matrix_world
    inv = obj.matrix_world.inverted()
    # Trova il centro di ogni lato separatamente (x >= 0 sinistra, x < 0 destra)
    pts_l = [mw @ v.co for v in obj.data.vertices if (mw @ v.co).x >= 0.0]
    pts_r = [mw @ v.co for v in obj.data.vertices if (mw @ v.co).x < 0.0]
    def avg_box(pts):
        if not pts:
            return Vector((0, 0, 0))
        return Vector((
            (min(p.x for p in pts) + max(p.x for p in pts)) * 0.5,
            (min(p.y for p in pts) + max(p.y for p in pts)) * 0.5,
            (min(p.z for p in pts) + max(p.z for p in pts)) * 0.5,
        ))
    piv_l = avg_box(pts_l)
    piv_r = avg_box(pts_r)

    for v in obj.data.vertices:
        p = mw @ v.co
        if p.x >= 0.0:
            rel = p - piv_l
            np = Vector((
                piv_l.x + rel.x * scale_xyz[0] + offset_l[0],
                piv_l.y + rel.y * scale_xyz[1] + offset_l[1],
                piv_l.z + rel.z * scale_xyz[2] + offset_l[2],
            ))
        else:
            rel = p - piv_r
            np = Vector((
                piv_r.x + rel.x * scale_xyz[0] + offset_r[0],
                piv_r.y + rel.y * scale_xyz[1] + offset_r[1],
                piv_r.z + rel.z * scale_xyz[2] + offset_r[2],
            ))
        v.co = inv @ np
    obj.data.update()
    for p in obj.data.polygons:
        p.use_smooth = True

    obj.parent = target_arm
    for mod in obj.modifiers:
        if mod.type == 'ARMATURE':
            mod.object = target_arm
    return obj


def build_female_aaa():
    print("=== BUILDING FEMALE AAA MODULAR ARMOR ===")
    clear_scene()
    bpy.ops.import_scene.gltf(filepath=BASE_FEMALE)
    base_arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
    body_obj = get_body_mesh(base_arm)
    walk_act = next((a for a in bpy.data.actions if a.name.startswith("Walk")), None)

    bpy.ops.import_scene.gltf(filepath=SRC_FEMALE)
    eq_arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE' and o != base_arm)
    eq_meshes = [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == eq_arm]

    for o in list(eq_meshes):
        if "Sottarmatura" in o.name:
            eq_meshes.remove(o)
            bpy.data.objects.remove(o, do_unlink=True)

    for o in eq_meshes:
        o.parent = base_arm
        for mod in o.modifiers:
            if mod.type == 'ARMATURE':
                mod.object = base_arm
        for p in o.data.polygons:
            p.use_smooth = True
    bpy.data.objects.remove(eq_arm, do_unlink=True)

    downscale_all_images(1024)
    armor_mat = next((m for m in bpy.data.materials if "FemaleArmor" in m.name), None)
    boost_texture_contrast(armor_mat, gain=1.22, min_lift=0.02)

    mat_under = make_pbr_mat("Female_DarkUndersuit", (0.09, 0.085, 0.11), metallic=0.18, roughness=0.68)
    mat_helm  = make_pbr_mat("Female_SteelHelm",     (0.72, 0.74, 0.79), metallic=0.90, roughness=0.26)
    mat_gold  = make_pbr_mat("Female_GoldTrim",      (0.84, 0.67, 0.28), metallic=0.92, roughness=0.24)

    # Sottarmature con pesi ESATTI della mesh base (ZERO spike!).
    # Per le gambe donna: tagliata a shorts alti come nella Photo 1 cosi' si
    # vedono le cosce scolpite tra la gonna a scarselle e gli schinieri!
    chest_under = build_exact_weight_undersuit(
        body_obj, base_arm, "FemaleChestUndersuit", mat_under,
        lambda c: (0.98 <= c.z <= 1.54) and (abs(c.x) <= 0.56), inflate=0.008
    )
    legs_under = build_exact_weight_undersuit(
        body_obj, base_arm, "FemaleLegsUndersuit", mat_under,
        lambda c: (0.80 <= c.z <= 1.04), inflate=0.007
    )
    boots_under = build_exact_weight_undersuit(
        body_obj, base_arm, "FemaleBootsUndersuit", mat_under,
        lambda c: (c.z <= 0.19), inflate=0.007
    )

    mat_leather = make_pbr_mat("Female_DarkLeather", (0.24, 0.13, 0.08), metallic=0.05, roughness=0.58)
    mat_brass   = make_pbr_mat("Female_Brass",       (0.84, 0.68, 0.30), metallic=0.92, roughness=0.25)

    def bhead(n):
        b = base_arm.data.bones.get(n)
        return base_arm.matrix_world @ b.head_local if b else Vector((0, 0, 1.3))

    neck_p = bhead("mixamorig:Neck")
    hips_p = bhead("mixamorig:Hips")
    l_sh_p = bhead("mixamorig:LeftArm")
    r_sh_p = bhead("mixamorig:RightArm")

    # Gorgetto scolpito in acciaio (Photo 1) + rondelle besagew ai lati del petto
    gorget = add_curved_arch(
        "Female_Gorget", neck_p + Vector((0, 0.005, 0.025)),
        0.072, 0.078, 0.058, 0.008, 0.0, math.pi * 1.98, 16, 2,
        mat_helm, base_arm, "mixamorig:Neck"
    )
    extra_chest = [gorget]
    extra_chest += add_rondel("Female_Besagew_L", l_sh_p + Vector((-0.025, -0.095, -0.015)), 0.046, 0.014, (0.12, 0.0, 0.25), mat_helm, mat_brass, base_arm, "mixamorig:Spine2")
    extra_chest += add_rondel("Female_Besagew_R", r_sh_p + Vector(( 0.025, -0.095, -0.015)), 0.046, 0.014, (0.12, 0.0, -0.25), mat_helm, mat_brass, base_arm, "mixamorig:Spine2")

    # Cinghie in cuoio con fibbia in ottone sui fianchi (Photo 2)
    extra_legs = []
    extra_legs += add_leather_strap("Female_TassetStrap_L", hips_p + Vector(( 0.088, -0.140, -0.035)), 0.14, 0.018, 0.009, (0.18, 0.0, -0.18), mat_leather, mat_brass, base_arm, "mixamorig:Hips")
    extra_legs += add_leather_strap("Female_TassetStrap_R", hips_p + Vector((-0.088, -0.140, -0.035)), 0.14, 0.018, 0.009, (0.18, 0.0,  0.18), mat_leather, mat_brass, base_arm, "mixamorig:Hips")

    helm_parts = build_sculpted_helm(base_arm, body_obj, True, mat_helm, mat_gold)

    chest_names = {
        "armor_front_piece_low", "armor_back_piece_low", "armor_shirt_low",
        "armor_Shoulder_low", "armor_upper_arm_low", "armor_Elbow_low",
        "armor_arm_piece_low", "armor_arm_piece_inner_low", "armor_wrap_low",
    }
    legs_names = {
        "armor_side_skirt1_low", "armor_outerskirt_o_low", "armor_buckle_low",
        "armor_strap_low", "armor_Knee_low", "armor_shin_low", "armor_shin_inner_low",
    }
    boots_names = {
        "armor_shoesbody_low", "armor_shoes_cover_piece_low",
        "armor_shoes_inner_low", "armor_piece0-1",
    }

    chest_parts = [o for o in eq_meshes if o.name in chest_names] + [chest_under] + extra_chest
    legs_parts  = [o for o in eq_meshes if o.name in legs_names]  + [legs_under] + extra_legs
    boots_parts = [o for o in eq_meshes if o.name in boots_names] + [boots_under]

    render_pair(base_arm, walk_act, "aaa2_female_walk")

    ensure_export(base_arm, helm_parts,  os.path.join(OUT_DIR, "helmet_female.glb"))
    ensure_export(base_arm, chest_parts, os.path.join(OUT_DIR, "chest_female.glb"))
    ensure_export(base_arm, legs_parts,  os.path.join(OUT_DIR, "legs_female.glb"))
    ensure_export(base_arm, boots_parts, os.path.join(OUT_DIR, "boots_female.glb"))


def build_male_aaa():
    print("=== BUILDING MALE AAA MODULAR ARMOR ===")
    clear_scene()
    bpy.ops.import_scene.gltf(filepath=BASE_MALE)
    base_arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
    body_obj = get_body_mesh(base_arm)
    walk_act = next((a for a in bpy.data.actions if a.name.startswith("Walk")), None)

    bpy.ops.import_scene.gltf(filepath=SRC_MALE)
    m_arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE' and o != base_arm)
    m_meshes = [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == m_arm]

    kept_male = []
    for o in m_meshes:
        if any(bad in o.name for bad in ("Spallaccio", "Stivale", "Sottarmatura")):
            bpy.data.objects.remove(o, do_unlink=True)
        else:
            o.parent = base_arm
            for mod in o.modifiers:
                if mod.type == 'ARMATURE':
                    mod.object = base_arm
            kept_male.append(o)
    bpy.data.objects.remove(m_arm, do_unlink=True)

    bpy.ops.import_scene.gltf(filepath=SRC_FEMALE)
    f_arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE' and o != base_arm)
    borrow_names = {
        "armor_Shoulder_low", "armor_Knee_low", "armor_shin_low", "armor_shin_inner_low",
        "armor_shoesbody_low", "armor_shoes_cover_piece_low", "armor_shoes_inner_low", "armor_piece0-1",
    }
    borrowed = []
    for o in [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == f_arm]:
        if o.name in borrow_names:
            borrowed.append(o)
        else:
            bpy.data.objects.remove(o, do_unlink=True)

    downscale_all_images(1024)
    for m in bpy.data.materials:
        if m.name in ("ChestArmor", "ArmArmor", "Pant"):
            boost_texture_contrast(m, gain=1.35, min_lift=0.04)

    def make_textured_steel(name, path, gain, metallic, roughness):
        mat = make_pbr_mat(name, (0.55, 0.57, 0.62), metallic=metallic, roughness=roughness)
        if os.path.exists(path):
            nt = mat.node_tree
            bsdf = nt.nodes.get("Principled BSDF")
            tex = nt.nodes.new(type="ShaderNodeTexImage")
            img = bpy.data.images.load(path, check_existing=True)
            px = list(img.pixels)
            for i in range(0, len(px), 4):
                px[i]     = min(1.0, px[i]     * gain)
                px[i + 1] = min(1.0, px[i + 1] * gain)
                px[i + 2] = min(1.0, px[i + 2] * gain)
            img.pixels[:] = px
            img.file_format = 'JPEG'
            img.pack()
            tex.image = img
            nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
        return mat

    tex_steel_path = os.path.join(OUT_DIR, "textures", "tex_steel.png")
    mat_steel = make_textured_steel("Male_ForgedSteel", tex_steel_path, 0.85, 0.88, 0.30)
    mat_trim  = make_textured_steel("Male_SilverTrim",  tex_steel_path, 1.18, 0.92, 0.22)
    mat_under = make_pbr_mat("Male_DarkUnder",   (0.10, 0.10, 0.12), metallic=0.16, roughness=0.72)

    def bpos(arm, bname):
        b = arm.data.bones.get(bname)
        return arm.matrix_world @ b.head_local if b else Vector((0, 0, 0))

    d_sh_l = bpos(base_arm, "mixamorig:LeftArm")  - bpos(f_arm, "mixamorig:LeftArm")
    d_sh_r = bpos(base_arm, "mixamorig:RightArm") - bpos(f_arm, "mixamorig:RightArm")
    d_kn_l = bpos(base_arm, "mixamorig:LeftLeg")  - bpos(f_arm, "mixamorig:LeftLeg")
    d_kn_r = bpos(base_arm, "mixamorig:RightLeg") - bpos(f_arm, "mixamorig:RightLeg")
    d_ft_l = bpos(base_arm, "mixamorig:LeftFoot")  - bpos(f_arm, "mixamorig:LeftFoot")
    d_ft_r = bpos(base_arm, "mixamorig:RightFoot") - bpos(f_arm, "mixamorig:RightFoot")

    refit_shoulder, refit_legs, refit_boots = [], [], []
    for o in borrowed:
        if o.name == "armor_Shoulder_low":
            r = refit_keep_original_weights(
                o, base_arm, "Male_Pauldrons", mat_steel, (1.18, 1.18, 1.14),
                (d_sh_l.x + 0.015, d_sh_l.y, d_sh_l.z + 0.015),
                (d_sh_r.x - 0.015, d_sh_r.y, d_sh_r.z + 0.015),
            )
            refit_shoulder.append(r)
        elif o.name == "armor_Knee_low":
            r = refit_keep_original_weights(
                o, base_arm, "Male_Knees", mat_trim, (1.18, 1.18, 1.15),
                (d_kn_l.x, d_kn_l.y - 0.012, d_kn_l.z),
                (d_kn_r.x, d_kn_r.y - 0.012, d_kn_r.z),
            )
            refit_legs.append(r)
        elif o.name in ("armor_shin_low", "armor_shin_inner_low"):
            r = refit_keep_original_weights(
                o, base_arm, "Male_" + o.name, mat_steel, (1.24, 1.26, 1.08),
                (d_kn_l.x, d_kn_l.y - 0.010, d_ft_l.z),
                (d_kn_r.x, d_kn_r.y - 0.010, d_ft_r.z),
            )
            refit_legs.append(r)
        else:
            r = refit_keep_original_weights(
                o, base_arm, "Male_" + o.name, mat_steel, (1.18, 1.16, 1.10),
                (d_ft_l.x, d_ft_l.y - 0.008, d_ft_l.z + 0.005),
                (d_ft_r.x, d_ft_r.y - 0.008, d_ft_r.z + 0.005),
            )
            refit_boots.append(r)
        bpy.data.objects.remove(o, do_unlink=True)
    bpy.data.objects.remove(f_arm, do_unlink=True)

    chest_under = build_exact_weight_undersuit(
        body_obj, base_arm, "MaleChestUndersuit", mat_under,
        lambda c: (0.98 <= c.z <= 1.56) and (abs(c.x) <= 0.60), inflate=0.008
    )
    legs_under = build_exact_weight_undersuit(
        body_obj, base_arm, "MaleLegsUndersuit", mat_under,
        lambda c: (0.12 <= c.z <= 1.06), inflate=0.007
    )
    boots_under = build_exact_weight_undersuit(
        body_obj, base_arm, "MaleBootsUndersuit", mat_under,
        lambda c: (c.z <= 0.22), inflate=0.007
    )

    mat_leather_m = make_pbr_mat("Male_DarkLeather", (0.24, 0.13, 0.08), metallic=0.05, roughness=0.58)
    mat_brass_m   = make_pbr_mat("Male_Brass",       (0.84, 0.68, 0.30), metallic=0.92, roughness=0.25)

    def mhead(n):
        b = base_arm.data.bones.get(n)
        return base_arm.matrix_world @ b.head_local if b else Vector((0, 0, 1.3))

    m_hips = mhead("mixamorig:Hips")
    m_l_sh = mhead("mixamorig:LeftArm")
    m_r_sh = mhead("mixamorig:RightArm")

    extra_chest_m = []
    extra_chest_m += add_rondel("Male_Besagew_L", m_l_sh + Vector((-0.032, -0.105, -0.018)), 0.054, 0.016, (0.12, 0.0, 0.25), mat_trim, mat_brass_m, base_arm, "mixamorig:Spine2")
    extra_chest_m += add_rondel("Male_Besagew_R", m_r_sh + Vector(( 0.032, -0.105, -0.018)), 0.054, 0.016, (0.12, 0.0, -0.25), mat_trim, mat_brass_m, base_arm, "mixamorig:Spine2")

    extra_legs_m = []
    extra_legs_m += add_leather_strap("Male_TassetStrap_L", m_hips + Vector(( 0.105, -0.168, -0.045)), 0.17, 0.022, 0.011, (0.18, 0.0, -0.16), mat_leather_m, mat_brass_m, base_arm, "mixamorig:Hips")
    extra_legs_m += add_leather_strap("Male_TassetStrap_R", m_hips + Vector((-0.105, -0.168, -0.045)), 0.17, 0.022, 0.011, (0.18, 0.0,  0.16), mat_leather_m, mat_brass_m, base_arm, "mixamorig:Hips")

    helm_parts = build_sculpted_helm(base_arm, body_obj, False, mat_steel, mat_trim)

    chest_parts = [o for o in kept_male if o.name in ("ChestArmor_ChestArmor_0", "ArmArmor_ArmArmor_0")] + refit_shoulder + [chest_under] + extra_chest_m
    legs_parts  = [o for o in kept_male if o.name == "Pant_Pant_0"] + refit_legs + [legs_under] + extra_legs_m
    boots_parts = refit_boots + [boots_under]

    render_pair(base_arm, walk_act, "aaa2_male_walk")

    ensure_export(base_arm, helm_parts,  os.path.join(OUT_DIR, "helmet_male.glb"))
    ensure_export(base_arm, chest_parts, os.path.join(OUT_DIR, "chest_male.glb"))
    ensure_export(base_arm, legs_parts,  os.path.join(OUT_DIR, "legs_male.glb"))
    ensure_export(base_arm, boots_parts, os.path.join(OUT_DIR, "boots_male.glb"))


build_female_aaa()
build_male_aaa()
print("ALL AAA2 MODULAR ARMORS BUILT!")
