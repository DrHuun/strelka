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


# ---------------------------------------------------------------- fighting stance
# Everything a fighter does starts and ends here, not in the library's casual idle: left foot forward, knees
# bent, body turned a little away, fists up. The feet are held on the floor by a two-bone leg solver, so a
# strike does not make them jump.
Z = Vector((0, 0, 1))
X = Vector((1, 0, 0))
IDLE_BASE = dict(BASE)


def world_pos(name):
    return arm.pose.bones[name].matrix.translation.copy()


def aim_at(bone, child, direction):
    """Point the line from a bone to its child along a world direction."""
    pb = arm.pose.bones[bone]
    m = pb.matrix.copy()
    current = (arm.pose.bones[child].matrix.translation - m.translation).normalized()
    q = current.rotation_difference(Vector(direction).normalized())
    head = Matrix.Translation(m.translation)
    pb.matrix = head @ q.to_matrix().to_4x4() @ head.inverted() @ m
    refresh()


def set_rot(bone, rot3):
    pb = arm.pose.bones[bone]
    m = rot3.to_4x4()
    m.translation = pb.matrix.translation.copy()
    pb.matrix = m
    refresh()


def pelvis_move(delta):
    pelvis = arm.pose.bones['pelvis']
    pelvis.matrix = Matrix.Translation(delta) @ pelvis.matrix
    refresh()


def snapshot():
    return {pb.name: (pb.location.copy(), pb.rotation_quaternion.copy()) for pb in arm.pose.bones}


_rb = arm.data.bones
LEG = {side: ((_rb['calf_' + side].head_local - _rb['thigh_' + side].head_local).length,
              (_rb['foot_' + side].head_local - _rb['calf_' + side].head_local).length) for side in 'lr'}


def leg_ik(side, ankle, foot_rot=None, pole=None):
    """Bend the leg so that the ankle is at the given point; the knee goes towards the pole direction."""
    a, b = LEG[side]
    hip = world_pos('thigh_' + side)
    v = Vector(ankle) - hip
    d = min(max(v.length, 1e-4), (a + b) * 0.999)
    n = v.normalized()
    x = (a * a - b * b + d * d) / (2 * d)
    h = math.sqrt(max(a * a - x * x, 0.0))
    pole = Vector(pole if pole is not None else F)
    pole = pole - n * pole.dot(n)
    pole.normalize()
    knee = hip + n * x + pole * h
    aim_at('thigh_' + side, 'calf_' + side, knee - hip)
    aim_at('calf_' + side, 'foot_' + side, hip + n * d - world_pos('calf_' + side))
    if foot_rot is not None:
        set_rot('foot_' + side, foot_rot)


def reach_feet(sides, targets):
    """Lower the hips until the given feet can reach their targets."""
    for _ in range(40):
        if all((targets[side] - world_pos('thigh_' + side)).length <= sum(LEG[side]) * 0.985 for side in sides):
            break
        pelvis_move(Vector((0, 0, -0.01)))


for pb in arm.pose.bones:
    pb.matrix_basis = IDLE_BASE[pb.name]
refresh()
# fists: every finger joint is bent the way that brings the fingertip closest to the wrist
for side in 'lr':
    wrist = world_pos('hand_' + side)
    for finger in ('index', 'middle', 'ring', 'pinky', 'thumb'):
        tip = '%s_04_leaf_%s' % (finger, side)
        for joint, angle in (('01', 62), ('02', 80), ('03', 60)):
            pb = arm.pose.bones.get('%s_%s_%s' % (finger, joint, side))
            if not pb or tip not in arm.pose.bones:
                continue
            if finger == 'thumb':
                angle *= 0.45
            start = pb.rotation_quaternion.copy()
            best, best_q = 1e9, start
            for axis in ('X', 'Z'):
                for sign in (1, -1):
                    q = start @ Matrix.Rotation(math.radians(angle * sign), 3, axis).to_quaternion()
                    pb.rotation_quaternion = q
                    refresh()
                    d = (world_pos(tip) - wrist).length
                    if d < best:
                        best, best_q = d, q
            pb.rotation_quaternion = best_q
            refresh()
