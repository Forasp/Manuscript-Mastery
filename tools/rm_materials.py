#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The Reaction Mass pieces' materials, after tools/import_kit.py (2026-12-21: the room's download held to ~30 MB).

1. Wear versions as materials, not meshes: the heavily worn look (_Worn: the cases, the portrait frame, the buttress) and
   the well-kept one (_Clean: the cases) are painted from the as-generated look on the piece's own mesh and UVs
   (art/blender/scripts/paint_rm_worn.py). Here each becomes <name>.bmat: the plain piece's material with its own base
   colour (JPEG, as the importer writes them) and its own ORM, the plain one's normal map shared. A placement names it in
   MeshRenderer.material on the plain mesh's main part.
2. Every Reaction Mass Tripo set's ORM (cases, frame, buttress, door, pedestal, the volumes' masters) at 512 px, PNG,
   R = 255 (no AO): roughness and metal need no more on these; normals stay 1024.
3. The door and the pedestal (one of each in the room) have the heavily worn look alone, painted the same way: their own
   maps are written over the import's.
4. The cases' lit strips and lamps and the door's handle glow softly (emissive maps, paint_rm_worn.py --glow): material
   glow alone, no lights.

    python tools/rm_materials.py           # write them
    python tools/rm_materials.py --check   # exit 1 if any is missing or stale
"""
import argparse
import glob
import json
import os
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, 'project', 'assets')
BAKED = os.path.join(ROOT, 'art', 'textures', 'baked')
ORM_PX = 512
GLOW = {'SM_RM_Door_D1_T': 1.0}           # its handle's teal light, softly (its emissive_strength): how the door is found
CASE_GLOW = {'': 0.42, '_Worn': 0.32, '_Clean': 0.45}   # the cases' strips and lamps, per look: under the plaques (1.5) and wall lamps
LIT = [f'SM_RM_Bookcase_{L}' for L in 'ABDE']        # (C has no lights in its design)
BASE_Q = 88                              # mesh_compiler's own --base-quality
WEAR = [(f'SM_RM_Bookcase_{L}{w}', f'SM_RM_Bookcase_{L}') for L in 'ABCDE' for w in ('_Worn', '_Clean')] + \
       [(f'SM_RM_{p}{w}', f'SM_RM_{p}') for p in ('PortraitFrame_T', 'WallRib_T') for w in ('_Worn',)]
SINGLE = ['SM_RM_Door_D1_T', 'SM_RM_Pedestal_T']


def glow(m, name, strength):
    """The material m with <name>'s emissive map (art/textures/baked/<name>_emissive.png, paint_rm_worn.py) at 512."""
    return dict(m, emissive=[1.0, 1.0, 1.0], emissive_strength=strength, emissive_map=f'KIT_MM_{name}_Baked_emissive.png')


def glow_map(name):
    im = Image.open(os.path.join(BAKED, name + '_emissive.png')).convert('RGB').resize((512, 512), Image.LANCZOS)
    im.save(os.path.join(ASSETS, f'KIT_MM_{name}_Baked_emissive.png'), optimize=True)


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
    # 4. the plain cases' lights (their own material is the import's: set again after each one)
    for name in LIT:
        bp = os.path.join(ASSETS, name + '.bmat')
        m = json.load(open(bp, encoding='utf-8')); want = glow(m, name, CASE_GLOW[''])
        if a.check:
            if m != want or not os.path.exists(os.path.join(ASSETS, want['emissive_map'])):
                print(f'{name}: its glow is missing'); bad += 1
            continue
        glow_map(name)
        open(bp, 'w', encoding='utf-8', newline='\n').write(json.dumps(want, indent=2) + '\n')
    # 1. the wear versions
    for name, plain in WEAR:
        pb = os.path.join(ASSETS, plain + '.bmat')
        bc, orm = os.path.join(BAKED, name + '_basecolor.png'), os.path.join(BAKED, name + '_orm.png')
        if not (os.path.exists(pb) and os.path.exists(bc) and os.path.exists(orm)):
            print(f'{name}: missing its plain material or its bake'); bad += 1; continue
        m = json.load(open(pb, encoding='utf-8'))
        base_f, orm_f = f'KIT_MM_{name}_Baked_base.jpg', f'KIT_MM_{name}_Baked_orm.png'
        want = dict(m, base_map=base_f, orm_map=orm_f, source=f'{name} (on {plain}\'s mesh)')
        if plain in LIT:
            want = glow(want, name, CASE_GLOW[name[len(plain):]])
            if not a.check:
                glow_map(name)
        bp = os.path.join(ASSETS, name + '.bmat')
        if a.check:
            if not os.path.exists(bp) or json.load(open(bp, encoding='utf-8')) != want or \
                    not os.path.exists(os.path.join(ASSETS, base_f)) or not os.path.exists(os.path.join(ASSETS, orm_f)):
                print(f'{name}: stale'); bad += 1
            continue
        im = Image.open(bc).convert('RGB')
        im.save(os.path.join(ASSETS, base_f), 'JPEG', quality=BASE_Q)
        orm_512(orm, os.path.join(ASSETS, orm_f))
        open(bp, 'w', encoding='utf-8', newline='\n').write(json.dumps(want, indent=2) + '\n')
    # 3. the single-look pieces
    for name in SINGLE:
        src = {k: os.path.join(BAKED, f'{name}_{k}.png') for k in ('basecolor', 'orm', 'normal')}
        if not all(os.path.exists(p) for p in src.values()):
            print(f'{name}: missing its bake'); bad += 1; continue
        kit = os.path.join(ASSETS, f'KIT_MM_{name}_Baked_')
        if name in GLOW:
            bp = os.path.join(ASSETS, name + '.bmat')
            m = json.load(open(bp, encoding='utf-8'))
            want = glow(m, name, GLOW[name])
            if a.check:
                if m != want or not os.path.exists(kit + 'emissive.png'):
                    print(f'{name}: its glow is missing'); bad += 1
            else:
                glow_map(name)
                open(bp, 'w', encoding='utf-8', newline='\n').write(json.dumps(want, indent=2) + '\n')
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
