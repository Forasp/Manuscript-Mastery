# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Close-up of a point: blender -b <file> --python tk_closeup.py -- <repo> <out_prefix> <object> <x,y,z> <size> [views]"""
import bpy, sys
from mathutils import Vector
a = sys.argv[sys.argv.index('--') + 1:]
out, name, c, size = a[1], a[2], Vector([float(t) for t in a[3].split(',')]), float(a[4])
views = a[5].split(',') if len(a) > 5 else ['front', 'back', 'out', 'in']
sc = bpy.context.scene; ob = bpy.data.objects[name]
for o in sc.objects: o.hide_render = o is not ob
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'TEXTURE'; sh.show_specular_highlight = False
sh.show_backface_culling = True
sc.render.resolution_x = sc.render.resolution_y = 500
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.2, 0.6, 0.9)
cd = bpy.data.cameras.new('c'); cd.type = 'ORTHO'; cd.ortho_scale = size
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
sgn = -1 if c.x < 0 else 1
D = {'front': (0, -1, 0), 'back': (0, 1, 0), 'out': (sgn, 0, 0), 'in': (-sgn, 0, 0.0001), 'below': (0, 0.0001, -1)}
for v in views:
    d = Vector(D[v]).normalized(); cam.location = c + d * 2
    cam.rotation_euler = (-d).to_track_quat('-Z', 'Y' if v == 'below' else 'Z').to_euler()
    sc.render.filepath = f'{out}_{v}.png'; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
