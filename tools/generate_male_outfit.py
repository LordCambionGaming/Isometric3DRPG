# Blender 3.2 script to generate the Male Outfit matching the reference photo:
# 1) Black medieval laced shirt with 3/4 puffed sleeves & brown leather belt
# 2) Black trousers
# 3) Dark brown leather shoes/ankle boots
#
# CRITICAL: Built directly from tools/mixamo/male/base_male.fbx with
# automatic_bone_orientation=False + transform_apply(rotation=True, scale=True)
# + reshape_body("male") — identical to build_player_customization_blender32_v6.py —
# so all 57 bone node orientations, translations, and inverseBindMatrices match
# human_male_base.glb BIT-FOR-BIT for Raylib's UpdateModelAnimation.
import bpy
import bmesh
import math
import os
from mathutils import Vector, Matrix
from mathutils.bvhtree import BVHTree

BASE_DIR = r"c:\Users\tiger\OneDrive\Desktop\Isometric3DRPG"
BASE_FBX = os.path.join(BASE_DIR, "tools", "mixamo", "male", "base_male.fbx")
OUT_DIR  = os.path.join(BASE_DIR, "assets", "models", "equipment", "male", "medieval_outfit_01")
os.makedirs(OUT_DIR, exist_ok=True)


def clear_scene():
    bpy.ops.object.select_all(action='SELECT')
    bpy.ops.object.delete(use_global=False)


def make_mat(name, rgba, roughness=0.78, metallic=0.0):
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = rgba
        bsdf.inputs["Roughness"].default_value = roughness
        bsdf.inputs["Metallic"].default_value = metallic
    return mat


def smooth_bell(value, center, width):
    if width <= 0:
        return 0.0
    t = (value - center) / width
    return math.exp(-0.5 * t * t)


def reshape_body_male(obj):
    """Exact same male proportion reshape used when building human_male_base.glb."""
    pts = [obj.matrix_world @ v.co for v in obj.data.vertices]
    zmin = min(p.z for p in pts)
    zmax = max(p.z for p in pts)
    xmin = min(p.x for p in pts)
    xmax = max(p.x for p in pts)
    ymin = min(p.y for p in pts)
    ymax = max(p.y for p in pts)
    height = max(1e-6, zmax - zmin)
    width  = max(1e-6, xmax - xmin)
    cx = (xmin + xmax) * 0.5
    cy = (ymin + ymax) * 0.5
    inv = obj.matrix_world.inverted()
    for vertex in obj.data.vertices:
        p = obj.matrix_world @ vertex.co
        zn = (p.z - zmin) / height
        xn = abs(p.x - cx) / width
        relx = p.x - cx
        rely = p.y - cy
        torso_center = max(0.0, 1.0 - (xn / 0.27) ** 2)
        arm_region   = min(1.0, max(0.0, (xn - 0.16) / 0.12))
        thigh_region = min(1.0, max(0.0, (xn - 0.035) / 0.12))
        chest    = smooth_bell(zn, 0.715, 0.075) * torso_center
        shoulder = smooth_bell(zn, 0.775, 0.065)
        waist    = smooth_bell(zn, 0.555, 0.060) * torso_center
        hip      = smooth_bell(zn, 0.475, 0.075) * torso_center
        biceps   = smooth_bell(zn, 0.685, 0.085) * arm_region
        thighs   = smooth_bell(zn, 0.335, 0.090) * thigh_region
        sx = 1.0 + 0.105 * chest + 0.085 * shoulder + 0.055 * biceps + 0.035 * thighs - 0.075 * waist
        sy = 1.0 + 0.070 * chest + 0.045 * biceps + 0.025 * thighs - 0.025 * waist
        new_world = Vector((cx + relx * sx, cy + rely * sy, p.z))
        vertex.co = inv @ new_world
    obj.data.update()
    bpy.context.view_layer.update()


def load_male_fbx_base():
    clear_scene()
    bpy.ops.import_scene.fbx(filepath=BASE_FBX, use_anim=False, automatic_bone_orientation=False)
    arm = [o for o in bpy.context.scene.objects if o.type == 'ARMATURE'][0]
    arm.name = "Human_Male_Crop_Rig"
    arm.data.name = "Human_Male_Crop_Skeleton"
    arm.data.pose_position = 'REST'

    # Discard unrigged stray cubes if any
    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    body = None
    for m in meshes:
        if any(mod.type == 'ARMATURE' for mod in m.modifiers) or len(m.vertex_groups) > 0:
            body = m
        else:
            bpy.data.objects.remove(m, do_unlink=True)
    if body is None:
        raise RuntimeError("No rigged body mesh found in base_male.fbx")

    bpy.ops.object.select_all(action='DESELECT')
    arm.select_set(True)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    bpy.context.view_layer.update()

    # Apply the exact same body reshape as human_male_base.glb
    reshape_body_male(body)
    return arm, body


