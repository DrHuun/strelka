# Blender (5.x) script: turns a Quaternius CC0 base character plus the Universal Animation Library
# into one GLB for Unreal, and paints clothing masks from the skeleton weights.
#
#   blender -b -P build_fighter.py -- <character.gltf> <UAL1.glb> <UAL2.glb> <out_dir> <Name> [<hair.gltf>]
#
# Output: <out_dir>/<Name>.glb (mesh + skeleton + fight clips), <Name>_Mask<N>.png (R jacket, G trousers,
# B shoes), <Name>_Preview.png (a quick render to check the clothing without opening Unreal).
#
# The free libraries have no kicks, knees or grabs, so those clips are authored here from key poses
# (see OWN_CLIPS): each pose is "aim this bone along this direction", the keys are interpolated.
import bpy, os, sys, math
import numpy as np
from mathutils import Vector, Matrix

argv = sys.argv[sys.argv.index('--') + 1:]
CHAR, UAL1, UAL2, OUT, NAME = argv[:5]
HAIR = argv[5] if len(argv) > 5 else ''
MOCAP_DIR = argv[6] if len(argv) > 6 else ''   # folder with CMU motion capture clips (RancidMilk glTF conversion)
OUT = os.path.abspath(OUT)   # Blender resolves relative image paths against its own folder
os.makedirs(OUT, exist_ok=True)

# clips the fight needs; everything else in the libraries (farming, swimming, pistols...) is left out
WANTED = [
    'Idle_Loop', 'Walk_Loop', 'Jog_Fwd_Loop', 'Sprint_Loop', 'Crouch_Idle_Loop', 'Crouch_Fwd_Loop',
    'Punch_Jab', 'Punch_Cross', 'Hit_Chest', 'Hit_Head', 'Death01', 'Roll', 'Jump_Loop', 'Jump_Land',
    'Melee_Hook', 'Melee_Hook_Rec', 'Hit_Knockback', 'LayToIdle', 'Sword_Block', 'OverhandThrow',
    'Shield_Dash', 'Slide_Loop', 'Sword_Attack', 'Idle_FoldArms_Loop', 'Dance_Loop',
]

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=CHAR)
arm = next(o for o in bpy.context.scene.objects if o.type == 'ARMATURE')
for junk in [o for o in bpy.context.scene.objects if o.type == 'MESH' and o.parent is None]:
    bpy.data.objects.remove(junk, do_unlink=True)   # a stray helper sphere ships inside the source file
meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
body = max(meshes, key=lambda o: len(o.data.vertices))
print('BODY', body.name, 'verts', len(body.data.vertices), 'meshes', [m.name for m in meshes])

# ---------------------------------------------------------------- hair
# The hairstyles ship skinned to a copy of the same skeleton: move the mesh onto our armature and line it
# up with this character's head bone (the female head sits lower than the male one).
if HAIR:
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=HAIR)
    new = set(bpy.context.scene.objects) - before
    hair_arm = next(o for o in new if o.type == 'ARMATURE')
    hair = next(o for o in new if o.type == 'MESH' and o.parent == hair_arm)
    delta = arm.data.bones['Head'].head_local - hair_arm.data.bones['Head'].head_local
    for v in hair.data.vertices:
        v.co += delta
    hair.parent = arm
    for mod in hair.modifiers:
        if mod.type == 'ARMATURE':
            mod.object = arm
    hair.name = 'Hair'
    hair.data.name = 'Hair'
    for o in new:
        if o is not hair:
            bpy.data.objects.remove(o, do_unlink=True)
    meshes.append(hair)
    print('HAIR', os.path.basename(HAIR), 'verts', len(hair.data.vertices), 'head offset', tuple(round(c, 3) for c in delta))

# ---------------------------------------------------------------- animations
for lib in (UAL1, UAL2):
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=lib)
    for obj in set(bpy.context.scene.objects) - before:
        bpy.data.objects.remove(obj, do_unlink=True)  # the library mannequin itself is not needed, only its actions

def channel_bags(action):
    """F-curve containers of an action: layered actions (Blender 4.4+) or the legacy flat list."""
    bags = []
    for layer in getattr(action, 'layers', []):
        for strip in layer.strips:
            bags.extend(getattr(strip, 'channelbags', []))
    if not bags and hasattr(action, 'fcurves'):
        bags.append(action)
    return bags


