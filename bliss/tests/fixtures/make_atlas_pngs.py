#!/usr/bin/env python3
"""Two layers of a 4 x 4 cover ATLAS for tests/e2e_atlas.js (docs/lighting.md ▸ Atlases):

    python tests/fixtures/make_atlas_pngs.py <dir>     -> <dir>/atlas_l0.png, <dir>/atlas_l1.png

256 x 256 each, tiles 64 x 64 px, every tile one solid colour (its padding is the tile's own
colour, as an atlas baker's edge padding would be). Variant v is tile v % 16 of layer v // 16.
The colours the test reads: 0 white, 5 red, 10 green, 15 blue, 16 yellow, 21 cyan, 31 magenta.
Around variant 5 (tile (1, 1)) the four neighbours are bright green, so a sample that strays
out of tile 5 (no padding, an uncapped mip) turns its red toward green. Every other tile is
dark grey.
"""
import os
import sys
from PIL import Image

COLOURS = {0: (255, 255, 255), 5: (230, 20, 20), 10: (20, 210, 20), 15: (30, 40, 240),
           16: (235, 220, 20), 21: (20, 220, 225), 31: (225, 20, 220)}
NEIGHBOURS_OF_5 = (1, 4, 6, 9)
GREEN = (0, 255, 0)
GREY = (45, 45, 45)
TILE, N = 64, 4


def main(out):
    os.makedirs(out, exist_ok=True)
    for layer in range(2):
        im = Image.new('RGB', (TILE * N, TILE * N), GREY)
        for t in range(N * N):
            v = layer * N * N + t
            c = COLOURS.get(v, GREEN if (layer == 0 and t in NEIGHBOURS_OF_5) else GREY)
            x, y = (t % N) * TILE, (t // N) * TILE
            im.paste(c, (x, y, x + TILE, y + TILE))
        im.save(os.path.join(out, f'atlas_l{layer}.png'))
    print(f'{out}: atlas_l0.png, atlas_l1.png (4 x 4 tiles of 64 px)')


if __name__ == '__main__':
    main(sys.argv[1])
