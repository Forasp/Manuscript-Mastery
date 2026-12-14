# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Ship the Tripo keeper (the director approved, 2026-11-30): the f3a pass under the shipping names.
  project/assets/models/SK_Keeper.glb       rig SK_Simulacrum (18 joints, 8 clips, 4 sockets); meshes SK_Keeper_Mesh
                                            (LOD0) and SK_Keeper_LOD1 (compiled by mesh_compiler to SK_Keeper_LOD1.bmesh)
  project/assets/models/SK_KeeperHands.glb  rig SK_KeeperHands (37 joints, 27 clips, 9 sockets); mesh SK_KeeperHands_Mesh
blender -b --python tk_ship.py -- <repo>   (TK_PASS=f3a)"""
import bpy, sys, os, json
sys.path.insert(0, os.path.dirname(__file__))
from tk_common import *
MODELS = os.path.join(repo(), 'project', 'assets', 'models')
out = {}
def ship(blend, rig_name, meshes, mat_name, glb):
    bpy.ops.wm.open_mainfile(filepath=trial('work', blend))
    rig = bpy.data.objects[rig_name]
    obs = []
    for src, dst in meshes:
        o = bpy.data.objects[src]
        o.name = dst; o.data.name = dst
        if 'hand_shell' in o.data.attributes: o.data.attributes.remove(o.data.attributes['hand_shell'])
        obs.append(o)
    obs[0].data.materials[0].name = mat_name
    for o in obs[1:]:
        o.data.materials[0] = obs[0].data.materials[0]
    objs = [rig] + obs + [o for o in rig.children if o.type == 'EMPTY']
    select_only(*objs); bpy.context.view_layer.objects.active = rig
    rig.animation_data_create(); rig.animation_data.action = None
    for t in list(rig.animation_data.nla_tracks): rig.animation_data.nla_tracks.remove(t)
    for act in [a for a in bpy.data.actions if a.get('loop') is not None]:
        tr = rig.animation_data.nla_tracks.new(); tr.name = act.name
        st = tr.strips.new(act.name, int(act.frame_range[0]), act); st.name = act.name; tr.mute = True
    path = os.path.join(MODELS, glb)
    bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', use_selection=True, export_skins=True,
                              export_animations=True, export_animation_mode='NLA_TRACKS', export_extras=True,
                              export_yup=True, export_apply=False)
    out[glb] = {'meshes': {o.name: tris(o) for o in obs}, 'bones': len(rig.data.bones),
                'clips': len(rig.animation_data.nla_tracks), 'sockets': len(objs) - 1 - len(obs), 'bytes': os.path.getsize(path)}
ship('tk_body_rigged.blend', 'SK_Simulacrum', [('SK_TripoKeeper_Mesh', 'SK_Keeper_Mesh'), ('SK_TripoKeeper_LOD1', 'SK_Keeper_LOD1')],
     'MM_Keeper', 'SK_Keeper.glb')
ship('tk_arms_rigged.blend', 'SK_KeeperHands', [('SK_TripoKeeperHands_Mesh', 'SK_KeeperHands_Mesh')], 'MM_KeeperHands', 'SK_KeeperHands.glb')
print('JSON:' + json.dumps(out))
