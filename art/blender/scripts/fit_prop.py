# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""A dressing prop from a Tripo model (round 1 and round 2 dressing, 2026-12-06): one whole static piece, empty.

    blender -b --factory-startup -P art/blender/scripts/fit_prop.py -- <src.glb> <Name> <height m> [tris=3000]
        [--wall] [--bands N] [--flip] [--rot90] [--hull] [--no-remesh] [--tex 512] [--cage 0.03]

- Tripo delivers every model facing +X; it is turned to face -Y (the house convention), --flip / --rot90 as for the
  bookcases when a render shows otherwise.
- Scaled uniformly to <height> m tall (the concept's proportions kept).
- Origin: the bottom centre of its footprint; with --wall (a piece that stands or hangs against a wall: tool rack,
  herb rack, tapestry frame) the bottom centre of its back face, the back at y = 0, like the bookcases.
- Decimated to the triangle budget (props: 1,500-5,000), re-UVed and baked from the Tripo mesh to one 1024² set
  (basecolor / normal / ORM, PNG, no compression) in art/textures/baked/; an LOD1 at 30 %.
- Colliders: the piece cut into N horizontal bands (default 3), one COL_ box round each band's vertices, so a pew's
  seat and back, or a candelabrum's foot and stem, get their own boxes. --hull: one convex COL_ hull instead (round
  pieces: armillary, globe).
- Exports project/assets/models/SM_Prop_<Name>.glb and art/layouts/props/<Name>.json: width, depth, height, the
  footprint (Blender x0, x1, y0, y1 from the origin), tris, lod1_tris, texture bytes, and disc_radius (half the
  footprint's diagonal + 0.5 m, as game core reserves round-1 discs).

No baked-in books (design ruling): sources are generated empty; a piece that holds books gets them from game core.
"""
import json
import math
import os
import sys

import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm               # noqa: E402
import fit_tripo_bookcase as F        # noqa: E402  (import_src, orient, bounds, bake_from, decimate; reads --flip/--rot90)

argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
SRC, NAME = argv[0], argv[1]
_opt = {'--bands', '--tex', '--cage'}
nums = [a for k, a in enumerate(argv[2:], 2) if not a.startswith('--') and argv[k - 1] not in _opt]
HEIGHT = float(nums[0]) if len(nums) > 0 else 1.0
TRIS = int(nums[1]) if len(nums) > 1 else 3000
WALL = '--wall' in argv
HULL = '--hull' in argv
BANDS = int(argv[argv.index('--bands') + 1]) if '--bands' in argv else 3
TEX = int(argv[argv.index('--tex') + 1]) if '--tex' in argv else 1024     # 512: a quarter of the GPU memory (4 MiB a set)
CAGE = float(argv[argv.index('--cage') + 1]) if '--cage' in argv else 0.01   # bake cage extrusion (m)
REMESH = '--no-remesh' not in argv
VOXELS = 220                     # voxel remesh resolution along the longest side before decimating
LAYOUT_DIR = os.path.join(mm.ART, 'layouts', 'props')
MESH = NAME if NAME.startswith('SM_') else f'SM_Prop_{NAME}'      # a full SM_ name (game core's pick names) is kept


def place(src):
    lo, hi, _ = F.bounds(src)
    s = HEIGHT / (hi.z - lo.z)
    y_anchor = hi.y if WALL else (lo.y + hi.y) / 2
    src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, y_anchor, lo.z))))
    src.data.transform(Matrix.Scale(s, 4))
    src.data.update()


def band_boxes(ob, n):
    """One box per horizontal band round the band's vertices (bands with too few vertices merge into the next)."""
    lo, hi, vs = F.bounds(ob)
    H = hi.z - lo.z
    out, acc = [], []
    for i in range(n):
        z0, z1 = lo.z + H * i / n, lo.z + H * (i + 1) / n
        acc += [v for v in vs if z0 - 1e-6 <= v.z <= z1 + 1e-6]
        if len(acc) < 12 and i < n - 1:
            continue
        if acc:
            bl = Vector((min(v.x for v in acc), min(v.y for v in acc), max(z0 if out else lo.z, min(v.z for v in acc))))
            bh = Vector((max(v.x for v in acc), max(v.y for v in acc), z1))
            out.append((bl, bh))
        acc = []
    return out


def build():
    mm.reset_scene()
    coll = mm.collection(f'Prop_{NAME}')
    src = F.import_src()
    F.orient(src)
    place(src)
    low = src.copy()
    low.data = src.data.copy()
    for c in list(low.users_collection):
        c.objects.unlink(low)
    coll.objects.link(low)
    if REMESH:
        # straight collapse from Tripo's ~100k triangles shreds thin parts; a voxel remesh first gives a closed, even
        # mesh that decimates cleanly (the detail comes back in the normal bake)
        lo_, hi_, _ = F.bounds(low)
        mod = low.modifiers.new('Remesh', 'REMESH')
        mod.mode = 'VOXEL'
        mod.voxel_size = max(hi_ - lo_) / VOXELS
        mod.adaptivity = 0.0
        bpy.context.view_layer.objects.active = low
        bpy.ops.object.modifier_apply(modifier='Remesh')
    F.decimate(low, TRIS)
    low.name = low.data.name = MESH
    F.SIZE = TEX
    F.CAGE = CAGE
    F.bake_from(src, low, low.name)
    if HULL:
        lo_, hi_, vs = F.bounds(low)
        mm.collider_hull(f'COL_{MESH[3:]}_Hull', vs, coll)
    else:
        for i, (bl, bh) in enumerate(band_boxes(low, BANDS)):
            mm.collider_box(f'COL_{MESH[3:]}_{i}', tuple(bl), tuple(bh), coll)
    lod = mm.make_lod(low, 0.3)
    bpy.data.objects.remove(src, do_unlink=True)
    mm.export_glb(coll, low.name)
    lo, hi, _ = F.bounds(low)
    w, d = hi.x - lo.x, hi.y - lo.y
    info = {'name': low.name, 'width': round(w, 3), 'depth': round(d, 3), 'height': round(hi.z - lo.z, 3),
            'footprint': [round(lo.x, 3), round(hi.x, 3), round(lo.y, 3), round(hi.y, 3)],
            'wall': WALL, 'tris': mm.tri_count(low), 'lod1_tris': mm.tri_count(lod),
            'texture_set': TEX, 'texture_bytes': 3 * TEX * TEX * 4,
            'disc_radius': round(math.hypot(w, d) / 2 + 0.5, 3), 'colliders': 'hull' if HULL else BANDS}
    os.makedirs(LAYOUT_DIR, exist_ok=True)
    with open(os.path.join(LAYOUT_DIR, f'{MESH}.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(info, f, indent=1)
    return info


if __name__ == '__main__':
    print('PROP_RESULT', json.dumps(build()))
