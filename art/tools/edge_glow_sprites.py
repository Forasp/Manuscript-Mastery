#!/usr/bin/env python3
"""THE EDGE GLOW's sprites (design ruling, r41: "the edges of the screen don't glow in the direction of an off-screen shelf ...
instead we see a tiny little arrow"): a soft band, white (src/mm_hud.cpp tints it the HUD's amber), opaque at the
screen's edge and fading inward, even along its length: where two sides glow, their bands overlap at the corner and
add, so the corner reads as the way to turn.

    python -I art/tools/edge_glow_sprites.py      -> project/sprites/hud_edge_glow_{l,r,u,d}.png
"""
import os

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, 'project', 'sprites')
DEPTH, LENGTH = 128, 8          # across the band (edge -> inward), along it (stretched: even along its length)


def main():
    left = Image.new('RGBA', (DEPTH, LENGTH))
    up = Image.new('RGBA', (LENGTH, DEPTH))
    for i in range(DEPTH):
        t = i / (DEPTH - 1)
        a = (1.0 - t) ** 2.4 * (1.0 - 0.15 * t)        # strongest at the edge, a long soft tail inward, nothing at the end
        v = int(round(255 * a))
        for j in range(LENGTH):
            left.putpixel((i, j), (255, 255, 255, v))
            up.putpixel((j, i), (255, 255, 255, v))
    os.makedirs(OUT, exist_ok=True)
    left.save(os.path.join(OUT, 'hud_edge_glow_l.png'))
    left.transpose(Image.Transpose.FLIP_LEFT_RIGHT).save(os.path.join(OUT, 'hud_edge_glow_r.png'))
    up.save(os.path.join(OUT, 'hud_edge_glow_u.png'))
    up.transpose(Image.Transpose.FLIP_TOP_BOTTOM).save(os.path.join(OUT, 'hud_edge_glow_d.png'))
    print('wrote', ', '.join(f'hud_edge_glow_{s}.png' for s in 'lrud'))


if __name__ == '__main__':
    main()