if arm.animation_data is None:
    arm.animation_data_create()
arm.animation_data.action = None
found = []
for want in WANTED:
    act = next((a for a in bpy.data.actions if a.name == want or a.name.startswith(want + '_') or a.name.startswith(want + '.')), None)
    if act is None:
        print('MISSING CLIP', want)
        continue
    act.name = want
    # The characters share the library rig but not its proportions: keep rotations, and translation only
    # for the root and pelvis, so limbs keep the character's own lengths.
    removed = 0
    for bag in channel_bags(act):
        for fc in list(bag.fcurves):
            keep_translation = ('"root"' in fc.data_path or '"pelvis"' in fc.data_path)
            if (fc.data_path.endswith('.location') and not keep_translation) or fc.data_path.endswith('.scale'):
                bag.fcurves.remove(fc)
                removed += 1
    found.append(want)
print('CLIPS', len(found), found)

# ---------------------------------------------------------------- own clips: kicks, knee, sweep, uppercut, grab
scene = bpy.context.scene
FPS = scene.render.fps
F, U, R = Vector((0, -1, 0)), Vector((0, 0, 1)), Vector((-1, 0, 0))   # the character faces -Y; its right is -X


def use_action(act):
    arm.animation_data.action = act
    if act is not None and hasattr(arm.animation_data, 'action_slot') and getattr(act, 'slots', None):
        arm.animation_data.action_slot = act.slots[0]


def bone_world(name):
    return (arm.matrix_world @ arm.pose.bones[name].matrix).translation.copy()


# measurements for the game: where in each library clip the blow lands, and where the body ends up lying
for clip in ('Punch_Jab', 'Punch_Cross', 'Melee_Hook', 'Sword_Attack', 'OverhandThrow'):
    act = bpy.data.actions.get(clip)
    if not act:
        continue
    use_action(act)
    f0, f1 = int(act.frame_range[0]), int(act.frame_range[1])
    best, best_f = -1e9, f0
    for f in range(f0, f1 + 1):
        scene.frame_set(f)
        reach = max(-bone_world('hand_l').y, -bone_world('hand_r').y)
        if reach > best:
            best, best_f = reach, f
    print('HITFRAC %s %.2f reach %.2f' % (clip, (best_f - f0) / max(f1 - f0, 1), best))
for clip, at_end in (('Death01', True), ('LayToIdle', False), ('Hit_Knockback', True)):
    act = bpy.data.actions.get(clip)
    if not act:
        continue
    use_action(act)
    scene.frame_set(int(act.frame_range[1] if at_end else act.frame_range[0]))
    print('LIE %s pelvis %s head %s foot %s' % (clip, tuple(round(c, 2) for c in bone_world('pelvis')),
          tuple(round(c, 2) for c in bone_world('Head')), tuple(round(c, 2) for c in bone_world('foot_l'))))

# every own clip starts and ends in the first frame of the idle stance
idle = bpy.data.actions['Idle_Loop']
use_action(idle)
scene.frame_set(int(idle.frame_range[0]))
bpy.context.view_layer.update()
BASE = {pb.name: pb.matrix_basis.copy() for pb in arm.pose.bones}
use_action(None)


def refresh():
    bpy.context.view_layer.update()


def turn(bone, axis, degrees):
    """Rotate a bone (and everything below it) about a world axis through the bone's head."""
    pb = arm.pose.bones[bone]
    m = pb.matrix.copy()
    head = Matrix.Translation(m.translation)
    pb.matrix = head @ Matrix.Rotation(math.radians(degrees), 4, axis) @ head.inverted() @ m
    refresh()


def aim(bone, direction):
    """Point a bone along a world direction by the shortest arc."""
    pb = arm.pose.bones[bone]
    m = pb.matrix.copy()
    current = (m.to_3x3() @ Vector((0, 1, 0))).normalized()
    q = current.rotation_difference(Vector(direction).normalized())
    head = Matrix.Translation(m.translation)
    pb.matrix = head @ q.to_matrix().to_4x4() @ head.inverted() @ m
    refresh()


