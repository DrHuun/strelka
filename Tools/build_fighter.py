# Blender (5.x) script: turns a Quaternius CC0 base character plus the Universal Animation Library
# into one GLB for Unreal, and paints clothing masks from the skeleton weights.
#
#   blender -b -P build_fighter.py -- <character.gltf> <UAL1.glb> <UAL2.glb> <out_dir> <Name>
#
# Output: <out_dir>/<Name>.glb (mesh + skeleton + fight clips), <Name>_Mask<N>.png (R jacket, G trousers,
# B shoes), <Name>_Preview.png (a quick render to check the clothing without opening Unreal).
import bpy, os, sys, math
import numpy as np

argv = sys.argv[sys.argv.index('--') + 1:]
CHAR, UAL1, UAL2, OUT, NAME = argv[:5]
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
meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
body = max(meshes, key=lambda o: len(o.data.vertices))
print('BODY', body.name, 'verts', len(body.data.vertices), 'meshes', [m.name for m in meshes])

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
    track = arm.animation_data.nla_tracks.new()
    track.name = want
    strip = track.strips.new(want, int(act.frame_range[0]), act)
    if hasattr(strip, 'action_slot') and getattr(act, 'slots', None):
        strip.action_slot = act.slots[0]
    found.append(want)
print('CLIPS', len(found), found)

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

    arm.animation_data.action = bpy.data.actions.get('Punch_Jab')
    if hasattr(arm.animation_data, 'action_slot') and arm.animation_data.action and getattr(arm.animation_data.action, 'slots', None):
        arm.animation_data.action_slot = arm.animation_data.action.slots[0]
    for t in arm.animation_data.nla_tracks:
        t.mute = True
    scene = bpy.context.scene
    scene.frame_set(8)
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
except Exception as e:
    print('PREVIEW FAILED', repr(e))
