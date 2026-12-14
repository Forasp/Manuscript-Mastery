# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Render exported glbs side by side for review (themed bookcases and props).

    blender -b --factory-startup -P art/blender/scripts/review_glbs.py -- <out.png> <a.glb> [<b.glb> ...]

Each glb's visual meshes (no COL_, no _LOD1) are placed 1.3 m apart along X and rendered from the front three-quarter
view with mm.review_render."""
import os
import sys

import bpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm  # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
out, glbs = argv[0], argv[1:]
mm.reset_scene()
shown = []
for i, g in enumerate(glbs):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=g)
    new = [o for o in bpy.data.objects if o not in before]
    for o in new:
        if o.type != 'MESH' or o.name.startswith('COL_') or o.name.endswith('_LOD1') or o.parent is not None and o.parent.type == 'MESH':
            o.hide_render = True
            continue
        o.location.x += i * 1.3
        shown.append(o)
mm.review_render(shown, out, yaw_deg=-30, pitch_deg=10, res=(1600, 900))
print('REVIEW', out)