IDLE_BASE = {pb.name: pb.matrix_basis.copy() for pb in arm.pose.bones}
IDLE_PELVIS = world_pos('pelvis')
_ank0 = {side: world_pos('foot_' + side) for side in 'lr'}
_foot0 = {side: arm.pose.bones['foot_' + side].matrix.to_3x3().normalized() for side in 'lr'}
STANCE_YAW = -30.0                                             # the chest turns to the right: left side leads
STANCE_ANK = {'l': _ank0['l'] + F * 0.11, 'r': _ank0['r'] - F * 0.13 + R * 0.05}
STANCE_FOOT = {'l': _foot0['l'], 'r': Matrix.Rotation(math.radians(-40), 3, 'Z') @ _foot0['r']}
POLE = {'l': F - R * 0.15, 'r': F + R * 0.7}
NO_STEP = {'l': Vector((0, 0, 0)), 'r': Vector((0, 0, 0))}


def stance_arms():
    aim('upperarm_l', -U * 0.9 + F * 0.42 - R * 0.2)          # the lead fist is out in front of the chin
    aim('lowerarm_l', U * 0.95 + F * 0.42 + R * 0.15)
    aim('upperarm_r', -U + F * 0.25 + R * 0.3)                  # the rear fist is by the cheek
    aim('lowerarm_r', U + F * 0.4 - R * 0.35)


def stance_pose(drop=0.0, shift=None, yaw=0.0, lean=0.0, head=0.0, arms=None, feet=None):
    """The stance with variations: hips lower by `drop`, moved by `shift`, body turned and leaning, feet moved."""
    for pb in arm.pose.bones:
        pb.matrix_basis = IDLE_BASE[pb.name]
    refresh()
    turn('pelvis', Z, STANCE_YAW + yaw)
    pelvis_move(Vector((0, 0, -0.07 - drop)) - F * 0.02 + (shift if shift is not None else Vector((0, 0, 0))))
    turn('spine_01', X, 9 + lean)
    turn('neck_01', Z, -(STANCE_YAW + yaw) * 0.8)              # the eyes stay on the opponent
    if head:
        turn('neck_01', X, head)
    (arms or stance_arms)()
    feet = feet or NO_STEP
    targets = {side: STANCE_ANK[side] + feet[side] for side in 'lr'}
    reach_feet('lr', targets)
    for side in 'lr':
        leg_ik(side, targets[side], STANCE_FOOT[side], POLE[side])
    return snapshot()


STANCE = stance_pose()
STANCE_PELVIS = world_pos('pelvis')
BASE = {pb.name: pb.matrix_basis.copy() for pb in arm.pose.bones}   # from here on the base pose is the stance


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
        if plant == 'foot_l':
            # and it stays flat on the floor, exactly where the stance has it
            reach_feet('l', STANCE_ANK)
            leg_ik('l', STANCE_ANK['l'], STANCE_FOOT['l'], POLE['l'])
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
    'Mocap_Cross': ('14_02', 764, 9, 8, 'rHand'),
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
    # a kick stands on one foot, a punch on both: those feet stay where the stance has them
    if striker == 'foot':
        locked = 'r' if ends[0].z > ends[1].z else 'l'
    else:
        locked = 'lr'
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
        # where the hips are relative to the standing feet: that, not the walk across the hall, is kept
        src_feet = [(src.matrix_world @ src.pose.bones[side + 'Foot'].matrix).translation for side in locked]
        src_mid = sum(src_feet, Vector((0, 0, 0))) / len(src_feet)
        dst_mid = sum((STANCE_ANK[side] for side in locked), Vector((0, 0, 0))) / len(locked)
        offset = turn_z @ Vector((p.x - src_mid.x, p.y - src_mid.y, 0.0)) * scale
        hips = Vector((dst_mid.x + offset.x, dst_mid.y + offset.y, IDLE_PELVIS.z + (p.z - floor_z - stand) * scale))
        hips.z = max(hips.z, STANCE_PELVIS.z - 0.10)    # the performer's deep squat between strikes is not ours
        for pb in arm.pose.bones:
            pb.matrix_basis = BASE[pb.name]
        refresh()
        for a, b in MOCAP_MAP:
            pb = arm.pose.bones[b]
            world = turn_z @ (src_rots[a] @ src_rest[a].inverted()) @ dst_rest[b]
            m = world.to_4x4()
            m.translation = hips if b == 'pelvis' else pb.matrix.translation.copy()
            pb.matrix = m
            refresh()
        reach_feet(locked, STANCE_ANK)
        for side in locked:
            leg_ik(side, STANCE_ANK[side], STANCE_FOOT[side], POLE[side])
        if len(locked) == 1:
            # the kicking leg must not go through the floor on the way up and down
            free = 'l' if locked == 'r' else 'r'
            low = world_pos('foot_' + free).z - base_foot_z
            if low < 0:
                ank = world_pos('foot_' + free)
                ank.z = base_foot_z
                leg_ik(free, ank, None, POLE[free])
        # ease in and out of the idle stance
        weight = min(1.0, i / 5.0, (count - 1 - i) / 8.0)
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


