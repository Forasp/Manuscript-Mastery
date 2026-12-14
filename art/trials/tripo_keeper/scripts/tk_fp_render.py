# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""First-person clip review through the game's lens (50 deg vertical, 16:9, camera at the hands rig's origin looking -Y).
blender -b <file> --python tk_fp_render.py -- <repo> <out_prefix> <rig> <mesh> <clip:frame,...>"""
import bpy, sys, math, os
a = sys.argv[sys.argv.index('--') + 1:]
out, rig, mesh, shots = a[1], bpy.data.objects[a[2]], bpy.data.objects[a[3]], a[4].split(',')
sc = bpy.context.scene
for o in sc.objects: o.hide_render = o is not mesh
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'TEXTURE'; sh.show_specular_highlight = False
sc.render.resolution_x, sc.render.resolution_y = (int(x) for x in os.environ.get('TK_RES', '640x360').split('x'))
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.45, 0.42, 0.38)
cd = bpy.data.cameras.new('c'); cd.sensor_fit = 'VERTICAL'; cd.angle_y = math.radians(50); cd.clip_start = 0.02
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
from mathutils import Vector
cam.matrix_world = rig.matrix_world @ Vector((0, -1, 0)).to_track_quat('-Z', 'Y').to_matrix().to_4x4()
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
for s in shots:
    clip, f = s.split(':')
    rig.animation_data.action = bpy.data.actions[clip]
    if getattr(rig.animation_data.action, 'slots', None):
        rig.animation_data.action_slot = rig.animation_data.action.slots[0]
    sc.frame_set(int(f))
    sc.render.filepath = f'{out}_{clip}_{f}.png'
    bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