def guard(side_scale=1.0):
    """Both fists up in front of the chest."""
    for side, out in (('l', -R), ('r', R)):
        aim('upperarm_' + side, -U + F * 0.45 + out * 0.25)
        aim('lowerarm_' + side, U + F * 0.55 - out * 0.3 * side_scale)


def pose_kick_mid(k):          # k: 0 chamber, 1 full extension
    turn('pelvis', Vector((1, 0, 0)), -6 - 8 * k)             # hips forward, shoulders back
    guard()
    aim('thigh_r', F + U * (0.25 - 0.2 * k))
    aim('calf_r', (F * 0.15 - U) if k < 0.5 else (F + U * 0.03))
    aim('foot_r', F * 0.3 - U if k < 0.5 else F * 0.5 + U)


def pose_kick_high(k):
    turn('pelvis', Vector((0, 0, 1)), 35 + 45 * k)            # the hip turns over
    turn('spine_01', Vector((0, 0, 1)), -(20 + 30 * k))       # the shoulders stay on the opponent
    turn('spine_01', Vector((0, 1, 0)), -(8 + 14 * k))        # lean away from the kicking leg
    guard()
    aim('thigh_r', F + U * (0.35 + 0.45 * k) + R * (0.5 - 0.5 * k))
    aim('calf_r', (R * 0.6 - U * 0.6 - F * 0.2) if k < 0.5 else (F + U * 0.85))
    aim('thigh_l', -U + R * 0.05)                              # the standing leg stays under the body


def pose_kick_low(k):
    turn('pelvis', Vector((0, 0, 1)), 20 + 25 * k)
    turn('spine_01', Vector((0, 0, 1)), -(10 + 20 * k))
    guard()
    aim('thigh_r', F * (0.5 + 0.4 * k) - U + R * (0.4 - 0.4 * k))
    aim('calf_r', (-F * 0.5 - U + R * 0.3) if k < 0.5 else (F * 0.8 - U * 0.75))
    aim('thigh_l', F * 0.25 - U)
    aim('calf_l', -F * 0.3 - U)


def pose_sweep(k):
    turn('pelvis', Vector((0, 0, 1)), 15 + 30 * k)
    turn('spine_01', Vector((1, 0, 0)), 22)                    # lean forward over the bent knee
    turn('spine_01', Vector((0, 0, 1)), -(10 + 20 * k))
    guard()
    aim('upperarm_l', -U + F * 0.3 - R * 0.5)                  # the left hand goes towards the floor
    aim('lowerarm_l', -U + F * 0.2)
    aim('thigh_l', F - U * 0.25 - R * 0.35)                    # deep squat on the left leg
    aim('calf_l', -F * 0.75 - U)
    aim('foot_l', F - U * 0.6)
    aim('thigh_r', F * (0.6 + 0.4 * k) - U * 0.2 + R * (0.8 - 0.7 * k))
    aim('calf_r', F * (0.4 + 0.6 * k) - U * 0.12 + R * (0.6 - 0.6 * k))
    aim('foot_r', F + U * 0.2)


def pose_knee(k):
    turn('pelvis', Vector((1, 0, 0)), -4 - 10 * k)
    guard()
    aim('upperarm_l', F + U * 0.1 - R * 0.2)                   # hands pull the opponent onto the knee
    aim('lowerarm_l', F * 0.6 - U * (0.2 + 0.6 * k) + R * 0.3)
    aim('upperarm_r', F + U * 0.1 + R * 0.2)
    aim('lowerarm_r', F * 0.6 - U * (0.2 + 0.6 * k) - R * 0.3)
    aim('thigh_r', F + U * (0.05 + 0.6 * k))
    aim('calf_r', -U - F * (0.5 - 0.2 * k))
    aim('foot_r', -U - F * 0.3)


def pose_uppercut(k):          # 0 dip, 1 the fist is up
    turn('pelvis', Vector((0, 0, 1)), -25 + 60 * k)
    turn('spine_01', Vector((1, 0, 0)), 18 - 30 * k)
    guard()
    if k < 0.5:
        aim('upperarm_r', -U - F * 0.25 + R * 0.2)
        aim('lowerarm_r', F - U * 0.15)
        aim('thigh_l', F * 0.3 - U)
        aim('calf_l', -F * 0.35 - U)
        aim('thigh_r', F * 0.25 - U + R * 0.1)
        aim('calf_r', -F * 0.4 - U)
    else:
        aim('upperarm_r', F * 0.8 + U * 0.55 + R * 0.1)
        aim('lowerarm_r', U + F * 0.15)