# ---------------------------------------------------------------- stance clips: idle, steps, block, crouch, hits
def blend(p, q, w):
    out = {}
    for name in p:
        a, b = p[name][1], q[name][1].copy()
        if a.dot(b) < 0:
            b.negate()
        out[name] = (p[name][0].lerp(q[name][0], w), a.slerp(b, w))
    return out


def tween(keys):
    """keys: [(frame, pose)] -> one pose per frame, eased between the keys."""
    frames = []
    for (f0, p0), (f1, p1) in zip(keys, keys[1:]):
        for f in range(f0, f1):
            w = (f - f0) / (f1 - f0)
            frames.append(blend(p0, p1, w * w * (3 - 2 * w)))
    frames.append(keys[-1][1])
    return frames


def arms_block():
    for side, out in (('l', -R), ('r', R)):                    # forearms upright in front of the face
        aim('upperarm_' + side, -U * 0.35 + F * 0.9 + out * 0.05)
        aim('lowerarm_' + side, U - F * 0.12 - out * 0.22)


def arms_hit_high():
    for side, out in (('l', -R), ('r', R)):                    # the guard is knocked open
        aim('upperarm_' + side, -U * 0.9 + F * 0.15 + out * 0.6)
        aim('lowerarm_' + side, U * 0.4 + F * 0.7 + out * 0.5)


def arms_hit_mid():
    for side, out in (('l', -R), ('r', R)):                    # the arms close over the stomach
        aim('upperarm_' + side, -U + F * 0.2 + out * 0.2)
        aim('lowerarm_' + side, F * 0.7 - U * 0.1 - out * 0.8)


def step_pose(t):
    """An in-place shuffle forward: the foot on the floor slides back, the other one is carried forward."""
    feet = {}
    for side, phase in (('l', 0.0), ('r', 0.5)):
        u = (t + phase) % 1.0
        along = 0.07 * math.cos(2 * math.pi * u)
        lift = 0.05 * max(0.0, math.sin(2 * math.pi * (u - 0.5)))
        feet[side] = F * along + U * lift
    return stance_pose(drop=0.012 * math.cos(4 * math.pi * t), feet=feet)


STANCE_CLIPS = {}
count = 36
STANCE_CLIPS['Stance_Loop'] = [stance_pose(drop=0.012 * (0.5 - 0.5 * math.cos(2 * math.pi * i / (count - 1))),
                                           lean=1.5 * math.sin(2 * math.pi * i / (count - 1))) for i in range(count)]
count = 17
STANCE_CLIPS['Stance_Step'] = [step_pose(i / (count - 1)) for i in range(count)]


def side_pose(t):
    """An in-place step to the fighter's right: the same shuffle, across instead of along."""
    feet = {}
    for side, phase in (('r', 0.0), ('l', 0.5)):
        u = (t + phase) % 1.0
        feet[side] = R * 0.07 * math.cos(2 * math.pi * u) + U * 0.05 * max(0.0, math.sin(2 * math.pi * (u - 0.5)))
    return stance_pose(drop=0.03 + 0.012 * math.cos(4 * math.pi * t), feet=feet)


