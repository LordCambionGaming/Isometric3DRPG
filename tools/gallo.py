"""Gallo low-poly ORIGINALE da zero, stile facce piatte.
Corpo-collo: tubo rastremato a sezioni esagonali lungo la spina.
Coda: tubi curvi sottili a falce. Zampe rastremate, piedi a stella.
    blender --background --python gallo.py
"""
import os, math
import bpy, bmesh
OUT_DIR = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "models", "entities"))
GLB_PATH = os.path.join(OUT_DIR, "gallo.glb")
os.makedirs(OUT_DIR, exist_ok=True)
PREVIEW_PATH = os.path.join(OUT_DIR, "anteprima.png")
PROFILE_PATH = os.path.join(OUT_DIR, "profilo.png")
R = math.radians
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.engine = 'CYCLES'; scene.cycles.device = 'CPU'
scene.cycles.samples = 24; scene.cycles.use_denoising = True
scene.render.resolution_x = 800; scene.render.resolution_y = 600
world = bpy.data.worlds.new("World"); world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0.03,0.03,0.035,1)
world.node_tree.nodes["Background"].inputs[1].default_value = 0.9
scene.world = world

def make_mat(name, rgb, rough=0.9):
    m = bpy.data.materials.new(name); m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*rgb,1.0)
    b.inputs["Roughness"].default_value = rough
    return m
MAT_BODY = make_mat("Corpo", (0.32,0.13,0.05))
MAT_WING = make_mat("Ala", (0.38,0.17,0.07))
MAT_TAIL = make_mat("CodaTeal", (0.01,0.13,0.14), 0.7)
MAT_TAIL2= make_mat("CodaTeal2",(0.02,0.20,0.21), 0.7)
MAT_RED  = make_mat("Cresta", (0.55,0.02,0.02), 0.55)
MAT_BEAK = make_mat("Becco", (0.45,0.28,0.12), 0.5)
MAT_LEG  = make_mat("Zampe", (0.75,0.45,0.04), 0.6)
MAT_EYE  = make_mat("Occhio", (0.01,0.01,0.01), 0.2)

parts = []
def finish(ob, mat, group):
    for p in ob.data.polygons: p.use_smooth = False
    if mat: ob.data.materials.append(mat)
    vg = ob.vertex_groups.new(name=group)
    vg.add(range(len(ob.data.vertices)), 1.0, 'ADD')
    parts.append(ob); return ob

def mesh_obj(name, verts, faces, mat, group):
    me = bpy.data.meshes.new(name+"Mesh"); me.from_pydata(verts, [], faces); me.update()
    bm = bmesh.new(); bm.from_mesh(me)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces)); bm.to_mesh(me); bm.free()
    ob = bpy.data.objects.new(name, me); bpy.context.collection.objects.link(ob)
    return finish(ob, mat, group)

def tube(name, pts, radii, mat, group, sides=8, xscale=0.82):
    """pts: [(x,y,z)...] radii per punto. Sezioni poligonali perpendicolari."""
    verts, faces = [], []
    for i,(x,y,z) in enumerate(pts):
        if i == 0: dy,dz = pts[1][1]-y, pts[1][2]-z
        elif i == len(pts)-1: dy,dz = y-pts[-2][1], z-pts[-2][2]
        else: dy,dz = pts[i+1][1]-pts[i-1][1], pts[i+1][2]-pts[i-1][2]
        L = math.hypot(dy,dz) or 1; py,pz = -dz/L, dy/L
        r = radii[i]
        for k in range(sides):
            a = 2*math.pi*k/sides + math.pi/sides
            verts.append((x + math.cos(a)*r*xscale,
                          y + math.sin(a)*r*py,
                          z + math.sin(a)*r*pz))
    for i in range(len(pts)-1):
        for k in range(sides):
            j = (k+1) % sides
            faces.append((i*sides+k, i*sides+j, (i+1)*sides+j, (i+1)*sides+k))
    faces.append(tuple(range(sides-1,-1,-1)))
    base = (len(pts)-1)*sides
    faces.append(tuple(range(base, base+sides)))
    return mesh_obj(name, verts, faces, mat, group)

