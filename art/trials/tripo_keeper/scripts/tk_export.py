# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Stage 8: export the trial glbs to art/trials/tripo_keeper/ (never project/assets: the director decides).
SK_TripoKeeper.glb (LOD0) and SK_TripoKeeper_LOD1.glb on the keeper rig with its 8 clips and 4 sockets;
SK_TripoKeeperHands.glb on the hands rig with its 26 clips and 7 sockets. Same export path as build_simulacrum /
build_hands (NLA tracks, y-up, skins, extras)."""
import bpy, sys, os, json
sys.path.insert(0, os.path.dirname(__file__))
from tk_common import *
out = {}
def export(blend, rig_name, mesh_name, glb, drop=(), extra=()):
    bpy.ops.wm.open_mainfile(filepath=trial('work', blend))
    rig = bpy.data.objects[rig_name]; mesh = bpy.data.objects[mesh_name]
    for n in drop:
        if n in bpy.data.objects: bpy.data.objects.remove(bpy.data.objects[n])
    for o in [mesh] + [bpy.data.objects[n] for n in extra]:
        if 'hand_shell' in o.data.attributes: o.data.attributes.remove(o.data.attributes['hand_shell'])
    objs = [rig, mesh] + [bpy.data.objects[n] for n in extra] + [o for o in rig.children if o.type == 'EMPTY']
    select_only(*objs); bpy.context.view_layer.objects.active = rig
    rig.animation_data_create(); rig.animation_data.action = None
    for t in list(rig.animation_data.nla_tracks): rig.animation_data.nla_tracks.remove(t)
    for act in [a for a in bpy.data.actions if a.get('loop') is not None]:
        tr = rig.animation_data.nla_tracks.new(); tr.name = act.name
        st = tr.strips.new(act.name, int(act.frame_range[0]), act); st.name = act.name; tr.mute = True
    path = trial(glb)
    bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', use_selection=True, export_skins=True,
                              export_animations=True, export_animation_mode='NLA_TRACKS', export_extras=True,
                              export_yup=True, export_apply=False)
    out[glb] = {'tris': tris(mesh), 'bones': len(rig.data.bones), 'clips': len(rig.animation_data.nla_tracks),
                'sockets': len(objs) - 2 - len(extra), 'bytes': os.path.getsize(path)}
# LOD1 rides in the same glb as a node named *_LOD1: tools/mesh_compiler.py compiles it to <stem>_LOD1.bmesh
export('tk_body_rigged.blend', 'SK_Simulacrum', 'SK_TripoKeeper_Mesh', 'SK_TripoKeeper.glb', extra=['SK_TripoKeeper_LOD1'])
export('tk_arms_rigged.blend', 'SK_KeeperHands', 'SK_TripoKeeperHands_Mesh', 'SK_TripoKeeperHands.glb')
print('JSON:' + json.dumps(out))
