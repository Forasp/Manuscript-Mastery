#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The Reaction Mass volumes' maps, after tools/import_kit.py (2026-12-21).

art/blender/scripts/fit_tripo_rm_book.py writes one textured master per style (SM_Vol_X_<Style>.glb, its baked maps
embedded) and every size of it WITHOUT images (SM_Vol_X_<Style>_<cm>_<mm>.glb, ~6 KB rather than ~1 MB each: 160-odd
of them). import_kit stores the master's maps once (KIT_MM_SM_Vol_X_<Style>_Baked_*); this points each size's book
part at the same maps and factors as its master's, so all of a style's sizes share one set.

    python tools/rm_volume_maps.py            # every imported SM_Vol_X_* size
    python tools/rm_volume_maps.py --check    # exit 1 if any size's maps differ from its master's
"""
import argparse
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, 'project', 'assets')
KEYS = ('base_color', 'base_map', 'normal_map', 'normal_scale', 'orm_map', 'roughness', 'metallic',
        'occlusion_strength', 'uv_scale', 'wrap')
SIZE = re.compile(r'^SM_Vol_X_([A-Za-z]+)_\d+_\d+\.bmat$')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    masters, bad, done = {}, 0, 0
    for f in sorted(os.listdir(ASSETS)):
        m = SIZE.match(f)
        if not m:
            continue
        st = m.group(1)
        if st not in masters:
            mp = os.path.join(ASSETS, f'SM_Vol_X_{st}.bmat')
            if not os.path.exists(mp):
                print(f'{f}: no master SM_Vol_X_{st}.bmat (import the master first)')
                bad += 1
                continue
            masters[st] = json.load(open(mp, encoding='utf-8'))
        src = masters[st]
        p = os.path.join(ASSETS, f)
        b = json.load(open(p, encoding='utf-8'))
        want = dict(b, **{k: src[k] for k in KEYS if k in src})
        if want != b:
            if a.check:
                print(f'{f}: its maps are not its master\'s')
                bad += 1
                continue
            open(p, 'w', encoding='utf-8', newline='\n').write(json.dumps(want, indent=2) + '\n')
            done += 1
    print(f'rm_volume_maps: {done} pointed at their masters, {bad} problems')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
