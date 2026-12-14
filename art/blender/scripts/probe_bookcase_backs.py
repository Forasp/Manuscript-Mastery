# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Measure holes in whole bookcases' backs (art-themed, 2026-12-07): rays through the shelf openings that leave by the back.

    blender -b --factory-startup -P art/blender/scripts/probe_bookcase_backs.py -- <out.json> <a.glb> [<b.glb> ...]

For each glb, the visual mesh (the node named after the file) goes into a BVH. The probe window is the case's
interior as its own colliders bound it: x between COL_..._SideL's right face and COL_..._SideR's left face, z between
the top of COL_..._Plinth and the bottom of COL_..._Top, inset 1 cm. A ray grid 2 cm apart is cast:
- from the front (in front of the case, toward the back, +Y in Blender): a ray with no hit at all passes clean through.
  For a ray whose LAST hit (walking hit after hit) is at the back plane, the face normal there says which way the
  inner back faces: toward the room (-Y: lit from the front) or away (+Y: dark under single-sided lighting).
- from behind (toward the front, -Y): a ray with no hit sees through the case from the back wall's side.
Per case: n rays, % through from the front, % through from behind, % of back hits whose normal faces away from the
front, the back plane's y, and the holes' z range (where light gets through). Written to <out.json>.
"""
import json
import os
import sys

import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree

argv = sys.argv[sys.argv.index('--') + 1:]
OUT, GLBS = argv[0], argv[1:]
STEP = 0.02
INSET = 0.01


def box(name):
    o = bpy.data.objects.get(name)
    if o is None:
        return None
    vs = [o.matrix_world @ Vector(c) for c in o.bound_box]
    return (Vector([min(v[i] for v in vs) for i in range(3)]), Vector([max(v[i] for v in vs) for i in range(3)]))


def walk(bvh, org, d, far):
    """Every hit along the ray, in order: (location, normal)."""
    hits = []
    p = org.copy()
    left = far
    while left > 0:
        loc, nrm, idx, dist = bvh.ray_cast(p, d, left)
        if loc is None:
            break
        hits.append((loc, nrm))
        p = loc + d * 1e-4
        left -= dist + 1e-4
        if len(hits) > 64:
            break
    return hits


res = {}
for path in GLBS:
    stem = os.path.splitext(os.path.basename(path))[0]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=path)
    low = bpy.data.objects.get(stem)
    key = stem[len('SM_Bookcase_'):]
    sl, sr = box(f'COL_Bookcase_{key}_SideL'), box(f'COL_Bookcase_{key}_SideR')
    pl, tp = box(f'COL_Bookcase_{key}_Plinth'), box(f'COL_Bookcase_{key}_Top')
    if low is None or not all((sl, sr, pl, tp)):
        res[key] = {'error': 'missing visual mesh or side/plinth/top colliders'}
        print('PROBE_SKIP', key)
        continue
    dg = bpy.context.evaluated_depsgraph_get()
    bvh = BVHTree.FromObject(low, dg)
    vs = [low.matrix_world @ v.co for v in low.data.vertices]
    ylo, yhi = min(v.y for v in vs), max(v.y for v in vs)
    a, b = sorted((sl, sr), key=lambda bx: bx[0].x + bx[1].x)    # left box, right box (by centre)
    x0, x1 = a[1].x + INSET, b[0].x - INSET
    z0, z1 = pl[1].z + INSET, tp[0].z - INSET
    n = thru_f = thru_b = back_hits = back_away = 0
    hole_z = []
    far = (yhi - ylo) + 1.0
    nx, nz = int((x1 - x0) / STEP) + 1, int((z1 - z0) / STEP) + 1
    for i in range(nx):
        for k in range(nz):
            x, z = x0 + i * STEP, z0 + k * STEP
            n += 1
            hf = walk(bvh, Vector((x, ylo - 0.5, z)), Vector((0, 1, 0)), far)
            if not hf:
                thru_f += 1
                hole_z.append(z)
            else:
                loc, nrm = hf[-1]
                if loc.y > yhi - 0.06:            # the last surface is at the back plane
                    back_hits += 1
                    # the inner back face is the first hit within the back plane band
                    inner = next(h for h in hf if h[0].y > yhi - 0.06)
                    back_away += inner[1].y > 0   # normal points +Y: away from the room
            if not bvh.ray_cast(Vector((x, yhi + 0.5, z)), Vector((0, -1, 0)), far)[0]:
                thru_b += 1
    r = {'rays': n, 'through_front_pct': round(100 * thru_f / n, 2), 'through_back_pct': round(100 * thru_b / n, 2),
         'back_hits': back_hits, 'back_normal_away_pct': round(100 * back_away / max(back_hits, 1), 1),
         'back_y': round(yhi, 3), 'window': [round(x0, 3), round(x1, 3), round(z0, 3), round(z1, 3)],
         'hole_z': [round(min(hole_z), 2), round(max(hole_z), 2)] if hole_z else None}
    res[key] = r
    print('PROBE', key, json.dumps(r))
with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
    json.dump(res, f, indent=1)
