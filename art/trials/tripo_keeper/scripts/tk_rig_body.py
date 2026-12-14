# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Stage 5: rig the baked LOD0 on SK_Keeper's own skeleton (kit_keeper.blend: 18 joints, 8 clips, 4 sockets).
A copy of the rig with its arms moved onto Tripo's wider A-pose arms ('fit') heat-weights the mesh; the fit rig is then
posed into the keeper rig's rest, the pose applied, and the mesh bound to the keeper rig with the same weights.
LOD1 is a collapse-decimate of the rigged LOD0 (weights and UVs carried). Saves work/tk_body_rigged.blend."""
import bpy, bmesh, sys, os, json, math, time
_T0 = time.time()
sys.path.insert(0, os.path.dirname(__file__))
import numpy as np
from mathutils import Vector, Matrix
from tk_common import *
t0 = time.time()
_A = sys.argv[sys.argv.index('--') + 2:]
LOD1_TRIS = int(_A[0]) if _A else 3000
bpy.ops.wm.open_mainfile(filepath=trial('work', 'tk_lod0_baked.blend'))
low = bpy.data.objects['TK_LOD0']
keeper_blend = os.path.join(repo(), 'art', 'blender', 'kit_keeper.blend')
with bpy.data.libraries.load(keeper_blend) as (src, dst):
    dst.objects = ['SK_Simulacrum', 'SOCKET_Carry', 'SOCKET_Ground', 'SOCKET_Hand_R', 'SOCKET_Head']
    dst.actions = list(src.actions)
for o in dst.objects:
    bpy.context.scene.collection.objects.link(o)
for act in dst.actions:
    act.use_fake_user = True                     # keep the 8 clips on save
rig = bpy.data.objects['SK_Simulacrum']
rig.animation_data_create(); rig.animation_data.action = None
for t in list(rig.animation_data.nla_tracks): rig.animation_data.nla_tracks.remove(t)
out = {'actions': [a.name for a in bpy.data.actions]}
# ---- Tripo arm landmarks from the low mesh (arm centre line, bins along |x|)
co = np.array([low.matrix_world @ v.co for v in low.data.vertices])
def centre(sgn, ax):
    m = (co[:, 0] * sgn >= ax - 0.012) & (co[:, 0] * sgn < ax + 0.012) & (co[:, 2] > 0.85)
    p = co[m]
    return Vector((sgn * ax, float((p[:, 1].min() + p[:, 1].max()) / 2), float((p[:, 2].min() + p[:, 2].max()) / 2)))
land = {}
for side, sgn in (() if os.environ.get('TK_LANDMARKS') == 'split' else (('R', -1), ('L', 1))):
    tipx = float(np.abs(co[(co[:, 0] * sgn > 0.3) & (co[:, 2] > 0.85), 0]).max())
    a1, a2 = centre(sgn, 0.27), centre(sgn, 0.45)
    d = (a2 - a1).normalized()
    sh = a1 + d * ((0.19 - 0.27) / d.x * sgn) if False else a1 - d * ((0.27 - 0.19) / abs(d.x))
    wr = centre(sgn, tipx - 0.13)
    tip = centre(sgn, tipx - 0.03)
    el = sh + (wr - sh) * 0.53
    el = centre(sgn, abs(el.x))
    land[side] = {'shoulder': sh, 'elbow': el, 'wrist': wr, 'tip': tip}
if os.environ.get('TK_LANDMARKS') == 'split':      # arms down (F3): the split measured them on the high mesh
    land = {s: {k: Vector(v) for k, v in d.items()} for s, d in json.load(open(trial('work', 'landmarks.json'))).items()}
out['landmarks'] = {s: {k: [round(x, 3) for x in v] for k, v in d.items()} for s, d in land.items()}
if os.environ.get('TK_LANDMARKS') != 'split':
    json.dump(out['landmarks'], open(trial('work', 'landmarks.json'), 'w'), indent=1)
# ---- the fit rig: a copy of the keeper rig with Tripo's arm joints
fit = rig.copy(); fit.data = rig.data.copy(); fit.name = 'TK_FitRig'; bpy.context.scene.collection.objects.link(fit)
fit.animation_data_clear()
X = Vector((1, 0, 0))
def frame(head, tail):
    y = (tail - head).normalized(); x = X - y * X.dot(y); x.normalize(); z = x.cross(y)
    m = Matrix((x, y, z)).transposed().to_4x4(); m.translation = head; return m
select_only(fit); bpy.ops.object.mode_set(mode='EDIT')
eb = fit.data.edit_bones
for side, L in land.items():
    hand_len = eb[f'hand_{side}'].length
    for b, h, t in ((f'upperarm_{side}', L['shoulder'], L['elbow']), (f'forearm_{side}', L['elbow'], L['wrist']),
                    (f'hand_{side}', L['wrist'], L['wrist'] + (L['tip'] - L['wrist']).normalized() * hand_len)):
        e = eb[b]; e.use_connect = False
        e.matrix = frame(h, t); e.length = (t - h).length
bpy.ops.object.mode_set(mode='OBJECT')
# ---- heat weights on the fit rig
low = heat_bind_parts(low, fit, out)
if os.environ.get('TK_CONFINE') == '1':           # arms against the body (F3): keep arm weights on the arms
    select_only(low); bpy.ops.object.vertex_group_normalize_all(group_select_mode='ALL', lock_active=False)
    confine_arm_weights(low, {s: {k: list(v) for k, v in d.items()} for s, d in land.items()}, out=out)
vg = {g.index: g.name for g in low.vertex_groups}
unweighted = sum(1 for v in low.data.vertices if not any(g.weight > 1e-4 for g in v.groups))
out['unweighted_verts'] = unweighted
if unweighted:                                   # heat missed some verts: take the nearest weighted vertex's weights
    from mathutils.kdtree import KDTree
    vs = low.data.vertices
    good = [v.index for v in vs if any(g.weight > 1e-4 for g in v.groups)]
    kd = KDTree(len(good))
    for i in good: kd.insert(vs[i].co, i)
    kd.balance()
    for v in vs:
        if any(g.weight > 1e-4 for g in v.groups): continue
        j = kd.find(v.co)[1]
        for g in vs[j].groups:
            low.vertex_groups[g.group].add([v.index], g.weight, 'REPLACE')
    out['unweighted_after'] = sum(1 for v in vs if not any(g.weight > 1e-4 for g in v.groups))
# ---- pose the fit rig into the keeper rest; arms stretched to the keeper's bone lengths (hands kept rigid)
for b in fit.data.bones: b.inherit_scale = 'NONE'
order = [b.name for b in rig.data.bones]          # parents come first
for name in order:
    pb = fit.pose.bones[name]
    tgt = rig.data.bones[name].matrix_local.copy()
    s = rig.data.bones[name].length / fit.data.bones[name].length
    if name.startswith('hand_') or not name.startswith(('upperarm', 'forearm')): s = 1.0
    dg = (HAND_SCALE,) * 3 if name.startswith('hand_') else (1, s, 1)   # the hands scaled about the wrist, as the arms
    pb.matrix = tgt @ Matrix.Diagonal((*dg, 1))
    bpy.context.view_layer.update()
# apply the posed armature to the mesh, then rebind to the keeper rig
select_only(low)
mod = next(m for m in low.modifiers if m.type == 'ARMATURE')
bpy.ops.object.modifier_apply(modifier=mod.name)
low.parent = None
bpy.data.objects.remove(fit)
low.parent = rig
m = low.modifiers.new('rig', 'ARMATURE'); m.object = rig
low.name = 'SK_TripoKeeper_Mesh'; low.data.name = 'SK_TripoKeeper_Mesh'
low.data.materials[0].name = 'MM_TripoKeeper'
out['cuff_verts_welded'] = weld_cuffs(low)
# limit to 4 influences, normalised (glTF)
select_only(low)
bpy.ops.object.vertex_group_limit_total(group_select_mode='ALL', limit=4)
bpy.ops.object.vertex_group_normalize_all(group_select_mode='ALL', lock_active=False)
out['lod0_tris'] = tris(low)
# ---- LOD1
l1 = low.copy(); l1.data = low.data.copy(); bpy.context.scene.collection.objects.link(l1)
l1.name = l1.data.name = 'SK_TripoKeeper_LOD1'
l1.parent = rig
for mm in list(l1.modifiers):
    if mm.type != 'ARMATURE': l1.modifiers.remove(mm)
d = l1.modifiers.new('dec', 'DECIMATE'); d.ratio = LOD1_TRIS / tris(l1); d.use_collapse_triangulate = True
l1.modifiers.move(len(l1.modifiers) - 1, 0)
select_only(l1); bpy.ops.object.modifier_apply(modifier='dec')
out['lod1_tris'] = tris(l1)
bpy.ops.wm.save_as_mainfile(filepath=trial('work', 'tk_body_rigged.blend'))
out['secs'] = round(time.time() - _T0, 1)
print('JSON:' + json.dumps(out))
