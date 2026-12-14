# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Stage 6: first-person arms geometry, in the Tripo pose. A denser voxel + QuadriFlow pass of the whole high mesh,
cut to the arms from ~45% down the upper arm, sleeves capped; the bare hands decimated from the high mesh.
blender -b --python tk_arms_geo.py -- <repo> <quads> <hand tris each>. Saves work/tk_arms_geo.blend."""
import bpy, bmesh, sys, os, json, time
sys.path.insert(0, os.path.dirname(__file__))
import numpy as np
from mathutils import Vector
from mathutils.kdtree import KDTree
from tk_common import *
a = sys.argv[sys.argv.index('--') + 2:]
QUADS, HAND = int(a[0]), int(a[1])
t0 = time.time()
bpy.ops.wm.open_mainfile(filepath=trial('work', 'tk_high.blend'))
hi = bpy.data.objects['TK_High']
L = json.load(open(trial('work', 'landmarks.json')))
skin = np.load(trial('work', 'skin_mask.npy'))
co = np.array([v.co[:] for v in hi.data.vertices])
hand_v = np.load(trial('work', 'hand_mask.npy'))
fmask = np.array([all(hand_v[i] for i in p.vertices) for p in hi.data.polygons])
hands = split_by_faces(hi, fmask, 'TK_ArmsHands')
body = split_by_faces(hi, np.ones(len(fmask), bool), 'TK_Arms')
out = {}
select_only(hands)
bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT')
bpy.ops.mesh.remove_doubles(threshold=0.00002)            # Tripo's glb splits vertices at UV seams: weld before decimating
bpy.ops.object.mode_set(mode='OBJECT')
_bm = bmesh.new(); _bm.from_mesh(hands.data)                # cap the shell's open wrist end: no ragged edge when the wrist bends
_loops, _seen = [], set()                                      # boundary loops; cap only the two longest (the wrists)
for _e in _bm.edges:
    if not _e.is_boundary or _e in _seen: continue
    _comp, _st = [], [_e]; _seen.add(_e)
    while _st:
        _g = _st.pop(); _comp.append(_g)
        for _v in _g.verts:
            for _h in _v.link_edges:
                if _h.is_boundary and _h not in _seen: _seen.add(_h); _st.append(_h)
    _loops.append((sum(x.calc_length() for x in _comp), _comp))
_loops.sort(key=lambda t: -t[0])
for _len, _comp in _loops[:2]:
    bmesh.ops.holes_fill(_bm, edges=_comp, sides=0)
bmesh.ops.triangulate(_bm, faces=[f for f in _bm.faces if len(f.verts) > 4])
_bm.to_mesh(hands.data); _bm.free()
hands.data.attributes.new('hand_shell', 'BOOLEAN', 'POINT').data.foreach_set('value', [True] * len(hands.data.vertices))
_hv = float(os.environ.get('TK_HAND_VOX', '0'))
if _hv > 0:                                              # a watertight hand: no holes, no torn faces, no spiked nails
    select_only(hands)
    _LM = json.load(open(trial('work', 'landmarks.json')))
    _bm = bmesh.new(); _bm.from_mesh(hands.data)          # a clean planar wrist, 3 cm up the forearm: the mask's
    for _s in ('R', 'L'):                                 # jagged edge, filled, folds through the back of the hand
        _w, _t = Vector(_LM[_s]['wrist']), Vector(_LM[_s]['tip'])
        _n = (_t - _w).normalized(); _p = _w - _n * float(os.environ.get('TK_WRIST_CUT', '0.03'))
        _side = [g for g in list(_bm.verts) + list(_bm.edges) + list(_bm.faces)
                 if (g.co if isinstance(g, bmesh.types.BMVert) else g.verts[0].co).x * (1 if _s == 'L' else -1) > 0]
        bmesh.ops.bisect_plane(_bm, geom=_side, plane_co=_p, plane_no=_n, clear_inner=True)
        _ext = float(os.environ.get('TK_WRIST_EXT', '0.06'))   # and a clean tube on, up into the sleeve: the cuff
        if _ext > 0:                                              # ends a few cm above Tripo's bare wrist
            _loop = [e for e in _bm.edges if e.is_boundary and abs((e.verts[0].co - _p).dot(_n)) < 1e-4
                     and abs((e.verts[1].co - _p).dot(_n)) < 1e-4]
            _c = sum((e.verts[0].co for e in _loop), Vector()) / max(1, len(_loop))
            for _step in range(3):
                _r = bmesh.ops.extrude_edge_only(_bm, edges=_loop)
                _nv = [g for g in _r['geom'] if isinstance(g, bmesh.types.BMVert)]
                _c = _c - _n * (_ext / 3)
                for v in _nv: v.co = _c + (v.co - _n * (_ext / 3) - _c) * 0.97
                _loop = [g for g in _r['geom'] if isinstance(g, bmesh.types.BMEdge) and g.is_boundary]
    _bm.to_mesh(hands.data); _bm.free()
    _bm = bmesh.new(); _bm.from_mesh(hands.data)          # Tripo's palm side is torn where the hand met the thigh:
    bmesh.ops.holes_fill(_bm, edges=[e for e in _bm.edges if e.is_boundary], sides=0)   # close every hole first, so
    bmesh.ops.triangulate(_bm, faces=[f for f in _bm.faces if len(f.verts) > 4], quad_method='BEAUTY', ngon_method='BEAUTY')
    _bm.to_mesh(hands.data); _bm.free()                   # the voxel pass makes a solid hand, not a hollow double wall
    _mir = os.environ.get('TK_HAND_MIRROR', '')            # f3a: the right hand's palm is torn past filling (65 cm3
    if _mir in ('L', 'R'):                                # solid against the left's 726): mirror the good hand over
        _bm = bmesh.new(); _bm.from_mesh(hands.data)
        _keep = 1 if _mir == 'L' else -1
        bmesh.ops.delete(_bm, geom=[v for v in _bm.verts if v.co.x * _keep < 0], context='VERTS')
        _d = bmesh.ops.duplicate(_bm, geom=list(_bm.verts) + list(_bm.edges) + list(_bm.faces))
        _nv = [g for g in _d['geom'] if isinstance(g, bmesh.types.BMVert)]
        for v in _nv: v.co.x = -v.co.x
        bmesh.ops.reverse_faces(_bm, faces=[g for g in _d['geom'] if isinstance(g, bmesh.types.BMFace)])
        _bm.to_mesh(hands.data); _bm.free()
    hands.data.remesh_voxel_size = _hv; hands.data.use_remesh_preserve_volume = True
    bpy.ops.object.voxel_remesh()
    _sm = hands.modifiers.new('sm', 'SMOOTH'); _sm.factor = 0.5; _sm.iterations = 4
    bpy.ops.object.modifier_apply(modifier='sm')
    for _n in ('hand_shell', 'UVMap', 'custom_normal', 'sharp_face'):   # interpolated UVs pin the decimator at ~13k
        _a = hands.data.attributes.get(_n)
        if _a is not None: hands.data.attributes.remove(_a)
    hands.data.attributes.new('hand_shell', 'BOOLEAN', 'POINT').data.foreach_set('value', [True] * len(hands.data.vertices))
m = hands.modifiers.new('dec', 'DECIMATE'); m.ratio = min(1.0, 2 * HAND / tris(hands))
bpy.ops.object.modifier_apply(modifier='dec')
for _k in range(6):                                       # the voxel hand decimates in steps
    if tris(hands) <= 2 * HAND * 1.05: break
    select_only(hands)
    m = hands.modifiers.new('dec', 'DECIMATE'); m.ratio = 2 * HAND / tris(hands)
    bpy.ops.object.modifier_apply(modifier='dec')
out['hands_tris'] = tris(hands)
select_only(body)
body.data.remesh_voxel_size = 0.006; bpy.ops.object.voxel_remesh()
bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT')
bpy.ops.mesh.remove_doubles(threshold=0.0004); bpy.ops.mesh.normals_make_consistent(inside=False)
bpy.ops.object.mode_set(mode='OBJECT')
out['qf'] = list(bpy.ops.object.quadriflow_remesh(target_faces=QUADS, use_mesh_symmetry=False, seed=3))
kd = KDTree(len(co))
for i, c in enumerate(co): kd.insert(c, i)
kd.balance()
CUT = float(os.environ.get('TK_ARM_CUT', '0.45'))      # where the sleeve starts: fraction of the upper arm
X_MIN = float(os.environ.get('TK_ARM_XMIN', '0'))       # and nothing nearer the midline than this (the torso)
def keep(c):
    for s in ('R', 'L'):
        sgn = 1 if s == 'L' else -1
        if c.x * sgn <= max(X_MIN, HAND_X - 0.03 if not X_MIN else 0): continue
        pts = [Vector(L[s][k]) for k in ('shoulder', 'elbow', 'wrist', 'tip')]
        best, along, acc = 9.0, 0.0, 0.0
        for a, b in zip(pts, pts[1:]):                   # nearest point on the shoulder-elbow-wrist-tip polyline
            ab = b - a; t = max(0.0, min(1.0, (c - a).dot(ab) / ab.length_squared))
            d = (c - (a + ab * t)).length
            if d < best: best, along = d, acc + t * ab.length
            acc += ab.length
        if best < ARM_RADIUS and along > CUT * (pts[1] - pts[0]).length:
            return True
    return False
bm = bmesh.new(); bm.from_mesh(body.data)
SKIN_DROP = os.environ.get('TK_SLEEVE_SKIN', 'drop') == 'drop'   # the bare wrist past the cuff belongs to the hand
# Tripo's linen shirt cuff (light, unsaturated, within 14 cm of the wrist) goes too: bent, its shards poked out of the
# oxblood cuff; the hand shell's tube (baked from that linen) shows as the shirt cuff instead
LINEN_DROP = os.environ.get('TK_SLEEVE_LINEN', 'drop') == 'drop'
_hc = vertex_colours(hi, image_of(hi))
_mx, _mn = _hc.max(1), _hc.min(1)
linen = (_mx > 0.45) & ((_mx - _mn) / np.maximum(_mx, 1e-6) < 0.3) & ~skin
_wrists = [Vector(L[s]['wrist']) for s in ('R', 'L')]
def _near_wrist(c): return min((c - w).length for w in _wrists) < 0.14
drop = [f for f in bm.faces if not keep(f.calc_center_median()) or hand_v[kd.find(f.calc_center_median())[1]]
        or (SKIN_DROP and skin[kd.find(f.calc_center_median())[1]])
        or (LINEN_DROP and linen[kd.find(f.calc_center_median())[1]] and _near_wrist(f.calc_center_median()))]
out['linen_faces_dropped'] = sum(1 for f in drop if LINEN_DROP and linen[kd.find(f.calc_center_median())[1]])
bmesh.ops.delete(bm, geom=drop, context='FACES')
# remove stray islands smaller than 40 faces
seen, small = set(), []
for f in bm.faces:
    if f in seen: continue
    comp, st = [], [f]; seen.add(f)
    while st:
        g = st.pop(); comp.append(g)
        for e in g.edges:
            for h in e.link_faces:
                if h not in seen: seen.add(h); st.append(h)
    if len(comp) < 40: small += comp
bmesh.ops.delete(bm, geom=small, context='FACES')
_wr = [Vector(L[s]['wrist']) for s in ('R', 'L')]
for _ring in range(int(os.environ.get('TK_CUFF_ERODE', '2'))):   # the cuff's rim, torn where the skin faces went:
    _rim = [f for f in bm.faces if any(e.is_boundary for e in f.edges)      # shave it back two rings
            and min((f.calc_center_median() - w).length for w in _wr) < 0.12]
    bmesh.ops.delete(bm, geom=_rim, context='FACES')
seen, small = set(), []
for f in bm.faces:
    if f in seen: continue
    comp, st = [], [f]; seen.add(f)
    while st:
        g = st.pop(); comp.append(g)
        for e in g.edges:
            for h in e.link_faces:
                if h not in seen: seen.add(h); st.append(h)
    if len(comp) < 40: small += comp
bmesh.ops.delete(bm, geom=small, context='FACES')
_wr = [Vector(L[s]['wrist']) for s in ('R', 'L')]         # cap the shoulder ends only: a cap across the cuff mouth
_bd = [e for e in bm.edges if e.is_boundary              # pokes through the hand shell when the wrist bends
       and min(((e.verts[0].co + e.verts[1].co) / 2 - w).length for w in _wr) > 0.12]
r = bmesh.ops.holes_fill(bm, edges=_bd, sides=0)
bmesh.ops.triangulate(bm, faces=[f for f in r['faces'] if len(f.verts) > 4])
bm.to_mesh(body.data); bm.free()
out['sleeve_tris'] = tris(body); out['caps'] = len(r['faces'])
for p in body.data.polygons: p.use_smooth = True
for p in hands.data.polygons: p.use_smooth = True
select_only(body, hands); bpy.ops.object.join()
body.name = body.data.name = 'TK_Arms'
for o in [o for o in bpy.context.scene.objects if o is not body]: bpy.data.objects.remove(o)
out['arms_tris'] = tris(body); out['secs'] = round(time.time() - t0, 1)
bpy.ops.wm.save_as_mainfile(filepath=trial('work', 'tk_arms_geo.blend'))
print('JSON:' + json.dumps(out))
