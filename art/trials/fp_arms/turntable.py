# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Turntable of a first-person arms mesh in a clip pose: blender -b <blend> --python turntable.py -- <out_prefix> <rig> <mesh>
<clip:frame> [n views]. Workbench, textured, the arms framed on their bounds, the camera circling about the vertical."""
import bpy, sys, math
from mathutils import Vector
a = sys.argv[sys.argv.index('--') + 1:]
out, rig, mesh, cf = a[0], bpy.data.objects[a[1]], bpy.data.objects[a[2]], a[3]
n = int(a[4]) if len(a) > 4 else 8
sc = bpy.context.scene
for o in sc.objects: o.hide_render = o is not mesh
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'TEXTURE'
sh.show_specular_highlight = False
sc.render.resolution_x, sc.render.resolution_y = 480, 480
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.42, 0.40, 0.37)
clip, f = cf.split(':')
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
rig.animation_data.action = bpy.data.actions[clip]
if getattr(rig.animation_data.action, 'slots', None): rig.animation_data.action_slot = rig.animation_data.action.slots[0]
sc.frame_set(int(f)); bpy.context.view_layer.update()
dg = bpy.context.evaluated_depsgraph_get(); ev = mesh.evaluated_get(dg)
pts = [mesh.matrix_world @ v.co for v in ev.data.vertices]
lo = Vector([min(p[i] for p in pts) for i in range(3)]); hi = Vector([max(p[i] for p in pts) for i in range(3)])
c = (lo + hi) / 2; r = (hi - lo).length * 0.62
cd = bpy.data.cameras.new('c'); cd.type = 'ORTHO'; cd.ortho_scale = r * 2
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
for i in range(n):
    t = 2 * math.pi * i / n
    cam.location = c + Vector((math.sin(t), -math.cos(t), 0.35)).normalized() * 3.0
    cam.rotation_euler = (c - cam.location).to_track_quat('-Z', 'Z').to_euler()
    sc.render.filepath = f'{out}_{i:02d}.png'; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