STANCE_CLIPS['Stance_Side'] = [side_pose(i / (count - 1)) for i in range(count)]
# the dash and the backdash: one long gliding step, played once over the dash
dash = stance_pose(drop=0.10, shift=F * 0.10, lean=20, feet={'l': F * 0.22 + U * 0.05, 'r': U * 0.02})
dash_end = stance_pose(drop=0.08, shift=F * 0.04, lean=12, feet={'l': F * 0.06, 'r': F * 0.10 + U * 0.06})
STANCE_CLIPS['Stance_Dash'] = tween([(0, STANCE), (2, dash), (4, dash), (6, dash_end), (8, STANCE)])
hop = stance_pose(drop=0.02, shift=-F * 0.10, lean=-10, feet={'l': -F * 0.02 + U * 0.07, 'r': -F * 0.20 + U * 0.04})
hop_end = stance_pose(drop=0.12, shift=-F * 0.05, lean=6, feet={'l': -F * 0.12 + U * 0.05, 'r': -F * 0.06})
STANCE_CLIPS['Stance_Backdash'] = tween([(0, STANCE), (2, hop), (4, hop), (7, hop_end), (10, STANCE)])
block = stance_pose(drop=0.06, shift=-F * 0.09, lean=-12, head=16, yaw=-8, arms=arms_block)
STANCE_CLIPS['Stance_Block'] = tween([(0, STANCE), (2, block), (10, block)])
CROUCH_FEET = {'l': -F * 0.03, 'r': F * 0.12}
crouch = stance_pose(drop=0.30, lean=22, head=-14, feet=CROUCH_FEET)
STANCE_CLIPS['Stance_Crouch'] = [stance_pose(drop=0.30 + 0.008 * (0.5 - 0.5 * math.cos(2 * math.pi * i / 23)), lean=22, head=-14, feet=CROUCH_FEET)
                                 for i in range(24)]
crouch_block = stance_pose(drop=0.30, lean=16, head=0, arms=arms_block, feet=CROUCH_FEET)
STANCE_CLIPS['Stance_CrouchBlock'] = tween([(0, crouch), (2, crouch_block), (10, crouch_block)])
hit_high = stance_pose(shift=-F * 0.12, lean=-36, head=-38, yaw=14, arms=arms_hit_high)
hit_high_out = stance_pose(shift=-F * 0.05, lean=-12, head=-10, yaw=6)
STANCE_CLIPS['Stance_HitHigh'] = tween([(0, STANCE), (1, hit_high), (5, hit_high), (10, hit_high_out), (16, STANCE)])
hit_mid = stance_pose(drop=0.10, shift=-F * 0.16, lean=38, head=20, arms=arms_hit_mid)
hit_mid_out = stance_pose(drop=0.04, shift=-F * 0.07, lean=14, head=8)
STANCE_CLIPS['Stance_HitMid'] = tween([(0, STANCE), (1, hit_mid), (6, hit_mid), (11, hit_mid_out), (17, STANCE)])
hit_low = stance_pose(drop=0.10, shift=-F * 0.02, lean=16, head=6, feet={'l': -F * 0.16 + U * 0.07, 'r': Vector((0, 0, 0))})
STANCE_CLIPS['Stance_HitLow'] = tween([(0, STANCE), (2, hit_low), (5, hit_low), (14, STANCE)])

# the uppercut: a dip on bent knees with the fist low, then the whole body drives it up to chin height
def arms_upper_dip():
    stance_arms()
    aim('upperarm_r', -U - F * 0.25 + R * 0.25)
    aim('lowerarm_r', F * 0.85 - U * 0.45)


def arms_upper_hit():
    stance_arms()
    aim('upperarm_r', F * 0.85 + U * 0.2 + R * 0.1)
    aim('lowerarm_r', U + F * 0.25 - R * 0.15)
    aim('upperarm_l', -U - F * 0.1 - R * 0.3)                   # the other fist is pulled back to the ribs
    aim('lowerarm_l', U * 0.5 + F * 0.8)


upper_dip = stance_pose(drop=0.16, yaw=-22, lean=16, head=-6, arms=arms_upper_dip)
upper_hit = stance_pose(drop=-0.06, yaw=48, lean=-12, head=4, shift=F * 0.06, arms=arms_upper_hit)
STANCE_CLIPS['Uppercut'] = tween([(0, STANCE), (5, upper_dip), (9, upper_hit), (12, upper_hit), (22, STANCE)])


