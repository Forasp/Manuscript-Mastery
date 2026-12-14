"""Cut a held-book reading image out of its flat chroma-green ground (art/concepts/reading-ui, round 2 and on): a
transparent PNG trimmed to the book, its green fringe despilled, ready for the reading view to lay over the world.

    python art/tools/reading_cutout.py <image.png> ... [--out DIR] [--pad 12]

The ground's colour is read from the image's border. Alpha comes from the colour distance to it: under LO fully
clear, over HI fully solid, smooth between. That keeps a dark green cloth binding solid (it sits about 110 away).
Where the alpha is partial, green is pulled down to the brighter of red and blue, so no green halo is left.
"""
import argparse
import os

import numpy as np
from PIL import Image

LO, HI = 45.0, 95.0


def cutout(path, out_dir, pad=12):
    a = np.asarray(Image.open(path).convert('RGB'), np.float32)
    h, w = a.shape[:2]
    border = np.concatenate([a[:8].reshape(-1, 3), a[-8:].reshape(-1, 3), a[:, :8].reshape(-1, 3), a[:, -8:].reshape(-1, 3)])
    bg = np.median(border, 0)
    d = np.sqrt(((a - bg) ** 2).sum(-1))
    alpha = np.clip((d - LO) / (HI - LO), 0, 1)
    rgb = a.copy()
    edge = alpha < 0.999
    cap = np.maximum(rgb[..., 0], rgb[..., 2])
    rgb[..., 1] = np.where(edge, np.minimum(rgb[..., 1], cap), rgb[..., 1])   # despill the fringe
    ys, xs = np.where(alpha > 0.5)
    x0, x1 = max(0, xs.min() - pad), min(w, xs.max() + pad + 1)
    y0, y1 = max(0, ys.min() - pad), min(h, ys.max() + pad + 1)
    rgba = np.dstack([rgb, alpha * 255]).astype(np.uint8)[y0:y1, x0:x1]
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, os.path.basename(path))
    Image.fromarray(rgba, 'RGBA').save(out, optimize=True)
    return out, (x1 - x0, y1 - y0), [round(float(c)) for c in bg]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('images', nargs='+'); ap.add_argument('--out'); ap.add_argument('--pad', type=int, default=12)
    a = ap.parse_args()
    for p in a.images:
        out, size, bg = cutout(p, a.out or os.path.join(os.path.dirname(p), 'cut'), a.pad)
        print(out, size, 'ground', bg)


if __name__ == '__main__':
    main()
