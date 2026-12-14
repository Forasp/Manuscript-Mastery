"""The fixed marks where a Severed stray rests (docs/art-pipeline.md section 4m): engine Decals, one material per
curse with two variants (0 lying flat, 1 standing on a shelf). Procedural, no generation.

  project/assets/mark_<kind>_{flat,standing}.png   256 x 256 RGBA (alpha is the mark's shape)
  project/assets/mark_<kind>.bmat                  base_maps [flat, standing]; Decal.variant picks one

  scorch   (hot)        multiply: a ragged char blot, black at the heart, brown at the fringe
  crack    (immovable)  multiply: hairline cracks running out from the footprint's edges
  frost    (recursive)  lit paint: a ragged frost patch with crystal spikes at its edge
  filings  (possession) lit paint: iron filings drawn into fern-like sprays toward the book's two ends

The decal box (game core): centred under the book, size_x and size_z = 1.5 x the footprint + 0.03 m (lying flat:
the book's height by its width; standing: its thickness by its width), size_y 0.1. The footprint is then the
middle of the texture, and the mark spreads past it. The standing variant is drawn at 1:3.5 and squashed to the
square, so the decal's own stretch restores it.
    python art/tools/stray_marks.py
"""
import json
import math
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'project', 'assets')
N = 256
KINDS = ('scorch', 'crack', 'frost', 'filings')
MODE = {'scorch': 0, 'crack': 0, 'frost': 1, 'filings': 1}     # Decal.mode: 0 multiply, 1 lit paint
ASPECT = {'flat': 0.65, 'standing': 3.5}                       # canvas height / width before squashing
LW = {'flat': 1, 'standing': 3}                                # stroke width: the standing canvas is squashed 3.5x
lw = 1


def canvas(aspect):
    w = 512
    return w, int(round(w * aspect))


def foot(w, h):
    """The footprint's box in the canvas: the middle 1/1.5 of each axis (less the margin's share)."""
    fx, fy = w / 1.5 * 0.92, h / 1.5 * 0.92
    return (w - fx) / 2, (h - fy) / 2, (w + fx) / 2, (h + fy) / 2


def ragged_box(rng, box, grow, amp, n=160):
    """A ragged closed outline round a box, grown by `grow` px, its radius jittered by up to amp px."""
    x0, y0, x1, y1 = box
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    hx, hy = (x1 - x0) / 2 + grow, (y1 - y0) / 2 + grow
    pts = []
    noise = np.convolve(rng.normal(0, 1, n + 8), np.ones(5) / 5, 'same')[4:n + 4]
    for i in range(n):
        a = 2 * math.pi * i / n
        c, s = math.cos(a), math.sin(a)
        k = 1 / max(abs(c) / hx, abs(s) / hy)            # the box's edge in this direction
        r = k + amp * noise[i]
        pts.append((cx + r * c, cy + r * s))
    return pts


def finish(rgba, name):
    im = Image.fromarray(rgba, 'RGBA')
    return im


def scorch(rng, w, h):
    box = foot(w, h)
    a = Image.new('L', (w, h), 0)
    d = ImageDraw.Draw(a)
    d.polygon(ragged_box(rng, box, 26, 18), fill=150)              # the brown fringe
    d.polygon(ragged_box(rng, box, 10, 10), fill=255)              # the black heart
    a = a.filter(ImageFilter.GaussianBlur(3))
    al = np.asarray(a).astype(np.float32) / 255
    heart = np.clip((al - 0.55) / 0.45, 0, 1)
    rgb = np.stack([0.42 - 0.34 * heart, 0.30 - 0.25 * heart, 0.22 - 0.19 * heart], -1)
    grain = rng.normal(0, 0.04, (h, w))
    rgb = np.clip(rgb + grain[..., None], 0, 1)
    alpha = np.clip(al * 1.25, 0, 1) * (0.85 + 0.15 * rng.random((h, w)))
    return np.uint8(np.dstack([rgb, alpha]) * 255)


def crack(rng, w, h):
    x0, y0, x1, y1 = foot(w, h)
    img = Image.new('L', (w, h), 0)
    d = ImageDraw.Draw(img)
    per = 2 * ((x1 - x0) + (y1 - y0))
    n = max(8, int(per / 90))
    for i in range(n):                                   # each crack starts on the footprint's edge, runs outward
        t = rng.random() * per
        if t < x1 - x0:
            p, out = (x0 + t, y0), (0, -1)
        elif t < (x1 - x0) + (y1 - y0):
            p, out = (x1, y0 + t - (x1 - x0)), (1, 0)
        elif t < 2 * (x1 - x0) + (y1 - y0):
            p, out = (x1 - (t - (x1 - x0) - (y1 - y0)), y1), (0, 1)
        else:
            p, out = (x0, y1 - (t - 2 * (x1 - x0) - (y1 - y0))), (-1, 0)
        ang = math.atan2(out[1], out[0]) + rng.normal(0, 0.35)
        length = rng.uniform(0.35, 0.95) * min(w, h) * 0.22
        steps = 12
        x, y, wd = p[0], p[1], 3.2
        for k in range(steps):
            ang += rng.normal(0, 0.35)
            nx, ny = x + math.cos(ang) * length / steps, y + math.sin(ang) * length / steps
            d.line((x, y, nx, ny), fill=255, width=max(lw, int(round(wd * lw))))
            if k == steps // 2 and rng.random() < 0.6:   # a branch
                ba, bx, by = ang + rng.choice((-1, 1)) * rng.uniform(0.5, 1.0), nx, ny
                for _ in range(5):
                    ba += rng.normal(0, 0.3)
                    ex, ey = bx + math.cos(ba) * length / steps, by + math.sin(ba) * length / steps
                    d.line((bx, by, ex, ey), fill=200, width=lw)
                    bx, by = ex, ey
            x, y, wd = nx, ny, wd * 0.86
    al = np.asarray(img.filter(ImageFilter.GaussianBlur(0.6))).astype(np.float32) / 255
    rgb = np.full((h, w, 3), 0.1, np.float32)
    return np.uint8(np.dstack([rgb, np.clip(al * 1.1, 0, 1)]) * 255)