# ---- in the air. The game lays a launched fighter along a horizontal capsule 25 cm above its point, feet
# towards the opponent. The pose depends on how fast the body is going up or down: thrown up, it arches and
# the limbs trail below; at the top it is loose; coming down it folds, hips first.
def air_body(pitch, height, spine, neck, thigh_l, thigh_r, calf_l, calf_r, arms):
    for pb in arm.pose.bones:
        pb.matrix_basis = IDLE_BASE[pb.name]
    refresh()
    turn('pelvis', X, -pitch)                                   # 90: flat on the back, head away from the opponent
    here = world_pos('pelvis')
    pelvis_move(Vector((-here.x, 0.07 * (pitch / 90.0) - here.y, height - here.z)))
    turn('spine_01', X, spine)
    turn('neck_01', X, neck)
    turn('thigh_l', X, thigh_l)
    turn('thigh_r', X, thigh_r)
    turn('calf_l', X, calf_l)
    turn('calf_r', X, calf_r)
    arms()
    return snapshot()


def arms_air_up():                                              # thrown up: the arms hang back past the head
    aim('upperarm_l', -F * 0.8 - U * 0.5 - R * 0.5)
    aim('lowerarm_l', -F - U * 0.6 - R * 0.2)
    aim('upperarm_r', -F * 0.5 - U * 0.6 + R * 0.7)
    aim('lowerarm_r', -F * 0.9 - U * 0.3 + R * 0.4)


def arms_air_top():                                             # at the top: spread out, loose
    aim('upperarm_l', -R + U * 0.15 - F * 0.2)
    aim('lowerarm_l', -R * 0.7 + U * 0.5 + F * 0.3)
    aim('upperarm_r', R * 0.9 - F * 0.4 + U * 0.1)
    aim('lowerarm_r', R * 0.6 + U * 0.6 - F * 0.1)


def arms_air_down():                                            # falling: the arms are left above the body
    aim('upperarm_l', U + F * 0.4 - R * 0.5)
    aim('lowerarm_l', U * 0.8 + F * 0.7 - R * 0.2)
    aim('upperarm_r', U * 0.8 + F * 0.2 + R * 0.7)
    aim('lowerarm_r', U + F * 0.5 + R * 0.3)


air_up = air_body(90, 0.30, -28, -22, 22, 32, 38, 18, arms_air_up)
air_top = air_body(90, 0.25, 6, 8, -16, 4, 42, 14, arms_air_top)
air_down = air_body(90, 0.20, 30, 18, -42, -30, 26, 44, arms_air_down)
STANCE_CLIPS['Air_Arc'] = tween([(0, air_up), (10, air_top), (20, air_down)])
# the launch itself: the head snaps back while still upright, then the body goes over onto its back
launch_0 = stance_pose(drop=-0.06, shift=-F * 0.06, lean=-30, head=-36, yaw=10, arms=arms_hit_high)
launch_1 = air_body(50, 0.55, -24, -26, 16, 30, 30, 14, arms_air_up)
STANCE_CLIPS['Air_Launch'] = tween([(0, launch_0), (5, launch_1), (10, air_up)])

# ---- landing: from the folded fall, a flat slap on the floor, a small bounce, and then exactly the first frame of
# the library's get-up clip, so that getting up starts without a jump
lay = bpy.data.actions.get('LayToIdle')
if lay:
    use_action(lay)
    scene.frame_set(int(lay.frame_range[0]))
    refresh()
    lay_0 = snapshot()
    chest = arm.pose.bones['spine_03'].matrix.to_3x3() @ arm.data.bones['spine_03'].matrix_local.to_3x3().inverted() @ F
    print('LAY face up %.2f pelvis %s' % (chest.z, tuple(round(c, 2) for c in world_pos('pelvis'))))
    use_action(None)
    slap = air_body(90, 0.11, 0, 6, -4, 2, 8, 4, arms_air_top)
    bounce = air_body(90, 0.17, 8, 12, -14, -6, 24, 12, arms_air_top)
    if chest.z > 0.3:
        STANCE_CLIPS['Down_Land'] = tween([(0, air_down), (2, slap), (5, bounce), (8, slap), (12, lay_0)])
    else:
        STANCE_CLIPS['Down_Land'] = tween([(0, air_down), (2, slap), (5, bounce), (8, slap)])


