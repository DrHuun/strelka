#!/bin/sh
# Rebuilds both fighters in headless Blender. Run from the project root (Git Bash):  sh Tools/build_all.sh [Male|Female]
# Sources are expected in Downloads/ (not in the repository): the Quaternius packs and, optionally,
# Downloads/rancidmilk/pick with the CMU motion capture clips listed in MOCAP_CLIPS of build_fighter.py.
BLENDER="${BLENDER:-/c/Program Files/Blender Foundation/Blender 5.3/blender.exe}"
BASE="Downloads/x_Universal_Base_CharactersStandard/Universal Base Characters[Standard]"
HAIR="$BASE/Hairstyles/Rigged to Head Bone/glTF (Godot -Unreal)"
UAL1="Downloads/x_Universal_Animation_LibraryStandard/Universal Animation Library[Standard]/Unreal-Godot/UAL1_Standard.glb"
UAL2="Downloads/x_Universal_Animation_Library_2Standard/Universal Animation Library 2[Standard]/Unreal-Godot/UAL2_Standard.glb"
MOCAP="Downloads/rancidmilk/pick"
for NAME in ${1:-Male Female}; do
    if [ "$NAME" = "Male" ]; then STYLE=Hair_Buzzed; else STYLE=Hair_Buns; fi
    "$BLENDER" -b -P Tools/build_fighter.py -- "$BASE/Base Characters/Godot - UE/Superhero_${NAME}_FullBody.gltf" \
        "$UAL1" "$UAL2" Downloads/built "$NAME" "$HAIR/$STYLE.gltf" "$MOCAP" 2>&1 \
        | grep -E "^(BODY|HAIR|MISSING|OWN|MOCAP|STANCE|LAY|EXPORTED|PREVIEW)|Error|Traceback|  File "
done