def pose_grab(k):              # 0 reach, 1 clinch
    turn('pelvis', Vector((1, 0, 0)), 6 + 6 * k)
    for side, out in (('l', -R), ('r', R)):
        aim('upperarm_' + side, F + U * 0.05 + out * (0.45 - 0.3 * k))
        aim('lowerarm_' + side, (F + out * 0.1) if k < 0.5 else (F * 0.7 - out * 0.7 + U * 0.15))
    aim('thigh_l', F * 0.45 - U)                               # a step in
    aim('calf_l', -F * 0.2 - U)
    aim('thigh_r', -F * 0.3 - U)
    aim('calf_r', -F * 0.25 - U)


# name -> (pose function, frames of: chamber, hit, hold end, return to chamber, total); 30 keys per second
OWN_CLIPS = {
    'Kick_Mid': (pose_kick_mid, 7, 12, 15, 21, 30),
    'Kick_High': (pose_kick_high, 7, 12, 15, 21, 30),
    'Kick_Low': (pose_kick_low, 7, 12, 14, 20, 30),
    'Sweep': (pose_sweep, 8, 14, 17, 24, 34),
    'Knee': (pose_knee, 6, 11, 14, 19, 28),
    'Uppercut': (pose_uppercut, 6, 11, 14, 20, 30),
    'Grab': (pose_grab, 6, 11, 16, 22, 30),
}


def build_pose(fn, k, plant='foot_l'):
    for pb in arm.pose.bones:
        pb.matrix_basis = BASE[pb.name]
    refresh()
    anchor = arm.pose.bones[plant].matrix.translation.copy()
    if fn:
        fn(k)
        # the standing foot stays where it was: the whole body moves by the difference
        pelvis = arm.pose.bones['pelvis']
        pelvis.matrix = Matrix.Translation(anchor - arm.pose.bones[plant].matrix.translation) @ pelvis.matrix
        refresh()
    return {pb.name: (pb.location.copy(), pb.rotation_quaternion.copy()) for pb in arm.pose.bones}


for clip, (fn, t_chamber, t_hit, t_hold, t_back, t_end) in OWN_CLIPS.items():
    rest, chamber, hit = build_pose(None, 0), build_pose(fn, 0.0), build_pose(fn, 1.0)
    keys = [(0, rest), (t_chamber, chamber), (t_hit, hit), (t_hold, hit), (t_back, chamber), (t_end, rest)]
    act = bpy.data.actions.new(clip)
    use_action(act)
    last = {}
    for frame30, pose in keys:
        frame = round(frame30 * FPS / 30.0)
        for pb in arm.pose.bones:
            loc, quat = pose[pb.name]
            quat = quat.copy()
            if pb.name in last and last[pb.name].dot(quat) < 0:
                quat.negate()                                  # keep the interpolation on the short way round
            last[pb.name] = quat
            pb.rotation_quaternion = quat
            pb.keyframe_insert('rotation_quaternion', frame=frame)
            if pb.name == 'pelvis':
                pb.location = loc
                pb.keyframe_insert('location', frame=frame)
    use_action(None)
    found.append(clip)
    print('OWN CLIP %s hit at %.2f' % (clip, t_hit / t_end))
for pb in arm.pose.bones:
    pb.matrix_basis = BASE[pb.name]

