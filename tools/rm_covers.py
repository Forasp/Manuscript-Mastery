#!/usr/bin/env python3
"""THE REACTION MASS COVERS, on the front boards of its volumes (the author, 2026-12-21: "Fit them"): one painted cover per
chapter (made in Tripo Studio from the author's character cards), on every volume of that chapter, the front board only.

  - Each volume size's dressing (dressing(): its cover quad, and the spine plate's "REACTION MASS" and number squares), meshes
    at the book's own origin, so the hands carry them with the book.
  - RM_Cover_<Part>_<n>: one material a chapter, its image project/assets/RM_Cover_<Part>_<n>.jpg (the author's: all rights
    reserved, REUSE.toml).

    python tools/rm_covers.py <folder of RM_Cover_<Part>_<Roman>.jpg>    the images (600 x 800) and materials
    python tools/rm_covers.py --mesh                                     RM_SpineTitle and every size's dressing"""
import json
import os
import re
import sys

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, 'project', 'assets')
ROMAN = ['I', 'II', 'III', 'IV', 'V']
W, H = 600, 800


def spine_title():
    """THE SPINE'S TITLE (the approved plate, art's look 3: "REACTION MASS" over the volume's number): one small texture shared by
    every volume, in the house's paper number-plate look (art/tools/bindings.py numeral_atlas: #E4DAC0, ink #2A241E, a ruled
    box), the spine title's Cinzel. Its material repeats: the label quad's U runs 2..3, which a material without regions wraps."""
    from PIL import Image, ImageDraw, ImageFont
    S_ = 256
    img = Image.new('RGB', (S_, S_), (228, 218, 192))
    d = ImageDraw.Draw(img)
    ink = (42, 36, 30)
    d.rectangle((8, 8, S_ - 9, S_ - 9), outline=ink, width=10)
    f = ImageFont.truetype(os.path.join(ROOT, 'art', 'fonts', 'cinzel', 'Cinzel[wght].ttf'), 10)
    for size in range(80, 10, -1):
        f = ImageFont.truetype(os.path.join(ROOT, 'art', 'fonts', 'cinzel', 'Cinzel[wght].ttf'), size)
        try:
            f.set_variation_by_axes([700])
        except Exception:
            pass
        if d.textlength('REACTION', font=f) <= S_ - 56:
            break
    d.text((S_ / 2, S_ * 0.36), 'REACTION', font=f, fill=ink, anchor='mm')
    d.text((S_ / 2, S_ * 0.66), 'MASS', font=f, fill=ink, anchor='mm')
    img.resize((128, 128), Image.LANCZOS).save(os.path.join(ASSETS, 'RM_SpineTitle.png'))
    mat = {'bmat': 1, 'base_color': [1.0, 1.0, 1.0], 'base_map': 'RM_SpineTitle.png', 'normal_map': '', 'normal_scale': 1.0,
           'orm_map': '', 'roughness': 0.55, 'metallic': 0.0, 'occlusion_strength': 1.0, 'emissive': [0.0, 0.0, 0.0],
           'emissive_strength': 1.0, 'emissive_map': '', 'uv_scale': [1, 1], 'wrap': 'repeat',
           'source': 'Reaction Mass: the spine title on the volumes\' plates (tools/rm_covers.py)', 'cast_shadows': False}
    open(os.path.join(ASSETS, 'RM_SpineTitle.bmat'), 'w', encoding='utf-8', newline='\n').write(json.dumps(mat, indent=2) + '\n')
    print('wrote RM_SpineTitle')


GAP = 0.0008                     # a dressing quad's lift off the face it lies on (a fight-free gap)
SIZE = re.compile(r'^SM_Vol_X_([A-Za-z]+)_(\d+)_(\d+)$')
# WHERE THE PLATE GOES on each style's spine, in its baked map's UV (u0, v0, u1, v1): Plated's own painted plate (the lead,
# 12-22: "each spine reads as one plate" -- the labels on it, art's separate plate part hidden); Cased has no plate, the same
# place; Strapped, the gap between its two straps
PLATE_UV = {'Plated': (200 / 512, 118 / 512, 282 / 512, 190 / 512), 'Cased': (200 / 512, 118 / 512, 282 / 512, 190 / 512),
            'Strapped': (200 / 512, 150 / 512, 282 / 512, 240 / 512)}


