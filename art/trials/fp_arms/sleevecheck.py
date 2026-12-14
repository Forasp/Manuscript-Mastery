# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Skin through the sleeve (the engine contract, 2026-12-06: skin showed through both sleeves in hold_s1). The skin
vertices a sleeve covers at rest (a ray out along the normal meets the sleeve within 4 cm) are tracked through each
clip; one whose outward ray no longer meets the sleeve while a ray back in does has poked through it.
blender -b <arms blend> --python sleevecheck.py [-- clip,clip]"""
import bpy, bmesh, sys
from mathutils.bvhtree import BVHTree
names = sys.argv[sys.argv.index('--') + 1].split(',') if '--' in sys.argv and len(sys.argv) > sys.argv.index('--') + 1 else None
m = bpy.data.objects['FP_Arms_Mesh']; rig = bpy.data.objects['SK_KeeperHands']; sc = bpy.context.scene
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
rig.animation_data.action = None
for pb in rig.pose.bones: pb.matrix_basis.identity()


def evaluated():
    dg = bpy.context.evaluated_depsgraph_get(); e = m.evaluated_get(dg)
    bm = bmesh.new(); bm.from_mesh(e.data); bm.transform(m.matrix_world)
    bm.verts.ensure_lookup_table(); bm.faces.ensure_lookup_table(); return bm


def split(bm):
    sl = bmesh.new()
    vm = {}
    for f in bm.faces:
        if f.material_index != 1: continue
        vs = []
        for v in f.verts:
            if v.index not in vm: vm[v.index] = sl.verts.new(v.co)
            vs.append(vm[v.index])
        try: sl.faces.new(vs)
        except ValueError: pass
    sl.normal_update()
    skin = set(v.index for f in bm.faces if f.material_index == 0 for v in f.verts)
    return BVHTree.FromBMesh(sl), skin


sc.frame_set(1); bpy.context.view_layer.update()
bm = evaluated(); tree, skin = split(bm)
covered = [i for i in skin if tree.ray_cast(bm.verts[i].co, bm.verts[i].normal, 0.04)[0] is not None]
print('SLEEVE covered skin verts', len(covered))
acts = [bpy.data.actions[n] for n in names] if names else [a for a in bpy.data.actions if a.get('loop') is not None]
for act in acts:
    rig.animation_data.action = act
    if getattr(act, 'slots', None): rig.animation_data.action_slot = act.slots[0]
    worst = (0, 0, 0.0); worst_thin = (0, 0, 1.0)
    for f in range(int(act.frame_range[0]), int(act.frame_range[1]) + 1, 2):
        sc.frame_set(f); bm = evaluated(); tree, _ = split(bm)
        out = 0; deep = 0.0; thin = 0; gap = 1.0
        for i in covered:
            # still covered: a ray out along its normal meets the sleeve. Poked: it doesn't, and one back in does
            # (the sleeve is behind the skin), at that depth
            v = bm.verts[i]
            h = tree.ray_cast(v.co, v.normal, 0.06)
            if h[0] is not None:
                if h[3] < 0.001: thin += 1
                gap = min(gap, h[3]); continue
            hit = tree.ray_cast(v.co, -v.normal, 0.04)
            if hit[0] is not None: out += 1; deep = max(deep, hit[3])
        if out > worst[1]: worst = (f, out, deep)
        if thin > worst_thin[1]: worst_thin = (f, thin, gap)
        bm.free()
    print('SLEEVE %-14s worst @%-3d %4d verts out, deepest %.1f mm; under 1 mm of clearance: %4d verts @%d (least %.2f mm)'
          % (act.name, worst[0], worst[1], worst[2] * 1000, worst_thin[1], worst_thin[0], worst_thin[2] * 1000))