def bisect_keep(bm, plane_co, plane_no, keep_outer=True):
    geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
    bmesh.ops.bisect_plane(
        bm,
        geom=geom,
        dist=1e-5,
        plane_co=plane_co,
        plane_no=plane_no,
        use_snap_center=False,
        clear_outer=not keep_outer,
        clear_inner=keep_outer,
    )


def transfer_weights_from_body(obj, body):
    """Transfer clean skinning weights from `body` in object space while on `body`'s surface."""
    obj.vertex_groups.clear()
    for vg in body.vertex_groups:
        obj.vertex_groups.new(name=vg.name)

    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj

    dt = obj.modifiers.new(name="DataTransfer", type='DATA_TRANSFER')
    dt.object = body
    dt.use_vert_data = True
    dt.data_types_verts = {'VGROUP_WEIGHTS'}
    dt.vert_mapping = 'POLYINTERP_NEAREST'
    bpy.ops.object.modifier_apply(modifier=dt.name)

    bpy.ops.object.mode_set(mode='WEIGHT_PAINT')
    bpy.ops.object.vertex_group_normalize_all(lock_active=False)
    bpy.ops.object.mode_set(mode='OBJECT')


def extract_clean_garment(body, arm, name, cuts, inflate_amount, extra_inflate_fn=None, post_cut_face_keep_fn=None):
    bpy.ops.object.select_all(action='DESELECT')
    body.select_set(True)
    bpy.context.view_layer.objects.active = body
    bpy.ops.object.duplicate(linked=False)
    obj = bpy.context.active_object
    obj.name = name
    obj.data = obj.data.copy()
    obj.data.name = name + "Mesh"
    obj.data.materials.clear()

    # Ensure world transform matches body cleanly
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.0002)

    inv_w = obj.matrix_world.inverted()
    mat_w = obj.matrix_world.copy()
    for plane_co, plane_no, keep_outer in cuts:
        # Transform world-space cut plane into obj local space (in case parent has identity or local matrix)
        lco = inv_w @ Vector(plane_co)
        lno = (inv_w.to_3x3() @ Vector(plane_no)).normalized()
        bisect_keep(bm, lco, lno, keep_outer=keep_outer)

    if post_cut_face_keep_fn is not None:
        to_del = [f for f in bm.faces if not post_cut_face_keep_fn(mat_w @ f.calc_center_median())]
        if to_del:
            bmesh.ops.delete(bm, geom=to_del, context='FACES')

    loose_v = [v for v in bm.verts if not v.link_faces]
    if loose_v:
        bmesh.ops.delete(bm, geom=loose_v, context='VERTS')

    bm.normal_update()
    bm.to_mesh(obj.data)
    bm.free()

    # Transfer clean bone weights from `body` BEFORE inflating
    transfer_weights_from_body(obj, body)

    # Inflate outward along smooth vertex normals (in world meters, mapped to local)
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bm.normal_update()
    nmat_w = mat_w.to_3x3()
    nmat_inv = inv_w.to_3x3()
    for v in bm.verts:
        wco = mat_w @ v.co
        wnorm = (nmat_w @ v.normal).normalized()
        off = inflate_amount
        if extra_inflate_fn is not None:
            off += extra_inflate_fn(wco)
        new_wco = wco + wnorm * off
        v.co = inv_w @ new_wco
    bm.to_mesh(obj.data)
    bm.free()

    # Smooth normals cleanly or keep flat shading matching game style
    for p in obj.data.polygons:
        p.use_smooth = False

    return obj


def export_garment(obj, arm, out_path):
    bpy.ops.object.select_all(action='DESELECT')
    arm.select_set(True)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.export_scene.gltf(
        filepath=out_path,
        export_format='GLB',
        use_selection=True,
        export_skins=True,
        export_yup=True,
        export_animations=False,
        export_materials='EXPORT',
    )
    print("Exported:", out_path)


