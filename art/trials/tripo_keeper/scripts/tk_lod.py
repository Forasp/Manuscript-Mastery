# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Stage 3: LOD0 geometry in the Tripo pose. The body (everything but the bare hands) is voxel-remeshed and
QuadriFlow-retopologised to clean quads (symmetric in X); the hands are decimated from the high mesh so the fingers
survive. Saves work/tk_lod0_geo.blend."""
import bpy, bmesh, json, sys, os, time
sys.path.insert(0, os.path.dirname(__file__))
import numpy as np
from tk_common import *
args = sys.argv[sys.argv.index('--') + 2:]
QUADS = int(args[0]) if args else 4300
HAND_TRIS = int(args[1]) if len(args) > 1 else 700
VOX = float(args[2]) if len(args) > 2 else 0.01
SYM = (args[3] == 'sym') if len(args) > 3 else True
t0 = time.time()
bpy.ops.wm.open_mainfile(filepath=trial('work', 'tk_high.blend'))
hi = bpy.data.objects['TK_High']
skin = np.load(trial('work', 'skin_mask.npy'))
co = np.array([v.co[:] for v in hi.data.vertices])
hand_v = np.load(trial('work', 'hand_mask.npy'))
fmask = np.array([all(hand_v[i] for i in p.vertices) for p in hi.data.polygons])
hands = split_by_faces(hi, fmask, 'TK_Hands_geo')
body = split_by_faces(hi, np.ones(len(fmask), bool), 'TK_Body_geo')
out = {}
# hands: collapse decimate of the high hands, fingers kept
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
m = hands.modifiers.new('dec', 'DECIMATE'); m.ratio = min(1.0, 2 * HAND_TRIS / max(1, tris(hands)))
bpy.ops.object.modifier_apply(modifier='dec')
for _k in range(6):                                       # the voxel hand decimates in steps
    if tris(hands) <= 2 * HAND_TRIS * 1.05: break
    select_only(hands)
    m = hands.modifiers.new('dec', 'DECIMATE'); m.ratio = 2 * HAND_TRIS / tris(hands)
    bpy.ops.object.modifier_apply(modifier='dec')
out['hands_tris'] = tris(hands)
# body: voxel remesh of the whole high mesh (watertight), then QuadriFlow quads
src_me = body.data.copy()
out['quadriflow'] = []
for k, vox in enumerate((VOX, VOX * 1.15, VOX * 1.3, VOX * 1.5)):
    if k:
        body.data = src_me.copy()                  # retry from the untouched high copy with a coarser voxel
    select_only(body)
    body.data.remesh_voxel_size = vox; body.data.use_remesh_preserve_volume = True
    bpy.ops.object.voxel_remesh()
    out['voxel_tris'] = tris(body)
    bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.mesh.remove_doubles(threshold=0.0005); bpy.ops.mesh.normals_make_consistent(inside=False)
    bpy.ops.object.mode_set(mode='OBJECT')          # QuadriFlow refuses the raw voxel mesh without this
    r = bpy.ops.object.quadriflow_remesh(target_faces=QUADS, use_mesh_symmetry=SYM, use_preserve_sharp=False,
                                         use_preserve_boundary=False, seed=3)
    out['quadriflow'].append([round(vox, 4), list(r)[0]])
    if 'FINISHED' in r:
        break
assert 'FINISHED' in r, out
# drop the quad mittens: faces whose nearest high vertex is a bare-hand vertex
from mathutils.kdtree import KDTree
kd = KDTree(len(co))
for i, c in enumerate(co): kd.insert(c, i)
kd.balance()
bm = bmesh.new(); bm.from_mesh(body.data)
cand = {f for f in bm.faces if hand_v[kd.find(f.calc_center_median())[1]]}
drop, seen = [], set()
for f in cand:                                   # keep only the two big mitten regions, not stray faces on the cuffs
    if f in seen: continue
    comp, st = [], [f]; seen.add(f)
    while st:
        g = st.pop(); comp.append(g)
        for e in g.edges:
            for h in e.link_faces:
                if h in cand and h not in seen: seen.add(h); st.append(h)
    if len(comp) >= 30: drop += comp
out['mitten_faces_dropped'] = len(drop)
bmesh.ops.delete(bm, geom=drop, context='FACES')
seen, small = set(), []                          # stray faces QuadriFlow leaves (they break the bone-heat solve)
for f in bm.faces:
    if f in seen: continue
    comp, st = [], [f]; seen.add(f)
    while st:
        g = st.pop(); comp.append(g)
        for e in g.edges:
            for h in e.link_faces:
                if h not in seen: seen.add(h); st.append(h)
    if len(comp) < 50: small += comp
out['stray_faces'] = len(small)
bmesh.ops.delete(bm, geom=small, context='FACES')
bmesh.ops.delete(bm, geom=[v for v in bm.verts if not v.link_faces], context='VERTS')
r2 = bmesh.ops.holes_fill(bm, edges=[e for e in bm.edges if e.is_boundary], sides=0)   # cap the cuff mouths
out['caps'] = len(r2['faces'])
bmesh.ops.triangulate(bm, faces=[f for f in r2['faces'] if len(f.verts) > 4])
bm.to_mesh(body.data); bm.free()
bm = bmesh.new(); bm.from_mesh(body.data)
out['body_boundary_edges'] = sum(1 for e in bm.edges if e.is_boundary); out['body_nonmanifold_edges'] = sum(1 for e in bm.edges if not e.is_manifold)
bm.free()
out['body_tris'] = tris(body); out['body_quads'] = sum(1 for p in body.data.polygons if len(p.vertices) == 4)
out['body_non_quads'] = sum(1 for p in body.data.polygons if len(p.vertices) != 4)
for p in body.data.polygons: p.use_smooth = True
for p in hands.data.polygons: p.use_smooth = True
# join hands into the body as one LOD0 object (separate shells, the hands tucked into the cuffs)
select_only(body, hands); bpy.ops.object.join()
body.name = body.data.name = 'TK_LOD0'
out['lod0_tris'] = tris(body); out['secs'] = round(time.time() - t0, 1)
bpy.ops.wm.save_as_mainfile(filepath=trial('work', 'tk_lod0_geo.blend'))
print('JSON:' + json.dumps(out))
