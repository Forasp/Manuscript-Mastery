"""A linen weave source for texture_tool.py (no generation): art/textures/source/T_Linen_proc.png.

Plain weave, 128 threads a tile each way (one tile = materials.json tile_m), each thread a little
thicker or thinner along its length (linen's slubs), warp and weft a touch different in tone, faint
broad softness. Seamless by construction (every pattern repeats on the tile), so texture_tool builds
it with make_tileable false.

    python art/tools/linen_source.py && python art/tools/texture_tool.py build --only linen_weave
"""
import os

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'textures', 'source', 'T_Linen_proc.png')
S, N = 1024, 128                      # pixels, threads per tile
P = S // N                            # pixels per thread


def wrapped_noise(rng, n, scale):
    """Tileable smooth noise in 0..1 at `scale` cells per tile."""
    g = rng.random((scale, scale)).astype(np.float32)
    g = np.pad(g, ((0, 1), (0, 1)), mode='wrap')
    im = Image.fromarray((g * 255).astype(np.uint8)).resize((n + n // scale, n + n // scale), Image.BICUBIC)
    return np.asarray(im, np.float32)[:n, :n] / 255.0


def main():
    rng = np.random.default_rng(1817)
    y, x = np.mgrid[0:S, 0:S]
    ti, tj = y // P, x // P                       # weft row, warp column
    fy, fx = (y % P) / P, (x % P) / P             # position across a thread
    # slubs: each thread's thickness wanders along its length (periodic, so the tile wraps)
    warp_slub = np.stack([np.interp(np.arange(S), np.linspace(0, S, 9), np.r_[r, r[0]])
                          for r in rng.uniform(0.75, 1.15, (N, 8))])          # (N, S): warp thread j at row y
    weft_slub = np.stack([np.interp(np.arange(S), np.linspace(0, S, 9), np.r_[r, r[0]])
                          for r in rng.uniform(0.75, 1.15, (N, 8))])          # (N, S): weft thread i at column x
    ww = warp_slub[tj, y]
    wf = weft_slub[ti, x]
    # a thread's round profile across its width, scaled by its slub
    warp_h = np.clip(1 - ((fx - 0.5) * 2 / np.clip(ww, 0.5, 1.2)) ** 2, 0, 1)
    weft_h = np.clip(1 - ((fy - 0.5) * 2 / np.clip(wf, 0.5, 1.2)) ** 2, 0, 1)
    over = ((ti + tj) % 2 == 0)                   # plain weave: warp over where even
    h = np.where(over, warp_h * 0.9 + weft_h * 0.35, weft_h * 0.9 + warp_h * 0.35)
    warp_tone = rng.uniform(0.93, 1.05, N)[tj]
    weft_tone = rng.uniform(0.95, 1.04, N)[ti]
    tone = np.where(over, warp_tone, weft_tone)
    base = np.array([238, 232, 218], np.float32) / 255.0                       # #EEE8DA, the old flat linen
    soft = 0.97 + 0.05 * wrapped_noise(rng, S, 4)                              # broad softness
    a = base[None, None, :] * (0.82 + 0.18 * h)[..., None] * tone[..., None] * soft[..., None]
    a *= (0.985 + 0.03 * wrapped_noise(rng, S, 64))[..., None]                 # fibre fuzz
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    Image.fromarray(np.uint8(np.clip(a, 0, 1) * 255 + 0.5)).save(OUT)
    print('wrote', os.path.relpath(OUT))


if __name__ == '__main__':
    main()