def prim(name, kind, mat, loc, rot=(0,0,0), scale=(1,1,1), group="Body", seg=9):
    if kind=='sphere': bpy.ops.mesh.primitive_uv_sphere_add(segments=seg, ring_count=max(5,seg-3), radius=1.0)
    elif kind=='cone': bpy.ops.mesh.primitive_cone_add(vertices=seg, radius1=1.0, radius2=0.0, depth=1.0)
    else: bpy.ops.mesh.primitive_cylinder_add(vertices=seg, radius=1.0, depth=1.0)
    ob = bpy.context.active_object; ob.name = name
    ob.location = loc; ob.rotation_euler = rot; ob.scale = scale
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    return finish(ob, mat, group)

# --- Corpo+collo: compatto e pieno, collo corto e spesso (niente giraffa)
spine = [(0,-0.23,0.43),(0,-0.14,0.37),(0,-0.02,0.345),(0,0.07,0.40),
         (0,0.12,0.48),(0,0.155,0.555),(0,0.185,0.615),(0,0.21,0.65)]
radii = [0.085,0.145,0.165,0.145,0.11,0.082,0.060,0.042]
tube("CorpoCollo", spine, radii, MAT_BODY, "Body", sides=9, xscale=0.92)
# petto basso pieno
prim("Petto",'sphere',MAT_BODY,(0,0.02,0.29),rot=(R(-20),0,0),scale=(0.13,0.14,0.14),group="Body")

# --- Testa
prim("Testa",'sphere',MAT_BODY,(0,0.215,0.64),scale=(0.055,0.068,0.058),group="Head")
for sx in (-1,1):
    prim(f"Occhio_{sx}",'sphere',MAT_EYE,(sx*0.052,0.24,0.65),scale=(0.009,0.011,0.011),group="Head",seg=7)
prim("Becco",'cone',MAT_BEAK,(0,0.30,0.62),rot=(R(-96),0,0),scale=(0.026,0.022,0.07),group="Head",seg=8)
for sx in (-1,1):
    prim(f"Bargiglio_{sx}",'sphere',MAT_RED,(sx*0.021,0.255,0.55),
         rot=(R(6),0,R(sx*5)),scale=(0.017,0.023,0.052),group="Head",seg=8)
# cresta grande a punte (profilo proprio, estruso)
prof = [(0.145,0.665),(0.15,0.74),(0.175,0.69),(0.20,0.77),(0.225,0.705),
        (0.25,0.765),(0.27,0.70),(0.285,0.735),(0.29,0.665),(0.245,0.655),(0.175,0.655)]
t=0.016; n=len(prof)
verts=[(-t,y,z) for y,z in prof]+[(t,y,z) for y,z in prof]
faces=[tuple(range(n-1,-1,-1)),tuple(range(n,2*n))]
for i in range(n):
    j=(i+1)%n; faces.append((i,j,n+j,n+i))
mesh_obj("Cresta", verts, faces, MAT_RED, "Head")

# --- Ali: goccia sfaccettata a strati sul fianco, punta indietro-basso
for sx in (-1,1):
    s='L' if sx<0 else 'R'
    prof=[(0.050,0.360),(0.039,0.398),(0.007,0.429),(-0.039,0.446),(-0.091,0.438),(-0.137,0.407),(-0.169,0.367),(-0.180,0.325),(-0.169,0.290),(-0.137,0.269),(-0.091,0.266),(-0.039,0.274),(0.007,0.291),(0.039,0.322)]
    cy,cz=-0.065,0.36; verts=[]; faces=[]
    for xo,f in [(0.100,0.90),(0.124,1.0),(0.144,0.84)]:
        for y,z in prof:
            verts.append((sx*xo, cy+(y-cy)*f, cz+(z-cz)*f))
    n=len(prof)
    for layer in range(2):
        for i in range(n):
            j=(i+1)%n
            faces.append((layer*n+i, layer*n+j, (layer+1)*n+j, (layer+1)*n+i))
    faces.append(tuple(range(n-1,-1,-1)))
    faces.append(tuple(range(2*n,3*n)))
    mesh_obj(f"Ala_{s}", verts, faces, MAT_WING, f"Wing_{s}")

