#!/bin/bash
# the first-person arms from the sculpt on: retopo, arms (textures, normals, weights), review renders. build_all.sh <tag>
set -e
B="${BLENDER:-blender}"; R="$(git rev-parse --show-toplevel)"; W="$R/art/trials/fp_arms/work"
cd "$R/art/trials/fp_arms"
"$B" -b --python fp_hand_retopo.py -- "$W/fp_hand_sculpt.blend" "$W/fp_hand_lo.blend" ${QUADS:-8000} 2>&1 | grep -E "^JSON|Traceback|refused" -A4
"$B" -b --python fp_arms_build.py -- "$R" "$W/fp_hand_lo.blend" "$W/fp_arms_$1.blend" 2>&1 | grep -E "^JSON|Traceback|Error" -A4
bash review.sh "$1" "$W/fp_arms_$1.blend" FP_Arms_Mesh