# ---------------------------------------------------------------- motion capture: real kicks and punches
# CMU mocap (mocap.cs.cmu.edu, glTF conversion by RancidMilk) is on its own skeleton and is recorded as long
# takes of a karateka or a boxer moving across the hall. Both skeletons rest in the same T-pose facing the same way,
# so a bone's world rotation away from its rest pose carries over directly. Each clip is a window around
# the moment of the hit, turned so that the strike goes forward, with the walk across the hall taken out, and
# eased in and out of the idle stance.
# name -> (file, frame of the hit at 24 fps, frames before, frames after, striking limb)
MOCAP_CLIPS = {
    'Mocap_Kick_Front': ('135_04', 76, 14, 16, 'foot'),
    'Mocap_Kick_High': ('135_07', 156, 14, 16, 'foot'),
    'Mocap_Kick_Side': ('135_11', 124, 14, 16, 'foot'),
    'Mocap_Jab': ('14_02', 55, 9, 10, 'lHand'),
    'Mocap_Cross': ('14_02', 764, 9, 10, 'rHand'),
    'Mocap_Body': ('14_02', 896, 10, 10, 'rHand'),
    'Mocap_Hook': ('13_18', 248, 10, 10, 'rHand'),
}
MOCAP_MAP = [('hip', 'pelvis'), ('abdomen', 'spine_01'), ('chest', 'spine_03'), ('neck', 'neck_01'), ('head', 'Head')]
for side_src, side_dst in (('l', 'l'), ('r', 'r')):
    MOCAP_MAP += [(side_src + 'Collar', 'clavicle_' + side_dst), (side_src + 'Shldr', 'upperarm_' + side_dst),
                  (side_src + 'ForeArm', 'lowerarm_' + side_dst), (side_src + 'Hand', 'hand_' + side_dst),
                  (side_src + 'Thigh', 'thigh_' + side_dst), (side_src + 'Shin', 'calf_' + side_dst),
                  (side_src + 'Foot', 'foot_' + side_dst)]
BASE_POSE = {name: (m.to_translation(), m.to_quaternion()) for name, m in BASE.items()}
mocap_done = {}


def write_action(clip, frames):
    """frames: list of {bone: (location, quaternion)} — one key per scene frame."""
    act = bpy.data.actions.new(clip)
    use_action(act)
    last = {}
    for index, pose in enumerate(frames):
        for pb in arm.pose.bones:
            loc, quat = pose[pb.name]
            quat = quat.copy()
            if pb.name in last and last[pb.name].dot(quat) < 0:
                quat.negate()
            last[pb.name] = quat
            pb.rotation_quaternion = quat
            pb.keyframe_insert('rotation_quaternion', frame=index)
            if pb.name == 'pelvis':
                pb.location = loc
                pb.keyframe_insert('location', frame=index)
    use_action(None)