def add_chest_lacing_and_buckle(shirt_obj, body, arm, shirt_mat_idx=0, leather_mat_idx=1, metal_mat_idx=2):
    """Add crisp chest eyelets/laces and front belt buckle matching the reference photo."""
    bm_s = bmesh.new()
    bm_s.from_mesh(shirt_obj.data)
    bmesh.ops.transform(bm_s, matrix=shirt_obj.matrix_world, verts=bm_s.verts)
    bvh_shirt = BVHTree.FromBMesh(bm_s)
    bm_s.free()

    bm_det = bmesh.new()
    # Front chest lacing: 6 pairs of small silver eyelets + dark criss-cross laces from Z=1.30 to Z=1.51
    z_steps = [1.31, 1.35, 1.39, 1.43, 1.47, 1.51]
    eyelet_pts_L = []
    eyelet_pts_R = []
    for z in z_steps:
        for side, pts_list in ((-1.0, eyelet_pts_L), (1.0, eyelet_pts_R)):
            x = side * 0.024
            # Raycast from front (-Y) onto the world-space shirt surface
            loc, norm, _, _ = bvh_shirt.ray_cast(Vector((x, -0.5, z)), Vector((0.0, 1.0, 0.0)), 1.0)
            if loc is not None:
                p = loc + norm * 0.004
                pts_list.append(p)
                res = bmesh.ops.create_icosphere(bm_det, subdivisions=1, radius=0.0055)
                for v in res['verts']:
                    v.co = v.co + p
                    for f in v.link_faces:
                        f.material_index = metal_mat_idx

    # Add dark cord bars crossing between eyelet pairs
    for i in range(len(eyelet_pts_L) - 1):
        for p0, p1 in ((eyelet_pts_L[i], eyelet_pts_R[i + 1]), (eyelet_pts_R[i], eyelet_pts_L[i + 1]), (eyelet_pts_L[i], eyelet_pts_R[i])):
            mid = (p0 + p1) * 0.5
            vec = p1 - p0
            length = vec.length
            if length > 1e-4:
                res = bmesh.ops.create_cube(bm_det, size=1.0)
                rot = vec.normalized().to_track_quat('X', 'Z').to_matrix().to_4x4()
                m = Matrix.Translation(mid) @ rot @ Matrix.Diagonal((length, 0.004, 0.004, 1.0))
                for v in res['verts']:
                    v.co = m @ v.co
                    for f in v.link_faces:
                        f.material_index = leather_mat_idx

    # Belt buckle at front center (-Y) around Z = 1.028
    loc_b, norm_b, _, _ = bvh_shirt.ray_cast(Vector((0.0, -0.5, 1.028)), Vector((0.0, 1.0, 0.0)), 1.0)
    if loc_b is not None:
        bp = loc_b + norm_b * 0.012
        res = bmesh.ops.create_cube(bm_det, size=1.0)
        m = Matrix.Translation(bp) @ Matrix.Diagonal((0.052, 0.014, 0.062, 1.0))
        for v in res['verts']:
            v.co = m @ v.co
            for f in v.link_faces:
                f.material_index = metal_mat_idx

    if len(bm_det.verts) == 0:
        bm_det.free()
        return

    bmesh.ops.recalc_face_normals(bm_det, faces=bm_det.faces)
    # Convert world-space detail geometry into shirt_obj / body local space before DataTransfer & join
    inv_w = shirt_obj.matrix_world.inverted()
    bmesh.ops.transform(bm_det, matrix=inv_w, verts=bm_det.verts)

    det_mesh = bpy.data.meshes.new("ShirtDetailsTmpMesh")
    bm_det.to_mesh(det_mesh)
    bm_det.free()

    det_obj = bpy.data.objects.new("ShirtDetailsTmp", det_mesh)
    bpy.context.collection.objects.link(det_obj)
    for m in shirt_obj.data.materials:
        det_obj.data.materials.append(m)
    det_obj.parent = shirt_obj.parent
    det_obj.matrix_parent_inverse = shirt_obj.matrix_parent_inverse.copy()
    det_obj.matrix_local = shirt_obj.matrix_local.copy()
    bpy.context.view_layer.update()
    transfer_weights_from_body(det_obj, body)

    bpy.ops.object.select_all(action='DESELECT')
    det_obj.select_set(True)
    shirt_obj.select_set(True)
    bpy.context.view_layer.objects.active = shirt_obj
    bpy.ops.object.join()