def frost(rng, w, h):
    box = foot(w, h)
    a = Image.new('L', (w, h), 0)
    d = ImageDraw.Draw(a)
    d.polygon(ragged_box(rng, box, 14, 9), fill=205)
    x0, y0, x1, y1 = box
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    for pt in ragged_box(rng, box, 14, 9, n=90):        # crystal spikes out of the edge, each with two barbs
        ang = math.atan2(pt[1] - cy, pt[0] - cx) + rng.normal(0, 0.3)
        L = rng.uniform(8, 26)
        ex, ey = pt[0] + math.cos(ang) * L, pt[1] + math.sin(ang) * L
        d.line((pt[0], pt[1], ex, ey), fill=235, width=2 * lw)
        for sgn in (-1, 1):
            mx, my = pt[0] + math.cos(ang) * L * 0.55, pt[1] + math.sin(ang) * L * 0.55
            b = ang + sgn * 0.7
            d.line((mx, my, mx + math.cos(b) * L * 0.35, my + math.sin(b) * L * 0.35), fill=215, width=lw)
    al = np.asarray(a.filter(ImageFilter.GaussianBlur(0.8))).astype(np.float32) / 255
    speck = rng.random((h, w)) ** 3
    alpha = np.clip(al * (0.75 + 0.35 * speck), 0, 1)
    rgb = np.dstack([np.full((h, w), 0.86), np.full((h, w), 0.91), np.full((h, w), 0.96)]) + rng.normal(0, 0.03, (h, w))[..., None]
    return np.uint8(np.dstack([np.clip(rgb, 0, 1), alpha]) * 255)


def filings(rng, w, h):
    x0, y0, x1, y1 = foot(w, h)
    img = Image.new('L', (w, h), 0)
    d = ImageDraw.Draw(img)
    long_x = (x1 - x0) >= (y1 - y0)
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    poles = [(x0, cy), (x1, cy)] if long_x else [(cx, y0), (cx, y1)]
    for _ in range(900):                                  # short strokes along a dipole's field, outside the book
        px, py = rng.uniform(0, w), rng.uniform(0, h)
        if x0 - 4 < px < x1 + 4 and y0 - 4 < py < y1 + 4:
            continue
        (ax, ay), (bx, by) = poles
        ra = max(8.0, math.hypot(px - ax, py - ay)); rb = max(8.0, math.hypot(px - bx, py - by))
        fx = (px - ax) / ra ** 3 - (px - bx) / rb ** 3
        fy = (py - ay) / ra ** 3 - (py - by) / rb ** 3
        strength = math.hypot(fx, fy)
        dist = min(ra, rb)
        if rng.random() > min(1.0, 2600 / (dist ** 1.6)):  # thick near the poles, thinning out: a fern spray
            continue
        L = rng.uniform(4, 9)
        ux, uy = fx / (strength or 1), fy / (strength or 1)
        d.line((px - ux * L / 2, py - uy * L / 2, px + ux * L / 2, py + uy * L / 2), fill=255, width=lw + 1)
    al = np.asarray(img).astype(np.float32) / 255
    rgb = np.dstack([np.full((h, w), 0.17), np.full((h, w), 0.17), np.full((h, w), 0.19)])
    return np.uint8(np.dstack([rgb, al]) * 255)


DRAW = {'scorch': scorch, 'crack': crack, 'frost': frost, 'filings': filings}


def main():
    out = {}
    for kind in KINDS:
        files = []
        for var, aspect in ASPECT.items():
            global lw
            lw = LW[var]
            rng = np.random.default_rng(KINDS.index(kind) * 10 + len(var))
            w, h = canvas(aspect)
            im = Image.fromarray(DRAW[kind](rng, w, h), 'RGBA').resize((N, N), Image.LANCZOS)
            name = f'mark_{kind}_{var}.png'
            im.save(os.path.join(ASSETS, name))
            files.append(name)
        bmat = {'bmat': 1, 'base_color': [1, 1, 1], 'base_maps': files, 'wrap': 'clamp', 'roughness': 0.9, 'metallic': 0.0,
                '_decal': {'mode': MODE[kind], 'variants': {'flat': 0, 'standing': 1},
                           'box': 'size_x, size_z = 1.5 x footprint + 0.03 m; size_y 0.1; centred under the book'}}
        with open(os.path.join(ASSETS, f'mark_{kind}.bmat'), 'w', encoding='utf-8', newline='\n') as f:
            json.dump(bmat, f, indent=1)
            f.write('\n')
        out[kind] = files
    print(json.dumps(out))


if __name__ == '__main__':
    main()