def retarget(clip, file, hit, before, after, striker):
    path = os.path.join(MOCAP_DIR, file + '.glb')
    if not os.path.exists(path):
        print('MOCAP MISSING', path)
        return
    known = set(bpy.context.scene.objects)
    known_actions = set(bpy.data.actions)
    bpy.ops.import_scene.gltf(filepath=path)
    new = set(bpy.context.scene.objects) - known
    src = next(o for o in new if o.type == 'ARMATURE')

    def rot(m):
        return m.to_3x3().normalized()

    src_rest = {a: rot(src.matrix_world @ src.data.bones[a].matrix_local) for a, _ in MOCAP_MAP}
    dst_rest = {b: rot(arm.data.bones[b].matrix_local) for _, b in MOCAP_MAP}
    w = src.matrix_world
    src_leg = ((w @ src.data.bones['rThigh'].head_local) - (w @ src.data.bones['rFoot'].head_local)).length
    dst_leg = (arm.data.bones['thigh_r'].head_local - arm.data.bones['foot_r'].head_local).length
    scale = dst_leg / src_leg
    stand = (w @ src.data.bones['hip'].head_local).z - min((w @ b.tail_local).z for b in src.data.bones)

    start, end = hit - before, hit + after
    count = end - start + 1

    def hip_at(frame):
        scene.frame_set(frame)
        m = src.matrix_world @ src.pose.bones['hip'].matrix
        return m.translation.copy(), rot(m)

    p0, r0 = hip_at(start)
    p1, _ = hip_at(end)
    # the strike must go forward (-Y): turn the take so that, at the hit, the striking limb points away from
    # the hips ('foot' = whichever foot is higher, otherwise the name of the hand bone)
    ph, _ = hip_at(hit)
    ends = [(src.matrix_world @ src.pose.bones[n].matrix).translation.copy()
            for n in (('lFoot', 'rFoot') if striker == 'foot' else (striker,))]
    forward = max(ends, key=lambda v: v.z) - ph
    turn_z = Matrix.Rotation(-math.pi / 2 - math.atan2(forward.y, forward.x), 3, 'Z')

    for pb in arm.pose.bones:
        pb.matrix_basis = BASE[pb.name]
    refresh()
    base_pelvis = arm.pose.bones['pelvis'].matrix.translation.copy()
    base_foot_z = min(arm.pose.bones[n].matrix.translation.z for n in ('foot_l', 'foot_r'))
    floor_z = (w @ src.data.bones['hip'].head_local).z   # hip height is measured from the rest pose origin

    frames = []
    for i in range(count):
        p, _ = hip_at(start + i)
        src_rots = {a: rot(src.matrix_world @ src.pose.bones[a].matrix) for a, _ in MOCAP_MAP}
        t = i / max(count - 1, 1)
        drift = p0 + (p1 - p0) * t                      # the walk across the hall, taken out
        offset = turn_z @ Vector((p.x - drift.x, p.y - drift.y, 0.0)) * scale
        offset.z = (p.z - floor_z - stand) * scale      # how far the hips are below standing height
        for pb in arm.pose.bones:
            pb.matrix_basis = BASE[pb.name]
        refresh()
        for a, b in MOCAP_MAP:
            pb = arm.pose.bones[b]
            world = turn_z @ (src_rots[a] @ src_rest[a].inverted()) @ dst_rest[b]
            m = world.to_4x4()
            m.translation = (base_pelvis + offset) if b == 'pelvis' else pb.matrix.translation.copy()
            pb.matrix = m
            refresh()
        # the legs are not the same length as the performer's: put the standing foot back on the floor
        pelvis = arm.pose.bones['pelvis']
        low = min(arm.pose.bones[n].matrix.translation.z for n in ('foot_l', 'foot_r'))
        pelvis.matrix = Matrix.Translation((0, 0, base_foot_z - low)) @ pelvis.matrix
        refresh()
        # ease in and out of the idle stance
        weight = min(1.0, i / 5.0, (count - 1 - i) / 5.0)
        weight = weight * weight * (3 - 2 * weight)
        pose = {}
        for pb in arm.pose.bones:
            base_loc, base_quat = BASE_POSE[pb.name]
            pose[pb.name] = (base_loc.lerp(pb.location, weight), base_quat.slerp(pb.rotation_quaternion, weight))
        frames.append(pose)
    for o in new:
        bpy.data.objects.remove(o, do_unlink=True)
    for act in set(bpy.data.actions) - known_actions:
        bpy.data.actions.remove(act)
    write_action(clip, frames)
    found.append(clip)
    mocap_done[clip] = before
    print('MOCAP CLIP %s from %s: %d frames, hit at %.2f, scale %.4f, stand %.1f, hips %.1f..%.1f' % (
        clip, file, count, before / max(count - 1, 1), scale, stand, min(p0.z, p1.z), max(p0.z, p1.z)))


if MOCAP_DIR:
    for clip, (file, hit, before, after, striker) in MOCAP_CLIPS.items():
        retarget(clip, file, hit, before, after, striker)
    for pb in arm.pose.bones:
        pb.matrix_basis = BASE[pb.name]

for want in found:
    act = bpy.data.actions[want]
    track = arm.animation_data.nla_tracks.new()
    track.name = want
    strip = track.strips.new(want, int(act.frame_range[0]), act)
    if hasattr(strip, 'action_slot') and getattr(act, 'slots', None):
        strip.action_slot = act.slots[0]

# ---------------------------------------------------------------- clothing masks
mesh = body.data
groups = {g.index: g.name for g in body.vertex_groups}


def region_of(bone, variant):
    b = bone.lower()
    if b.startswith(('foot', 'ball')):
        return 2                                  # shoes
    if b.startswith(('pelvis', 'thigh', 'calf')):
        return 1                                  # trousers
    if b.startswith(('spine', 'clavicle', 'upperarm')):
        return 0                                  # jacket / shirt
    if b.startswith('lowerarm'):
        return 0 if variant != 1 else -1          # variant 1 is short-sleeved
    if b.startswith('neck'):
        return 0 if variant == 2 else -1          # variant 2 has a high collar
    return -1                                     # skin: head, hands, fingers


