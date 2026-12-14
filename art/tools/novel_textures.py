"""Textures for Novel's art pass (build_novel.py, build_novel_kinds.py). No generations.

    python art/tools/novel_textures.py   -> art/textures/props/novel_<name>.png

eye_<kind>      an eye's front, planar-mapped onto the eyeball: iris (its colour and a darker ring), the
                pupil (a cat's and a fox's slit, a hare's and a terrier's round) and a wet highlight
                kinds: cat (amber-green), fox (amber), hare (dark brown), terrier (the hare's, darker)
collar_ribbon   the collar's woven ribbon, along u: straw, madder and woad in a plain weave with picot
                edges (writing: the collar's three colours), seamless along its length
calico_normal   fur: fine strands running one way, tileable, a tangent-space normal for the calico and the
                kinds' coats (the bake folds it into each mesh's atlas normal)
"""
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'textures', 'props')


def rgb(h):
    h = h.lstrip('#')
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def eye(iris, ring, pupil, S=256):
    img = Image.new('RGB', (S, S), rgb('#F2EEE4'))           # the white, all but hidden by the lids
    d = ImageDraw.Draw(img)
    c, r = S / 2, S * 0.46
    yy, xx = np.mgrid[0:S, 0:S]
    rr = np.hypot(xx - c, yy - c) / r
    a = np.asarray(img).astype(np.float32)
    ic, rc = np.array(rgb(iris), np.float32), np.array(rgb(ring), np.float32)
    rng = np.random.default_rng(3)
    ang = np.arctan2(yy - c, xx - c)
    streak = 0.85 + 0.15 * np.sin(ang * 40 + rng.uniform(0, 6))      # the iris's radial fibres
    t = np.clip((rr - 0.55) / 0.45, 0, 1)[..., None]
    col = (ic * (1 - t) + rc * t) * streak[..., None]
    a = np.where((rr <= 1.0)[..., None], col, a)
    img = Image.fromarray(np.uint8(np.clip(a, 0, 255)))
    d = ImageDraw.Draw(img)
    if pupil == 'slit':
        d.ellipse((c - S * 0.07, c - S * 0.36, c + S * 0.07, c + S * 0.36), fill=(10, 8, 8))
    else:
        d.ellipse((c - S * 0.26, c - S * 0.26, c + S * 0.26, c + S * 0.26), fill=(10, 8, 8))
    d.ellipse((c - S * 0.2, c - S * 0.3, c - S * 0.06, c - S * 0.16), fill=(250, 250, 246))   # the wet highlight
    d.ellipse((c + S * 0.1, c + S * 0.12, c + S * 0.16, c + S * 0.18), fill=(230, 230, 226))
    return img.filter(ImageFilter.GaussianBlur(0.8))


def ribbon(W=512, H=64):
    cols = [rgb('#C9B27A'), rgb('#9C5B4A'), rgb('#5E7A8C')]           # straw, madder, woad
    a = np.zeros((H, W, 3), np.float32)
    band = H // 3
    for k, col in enumerate(cols):
        a[k * band:(k + 1) * band if k < 2 else H] = col
    y, x = np.mgrid[0:H, 0:W]
    weave = ((x // 2 + y // 2) % 2).astype(np.float32)               # a plain weave
    a *= (0.88 + 0.12 * weave)[..., None]
    for yy in (0, 1, H - 2, H - 1):                                  # picot edges
        a[yy, ::4] *= 0.6
    for k in (1, 2):                                                 # the seams between the colours
        a[k * band - 1:k * band + 1] *= 0.75
    return Image.fromarray(np.uint8(np.clip(a, 0, 255)))


def fur_normal(S=512):
    """Fine strands along v (a coat lies one way); the bake folds it into each mesh's atlas normal."""
    rng = np.random.default_rng(1817)
    h = np.zeros((S, S), np.float32)
    for _ in range(4000):
        x, y = rng.integers(S), rng.integers(S)
        L = rng.integers(8, 24)
        ys = (np.arange(L) + y) % S
        xs = (x + np.round(np.linspace(0, rng.uniform(-2, 2), L)).astype(int)) % S
        h[ys, xs] += np.linspace(1.0, 0.2, L)
    h = np.asarray(Image.fromarray(np.uint8(np.clip(h / h.max() * 255 * 1.5, 0, 255))).filter(ImageFilter.GaussianBlur(0.7)),
                   np.float32) / 255.0
    gy, gx = np.gradient(h)
    n = np.stack([-gx * 3.0, -gy * 3.0, np.ones_like(h)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return Image.fromarray(np.uint8((n * 0.5 + 0.5) * 255))


def darker(img, k=0.72):
    """The terrier's eye: the hare's iris and pupil darkened, the white and the highlight kept."""
    a = np.asarray(img).astype(np.float32)
    keep = (a.min(-1, keepdims=True) > 200) | (a.mean(-1, keepdims=True) > 235)
    return Image.fromarray(np.clip(np.where(keep, a, a * k), 0, 255).astype(np.uint8))


def main():
    os.makedirs(OUT, exist_ok=True)
    jobs = {'eye_cat': lambda: eye('#B8B04A', '#6E7A2E', 'slit'), 'eye_fox': lambda: eye('#D08A2A', '#8A4A18', 'slit'),
            'eye_hare': lambda: eye('#6A4426', '#2E1C10', 'round'), 'eye_terrier': lambda: darker(eye('#6A4426', '#2E1C10', 'round')),
            'collar_ribbon': ribbon, 'calico_normal': fur_normal}
    for k, fn in jobs.items():
        fn().save(os.path.join(OUT, f'novel_{k}.png'))
        print(k)


if __name__ == '__main__':
    main()
