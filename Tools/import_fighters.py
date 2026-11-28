# Unreal Python (runs headless): imports the fighters built by build_fighter.py and creates the clothing material.
#
#   UnrealEditor-Cmd.exe Strelka.uproject -run=pythonscript -script="Tools/import_fighters.py" -unattended -nullrhi
#
# Result in /Game/Fighters: <Name>/ (skeletal mesh, skeleton, clips, textures), M_FighterCloth,
# MI_<Name>_Cloth, T_<Name>_Mask0..2.
import os
import unreal

PROJECT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
BUILT = os.path.join(PROJECT, 'Downloads', 'built')
TEX_SRC = os.path.join(PROJECT, 'Downloads', 'x_Universal_Base_CharactersStandard', 'Universal Base Characters[Standard]',
                       'Base Characters', 'Textures')
ROOT = '/Game/Fighters'
SKINS = {'Male': 'T_Superhero_Male_Ligh.png', 'Female': 'T_Superhero_Female_Light_BaseColor.png'}

tools = unreal.AssetToolsHelpers.get_asset_tools()
lib = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary


def import_file(path, dest, name=None):
    task = unreal.AssetImportTask()
    task.filename = path
    task.destination_path = dest
    if name:
        task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    tools.import_asset_tasks([task])
    paths = list(task.imported_object_paths)
    unreal.log('IMPORTED %s -> %d assets' % (os.path.basename(path), len(paths)))
    return paths


def load_texture(path, dest, name, srgb):
    paths = import_file(path, dest, name)
    tex = unreal.load_asset(paths[0]) if paths else None
    if tex:
        tex.set_editor_property('srgb', srgb)
        if not srgb:
            # clothing masks: linear data, stored with the Masks compression the material sampler expects
            tex.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_MASKS)
        lib.save_loaded_asset(tex)
    return tex


# ---------------------------------------------------------------- fighters: meshes, clips, textures
registry = unreal.AssetRegistryHelpers.get_asset_registry()
fighters = {}
for name in ('Male', 'Female'):
    glb = os.path.join(BUILT, name + '.glb')
    if not os.path.exists(glb):
        unreal.log_warning('no ' + glb)
        continue
    dest = '%s/%s' % (ROOT, name)
    import_file(glb, dest)
    masks = [load_texture(os.path.join(BUILT, '%s_Mask%d.png' % (name, i)), ROOT, 'T_%s_Mask%d' % (name, i), False) for i in range(3)]
    skin_tex = load_texture(os.path.join(TEX_SRC, SKINS[name]), ROOT, 'T_%s_Skin' % name, True)
    normal_tex = None
    for data in registry.get_assets_by_path(dest, recursive=True):
        asset_name = str(data.asset_name)
        cls = str(data.asset_class_path.asset_name)
        unreal.log('ASSET %s %s %s' % (name, cls, data.package_name))
        if cls == 'Texture2D' and 'Superhero' in asset_name and 'Normal' in asset_name:
            normal_tex = data.get_asset()
    fighters[name] = (skin_tex, masks, normal_tex)

# ---------------------------------------------------------------- clothing material
# Texture parameters need default textures or the material does not compile, so it is built after the import.
default_skin, default_masks, default_normal = fighters['Male']
MAT_PATH = ROOT + '/M_FighterCloth'
for stale in (MAT_PATH, ROOT + '/MI_Male_Cloth', ROOT + '/MI_Female_Cloth'):
    if lib.does_asset_exist(stale):
        lib.delete_asset(stale)
mat = tools.create_asset('M_FighterCloth', ROOT, unreal.Material, unreal.MaterialFactoryNew())
mel.set_material_usage(mat, unreal.MaterialUsage.MATUSAGE_SKELETAL_MESH)   # fighters are skeletal meshes


def expr(cls, x, y):
    return mel.create_material_expression(mat, cls, x, y)


