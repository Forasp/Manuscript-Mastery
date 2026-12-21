#!/usr/bin/env python3
"""The Reaction Mass room's chapter plaques: one image per chapter case (dim, dirty amber glass, lit from behind, the part,
numeral and title etched dark into it), for SM_RM_Bookcase's plaque part (SM_RM_Bookcase_<L>-1 on the Tripo cases, UV 0-1 over its face).
Each image is both the plaque's base colour and its emission. The titles come from art/layouts/reaction-mass.json
("chapter case: <part> <n>: <title> (").

  python art/tools/rm_plaques.py      -> project/assets/RM_Plaque_<Part>_<n>.png (1024 x 216)

The titles are the author's (Reaction Mass, all rights reserved): REUSE.toml carries these images with the book."""
import json
import os
import re
import unicodedata

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
FONT = os.path.join(ROOT, 'art', 'fonts', 'spacegrotesk', 'SpaceGrotesk[wght].ttf')
W, H = 1024, 216                      # (the lead, sheet 2: unreadable past two metres: twice the pixels, bolder, bigger)
ROMAN = ['I', 'II', 'III', 'IV', 'V', 'VI', 'VII', 'VIII', 'IX', 'X']


def slug(s):
    return ''.join(c for c in unicodedata.normalize('NFKD', s) if c.isalnum())


def font(size, weight=600):
    f = ImageFont.truetype(FONT, size)
    try:
        f.set_variation_by_axes([weight])
    except Exception:
        pass
    return f


def plate(seed):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:H, 0:W]
    glow = np.exp(-(((x - W / 2) / (W * 0.55)) ** 2 + ((y - H / 2) / (H * 0.9)) ** 2))       # brighter in the middle
    base = np.array([0.36, 0.21, 0.07]) + np.array([0.30, 0.18, 0.05]) * glow[..., None]
    grime = np.asarray(Image.fromarray((rng.random((H // 8, W // 8)) * 255).astype(np.uint8)).resize((W, H), Image.BICUBIC)) / 255.0
    base *= (0.72 + 0.28 * grime)[..., None]
    edge = np.minimum(np.minimum(x, W - 1 - x) / 44.0, np.minimum(y, H - 1 - y) / 28.0).clip(0, 1)  # soot at its rim
    base *= (0.45 + 0.55 * edge)[..., None]
    im = Image.fromarray((base.clip(0, 1) * 255).astype(np.uint8), 'RGB')
    d = ImageDraw.Draw(im)
    for _ in range(14):                                                                          # scratches in the glass
        x0, y0 = rng.uniform(0, W), rng.uniform(0, H)
        a, L = rng.uniform(-0.5, 0.5), rng.uniform(10, 70)
        d.line((x0, y0, x0 + L * np.cos(a), y0 + L * np.sin(a)), fill=(150, 104, 52), width=2)
    return im


def plaque(part, n, title, path, seed):
    im = plate(seed)
    txt = Image.new('L', (W, H), 0)
    d = ImageDraw.Draw(txt)
    head = f'{part.upper()} \u00b7 {ROMAN[n - 1]}'
    t = title.upper()
    f1 = font(64, 700)
    size = 92
    while size > 30 and d.textlength(t, font=font(size, 700)) > W - 60:
        size -= 1
    f2 = font(size, 700)
    d.text((W / 2, 58), head, font=f1, fill=255, anchor='mm')
    d.text((W / 2, 150), t, font=f2, fill=255, anchor='mm')
    m = np.asarray(txt) / 255.0
    rng = np.random.default_rng(seed + 1)
    wear = np.asarray(Image.fromarray((rng.random((H // 6, W // 6)) * 255).astype(np.uint8)).resize((W, H), Image.BICUBIC)) / 255.0
    m = m * (0.88 + 0.12 * wear)                                                                 # the etching worn unevenly
    a = np.asarray(im).astype(float) / 255.0
    a = a * (1 - 0.92 * m[..., None]) + np.array([0.03, 0.02, 0.01]) * 0.92 * m[..., None]
    out = Image.fromarray((a.clip(0, 1) * 255).astype(np.uint8), 'RGB').filter(ImageFilter.GaussianBlur(0.4))
    out.save(path)


def main():
    lay = json.load(open(os.path.join(ROOT, 'art', 'layouts', 'reaction-mass.json'), encoding='utf-8'))
    out = os.path.join(ROOT, 'project', 'assets')
    made = []
    for i, p in enumerate(lay['pieces']):
        m = re.match(r'chapter case: (\S+) (\d+): (.*?) \(', p.get('note') or '')
        if not m:
            continue
        part, n, title = m.group(1), int(m.group(2)), m.group(3)
        name = f'RM_Plaque_{slug(part)}_{n}.png'
        plaque(part, n, title, os.path.join(out, name), 1000 + i)
        made.append((name, part, n, title))
    for r in made:
        print(*r, sep='\t')


if __name__ == '__main__':
    main()
