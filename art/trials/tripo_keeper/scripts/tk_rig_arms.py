# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Stage 7: rig the baked first-person arms on SK_KeeperHands' own skeleton (kit_hands.blend: 37 joints, 26 clips,
7 sockets). The arms are reposed from Tripo's A-pose into the hands rig's camera-frame rest: a 3-bone-a-side fit rig
built on Tripo's joints, framed by the palm (thumb forward in the A-pose), heat-weighted, posed onto the hands rig's
upperarm/forearm/hand frames (upper and fore arm stretched to its lengths, the hand rigid) and applied. The reposed
mesh is then heat-weighted to the full hands rig (fingers included). Saves work/tk_arms_rigged.blend."""
import bpy, sys, os, json, time, math
sys.path.insert(0, os.path.dirname(__file__))
from mathutils import Vector, Matrix
from tk_common import *
t0 = time.time()
bpy.ops.wm.open_mainfile(filepath=trial('work', 'tk_arms_baked.blend'))
arms = bpy.data.objects['TK_Arms']
hb = os.path.join(repo(), 'art', 'blender', 'kit_hands.blend')
with bpy.data.libraries.load(hb) as (src, dst):
    dst.objects = [n for n in src.objects if n == 'SK_KeeperHands' or n.startswith('SOCKET_')]
    dst.actions = list(src.actions)
for o in dst.objects: bpy.context.scene.collection.objects.link(o)
for a in dst.actions: a.use_fake_user = True
rig = bpy.data.objects['SK_KeeperHands']
rig.animation_data_create(); rig.animation_data.action = None
for t in list(rig.animation_data.nla_tracks): rig.animation_data.nla_tracks.remove(t)
out = {'rig_world_identity': rig.matrix_world == Matrix.Identity(4), 'actions': len(dst.actions)}
L = json.load(open(trial('work', 'landmarks.json')))
def frame(head, y, n):
    y = y.normalized(); z = (n - y * n.dot(y)).normalized(); x = y.cross(z)
    m = Matrix((x, y, z)).transposed().to_4x4(); m.translation = head; return m
src, tgt = {}, {}
B = rig.data.bones
for s in ('R', 'L'):
    S, E, W, T = (Vector(L[s][k]) for k in ('shoulder', 'elbow', 'wrist', 'tip'))
    dh = (T - W).normalized(); th = Vector((0, -1, 0))
    n = th.cross(dh) if s == 'R' else dh.cross(th)
    src[s] = {'upperarm': (S, E, n), 'forearm': (E, W, n), 'hand': (W, W + dh * B[f'hand_{s}'].length, n)}
    hd = (B[f'hand_{s}'].tail_local - B[f'hand_{s}'].head_local).normalized()
    tt = B[f'index_01_{s}'].head_local - B[f'pinky_01_{s}'].head_local
    nt = tt.cross(hd) if s == 'R' else hd.cross(tt)
    tgt[s] = {k: (B[f'{k}_{s}'].head_local.copy(), B[f'{k}_{s}'].tail_local.copy(), nt) for k in ('upperarm', 'forearm', 'hand')}
    out[f'palm_src_{s}'] = [round(x, 2) for x in n.normalized()]; out[f'palm_tgt_{s}'] = [round(x, 2) for x in nt.normalized()]
# fit rig in the Tripo pose
fa = bpy.data.armatures.new('TK_ArmFit'); fit = bpy.data.objects.new('TK_ArmFit', fa); bpy.context.scene.collection.objects.link(fit)
select_only(fit); bpy.ops.object.mode_set(mode='EDIT')
for s in src:
    for k, (h, t, n) in src[s].items():
        e = fa.edit_bones.new(f'{k}_{s}'); e.head = (0, 0, 0); e.tail = (0, 0.1, 0)
        e.matrix = frame(h, t - h, n); e.length = (t - h).length
bpy.ops.object.mode_set(mode='OBJECT')
arms = heat_bind_parts(arms, fit, out, 'fit_')                # per part, proxy fallback
vs = arms.data.vertices
out['unweighted_fit'] = sum(1 for v in vs if not any(g.weight > 1e-4 for g in v.groups))
if out['unweighted_fit']:
    from mathutils.kdtree import KDTree
    good = [v.index for v in vs if any(g.weight > 1e-4 for g in v.groups)]
    kd = KDTree(len(good))
    for i in good: kd.insert(vs[i].co, i)
    kd.balance()
    for v in vs:
        if not any(g.weight > 1e-4 for g in v.groups):
            for g in vs[kd.find(v.co)[1]].groups: arms.vertex_groups[g.group].add([v.index], g.weight, 'REPLACE')
for s in tgt:
    for k, (h, t, n) in tgt[s].items():
        pb = fit.pose.bones[f'{k}_{s}']
        sc = 1.0 if k == 'hand' else (t - h).length / fit.data.bones[f'{k}_{s}'].length
        dg = (float(os.environ.get('TK_FP_HAND_SCALE', HAND_SCALE)),) * 3 if k == 'hand' else (SLEEVE, sc, SLEEVE)
        pb.matrix = frame(h, t - h, n) @ Matrix.Diagonal((*dg, 1))
        out[f'stretch_{k}_{s}'] = round(sc, 3)
bpy.context.view_layer.update()
select_only(arms)
bpy.ops.object.modifier_apply(modifier=next(m.name for m in arms.modifiers if m.type == 'ARMATURE'))
arms.parent = None; bpy.data.objects.remove(fit)
arms.vertex_groups.clear()
# bind to the hands rig (heat, all 37 joints)
# Tripo's thumbs are spread; the rig's rest under the palm. Move the trial rig's thumb bones onto the mesh's thumbs
# (roll kept as close as possible to the original), so the heat solve gives the thumb, not the palm, to them.
import numpy as np
flag0 = [False] * len(arms.data.vertices); arms.data.attributes['hand_shell'].data.foreach_get('value', flag0)
select_only(rig); bpy.ops.object.mode_set(mode='EDIT')
E = rig.data.edit_bones
for s_ in ('R', 'L'):
    h = E[f'hand_{s_}'].head.copy(); d = (E[f'hand_{s_}'].tail - h).normalized()
    t = E[f'index_01_{s_}'].head - E[f'pinky_01_{s_}'].head; t = (t - d * t.dot(d)).normalized()
    P = np.array([v.co[:] for v, f in zip(arms.data.vertices, flag0) if f and (v.co.x < 0) == (s_ == 'R')])
    rel = P - np.array(h[:]); ax = rel @ np.array(d[:]); lat = rel @ np.array(t[:])
    nrm = t.cross(d) if s_ == 'R' else d.cross(t)
    sel = (lat > 0.035) & (ax > 0.0) & (ax < 0.09)       # the thumb sticks out past the index, wrist to knuckles
    C = P[sel]
    nmean = float(((C - np.array(h[:])) @ np.array(nrm[:])).mean())
    root = h + d * 0.012 + t * 0.022 + nrm * nmean       # the thumb's root, inside the heel of the palm
    dist = np.linalg.norm(C - np.array(root[:]), axis=1)
    tipv = Vector(C[dist.argmax()]) - (Vector(C[dist.argmax()]) - root).normalized() * 0.006
    seg = tipv - root
    pts = [root, root + seg * 0.38, root + seg * 0.72, tipv]
    for i in range(3):
        e = E[f'thumb_0{i + 1}_{s_}']; xold = e.x_axis.copy()
        e.use_connect = False; e.head = pts[i]; e.tail = pts[i + 1]
        e.align_roll(xold.cross(e.y_axis).cross(e.y_axis) * -1 if False else e.z_axis)
        # keep the old x axis: roll so that the new x is closest to it
        best, br = -2, 0.0
        for r in range(0, 360, 5):
            e.roll = math.radians(r)
            dd = e.x_axis.dot(xold)
            if dd > best: best, br = dd, e.roll
        e.roll = br
    out[f'thumb_{s_}'] = [[round(x, 3) for x in p] for p in (pts[0], pts[3])]
bpy.ops.object.mode_set(mode='OBJECT')
# heat per part (hand shells, sleeves), with a decimated-proxy fallback when a part's solve fails
arms = heat_bind_parts(arms, rig, out, '')
vs = arms.data.vertices
out['unweighted_hands'] = fill_unweighted(arms)
out['cuff_verts_welded'] = weld_cuffs(arms)
select_only(arms)
bpy.ops.object.vertex_group_limit_total(group_select_mode='ALL', limit=4)
bpy.ops.object.vertex_group_normalize_all(group_select_mode='ALL', lock_active=False)
arms.name = arms.data.name = 'SK_TripoKeeperHands_Mesh'
arms.data.materials[0].name = 'MM_TripoKeeperHands'
out['tris'] = tris(arms); out['secs'] = round(time.time() - t0, 1)
bpy.ops.wm.save_as_mainfile(filepath=trial('work', 'tk_arms_rigged.blend'))
print('JSON:' + json.dumps(out))