SIZE = 1024
uv = mesh.uv_layers.active.data
mesh.calc_loop_triangles()
tris = mesh.loop_triangles
tri_loops = np.array([t.loops[:] for t in tris], dtype=np.int64)
tri_verts = np.array([t.vertices[:] for t in tris], dtype=np.int64)
uv_all = np.array([(d.uv[0], d.uv[1]) for d in uv], dtype=np.float64)


def build_mask(variant):
    weights = np.zeros((len(mesh.vertices), 3), dtype=np.float64)
    for v in mesh.vertices:
        total = 0.0
        acc = [0.0, 0.0, 0.0]
        for g in v.groups:
            total += g.weight
            r = region_of(groups.get(g.group, ''), variant)
            if r >= 0:
                acc[r] += g.weight
        if total > 0:
            weights[v.index] = [a / total for a in acc]
    img = np.zeros((SIZE, SIZE, 3), dtype=np.float64)
    hit = np.zeros((SIZE, SIZE), dtype=bool)
    for ti in range(len(tris)):
        p = uv_all[tri_loops[ti]] * SIZE
        w = weights[tri_verts[ti]]
        x0, y0 = np.floor(p.min(axis=0)).astype(int) - 1
        x1, y1 = np.ceil(p.max(axis=0)).astype(int) + 1
        x0, y0, x1, y1 = max(x0, 0), max(y0, 0), min(x1, SIZE - 1), min(y1, SIZE - 1)
        if x1 < x0 or y1 < y0:
            continue
        xs, ys = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        d = (p[1, 1] - p[2, 1]) * (p[0, 0] - p[2, 0]) + (p[2, 0] - p[1, 0]) * (p[0, 1] - p[2, 1])
        if abs(d) < 1e-9:
            continue
        a = ((p[1, 1] - p[2, 1]) * (xs - p[2, 0]) + (p[2, 0] - p[1, 0]) * (ys - p[2, 1])) / d
        b = ((p[2, 1] - p[0, 1]) * (xs - p[2, 0]) + (p[0, 0] - p[2, 0]) * (ys - p[2, 1])) / d
        c = 1.0 - a - b
        inside = (a >= -0.02) & (b >= -0.02) & (c >= -0.02)   # a hair of padding over triangle edges
        if not inside.any():
            continue
        val = a[..., None] * w[0] + b[..., None] * w[1] + c[..., None] * w[2]
        sub = img[y0:y1 + 1, x0:x1 + 1]
        sub[inside] = val[inside]
        hit[y0:y1 + 1, x0:x1 + 1] |= inside
    # crisp garment edges, then grow the painted area a few pixels so UV seams do not show skin
    img = np.clip((img - 0.4) / 0.2, 0.0, 1.0)
    for _ in range(6):
        grown = img.copy()
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            shifted = np.roll(img, (dy, dx), axis=(0, 1))
            shifted_hit = np.roll(hit, (dy, dx), axis=(0, 1))
            take = (~hit) & shifted_hit
            grown[take] = shifted[take]
        new_hit = hit.copy()
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            new_hit |= np.roll(hit, (dy, dx), axis=(0, 1))
        img, hit = grown, new_hit
    return img


def save_png(array_rgb, path):
    h, w, _ = array_rgb.shape
    image = bpy.data.images.new(os.path.basename(path), w, h, alpha=False)
    rgba = np.ones((h, w, 4), dtype=np.float32)
    rgba[..., :3] = array_rgb
    image.pixels.foreach_set(rgba.ravel())
    image.filepath_raw = path
    image.file_format = 'PNG'
    image.save()
    return image


masks = []
for variant in range(3):
    m = build_mask(variant)
    masks.append(m)
    save_png(m, os.path.join(OUT, '%s_Mask%d.png' % (NAME, variant)))
    print('MASK', variant, 'coverage jacket/trousers/shoes: %.3f %.3f %.3f' % tuple(m.reshape(-1, 3).mean(axis=0)))

# ---------------------------------------------------------------- export for Unreal
bpy.ops.object.select_all(action='DESELECT')
for obj in [arm] + meshes:
    obj.select_set(True)
bpy.context.view_layer.objects.active = arm
bpy.ops.export_scene.gltf(
    filepath=os.path.join(OUT, NAME + '.glb'), export_format='GLB', use_selection=True,
    export_animations=True, export_animation_mode='NLA_TRACKS', export_skins=True, export_yup=True)
