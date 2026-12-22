#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""THE REACTION MASS VOLUMES' PAGE EDGES, pale paper (the lead on #291's pictures, 2026-12-21: the floor's heaps read as black
bricks, the house's yellow-edged books read as books at a glance): on each form x style's baked base map, the faces of its
page block -- top, bottom and fore-edge -- are painted a worn paper colour with faint page lines; the boards and the spine
keep their look.

Every size of a style shares its master's maps (tools/rm_volume_maps.py), but the sizes' UVs shift a little with their
thickness: a texel is painted where some size puts a page face and no size puts a board, the spine or anything else.
In the game a volume's page faces are +Y (top), -Y (bottom) and +Z (the fore-edge; the spine is -Z, the front board -X).

The page block's fore-edge samples the map's last column (u = 1): the volumes' materials clamp, so a repeating map does not
blend that column with the board at u = 0.

Writes the pixels outright (not over what is there), so it may run again; run it after tools/import_kit.py and
tools/rm_volume_maps.py, as those rewrite the maps.

    python tools/rm_page_edges.py            # KIT_MM_SM_Vol_X_<Style>_Baked_base.jpg, each style
    python tools/rm_page_edges.py --check    # exit 1 if a style's page faces are not painted"""
import glob
import json
import os
import re
import sys

import numpy as np
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, 'project', 'assets')
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import case_backs  # noqa: E402

PAPER = np.array([214, 202, 172], float)        # worn paper, a little yellowed
SIZE = re.compile(r'^SM_Vol_X_([A-Za-z]+)_\d+_\d+$')


def triangles(name):
    """(page triangles, other triangles) of a size's book part, each as its three UVs."""
    _ver, v, idx, _tex, _tail = case_backs.read(open(os.path.join(ASSETS, name + '.bmesh'), 'rb').read())
    page, other = [], []
    for k in range(0, len(idx), 3):
        a, b, c = (v[i] for i in idx[k:k + 3])
        ny, nz = (sum(p[j] for p in (a, b, c)) / 3 for j in (4, 5))
        (page if abs(ny) > 0.9 or nz > 0.9 else other).append([(p[6], p[7]) for p in (a, b, c)])
    return page, other


def masks(style, w, h):
    page, keep = Image.new('L', (w, h)), Image.new('L', (w, h))
    dp, dk = ImageDraw.Draw(page), ImageDraw.Draw(keep)
    for f in sorted(glob.glob(os.path.join(ASSETS, f'SM_Vol_X_{style}_*.bmesh'))):
        n = os.path.basename(f)[:-6]
        if not SIZE.match(n):
            continue
        p, o = triangles(n)
        for t in p:
            dp.polygon([(u * w, v * h) for u, v in t], fill=255)
        for t in o:
            dk.polygon([(u * w, v * h) for u, v in t], fill=255)
    return np.asarray(page) > 0, np.asarray(keep) > 0


def paper(h, w, seed):
    """Paper with faint page lines across the strip's long way, and a little grime."""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w]
    lines = 0.93 + 0.07 * np.sin((x + y) * 1.9 + rng.random() * 6) ** 8
    grime = 0.9 + 0.1 * rng.random((h, w))
    return np.clip(PAPER[None, None, :] * (lines * grime)[..., None], 0, 255)


def main():
    check = '--check' in sys.argv
    styles = sorted({SIZE.match(os.path.basename(f)[:-6]).group(1) for f in glob.glob(os.path.join(ASSETS, 'SM_Vol_X_*.bmesh'))
                     if SIZE.match(os.path.basename(f)[:-6])})
    bad = 0
    for i, st in enumerate(styles):
        p = os.path.join(ASSETS, f'KIT_MM_SM_Vol_X_{st}_Baked_base.jpg')
        im = np.asarray(Image.open(p).convert('RGB')).astype(float)
        h, w, _ = im.shape
        page, keep = masks(st, w, h)
        paint = page & ~keep
        if check:
            bad += sum(json.load(open(f, encoding='utf-8')).get('wrap') != 'clamp' for f in glob.glob(os.path.join(ASSETS, f'SM_Vol_X_{st}*.bmat'))
                       if SIZE.match(os.path.basename(f)[:-5]) or os.path.basename(f)[:-5] == f'SM_Vol_X_{st}')
            mean = im[paint].mean(0) if paint.any() else np.zeros(3)
            ok = paint.any() and np.abs(mean - PAPER * 0.88).max() < 30
            print(f'{st}: page faces {"pale" if ok else "NOT painted"} ({paint.sum()} texels, mean {mean.round()})')
            bad += not ok
            continue
        clamp = 0
        for f in glob.glob(os.path.join(ASSETS, f'SM_Vol_X_{st}*.bmat')):
            n = os.path.basename(f)[:-5]
            if n != f'SM_Vol_X_{st}' and not SIZE.match(n):
                continue
            m = json.load(open(f, encoding='utf-8'))
            if m.get('wrap') != 'clamp':
                m['wrap'] = 'clamp'
                open(f, 'w', encoding='utf-8', newline='\n').write(json.dumps(m, indent=2) + '\n')
                clamp += 1
        im[paint] = paper(h, w, 1000 + i)[paint]
        Image.fromarray(im.astype(np.uint8)).save(p, quality=92)
        print(f'{st}: {paint.sum()} texels of page edge ({100 * paint.mean():.1f}% of the map), {(page & keep).sum()} left to the boards; {clamp} materials set to clamp')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