skin = expr(unreal.MaterialExpressionTextureSampleParameter2D, -900, -200)
skin.set_editor_property('parameter_name', 'Skin')
skin.set_editor_property('texture', default_skin)
mask = expr(unreal.MaterialExpressionTextureSampleParameter2D, -900, 100)
mask.set_editor_property('parameter_name', 'Mask')
mask.set_editor_property('texture', default_masks[0])
mask.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
normal = expr(unreal.MaterialExpressionTextureSampleParameter2D, -900, 400)
normal.set_editor_property('parameter_name', 'Normal')
normal.set_editor_property('texture', default_normal)
normal.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)

colours = {}
for i, (pname, default) in enumerate((('Jacket', (0.05, 0.16, 0.6)), ('Trousers', (0.05, 0.16, 0.6)), ('Shoes', (0.85, 0.85, 0.85)))):
    node = expr(unreal.MaterialExpressionVectorParameter, -900, 650 + i * 200)
    node.set_editor_property('parameter_name', pname)
    node.set_editor_property('default_value', unreal.LinearColor(default[0], default[1], default[2], 1.0))
    colours[pname] = node

# skin -> jacket (mask R) -> trousers (mask G) -> shoes (mask B)
prev, prev_out = skin, 'RGB'
for i, (pname, channel) in enumerate((('Jacket', 'R'), ('Trousers', 'G'), ('Shoes', 'B'))):
    lerp = expr(unreal.MaterialExpressionLinearInterpolate, -450 + i * 180, -100 + i * 120)
    ok = mel.connect_material_expressions(prev, prev_out, lerp, 'A')
    ok = mel.connect_material_expressions(colours[pname], '', lerp, 'B') and ok
    ok = mel.connect_material_expressions(mask, channel, lerp, 'Alpha') and ok
    unreal.log('LERP %s connected: %s' % (pname, ok))
    prev, prev_out = lerp, ''
mel.connect_material_property(prev, '', unreal.MaterialProperty.MP_BASE_COLOR)
mel.connect_material_property(normal, 'RGB', unreal.MaterialProperty.MP_NORMAL)

# cloth is matte, skin a little glossier
rough_cloth = expr(unreal.MaterialExpressionConstant, -450, 500)
rough_cloth.set_editor_property('r', 0.85)
rough_skin = expr(unreal.MaterialExpressionConstant, -450, 600)
rough_skin.set_editor_property('r', 0.55)
cover = expr(unreal.MaterialExpressionAdd, -650, 300)
mel.connect_material_expressions(mask, 'R', cover, 'A')
mel.connect_material_expressions(mask, 'G', cover, 'B')
rough = expr(unreal.MaterialExpressionLinearInterpolate, -250, 520)
mel.connect_material_expressions(rough_skin, '', rough, 'A')
mel.connect_material_expressions(rough_cloth, '', rough, 'B')
mel.connect_material_expressions(cover, '', rough, 'Alpha')
mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
mel.recompile_material(mat)
lib.save_loaded_asset(mat)
unreal.log('MATERIAL %s, usage skeletal: %s' % (MAT_PATH, mat.get_editor_property('used_with_skeletal_mesh')))

# ---------------------------------------------------------------- one material instance per fighter
for name, (skin_tex, masks, normal_tex) in fighters.items():
    mi = tools.create_asset('MI_%s_Cloth' % name, ROOT, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(mi, mat)
    if skin_tex:
        mel.set_material_instance_texture_parameter_value(mi, 'Skin', skin_tex)
    if masks[0]:
        mel.set_material_instance_texture_parameter_value(mi, 'Mask', masks[0])
    if normal_tex:
        mel.set_material_instance_texture_parameter_value(mi, 'Normal', normal_tex)
    lib.save_loaded_asset(mi)
    unreal.log('FIGHTER %s done, normal map: %s' % (name, normal_tex.get_name() if normal_tex else 'none'))

lib.save_directory(ROOT, only_if_is_dirty=False, recursive=True)
unreal.log('IMPORT FINISHED')
