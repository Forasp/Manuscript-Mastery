#!/bin/bash
# build one modelled first-person hand (fp_hand_build.py) and its clay sheet: build_hand.sh <tag>
B="${BLENDER:-blender}"; R="$(git rev-parse --show-toplevel)"; W="$R/art/trials/fp_arms/work"; S="${TMPDIR:-/tmp}/fp_arms"
cd "$R/art/trials/fp_arms"
"$B" -b --python fp_hand_build.py -- "$R" "$W/fp_hand_$1.blend" ${2:-6000} 2>&1 | grep -E "^JSON|rror" -A3
"$B" -b "$W/fp_hand_$1.blend" --python-expr "
import bpy
h=bpy.data.objects['FP_Hand_R']; n=bpy.data.objects.get('FP_Nails_R')
for o in bpy.context.scene.objects: o.select_set(o in (h,n))
bpy.context.view_layer.objects.active=h
if n: bpy.ops.object.join()
bpy.ops.wm.save_mainfile()" 2>&1 | grep rror
"$B" -b "$W/fp_hand_$1.blend" --python fp_view.py -- "$S/$1.png" FP_Hand_R 2>&1 | grep rror
cd "$S" && python -I -c "
from PIL import Image
s=Image.new('RGB',(420*3,420*2))
for i in range(6): s.paste(Image.open(f'$1_{i}.png').convert('RGB'),((i%3)*420,(i//3)*420))
s.save('$1_sheet.jpg',quality=88)"
