# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Four keepers on screen (co-op): blender -b work/tk_body_rigged.blend --python tk_four.py -- <repo> <out.png>
Each copy shares the mesh data (as the game would) and plays a different clip."""
import bpy, sys, math
from mathutils import Vector
a = sys.argv[sys.argv.index('--') + 1:]
out = a[1]
sc = bpy.context.scene
rig = bpy.data.objects['SK_Simulacrum']; mesh = bpy.data.objects['SK_TripoKeeper_Mesh']
for o in sc.objects:
    o.hide_render = o not in (rig, mesh)
plays = [('walk', 9), ('idle', 36), ('carry', 24), ('cast', 13)]
for i, (clip, f) in enumerate(plays):
    if i == 0:
        r, m = rig, mesh
    else:
        r = rig.copy(); r.data = rig.data; sc.collection.objects.link(r)
        m = mesh.copy(); m.data = mesh.data; sc.collection.objects.link(m); m.parent = r
        m.modifiers['rig'].object = r
    r.location = Vector(((i - 1.5) * 0.9, (i % 2) * 0.6, 0))
    r.rotation_euler = (0, 0, math.radians((i - 1.5) * -12))
    r.animation_data_create()
    act = bpy.data.actions[clip].copy()
    r.animation_data.action = act
    if getattr(act, 'slots', None): r.animation_data.action_slot = act.slots[0]
    for fc in getattr(act, 'fcurves', []):
        for k in fc.keyframe_points: k.co.x += 0
    r['frame'] = f
# one frame cannot hold four different clip times; offset each action so its key frame lands on scene frame 50
for r in [o for o in sc.objects if o.type == 'ARMATURE']:
    f = r['frame']
    act = r.animation_data.action
    tr = r.animation_data.nla_tracks.new(); st = tr.strips.new(act.name, 50 - f + 1, act); r.animation_data.action = None
sc.frame_set(50)
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'TEXTURE'; sh.show_specular_highlight = False
sc.render.resolution_x, sc.render.resolution_y = 1600, 800
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.7, 0.7, 0.7)
cd = bpy.data.cameras.new('c'); cd.lens = 45
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
cam.location = Vector((0, -5.2, 1.5)); cam.rotation_euler = (Vector((0, 0.3, 1.0)) - cam.location).to_track_quat('-Z', 'Y').to_euler()
sc.render.filepath = out
bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
print('JSON:{"tris_on_screen": %d}' % (4 * sum(len(p.vertices) - 2 for p in mesh.data.polygons)))