# ---- the throw, 20 game frames for both: the thrower clinches, turns and pulls down; the thrown one is bent over
def arms_clinch():
    for side, out in (('l', -R), ('r', R)):
        aim('upperarm_' + side, F + U * 0.15 + out * 0.2)
        aim('lowerarm_' + side, F * 0.7 - out * 0.6 + U * 0.25)


def arms_pull_down():
    aim('upperarm_l', F * 0.5 - U * 0.8 - R * 0.2)
    aim('lowerarm_l', F * 0.6 - U * 0.7 + R * 0.4)
    aim('upperarm_r', F * 0.7 - U * 0.5 + R * 0.1)
    aim('lowerarm_r', F * 0.3 - U - R * 0.3)


def arms_pinned():
    for side, out in (('l', -R), ('r', R)):
        aim('upperarm_' + side, -U + out * 0.35 - F * 0.1)
        aim('lowerarm_' + side, -U * 0.7 + F * 0.5 + out * 0.3)


def arms_dangle():
    for side, out in (('l', -R), ('r', R)):
        aim('upperarm_' + side, -U + F * 0.5 + out * 0.3)
        aim('lowerarm_' + side, -U + F * 0.2 + out * 0.1)


clinch = stance_pose(shift=F * 0.10, lean=8, arms=arms_clinch)
wrench = stance_pose(drop=0.12, shift=F * 0.04, yaw=65, lean=30, head=-8, arms=arms_pull_down)
STANCE_CLIPS['Throw_Hold'] = tween([(0, clinch), (4, clinch), (10, wrench)])
caught = stance_pose(shift=F * 0.04, lean=10, head=14, yaw=8, arms=arms_pinned)
bent = stance_pose(drop=0.22, shift=F * 0.16, lean=66, head=24, yaw=-25, arms=arms_dangle)
STANCE_CLIPS['Thrown'] = tween([(0, caught), (4, caught), (10, bent)])
# the second throw: a shove off the clinch; the thrown one goes over backwards
def arms_shove():
    for side, out in (('l', -R), ('r', R)):
        aim('upperarm_' + side, F + U * 0.1 + out * 0.15)
        aim('lowerarm_' + side, F + U * 0.05 - out * 0.05)


load = stance_pose(drop=0.15, shift=-F * 0.09, lean=-4, yaw=-12, arms=arms_clinch)
shove = stance_pose(drop=0.06, shift=F * 0.24, lean=34, head=-18, yaw=14, arms=arms_shove, feet={'l': F * 0.16, 'r': Vector((0, 0, 0))})
STANCE_CLIPS['Throw_Hold2'] = tween([(0, clinch), (3, clinch), (6, load), (10, shove)])
tipped = stance_pose(drop=0.10, shift=-F * 0.20, lean=-46, head=-24, yaw=10, arms=arms_hit_high,
                     feet={'l': U * 0.10 - F * 0.05, 'r': Vector((0, 0, 0))})
STANCE_CLIPS['Thrown2'] = tween([(0, caught), (6, caught), (10, tipped)])
STANCE_CLIPS['Throw_End2'] = tween([(0, shove), (4, shove), (13, STANCE)])
follow = stance_pose(drop=0.05, yaw=30, lean=14)
STANCE_CLIPS['Throw_End'] = tween([(0, wrench), (4, wrench), (9, follow), (13, STANCE)])

for clip, frames in STANCE_CLIPS.items():
    write_action(clip, frames)
    found.append(clip)
    print('STANCE CLIP %s: %d frames' % (clip, len(frames)))
for pb in arm.pose.bones:
    pb.matrix_basis = BASE[pb.name]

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
    scene.render.resolution_x, scene.render.resolution_y = 420, 480
    for clip, frames in STANCE_CLIPS.items():
        use_action(bpy.data.actions[clip])
        last = len(frames) - 1
        for n in range(5):
            scene.frame_set(round(last * n / 4))
            scene.render.filepath = os.path.join(OUT, 'own', '%s_%s_%d.png' % (NAME, clip, n))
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