# --- Coda: 5 lame larghe ad arco (niente rastrello), teal
for i in range(5):
    f=(i-2)/2
    xc=f*0.045; lift=1-abs(f)*0.10; back=abs(f)*0.03
    prof=[(-0.19,0.45),(-0.25,0.57*lift+0.03),(-0.34-back,0.65*lift+0.02),
          (-0.44-back,0.67*lift),(-0.53-back,0.60*lift),
          (-0.45-back,0.60*lift),(-0.36-back,0.57),(-0.27,0.46),(-0.21,0.41)]
    th=0.030; n=len(prof)
    verts=[(xc-th/2,y,z) for y,z in prof]+[(xc+th/2,y,z) for y,z in prof]
    faces=[tuple(range(n-1,-1,-1)),tuple(range(n,2*n))]
    for k in range(n):
        j=(k+1)%n; faces.append((k,j,n+j,n+k))
    mesh_obj(f"Coda_{i}", verts, faces,
             MAT_TAIL if i%2==0 else MAT_TAIL2, "Tail")

# --- Zampe: coscia piumata, stinco rastremato dritto, piede a stella
for sx in (-1,1):
    s='L' if sx<0 else 'R'; grp=f"Leg_{s}"; x=sx*0.075
    prim(f"Coscia_{s}",'cone',MAT_BODY,(x,0.0,0.20),rot=(R(180),0,0),
         scale=(0.06,0.08,0.14),group=grp,seg=8)
    tube(f"Zampa_{s}", [(x,0,0.19),(x,0,0.10),(x,0.005,0.03)],
         [0.029,0.026,0.023], MAT_LEG, grp, sides=7, xscale=1.0)
    for j,ang in enumerate((-35,0,35)):
        dx=math.sin(R(ang)); dy=math.cos(R(ang))
        tube(f"Dito_{s}_{j}", [(x,0.01,0.022),(x+dx*0.045,0.01+dy*0.045,0.016),
                               (x+dx*0.09,0.01+dy*0.09,0.010)],
             [0.019,0.015,0.005], MAT_LEG, grp, sides=6, xscale=0.85)
    tube(f"DitoRetro_{s}", [(x,-0.01,0.022),(x,-0.06,0.012)],
         [0.016,0.005], MAT_LEG, grp, sides=6, xscale=0.85)

bpy.ops.object.select_all(action='DESELECT')
for ob in parts: ob.select_set(True)
bpy.context.view_layer.objects.active = parts[0]
bpy.ops.object.join()
pollo = bpy.context.active_object; pollo.name = "Gallo"

# ---------------------------------------------------------------- armature
import mathutils

bpy.ops.object.armature_add(enter_editmode=True, location=(0, 0, 0))
arm = bpy.context.active_object
arm.name = "Armature"
arm.show_in_front = True
# Pivot di Body al centro del petto/bacino così il beccare inclina il corpo in modo naturale.
# Pivot di Head dentro la sommità del collo (centro della sfera testa) per evitare distacchi.
bones_def = {
    "Root":   ((0, 0, 0.0), (0, 0, 0.06), None),
    "Body":   ((0, 0.0, 0.28), (0, 0.0, 0.44), "Root"),
    "Head":   ((0, 0.20, 0.61), (0, 0.25, 0.72), "Body"),
    "Wing_L": ((-0.13, 0.02, 0.39), (-0.15, -0.18, 0.26), "Body"),
    "Wing_R": ((0.13, 0.02, 0.39), (0.15, -0.18, 0.26), "Body"),
    "Leg_L":  ((-0.075, 0, 0.19), (-0.075, 0, 0.02), "Root"),
    "Leg_R":  ((0.075, 0, 0.19), (0.075, 0, 0.02), "Root"),
    "Tail":   ((0, -0.20, 0.42), (0, -0.42, 0.62), "Body"),
}
eb = arm.data.edit_bones
for b in list(eb):
    eb.remove(b)
created = {}
for name, (head, tail, parent) in bones_def.items():
    b = eb.new(name)
    b.head = head
    b.tail = tail
    if parent:
        b.parent = created[parent]
    created[name] = b
