#!/usr/bin/env python3
"""TEXTURE STREAMING test assets (2026-11-26, tests/e2e_texture_streaming.js).

    python tests/fixtures/make_streaming_assets.py <assets dir> [rooms] [variants] [size px]

Writes, into a scratch project's assets/, one cover material per room — cover_r0.bmat …
cover_r<rooms-1>.bmat — each with `variants` base, normal and ORM layers (base_maps,
normal_maps, orm_maps), the shape of art's per-room cover arrays (<Blank>_covers_<room>.bmat).
10 rooms x 60 variants x 3 maps = 1,800 small PNGs: the request storm that made Edge refuse most
of a level's covers at boot. Generated per run, never committed. Deterministic.
"""
import json
import os
import random
import sys

from PIL import Image, ImageDraw


def main():
    out = sys.argv[1]
    rooms = int(sys.argv[2]) if len(sys.argv) > 2 else 10
    variants = int(sys.argv[3]) if len(sys.argv) > 3 else 60
    size = int(sys.argv[4]) if len(sys.argv) > 4 else 256
    # NOISE, so the PNGs are the size real cover maps are (~200 KB at 256 px): the storm is
    # about bytes in flight as much as request count, and 32 px flat images never tripped it
    rnd = random.Random(7)
    noise = [Image.frombytes('L', (size, size), bytes(rnd.getrandbits(8) for _ in range(size * size))) for _ in range(4)]
    os.makedirs(out, exist_ok=True)
    for r in range(rooms):
        names = {'base': [], 'normal': [], 'orm': []}
        for k in range(variants):
            hue = ((r * 37 + k * 11) % 200 + 30, (r * 53 + k * 7) % 200 + 30, (r * 17 + k * 29) % 200 + 30)
            n0, n1 = noise[k % 4], noise[(k + r + 1) % 4]
            base = Image.merge('RGB', (n0.point(lambda v, c=hue[0]: (v + c) // 2), n1.point(lambda v, c=hue[1]: (v + c) // 2),
                                       n0.point(lambda v, c=hue[2]: (c + 255 - v) // 2)))
            ImageDraw.Draw(base).rectangle([size // 8, size // 8 + (k % 8) * size // 24, size * 7 // 8, size // 8 + (k % 8 + 1) * size // 24], fill=(230, 200, 120))
            nrm = Image.merge('RGB', (n1.point(lambda v: 120 + v // 16), n0.point(lambda v: 120 + v // 16), Image.new('L', (size, size), 255)))
            orm = Image.merge('RGB', (Image.new('L', (size, size), 255), n0.point(lambda v: 100 + v // 3), n1.point(lambda v: v // 8)))
            for key, im in (('base', base), ('normal', nrm), ('orm', orm)):
                f = f'cover_r{r}_{key}_{k}.png'
                im.save(os.path.join(out, f))
                names[key].append(f)
        d = {'bmat': 1, 'base_color': [1, 1, 1], 'base_map': '', 'base_maps': names['base'],
             'normal_map': '', 'normal_maps': names['normal'], 'normal_scale': 1.0,
             'orm_map': '', 'orm_maps': names['orm'], 'roughness': 0.8, 'metallic': 0.0,
             'occlusion_strength': 1.0, 'emissive': [0, 0, 0], 'emissive_strength': 1.0,
             'emissive_map': '', 'uv_scale': [1, 1], 'wrap': 'clamp'}
        with open(os.path.join(out, f'cover_r{r}.bmat'), 'w', encoding='utf-8', newline='\n') as f:
            json.dump(d, f, indent=1)
            f.write('\n')
    print(f'{rooms} rooms x {variants} variants x 3 maps = {rooms * variants * 3} images -> {out}')


if __name__ == '__main__':
    main()
