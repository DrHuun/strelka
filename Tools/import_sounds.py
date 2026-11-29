# Imports the synthesized fight sounds into /Game/Sounds. Run headless:
#   UnrealEditor-Cmd.exe Strelka.uproject -run=pythonscript -script=<this file> -unattended -nullrhi
import glob
import os

import unreal

SOURCE = os.path.join(unreal.Paths.project_dir(), 'Downloads', 'built', 'sounds')
tasks = []
for path in sorted(glob.glob(os.path.join(SOURCE, '*.wav'))):
    task = unreal.AssetImportTask()
    task.filename = path
    task.destination_path = '/Game/Sounds'
    task.automated = True
    task.replace_existing = True
    task.save = True
    tasks.append(task)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
for task in tasks:
    unreal.log('SOUND IMPORTED %s -> %s' % (os.path.basename(task.filename), list(task.imported_object_paths)))
unreal.log('SOUNDS FINISHED %d' % len(tasks))