bpy.ops.object.mode_set(mode='OBJECT')

# Sfumatura morbida tra Body e Head lungo il collo (z=0.50..0.64) così la testa non si stacca mai.
vg_body = pollo.vertex_groups.get("Body")
vg_head = pollo.vertex_groups.get("Head")
if vg_body and vg_head:
    body_idx = vg_body.index
    head_idx = vg_head.index
    for v in pollo.data.vertices:
        # Solo i vertici che appartengono esclusivamente a Body nella parte alta del collo.
        groups = {g.group: g.weight for g in v.groups}
        if body_idx in groups and head_idx not in groups and v.co.y > 0.11 and v.co.z > 0.49:
            t = max(0.0, min(1.0, (v.co.z - 0.49) / (0.64 - 0.49)))
            hw = t * 0.65
            bw = 1.0 - hw
            vg_body.add([v.index], bw, 'REPLACE')
            vg_head.add([v.index], hw, 'REPLACE')

bpy.ops.object.select_all(action='DESELECT')
pollo.select_set(True)
arm.select_set(True)
bpy.context.view_layer.objects.active = arm
bpy.ops.object.parent_set(type='ARMATURE')
for mod in pollo.modifiers:
    if mod.type == 'ARMATURE':
        mod.object = arm
        mod.use_vertex_groups = True
for pb in arm.pose.bones:
    pb.rotation_mode = 'QUATERNION'

# ---------------------------------------------------------------- animazioni
if not arm.animation_data:
    arm.animation_data_create()
adt = arm.animation_data
adt.action = None

def world_rot_to_local_quat(bone_name, rx=0.0, ry=0.0, rz=0.0):
    """Converte una rotazione Euler in spazio mondo (X=pitch, Y=roll, Z=yaw) nel quaternione locale dell'osso."""
    rest_rot = arm.data.bones[bone_name].matrix_local.to_3x3()
    world_rot = mathutils.Euler((rx, ry, rz), 'XYZ').to_matrix()
    local_rot = rest_rot.inverted() @ world_rot @ rest_rot
    return local_rot.to_quaternion()

def world_loc_to_local(bone_name, dx=0.0, dy=0.0, dz=0.0):
    """Converte uno spostamento in spazio mondo nel vettore locale dell'osso."""
    rest_rot = arm.data.bones[bone_name].matrix_local.to_3x3()
    return rest_rot.inverted() @ mathutils.Vector((dx, dy, dz))

def reset_pose():
    for pb in arm.pose.bones:
        pb.location = (0, 0, 0)
        pb.rotation_quaternion = (1, 0, 0, 0)
        pb.scale = (1, 1, 1)

def key(bone, frame, loc=None, rot=None, scl=None):
    pb = arm.pose.bones[bone]
    if loc is not None:
        pb.location = world_loc_to_local(bone, loc[0], loc[1], loc[2])
        pb.keyframe_insert(data_path="location", frame=frame)
    if rot is not None:
        pb.rotation_quaternion = world_rot_to_local_quat(bone, rot[0], rot[1], rot[2])
        pb.keyframe_insert(data_path="rotation_quaternion", frame=frame)
    if scl is not None:
        pb.scale = scl
        pb.keyframe_insert(data_path="scale", frame=frame)

R = math.radians

def make_action(name, nframes, build_fn):
    action = bpy.data.actions.new(name)
    action.use_fake_user = True
    adt.action = action
    reset_pose()
    for bone in arm.pose.bones:
        key(bone.name, 1, loc=(0, 0, 0), rot=(0, 0, 0), scl=(1, 1, 1))
        key(bone.name, nframes, loc=(0, 0, 0), rot=(0, 0, 0), scl=(1, 1, 1))
    build_fn()
    track = adt.nla_tracks.new()
    track.name = name
    track.mute = True
    strip = track.strips.new(name, 1, action)
    strip.frame_start = 1
    strip.frame_end = nframes
    strip.action_frame_start = 1
    strip.action_frame_end = nframes
    adt.action = None
    return action

