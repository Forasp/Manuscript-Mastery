# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Review renders: blender -b <file.blend> --python tk_render.py -- <repo> <out_prefix> <mode wire|tex> <objects,...> [views]
views: comma list of front,back,left,right,three,hand_r (default front,right,three)."""
import bpy, sys, os, math
from mathutils import Vector
a = sys.argv[sys.argv.index('--') + 1:]
out, mode, names = a[1], a[2], a[3].split(',')
views = a[4].split(',') if len(a) > 4 else ['front', 'right', 'three']
sc = bpy.context.scene
obs = [bpy.data.objects[n] for n in names]
for o in sc.objects:
    o.hide_render = o not in obs and o.type in ('MESH', 'EMPTY', 'ARMATURE', 'CURVE')
sc.render.engine = 'BLENDER_WORKBENCH'
sh = sc.display.shading
sh.light = 'STUDIO'; sh.color_type = 'TEXTURE' if mode == 'tex' else 'SINGLE'
sh.single_color = (0.62, 0.62, 0.6)
sh.show_cavity = False; sh.show_specular_highlight = False
if mode == 'wire':
    for o in obs:
        if o.type != 'MESH': continue
        w = o.copy(); w.data = o.data; sc.collection.objects.link(w); w.name = o.name + '_wire'
        m = w.modifiers.new('w', 'WIREFRAME'); m.thickness = 0.0015; m.use_replace = True; m.use_even_offset = False
        mat = bpy.data.materials.new('wire'); mat.diffuse_color = (0.05, 0.05, 0.05, 1); w.data = o.data
        w.active_material = mat
        sh.color_type = 'MATERIAL'
        o.active_material = None
        w.hide_render = False
sc.render.resolution_x = 600; sc.render.resolution_y = 800
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.75, 0.75, 0.75)
pts = []
dg = bpy.context.evaluated_depsgraph_get()
for o in obs:
    if o.type == 'MESH':
        e = o.evaluated_get(dg)
        pts += [e.matrix_world @ v.co for v in e.data.vertices]
lo = Vector([min(p[i] for p in pts) for i in range(3)]); hi = Vector([max(p[i] for p in pts) for i in range(3)])
cd = bpy.data.cameras.new('c'); cd.type = 'ORTHO'
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
D = {'front': (0, -1, 0), 'back': (0, 1, 0), 'left': (1, 0, 0), 'right': (-1, 0, 0), 'three': (-0.7, -1, 0.25), 'hand_r': (-0.3, -1, 0.1)}
for v in views:
    d = Vector(D[v]).normalized()
    c, size = (lo + hi) / 2, max(hi - lo) * 1.08
    if v == 'hand_r':
        hp = [p for p in pts if p.x < -0.45 and p.z > 0.85]
        if hp:
            l2 = Vector([min(p[i] for p in hp) for i in range(3)]); h2 = Vector([max(p[i] for p in hp) for i in range(3)])
            c, size = (l2 + h2) / 2, max(h2 - l2) * 1.3
    cd.ortho_scale = size
    sc.render.resolution_x = 800 if v == 'hand_r' else 600
    cam.location = c + d * 5; cam.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
    sc.render.filepath = f'{out}_{v}.png'
    bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
