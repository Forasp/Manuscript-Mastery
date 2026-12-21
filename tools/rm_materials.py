#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The Reaction Mass pieces' materials, after tools/import_kit.py (2026-12-21: the room's download held to ~30 MB).

1. Wear versions as materials, not meshes: on a case's, the portrait frame's and the buttress's own mesh and UVs, the
   near-pristine look is baked from Tripo's pass (art/blender/scripts/bake_rm_wear.py) and the heavily worn one painted
   over the as-generated look (art/blender/scripts/paint_rm_worn.py). Here each it becomes
   <name>.bmat: the plain piece's material with its own base colour (JPEG, as the importer writes them) and its own ORM,
   the plain one's normal map shared. A placement names it in MeshRenderer.material on the plain mesh's main part.
2. Every Reaction Mass Tripo set's ORM (cases, frame, buttress, door, pedestal, the volumes' masters) at 512 px, PNG,
   R = 255 (no AO): roughness and metal need no more on these; normals stay 1024.
3. SM_RM_Bookcase_E_Clean: Tripo's near-pristine pass paints E's bolts and pins cream; they are repainted to the
   surrounding clean gunmetal before its base colour is written.

4. The door and the pedestal (one of each in the room) have the heavily worn look alone, painted the same way: their own
   maps are written over the import's.

    python tools/rm_materials.py           # write them
    python tools/rm_materials.py --check   # exit 1 if any is missing or stale
"""
import argparse
import glob
import json
import os
import sys

import numpy as np
from PIL import Image, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, 'project', 'assets')
BAKED = os.path.join(ROOT, 'art', 'textures', 'baked')
ORM_PX = 512
BASE_Q = 88                              # mesh_compiler's own --base-quality
WEAR = [(f'SM_RM_Bookcase_{L}{w}', f'SM_RM_Bookcase_{L}') for L in 'ABCDE' for w in ('_Worn', '_Clean')] + \
       [(f'SM_RM_{p}{w}', f'SM_RM_{p}') for p in ('PortraitFrame_T', 'WallRib_T') for w in ('_Worn', '_Clean')]
SINGLE = ['SM_RM_Door_D1_T', 'SM_RM_Pedestal_T']
REPAINT = {'SM_RM_Bookcase_E_Clean'}


def repaint_cream(im):
    """Pale warm-white specks (the cream bolts and pins) filled from their surroundings (normalised blur)."""
    a = np.asarray(im.convert('RGB')).astype(np.float32) / 255
    mx, mn = a.max(2), a.min(2)
    sat = (mx - mn) / np.maximum(mx, 1e-3)
    mask = (mx > 0.6) & (sat < 0.35) & (a[..., 0] >= a[..., 2])
    mask = np.asarray(Image.fromarray((mask * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(5))) > 0
    keep = (~mask).astype(np.float32)
    out = a.copy()
    for r in (6, 14, 30):
        num = np.stack([np.asarray(Image.fromarray(((a[..., c] * keep) * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(r)))
                        for c in range(3)], 2).astype(np.float32) / 255
        den = np.asarray(Image.fromarray((keep * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(r))).astype(np.float32)[..., None] / 255
        fill = num / np.maximum(den, 1e-3)
        sel = mask & (den[..., 0] > 0.05) & (out == a).all(2)
        out[sel] = fill[sel]
    return Image.fromarray((out.clip(0, 1) * 255).astype(np.uint8)), int(mask.sum())


def orm_512(src, dst):
    im = Image.open(src).convert('RGB')
    if max(im.size) > ORM_PX:
        im = im.resize((ORM_PX, ORM_PX), Image.LANCZOS)
    r, g, b = im.split()
    Image.merge('RGB', (Image.new('L', im.size, 255), g, b)).save(dst, optimize=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    bad = 0
    # 1. the wear versions
    for name, plain in WEAR:
        pb = os.path.join(ASSETS, plain + '.bmat')
        bc, orm = os.path.join(BAKED, name + '_basecolor.png'), os.path.join(BAKED, name + '_orm.png')
        if not (os.path.exists(pb) and os.path.exists(bc) and os.path.exists(orm)):
            print(f'{name}: missing its plain material or its bake'); bad += 1; continue
        m = json.load(open(pb, encoding='utf-8'))
        base_f, orm_f = f'KIT_MM_{name}_Baked_base.jpg', f'KIT_MM_{name}_Baked_orm.png'
        want = dict(m, base_map=base_f, orm_map=orm_f, source=f'{name} (on {plain}\'s mesh)')
        bp = os.path.join(ASSETS, name + '.bmat')
        if a.check:
            if not os.path.exists(bp) or json.load(open(bp, encoding='utf-8')) != want or \
                    not os.path.exists(os.path.join(ASSETS, base_f)) or not os.path.exists(os.path.join(ASSETS, orm_f)):
                print(f'{name}: stale'); bad += 1
            continue
        im = Image.open(bc).convert('RGB')
        if name in REPAINT:
            im, n = repaint_cream(im)
            print(f'{name}: {n} cream pixels repainted')
        im.save(os.path.join(ASSETS, base_f), 'JPEG', quality=BASE_Q)
        orm_512(orm, os.path.join(ASSETS, orm_f))
        open(bp, 'w', encoding='utf-8', newline='\n').write(json.dumps(want, indent=2) + '\n')
    # 4. the single-look pieces
    for name in SINGLE:
        src = {k: os.path.join(BAKED, f'{name}_{k}.png') for k in ('basecolor', 'orm', 'normal')}
        if not all(os.path.exists(p) for p in src.values()):
            print(f'{name}: missing its bake'); bad += 1; continue
        kit = os.path.join(ASSETS, f'KIT_MM_{name}_Baked_')
        if a.check:
            if np.abs(np.asarray(Image.open(kit + 'base.jpg').convert('RGB'), float) - np.asarray(Image.open(src['basecolor']).convert('RGB'), float)).mean() > 6:
                print(f'{name}: stale'); bad += 1
            continue
        Image.open(src['basecolor']).convert('RGB').save(kit + 'base.jpg', 'JPEG', quality=BASE_Q)
        orm_512(src['orm'], kit + 'orm.png')
        Image.open(src['normal']).convert('RGB').save(kit + 'normal.png', optimize=True)
    # 2. every Tripo set's ORM at 512
    for f in sorted(glob.glob(os.path.join(ASSETS, 'KIT_MM_SM_RM_*_Baked_orm.png')) + glob.glob(os.path.join(ASSETS, 'KIT_MM_SM_Vol_X_*_Baked_orm.png'))):
        if max(Image.open(f).size) > ORM_PX:
            if a.check:
                print(f'{os.path.basename(f)}: over {ORM_PX} px'); bad += 1
            else:
                orm_512(f, f)
    print(f'rm_materials: {len(WEAR)} wear materials, {bad} problems')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
