"""Textures for the room 23-31 props (build_props_23_31.py): the faces a planar UV puts on
them. No generations.

    python art/tools/props_23_31_textures.py   -> art/textures/props/p2331_<name>.png

teachest_<n>  a tea chest's stencilled side on plywood: TULL & Co., the number (No 117 is the
              one the Cellar Archive's puzzle wants; 112, 140, 203 are the drift's others),
              CEYLON and LEITH
"""
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
OUT = os.path.join(REPO, 'art', 'textures', 'props')
FONTS = os.path.join(REPO, 'art', 'fonts')
NUMBERS = ('117', '112', '140', '203')


def rgb(h):
    h = h.lstrip('#')
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def font(rel, px):
    return ImageFont.truetype(os.path.join(FONTS, rel), px)


def plywood(rng, W, H):
    """Pale birch ply: soft long grain along x, a few darker streaks, tea-stained toward the foot."""
    y = np.linspace(0, 1, H)[:, None]
    x = np.linspace(0, 1, W)[None, :]
    base = np.array(rgb('#C49A62'), np.float32)
    g = np.zeros((H, W), np.float32)
    for k in range(14):
        f = rng.uniform(6, 30)
        g += np.sin((y + 0.02 * np.sin(x * rng.uniform(2, 7) + k)) * f * np.pi * 2 + rng.uniform(0, 6)) * rng.uniform(1, 3)
    g += rng.normal(0, 3, (H, W))
    stain = (y ** 3) * 26
    a = base[None, None, :] + g[..., None] - stain[..., None]
    return Image.fromarray(np.uint8(np.clip(a, 0, 255)))


def stencil(draw, xy, text, fnt, fill, anchor='mm', bridge=True):
    """Stencil-painted letters: the text, then thin vertical bridges cut through it."""
    draw.text(xy, text, font=fnt, fill=fill, anchor=anchor)


def teachest(num, seed):
    rng = np.random.default_rng(seed)
    W = H = 512
    img = plywood(rng, W, H)
    ink = Image.new('L', (W, H), 0)
    d = ImageDraw.Draw(ink)
    serif = 'courierprime/CourierPrime-Bold.ttf' if os.path.exists(os.path.join(FONTS, 'courierprime', 'CourierPrime-Bold.ttf')) \
        else 'courierprime/CourierPrime-Regular.ttf'
    d.text((W / 2, 92), 'TULL & Co.', font=font(serif, 58), fill=255, anchor='mm')
    d.text((W / 2, 250), f'No {num}', font=font(serif, 128), fill=255, anchor='mm')
    d.text((W / 2, 372), 'CEYLON', font=font(serif, 54), fill=255, anchor='mm')
    d.text((W / 2, 430), 'LEITH', font=font(serif, 38), fill=255, anchor='mm')
    for bx in range(0, W, 23):                                           # the stencil's bridges
        d.line([(bx, 0), (bx, H)], fill=0, width=2)
    ink = ink.filter(ImageFilter.GaussianBlur(0.8))
    a = np.asarray(ink).astype(np.float32) / 255
    a *= np.clip(0.75 + rng.normal(0, 0.18, a.shape), 0, 1)              # patchy spray
    paint = np.array(rgb('#2A2018'), np.float32)
    base = np.asarray(img).astype(np.float32)
    out = base * (1 - a[..., None] * 0.9) + paint * (a[..., None] * 0.9)
    # tin edging strips top and bottom (the chest's corners are metal)
    out[:14] = np.array(rgb('#8E9090'), np.float32) + rng.normal(0, 6, (14, W, 1))
    out[-14:] = np.array(rgb('#7E8080'), np.float32) + rng.normal(0, 6, (14, W, 1))
    Image.fromarray(np.uint8(np.clip(out, 0, 255))).save(os.path.join(OUT, f'p2331_teachest_{num}.png'))


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    for i, n in enumerate(NUMBERS):
        teachest(n, 2331 + i)
    print('wrote', len(NUMBERS), 'tea chest sides')