def dressing():
    """EACH VOLUME SIZE'S DRESSING, three one-quad meshes in the game's own frame (the size's front board is its -X face, its spine
    -Z, its spine plate art's part -1), each at the book's origin -- so they are the book's "~N" parts, which the hands carry with it
    (src/mm_player.cpp each_drawn_part: a part attached keeps the book's offset, not its own):
      SM_RM_Dress_<size>_Cover  the front board, 6 mm in from its edges and clear of the spine's curve: a chapter's RM_Cover_*;
      SM_RM_Dress_<size>_Title  the plate's top square (the plate: PLATE_UV, on the spine itself; art's part -1 is hidden), its U in 2..3 (RM_SpineTitle repeats it): "REACTION MASS";
      SM_RM_Dress_<size>_Num    the plate's bottom square, its U in 2..3: the binding's number-plate region, at the volume's cell.
    Written as .bmesh directly (tools/case_backs.py's format), from the size's own .bmesh."""
    sys.path.insert(0, os.path.join(ROOT, 'tools'))
    import case_backs
    blank = open(os.path.join(ASSETS, 'RM_SpineTitle.bmat'), encoding='utf-8').read()
    n = 0
    for f in sorted(os.listdir(ASSETS)):
        name = f[:-6]
        if not (f.endswith('.bmesh') and SIZE.match(name)):
            continue
        v = case_backs.read(open(os.path.join(ASSETS, f), 'rb').read())[1]
        x0 = min(p[0] for p in v)
        face = [p for p in v if abs(p[0] - x0) < 1e-4]
        y0, y1 = min(p[1] for p in face) + 0.006, max(p[1] for p in face) - 0.006
        z0, z1 = min(p[2] for p in face) + 0.014, max(p[2] for p in face) - 0.006
        x = x0 - GAP
        cover = [(x, y0, z0, -1, 0, 0, 0, 1), (x, y0, z1, -1, 0, 0, 1, 1), (x, y1, z1, -1, 0, 0, 1, 0), (x, y1, z0, -1, 0, 0, 0, 0)]
        # the spine's faces map its map's UV to the spine (an affine fit, exact on its flat faces): the plate's corners there
        idx = case_backs.read(open(os.path.join(ASSETS, f), 'rb').read())[2]
        sp = [v[i] for k in range(0, len(idx), 3) if all(v[j][5] < -0.5 for j in idx[k:k + 3]) for i in idx[k:k + 3]]
        A = np.linalg.lstsq(np.array([[q[6], q[7], 1.0] for q in sp]), np.array([[q[0], q[1]] for q in sp]), rcond=None)[0]
        u0, v0, u1, v1 = PLATE_UV[SIZE.match(name).group(1)]
        (ax, ay), (bx, by) = np.array([u0, v0, 1.0]) @ A, np.array([u1, v1, 1.0]) @ A
        px0, px1, py0, py1 = min(ax, bx), max(ax, bx), min(ay, by), max(ay, by)
        pz = min(q[2] for q in sp) - GAP
        side = min(0.8 * (px1 - px0), (py1 - py0 - 0.006) / 2)      # two squares stacked, the title over the number
        cx, h = (px0 + px1) / 2, side / 2

        def square(cy):
            return [(cx + h, cy - h, pz, 0, 0, -1, 2.0, 1), (cx - h, cy - h, pz, 0, 0, -1, 2.999, 1),
                    (cx - h, cy + h, pz, 0, 0, -1, 2.999, 0), (cx + h, cy + h, pz, 0, 0, -1, 2.0, 0)]
        dress = name.replace('SM_Vol_X_', 'SM_RM_Dress_')
        my = (py0 + py1) / 2
        for part, quad in (('Cover', cover), ('Title', square(my + h + 0.0015)), ('Num', square(my - h - 0.0015))):
            out = os.path.join(ASSETS, f'{dress}_{part}')
            open(out + '.bmesh', 'wb').write(case_backs.write(1, quad, [0, 1, 2, 0, 2, 3], b'', b''))
            open(out + '.bmat', 'w', encoding='utf-8', newline='\n').write(blank)
            n += 1
    print(f'rm_covers: {n} dressing quads')


def covers(src):
    from PIL import Image
    n = 0
    for f in sorted(os.listdir(src)):
        if not (f.startswith('RM_Cover_') and f.endswith('.jpg')):
            continue
        part, roman = f[:-4].split('_')[2:4]
        name = f'RM_Cover_{part}_{ROMAN.index(roman) + 1}'
        im = Image.open(os.path.join(src, f)).convert('RGB').resize((W, H), Image.LANCZOS)
        im.save(os.path.join(ASSETS, name + '.jpg'), quality=86, optimize=True)
        mat = {'bmat': 1, 'base_color': [1.0, 1.0, 1.0], 'base_map': name + '.jpg', 'normal_map': '', 'normal_scale': 1.0,
               'orm_map': '', 'roughness': 0.72, 'metallic': 0.0, 'occlusion_strength': 1.0, 'emissive': [0.0, 0.0, 0.0],
               'emissive_strength': 1.0, 'emissive_map': '', 'uv_scale': [1, 1], 'wrap': 'clamp',
               'source': f'Reaction Mass: the cover of {part} {roman} (the author\'s: all rights reserved)', 'cast_shadows': False}
        open(os.path.join(ASSETS, name + '.bmat'), 'w', encoding='utf-8', newline='\n').write(json.dumps(mat, indent=2) + '\n')
        n += 1
    print(f'rm_covers: {n} covers')
    return 0 if n == 22 else 1


if __name__ == '__main__':
    if '--mesh' in sys.argv:
        spine_title()
        dressing()
        sys.exit(0)
    sys.exit(covers(sys.argv[1]))
