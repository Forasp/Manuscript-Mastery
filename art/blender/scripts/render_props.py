# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Contact sheet of dressing props: each glb's visual mesh (no COL_, no _LOD1) in a row, spaced by its own width, warm
light, camera front three-quarter at eye height, with a 1 m scale bar at the left.

    blender -b --factory-startup -P art/blender/scripts/render_props.py -- <out.png> <a.glb> [<b.glb> ...]
"""
import math
import os
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm  # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
OUT, GLBS = argv[0], argv[1:]
mm.reset_scene()
x = 0.0
H = 0.0
for g in GLBS:
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=g)
    new = [o for o in bpy.data.objects if o not in before]
    vis = [o for o in new if o.type == 'MESH' and not o.name.startswith('COL_') and not o.name.endswith('_LOD1')]
    for o in new:
        if o not in vis:
            o.hide_render = True
    if not vis:
        continue
    vs = [o.matrix_world @ v.co for o in vis for v in o.data.vertices]
    lo = Vector([min(v[i] for v in vs) for i in range(3)])
    hi = Vector([max(v[i] for v in vs) for i in range(3)])
    w = hi.x - lo.x
    for o in new:
        if o.parent is None:
            o.location.x += x + 0.3 - lo.x
    x += w + 0.4
    H = max(H, hi.z - lo.z)
bpy.ops.mesh.primitive_cube_add(size=1, location=(-0.15, 0, 0.5))
bar = bpy.context.object
bar.scale = (0.04, 0.04, 1.0)
bar.data.materials.append(mm.flat_material('bar', mm.srgb_to_linear('#D0C040'), rough=0.8))
sc = bpy.context.scene
sc.render.engine = 'BLENDER_EEVEE'
sc.render.resolution_x, sc.render.resolution_y = 1600, 800
sc.view_settings.view_transform = 'AgX'
w = bpy.data.worlds.new('W'); sc.world = w; w.use_nodes = True
w.node_tree.nodes['Background'].inputs['Color'].default_value = (0.05, 0.045, 0.05, 1)
bpy.ops.mesh.primitive_plane_add(size=60, location=(x / 2, 0, 0))
bpy.context.object.data.materials.append(mm.flat_material('floor', mm.srgb_to_linear('#5A4A3A'), rough=0.9))
cx = x / 2
for loc, en, col, size in (((cx - 2, -4, 4), 900, (1.0, 0.75, 0.5), 6.0), ((cx + 3, -3, 3), 300, (0.6, 0.65, 0.85), 6.0),
                            ((cx, 3, 4), 300, (1.0, 0.85, 0.6), 6.0)):
    ld = bpy.data.lights.new('L', 'AREA'); ld.energy = en; ld.color = col; ld.size = size
    lo_ = bpy.data.objects.new('L', ld); sc.collection.objects.link(lo_); lo_.location = loc
    lo_.rotation_euler = (Vector((cx, 0, 0.6)) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
cd = bpy.data.cameras.new('C'); cd.lens = 35
cam = bpy.data.objects.new('C', cd); sc.collection.objects.link(cam); sc.camera = cam
dist = max(x * 0.95, H * 2.4, 3.0)
cam.location = (cx, -dist, max(1.6, H * 0.75))
cam.rotation_euler = (Vector((cx, 0, H * 0.4)) - cam.location).to_track_quat('-Z', 'Y').to_euler()
sc.render.filepath = OUT
bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
print('PROPS_RENDER', OUT)
