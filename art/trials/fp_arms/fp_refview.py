# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The arms in the rig's rest pose, textured and lit as fp_review, seen straight on like a reference photo: the backs
of the hands from above, then the palms from below. blender -b <arms.blend> --python fp_refview.py -- <out_prefix>"""
import bpy, sys, math
from mathutils import Vector
out = sys.argv[sys.argv.index('--') + 1:][0]
sc = bpy.context.scene
rig = next(o for o in sc.objects if o.type == 'ARMATURE'); rig.data.pose_position = 'REST'
mesh = next(o for o in sc.objects if o.type == 'MESH')
sc.render.engine = 'BLENDER_EEVEE'; sc.view_settings.view_transform = 'Standard'
sc.render.resolution_x, sc.render.resolution_y = 1400, 800
w = sc.world or bpy.data.worlds.new('w'); sc.world = w; w.use_nodes = True
bg = w.node_tree.nodes.get('Background'); bg.inputs['Color'].default_value = (0.05, 0.05, 0.05, 1); bg.inputs['Strength'].default_value = 1.0
def light(kind, col, e, loc, tgt, size):
    ld = bpy.data.lights.new('l', kind); ld.color = col; ld.energy = e; ld.size = size
    o = bpy.data.objects.new('l', ld); sc.collection.objects.link(o); o.location = loc
    o.rotation_euler = (Vector(tgt) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler(); return o
c = Vector((0, -0.46, -0.19))
cd = bpy.data.cameras.new('c'); cd.type = 'ORTHO'; cd.ortho_scale = 0.62
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
for tag, d in (('back', 1), ('palm', -1)):
    for o in [o for o in sc.objects if o.type == 'LIGHT']: bpy.data.objects.remove(o)
    light('AREA', (1.0, 0.92, 0.82), 30, c + Vector((0.3, 0.2, 0.8 * d)), c, 1.0)
    light('AREA', (0.8, 0.85, 1.0), 10, c + Vector((-0.5, -0.3, 0.4 * d)), c, 1.5)
    cam.location = c + Vector((0, 0, 1.0 * d))
    cam.rotation_euler = (c - cam.location).to_track_quat('-Z', 'Y' if d > 0 else 'Y').to_euler()
    sc.render.filepath = f'{out}_{tag}.png'; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