def build_shirt(arm, body):
    mat_shirt = make_mat("MaleShirt_Fabric", (0.032, 0.034, 0.040, 1.0), roughness=0.86)
    mat_belt  = make_mat("MaleShirt_Belt",   (0.11, 0.065, 0.04, 1.0), roughness=0.58)
    mat_metal = make_mat("MaleShirt_Metal",  (0.55, 0.57, 0.60, 1.0), roughness=0.35, metallic=0.85)

    cuts = [
        ((0.0, 0.0, 0.96), (0.0, 0.0, 1.0), True),    # clean waist hem at Z=0.96
        ((0.56, 0.0, 0.0), (1.0, 0.0, 0.0), False),   # 3/4 sleeve below left elbow
        ((-0.56, 0.0, 0.0), (-1.0, 0.0, 0.0), False), # 3/4 sleeve below right elbow
    ]

    def keep_collar_and_shoulders(c):
        # Remove only the head & neck above the collar while keeping ALL shoulder & upper-arm faces!
        if c.z > 1.598:
            return False
        if abs(c.x) < 0.105 and c.z > 1.565:
            return False
        if abs(c.x) < 0.088 and c.z > 1.552:
            return False
        return True

    def shirt_shape_inflate(co):
        ax = abs(co.x)
        extra = 0.0
        # Slight extra room around shoulders & upper arms so deltoids never poke through when arms lower
        if 0.10 <= ax <= 0.32 and co.z >= 1.46:
            extra += 0.008
        if 0.22 < ax < 0.53 and co.z > 1.32:
            extra += max(0.0, 0.018 * (1.0 - abs(ax - 0.37) / 0.16))
        if 1.04 < co.z < 1.30:
            extra += 0.005
        return extra

    obj = extract_clean_garment(body, arm, "MaleShirt", cuts, inflate_amount=0.025,
                                extra_inflate_fn=shirt_shape_inflate,
                                post_cut_face_keep_fn=keep_collar_and_shoulders)
    obj.data.materials.append(mat_shirt)
    obj.data.materials.append(mat_belt)
    obj.data.materials.append(mat_metal)
    for p in obj.data.polygons:
        p.material_index = 0

    # Brown leather belt at waist Z=1.00..1.055
    belt_cuts = [
        ((0.0, 0.0, 1.000), (0.0, 0.0, 1.0), True),
        ((0.0, 0.0, 1.055), (0.0, 0.0, 1.0), False),
    ]
    belt_obj = extract_clean_garment(body, arm, "MaleBeltTmp", belt_cuts, inflate_amount=0.032)
    belt_obj.data.materials.append(mat_shirt)
    belt_obj.data.materials.append(mat_belt)
    belt_obj.data.materials.append(mat_metal)
    for p in belt_obj.data.polygons:
        p.material_index = 1

    bpy.ops.object.select_all(action='DESELECT')
    belt_obj.select_set(True)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.join()

    add_chest_lacing_and_buckle(obj, body, arm, shirt_mat_idx=0, leather_mat_idx=1, metal_mat_idx=2)

    export_garment(obj, arm, os.path.join(OUT_DIR, "male_tunic_body_rigged.glb"))
    bpy.data.objects.remove(obj, do_unlink=True)


def build_trousers(arm, body):
    mat_pants = make_mat("MaleTrousers_Fabric", (0.042, 0.045, 0.052, 1.0), roughness=0.88)
    cuts = [
        ((0.0, 0.0, 0.08), (0.0, 0.0, 1.0), True),
        ((0.0, 0.0, 1.13), (0.0, 0.0, 1.0), False),
    ]

    def hip_extra(co):
        if 0.85 <= co.z <= 1.08:
            return 0.005
        return 0.0

    obj = extract_clean_garment(body, arm, "MaleTrousers", cuts, inflate_amount=0.016, extra_inflate_fn=hip_extra)
    obj.data.materials.append(mat_pants)
    for p in obj.data.polygons:
        p.material_index = 0

    export_garment(obj, arm, os.path.join(OUT_DIR, "male_trousers_legs_rigged.glb"))
    bpy.data.objects.remove(obj, do_unlink=True)


def build_shoes(arm, body):
    mat_leather = make_mat("MaleShoes_Leather", (0.13, 0.08, 0.05, 1.0), roughness=0.62)
    cuts = [
        ((0.0, 0.0, 0.24), (0.0, 0.0, 1.0), False),
    ]

    def toe_room(co):
        # Extra room over forefoot/toes so bent toe skin never pokes out
        if co.z < 0.08:
            return 0.005
        return 0.0

    obj = extract_clean_garment(body, arm, "MaleShoes", cuts, inflate_amount=0.020, extra_inflate_fn=toe_room)
    obj.data.materials.append(mat_leather)
    for p in obj.data.polygons:
        p.material_index = 0

    export_garment(obj, arm, os.path.join(OUT_DIR, "male_leather_boots_rigged.glb"))
    bpy.data.objects.remove(obj, do_unlink=True)


def main():
    arm, body = load_male_fbx_base()
    build_shirt(arm, body)
    build_trousers(arm, body)
    build_shoes(arm, body)
    print("All male outfit GLBs generated successfully from base_male.fbx.")


if __name__ == "__main__":
    main()