# Convenzione assi mondo (Blender, becco verso +Y, alto verso +Z, destra verso +X):
#   rx > 0: inclina il fronte verso l'alto | rx < 0: inclina il fronte verso il basso
#   ry > 0: inclina l'alto verso sinistra  | ry < 0: inclina l'alto verso destra
#   rz > 0: ruota (yaw) verso sinistra     | rz < 0: ruota (yaw) verso destra

def build_idle():
    key("Body", 1, loc=(0, 0, 0), rot=(0, 0, 0))
    key("Body", 30, loc=(0, 0, 0.004), rot=(R(1.5), 0, 0))
    key("Body", 60, loc=(0, 0, 0), rot=(0, 0, 0))
    key("Head", 1, rot=(0, 0, 0))
    key("Head", 18, rot=(R(3), R(2), R(7)))
    key("Head", 42, rot=(R(-2), R(-2), R(-7)))
    key("Head", 60, rot=(0, 0, 0))
    key("Tail", 1, rot=(0, 0, 0))
    key("Tail", 30, rot=(R(-3), 0, 0))
    key("Tail", 60, rot=(0, 0, 0))
make_action("Idle", 60, build_idle)

def build_walk():
    for f, l_leg, r_leg, bob, roll, head_p in [
        (1,  -26,  26, 0.000,  2.5,  3),
        (8,    0,   0, 0.010,  0.0, -4),
        (15,  26, -26, 0.000, -2.5,  3),
        (23,   0,   0, 0.010,  0.0, -4),
        (30, -26,  26, 0.000,  2.5,  3),
    ]:
        key("Leg_L", f, rot=(R(l_leg), 0, 0))
        key("Leg_R", f, rot=(R(r_leg), 0, 0))
        key("Body", f, loc=(0, 0, bob), rot=(R(-2), R(roll), 0))
        key("Head", f, rot=(R(head_p), 0, 0))
    key("Wing_L", 1, rot=(0, R(-5), 0))
    key("Wing_L", 15, rot=(0, R(-10), 0))
    key("Wing_L", 30, rot=(0, R(-5), 0))
    key("Wing_R", 1, rot=(0, R(5), 0))
    key("Wing_R", 15, rot=(0, R(10), 0))
    key("Wing_R", 30, rot=(0, R(5), 0))
    key("Tail", 1, rot=(R(2), 0, 0))
    key("Tail", 15, rot=(R(-2), 0, 0))
    key("Tail", 30, rot=(R(2), 0, 0))
make_action("Walk", 30, build_walk)

def build_run():
    for f, l_leg, r_leg, bob, flap in [
        (1,  -42,  42, 0.014, 12),
        (6,    0,   0, 0.000, 30),
        (12,  42, -42, 0.014, 12),
        (18,   0,   0, 0.000, 30),
        (24, -42,  42, 0.014, 12),
    ]:
        key("Leg_L", f, rot=(R(l_leg), 0, 0))
        key("Leg_R", f, rot=(R(r_leg), 0, 0))
        key("Body", f, loc=(0, 0, bob), rot=(R(-12), 0, 0))
        key("Wing_L", f, rot=(0, R(-flap), 0))
        key("Wing_R", f, rot=(0, R(flap), 0))
    key("Head", 1, rot=(R(10), 0, 0))
    key("Head", 24, rot=(R(10), 0, 0))
    key("Tail", 1, rot=(R(8), 0, 0))
    key("Tail", 24, rot=(R(8), 0, 0))
make_action("Run", 24, build_run)

def build_peck():
    # Tutto il corpo si inchina in avanti e la testa ruota sul collo senza mai staccarsi.
    key("Body", 1, loc=(0, 0, 0), rot=(0, 0, 0))
    key("Head", 1, rot=(0, 0, 0))
    key("Tail", 1, rot=(0, 0, 0))
    for base in (6, 18, 30):
        key("Body", base - 2, loc=(0, 0, -0.012), rot=(R(-18), 0, 0))
        key("Head", base - 2, rot=(R(-22), 0, 0))
        key("Tail", base - 2, rot=(R(12), 0, 0))

        key("Body", base + 2, loc=(0, 0, -0.028), rot=(R(-30), 0, 0))
        key("Head", base + 2, rot=(R(-36), 0, 0))
        key("Tail", base + 2, rot=(R(18), 0, 0))

        key("Body", base + 6, loc=(0, 0, -0.010), rot=(R(-14), 0, 0))
        key("Head", base + 6, rot=(R(-10), 0, 0))
        key("Tail", base + 6, rot=(R(8), 0, 0))
    key("Body", 40, loc=(0, 0, 0), rot=(0, 0, 0))
    key("Head", 40, rot=(0, 0, 0))
    key("Tail", 40, rot=(0, 0, 0))