print('EXPORTED', os.path.join(OUT, NAME + '.glb'))

# ---------------------------------------------------------------- preview render (tracksuit, blue and white)
try:
    mat = next(m for m in body.data.materials if m and 'Superhero' in m.name)
    tex_node = next(n for n in mat.node_tree.nodes if n.type == 'TEX_IMAGE' and n.image and 'Normal' not in n.image.name and 'Rough' not in n.image.name)
    src = tex_node.image
    w, h = src.size
    pix = np.empty(w * h * 4, dtype=np.float32)
    src.pixels.foreach_get(pix)
    base = pix.reshape(h, w, 4)[..., :3]
    mk = masks[0]
    if mk.shape[0] != h:
        idx = (np.arange(h) * mk.shape[0] // h)
        mk = mk[idx][:, (np.arange(w) * mk.shape[1] // w)]
    lum = base.mean(axis=2, keepdims=True) / max(base.mean(), 1e-3)
    out = base.copy()
    for ch, colour in enumerate(((0.05, 0.16, 0.6), (0.05, 0.16, 0.6), (0.9, 0.9, 0.9))):
        a = mk[..., ch:ch + 1]
        out = out * (1 - a) + np.array(colour) * np.clip(lum, 0.5, 1.4) * a
    tex_node.image = save_png(np.clip(out, 0, 1), os.path.join(OUT, NAME + '_PreviewTexture.png'))

    arm.animation_data.action = bpy.data.actions.get(os.environ.get('PREVIEW_CLIP', 'Punch_Jab'))
    if hasattr(arm.animation_data, 'action_slot') and arm.animation_data.action and getattr(arm.animation_data.action, 'slots', None):
        arm.animation_data.action_slot = arm.animation_data.action.slots[0]
    for t in arm.animation_data.nla_tracks:
        t.mute = True
    scene = bpy.context.scene
    scene.frame_set(int(os.environ.get('PREVIEW_FRAME', '8')))
    cam_data = bpy.data.cameras.new('Cam')
    cam = bpy.data.objects.new('Cam', cam_data)
    scene.collection.objects.link(cam)
    cam.location = (2.6, -3.4, 1.15)
    cam.rotation_euler = (math.radians(86), 0, math.radians(37))
    scene.camera = cam
    sun = bpy.data.objects.new('Sun', bpy.data.lights.new('Sun', 'SUN'))
    sun.data.energy = 3.0
    sun.rotation_euler = (math.radians(50), 0, math.radians(30))
    scene.collection.objects.link(sun)
    scene.render.engine = 'BLENDER_WORKBENCH'
    scene.display.shading.light = 'STUDIO'
    scene.display.shading.color_type = 'TEXTURE'
    scene.render.resolution_x, scene.render.resolution_y = 720, 900
    scene.render.filepath = os.path.join(OUT, NAME + '_Preview.png')
    bpy.ops.render.render(write_still=True)
    print('PREVIEW', scene.render.filepath)
    # contact sheet of the own clips at the moment of the hit, from the side
    cam.location = (4.2, -0.3, 1.0)
    cam.rotation_euler = (math.radians(90), 0, math.radians(90))
    scene.render.resolution_x, scene.render.resolution_y = 560, 640
    for clip, spec in OWN_CLIPS.items():
        use_action(bpy.data.actions[clip])
        scene.frame_set(round(spec[2] * FPS / 30.0))
        scene.render.filepath = os.path.join(OUT, 'own', '%s_%s.png' % (NAME, clip))
        bpy.ops.render.render(write_still=True)
    # motion capture clips: five frames each, the middle one is the hit
    scene.render.resolution_x, scene.render.resolution_y = 420, 480
    for clip, hit_index in mocap_done.items():
        use_action(bpy.data.actions[clip])
        steps = (-9, -4, 0, 5, 10) if hit_index > 11 else (-4, -2, 0, 2, 5)   # punches are quicker than kicks
        for n, frame in enumerate(hit_index + d for d in steps):
            scene.frame_set(frame)
            scene.render.filepath = os.path.join(OUT, 'own', '%s_%s_%d.png' % (NAME, clip, n))
            bpy.ops.render.render(write_still=True)
except Exception as e:
    print('PREVIEW FAILED', repr(e))
