# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Clay views of a mesh: blender -b <blend> --python fp_view.py -- <out.png> <object> [wire]
Six views (back, palm, thumb side, pinky side, fingertips, three-quarter) on one sheet, solid shading with cavity."""
import bpy, sys, math, os
from mathutils import Vector
a = sys.argv[sys.argv.index('--') + 1:]
out, name = a[0], a[1]
wire = len(a) > 2 and a[2] == 'wire'
sc = bpy.context.scene
ob = bpy.data.objects[name]
for o in sc.objects: o.hide_render = o is not ob
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading
sh.light = 'MATCAP' if not wire else 'STUDIO'; sh.color_type = 'SINGLE'; sh.single_color = (0.78, 0.66, 0.58)
sh.show_cavity = True; sh.cavity_type = 'BOTH'
if wire:
    w = ob.modifiers.new('w', 'WIREFRAME'); w.thickness = 0.00025; w.use_replace = False
sc.render.resolution_x = sc.render.resolution_y = 420
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.3, 0.3, 0.32)
pts = [ob.matrix_world @ v.co for v in ob.data.vertices]
lo = Vector([min(p[i] for p in pts) for i in range(3)]); hi = Vector([max(p[i] for p in pts) for i in range(3)])
# frame on the hand (the forward 60% of the bounds along -Y)
c = (lo + hi) / 2; c.y = lo.y + (hi.y - lo.y) * float(__import__('os').environ.get('FP_VIEW_Y', '0.36'))
cd = bpy.data.cameras.new('c'); cd.type = 'ORTHO'; cd.ortho_scale = float(__import__('os').environ.get('FP_VIEW_SCALE', '0.19'))
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
views = [(0, 0, 1), (0, 0, -1), (1, 0, 0.15), (-1, 0, 0.15), (0, -1, 0.2), (0.6, -0.6, 0.6)]
if __import__('os').environ.get('FP_VIEW_SET') == 'thumb':     # the thumb side of the back, as the director circled
    views = [(0.8, 0.0, 0.6), (0.6, 0.5, 0.6), (0.9, -0.3, 0.3), (0.4, 0.2, 0.9), (1, 0.4, -0.1), (0.7, -0.6, 0.4)]
files = []
for i, d in enumerate(views):
    d = Vector(d).normalized()
    cam.location = c + d * 1.0
    upv = 'Y' if abs(d.z) > 0.9 else 'Z'
    cam.rotation_euler = (c - cam.location).to_track_quat('-Z', upv).to_euler()
    f = out.replace('.png', f'_{i}.png'); sc.render.filepath = f; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True); files.append(f)
print('FILES:' + ';'.join(files))
