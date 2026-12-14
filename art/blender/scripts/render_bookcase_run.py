# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Render a themed bookcase as it stands in a room: a run of three bays (EndL with the first, EndR with the last),
warm candle-ish key, camera at eye height (1.65 m) about 3 m out. For judging the real look, not a long shot.

    blender -b --factory-startup -P art/blender/scripts/render_bookcase_run.py -- <Name> <out.png> [bays] [pitch]
"""
import math
import os
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm  # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
NAME, OUT = argv[0], argv[1]
N = int(argv[2]) if len(argv) > 2 else 3
PITCH = float(argv[3]) if len(argv) > 3 else 1.0
mm.reset_scene()


def place(glb, x):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=os.path.join(mm.MODELS_OUT, glb + '.glb'))
    for o in [o for o in bpy.data.objects if o not in before]:
        if o.type != 'MESH' or o.name.startswith('COL_') or o.name.endswith('_LOD1'):
            o.hide_render = True
        elif o.parent is None:
            o.location.x += x


xs = [(i - (N - 1) / 2) * PITCH for i in range(N)]
for x in xs:
    place(f'SM_Bookcase_{NAME}', x)
for side, x in (('L', xs[0]), ('R', xs[-1])):
    if os.path.exists(os.path.join(mm.MODELS_OUT, f'SM_Bookcase_{NAME}_End{side}.glb')):
        place(f'SM_Bookcase_{NAME}_End{side}', x)
sc = bpy.context.scene
sc.render.engine = 'BLENDER_EEVEE'
sc.render.resolution_x, sc.render.resolution_y = 1400, 1000
sc.view_settings.view_transform = 'AgX'
w = bpy.data.worlds.new('W'); sc.world = w; w.use_nodes = True
w.node_tree.nodes['Background'].inputs['Color'].default_value = (0.03, 0.028, 0.03, 1)
w.node_tree.nodes['Background'].inputs['Strength'].default_value = 1.0
# floor and back wall
bpy.ops.mesh.primitive_plane_add(size=12, location=(0, -2, 0))
fl = bpy.context.object; fl.data.materials.append(mm.flat_material('floor', mm.srgb_to_linear('#5A4A3A'), rough=0.9))
bpy.ops.mesh.primitive_plane_add(size=12, location=(0, 0.02, 3), rotation=(math.radians(90), 0, 0))
wl = bpy.context.object; wl.data.materials.append(mm.flat_material('wall', mm.srgb_to_linear('#B8A98C'), rough=0.95))
for loc, en, col, size in (((-1.6, -2.2, 2.6), 220, (1.0, 0.72, 0.42), 2.0), ((2.2, -2.8, 1.8), 80, (0.55, 0.62, 0.85), 3.0),
                            ((0.0, -1.2, 2.9), 60, (1.0, 0.8, 0.55), 1.5)):
    ld = bpy.data.lights.new('L', 'AREA'); ld.energy = en; ld.color = col; ld.size = size
    lo = bpy.data.objects.new('L', ld); sc.collection.objects.link(lo); lo.location = loc
    lo.rotation_euler = (Vector((0, -0.3, 1.2)) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
cd = bpy.data.cameras.new('C'); cd.lens = 28
cam = bpy.data.objects.new('C', cd); sc.collection.objects.link(cam); sc.camera = cam
cam.location = (0.9, -3.1, 1.65)
cam.rotation_euler = (Vector((0.0, -0.3, 1.25)) - cam.location).to_track_quat('-Z', 'Y').to_euler()
sc.render.filepath = OUT
bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
print('RUN', OUT)