make_action("Peck", 40, build_peck)

def build_look():
    key("Head", 1, rot=(0, 0, 0))
    key("Head", 10, rot=(R(2), R(5), R(30)))
    key("Head", 20, rot=(R(2), R(5), R(30)))
    key("Head", 32, rot=(R(2), R(-5), R(-30)))
    key("Head", 42, rot=(R(2), R(-5), R(-30)))
    key("Head", 52, rot=(R(10), 0, 0))
    key("Head", 60, rot=(0, 0, 0))
    key("Body", 1, loc=(0, 0, 0), rot=(0, 0, 0))
    key("Body", 15, loc=(0, 0, 0.003), rot=(0, 0, R(6)))
    key("Body", 37, loc=(0, 0, 0.003), rot=(0, 0, R(-6)))
    key("Body", 60, loc=(0, 0, 0), rot=(0, 0, 0))
make_action("LookAround", 60, build_look)

# ---------------------------------------------------------------- export GLB
# Le tracce NLA restano mutate durante la valutazione della posa ma vengono esportate
# come clip distinte (una per azione).
scene.frame_set(1)
adt.action = None
reset_pose()
bpy.ops.export_scene.gltf(
    filepath=GLB_PATH,
    export_format='GLB',
    export_animations=True,
    export_nla_strips=True,
    export_skins=True,
    export_apply=False,
    export_yup=True,
)

# ---------------------------------------------------------------- luci e camera, render
# Anteprima in posa di riposo: le 5 azioni sono tutte in NLA da frame 1,
# quindi senza mutarle si sovrappongono (Walk/Run ruotano le zampe in
# direzioni opposte e i piedi sembrano staccati). Muto le tracce NLA
# e azzero la posa DOPO l'export, così il GLB resta intatto.
for _track in list(adt.nla_tracks):
    _track.mute = True
adt.action = None
reset_pose()
scene.frame_set(1)
bpy.context.view_layer.update()
def add_sun():
    bpy.ops.object.light_add(type='SUN', location=(2, -2, 4))
    sun = bpy.context.active_object
    sun.data.energy = 3.0
    sun.rotation_euler = (math.radians(50), 0, math.radians(30))
    return sun

def add_camera(loc, target=(0, 0, 0.32)):
    bpy.ops.object.camera_add(location=loc)
    cam = bpy.context.active_object
    import mathutils
    direction = mathutils.Vector(target) - mathutils.Vector(loc)
    cam.rotation_euler = direction.to_track_quat('-Z', 'Y').to_euler()
    scene.camera = cam
    return cam

add_sun()
bpy.ops.object.light_add(type='AREA', location=(-2, 2, 2))
fill = bpy.context.active_object
fill.data.energy = 200
fill.data.shape = 'DISK'
fill.data.size = 2.0

# 3/4 frontale, più di lato per mostrare il corpo orizzontale allungato
add_camera((1.15, 1.6, 0.72), target=(0, -0.02, 0.40))
scene.render.filepath = PREVIEW_PATH
bpy.ops.render.render(write_still=True)

# Profilo: corpo allungato, coda in alto, 2 zampe sfalsate
add_camera((1.9, 0.30, 0.55), target=(0, -0.05, 0.40))
scene.render.filepath = PROFILE_PATH
bpy.ops.render.render(write_still=True)

tri_count = 0
for poly in pollo.data.polygons:
    tri_count += len(poly.vertices) - 2
print(f"POLLO OK: triangoli={tri_count} azioni={len(bpy.data.actions)} "
      f"glb={GLB_PATH} preview={PREVIEW_PATH} profilo={PROFILE_PATH}")
print("Azioni:", sorted(a.name for a in bpy.data.actions if a.use_fake_user))
