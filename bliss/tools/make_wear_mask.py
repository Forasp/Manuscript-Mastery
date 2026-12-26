#!/usr/bin/env python3
"""Make the default WEAR MASK for a material's wear layer (docs/lighting.md ▸ Wear).

A tileable RGBA image, every channel a greyscale mask the shader reads in world space:
  R  grime   large soft blotches (dirt, soot, the look of age)
  G  scratches  thin strokes, all within 23 degrees of level (scrapes, not runs), in clusters
  B  stains  sparse patches with soft edges (water, rust, spills; stretched into drips on walls)
  A  chips   fine broken noise, thresholded at edges into chipped paint
Every channel wraps at the image's edges, so the mask tiles with no seam. The same seed gives the same image.

    python bliss/tools/make_wear_mask.py OUT.png [--size 1024] [--seed 7]

Needs numpy and Pillow. The image is generated, so it is the project's own (no third-party source).
"""
import argparse
import numpy as np
from PIL import Image


def periodic_noise(n, cells, rng):
    """Value noise that wraps: a cells x cells lattice, smoothly interpolated over an n x n image."""
    g = rng.random((cells, cells)).astype(np.float32)
    x = np.arange(n, dtype=np.float32) * cells / n
    i0 = np.floor(x).astype(int)
    f = x - i0
    f = f * f * (3 - 2 * f)                     # smoothstep
    i1 = (i0 + 1) % cells
    i0 %= cells
    rows = g[i0][:, i0] * (1 - f)[None, :] + g[i0][:, i1] * f[None, :]
    rows2 = g[i1][:, i0] * (1 - f)[None, :] + g[i1][:, i1] * f[None, :]
    return rows * (1 - f)[:, None] + rows2 * f[:, None]


def fbm(n, cells, rng, octaves=5, gain=0.55):
    out = np.zeros((n, n), np.float32)
    amp, total = 1.0, 0.0
    for o in range(octaves):
        c = cells << o
        if c > n:
            break
        out += amp * periodic_noise(n, c, rng)
        total += amp
        amp *= gain
    return out / total


def norm(a):
    lo, hi = np.percentile(a, 1), np.percentile(a, 99)
    return np.clip((a - lo) / max(hi - lo, 1e-6), 0, 1)


def scratches(n, rng, count):
    """Thin strokes, drawn wrapping at the edges, in a few clusters."""
    img = np.zeros((n, n), np.float32)
    centres = rng.random((12, 2)) * n
    for _ in range(count):
        cx, cy = centres[rng.integers(len(centres))] + rng.normal(0, n * 0.08, 2)
        ang = float(np.clip(rng.normal(0.0, 0.2), -0.4, 0.4))     # level-ish only: an upright stroke reads as a run
        rng.random()                                                # (the old upright pick's draw: the other channels keep their noise)
        length = rng.uniform(n * 0.02, n * 0.11)
        val = rng.uniform(0.45, 1.0)
        steps = int(length * 1.5) + 1
        for t in np.linspace(0, 1, steps):
            x = int(cx + np.cos(ang) * length * t) % n
            y = int(cy + np.sin(ang) * length * t) % n
            img[y, x] = max(img[y, x], val * (1 - 0.4 * t))
    # a hair of blur: a stroke two pixels wide at its core, soft at its sides
    k = np.array([0.25, 0.5, 0.25], np.float32)
    img = sum(np.roll(img, d, 0) * w for d, w in zip((-1, 0, 1), k))
    img = sum(np.roll(img, d, 1) * w for d, w in zip((-1, 0, 1), k))
    return np.clip(img * 1.6, 0, 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('out')
    ap.add_argument('--size', type=int, default=1024)
    ap.add_argument('--seed', type=int, default=7)
    a = ap.parse_args()
    n = a.size
    rng = np.random.default_rng(a.seed)
    grime = norm(fbm(n, 4, rng, 6))
    marks = scratches(n, rng, int(900 * (n / 1024) ** 2))
    stains = norm(fbm(n, 6, rng, 5, 0.6))
    stains = np.clip((stains - 0.55) * 2.6, 0, 1) ** 1.3          # sparse patches
    chips = norm(fbm(n, 16, rng, 4, 0.6))
    rgba = np.stack([grime, marks, stains, chips], -1)
    Image.fromarray((rgba * 255 + 0.5).astype(np.uint8), 'RGBA').save(a.out, optimize=True)
    print(f'wear mask: {a.out} ({n} x {n}, seed {a.seed})')


if __name__ == '__main__':
    main()
