#!/usr/bin/env python3
"""Decal set for the advanced lighting model (engine mm/atmosphere `Decal`).

Writes one RGBA image per decal (painted procedurally, no generations) and
two materials that list them as variants:

  project/assets/decal_<name>.png
  project/assets/MM_Decals_Multiply.bmat   -> Decal.mode 0 (darkens: soot, stains, water)
  project/assets/MM_Decals_Paint.bmat      -> Decal.mode 1 (lit paint: dust, chalk, salt, paste)
  project/assets/decal_variants.json       -> name -> material, variant, mode, suggested size (m)

RGB is the mark's colour, A its coverage. Soft, broken edges in the house
painterly hand. The Reading Room's soot writing (rooms.md
reading-room.lamp-writing) is one of them, set in IM Fell English Italic.

    python art/tools/decals.py [--size 512]
"""
import argparse
import json
import math
import os
import random
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
REPO = os.path.dirname(ART)
sys.path.insert(0, HERE)
import texture_tool as tt  # noqa: E402

ASSETS = os.path.join(REPO, 'project', 'assets')
FELL_IT = os.path.join(ART, 'fonts', 'imfellenglish', 'IMFeENit28P.ttf')


def noise(n, rng, radius):
    return tt.gaussian(np.asarray(rng.random((n, n)), np.float32), radius)


def norm(a):
    return (a - a.min()) / max(float(a.max() - a.min()), 1e-6)


def radial(n, cx=0.5, cy=0.5, sx=0.5, sy=0.5):
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32) / n
    return np.sqrt(((xx - cx) / sx) ** 2 + ((yy - cy) / sy) ** 2)


def rgba(colour, alpha):
    c = np.ones(alpha.shape + (3,), np.float32) * np.array(colour, np.float32)
    return np.dstack([c, np.clip(alpha, 0, 1)])


def soot_bloom(n, rng):
    r = radial(n, 0.5, 0.62, 0.42, 0.5)
    a = np.clip(1.15 - r, 0, 1) ** 1.6 * (0.55 + 0.45 * norm(noise(n, rng, 6)))
    a *= np.clip(1.2 - radial(n, 0.5, 1.1, 0.6, 0.8) * 0.2, 0, 1)
    return rgba((0.09, 0.075, 0.065), a * 0.9)


def dust_patch(n, rng):
    r = radial(n)
    a = np.clip(1 - r, 0, 1) ** 1.2 * norm(noise(n, rng, 10)) ** 1.5
    speck = (np.asarray(rng.random((n, n))) > 0.985) * np.clip(1 - r, 0, 1)
    return rgba((0.62, 0.58, 0.52), np.clip(a * 0.8 + speck * 0.5, 0, 1))


def tea_ring(n, rng):
    a = np.zeros((n, n), np.float32)
    for cx, cy, rr in ((0.42, 0.46, 0.26), (0.6, 0.56, 0.22)):
        d = radial(n, cx, cy, rr, rr)
        ring = np.exp(-((d - 1.0) / 0.05) ** 2) * (0.6 + 0.4 * norm(noise(n, rng, 3)))
        fill = np.clip(1 - d, 0, 1) * 0.12
        a = np.maximum(a, ring + fill)
    return rgba((0.42, 0.26, 0.12), a * 0.85)


def water_tide(n, rng):
    yy = np.mgrid[0:n, 0:n][0].astype(np.float32) / n
    wav = 0.5 + 0.04 * np.sin(np.linspace(0, 7, n))[None, :] + (norm(noise(n, rng, 12)) - 0.5) * 0.08
    line = np.exp(-((yy - wav) / 0.012) ** 2)
    below = np.clip((yy - wav) * 6, 0, 1) * 0.25
    return rgba((0.35, 0.28, 0.2), np.clip(line * 0.9 + below, 0, 1) * np.clip(1 - radial(n, 0.5, 0.5, 0.75, 2) ** 4, 0, 1))


def scorch_crescent(n, rng):
    d1 = radial(n, 0.5, 0.55, 0.42, 0.42)
    d2 = radial(n, 0.58, 0.45, 0.36, 0.36)
    a = np.clip((1 - d1) * 2, 0, 1) * np.clip((d2 - 1) * 4 + 0.6, 0, 1)
    a *= 0.6 + 0.4 * norm(noise(n, rng, 4))
    return rgba((0.06, 0.04, 0.03), np.clip(a, 0, 1))


def ink_spill(n, rng):
    a = np.zeros((n, n), np.float32)
    for k in range(22):
        spread = 0.06 if k < 6 else 0.2
        cx, cy = 0.5 + rng.normal(0, spread), 0.45 + rng.normal(0, spread * 0.8)
        rr = (abs(rng.normal(0.08, 0.03)) + 0.02) if k < 6 else abs(rng.normal(0.02, 0.012)) + 0.006
        a = np.maximum(a, np.clip((1 - radial(n, cx, cy, rr, rr)) * 4, 0, 1))
    for _ in range(2):                                       # drips
        x = 0.5 + rng.normal(0, 0.12)
        yy, xx = np.mgrid[0:n, 0:n].astype(np.float32) / n
        a = np.maximum(a, np.clip(1 - abs(xx - x) / 0.012, 0, 1) * (yy > 0.45) * (yy < 0.45 + rng.uniform(0.1, 0.4)))
    a = tt.gaussian(a, 1.2)
    return rgba((0.05, 0.06, 0.12), np.clip(a, 0, 1) * (0.7 + 0.25 * norm(noise(n, rng, 2))))


def paste_smear(n, rng):
    r = radial(n, 0.5, 0.5, 0.45, 0.2)
    a = np.clip(1 - r, 0, 1) * norm(noise(n, rng, 5)) * 1.4
    return rgba((0.86, 0.83, 0.74), np.clip(a, 0, 0.7))


def chalk_ward(n, rng):
    """A keeper's chalk ward circle (wards are crafted from chalk and salt)."""
    img = Image.new('L', (n, n), 0)
    d = ImageDraw.Draw(img)
    w = max(2, n // 90)
    for rr in (0.44, 0.38):
        d.ellipse([n * (0.5 - rr), n * (0.5 - rr), n * (0.5 + rr), n * (0.5 + rr)], outline=255, width=w)
    for i in range(7):                                       # seven ticks, an open hand at the heart
        a = 2 * math.pi * i / 7
        p0 = (n * (0.5 + 0.38 * math.cos(a)), n * (0.5 + 0.38 * math.sin(a)))
        p1 = (n * (0.5 + 0.44 * math.cos(a)), n * (0.5 + 0.44 * math.sin(a)))
        d.line([p0, p1], fill=255, width=w)
    d.polygon([(n * 0.5, n * 0.36), (n * 0.62, n * 0.62), (n * 0.38, n * 0.62)], outline=255, width=w)
    a = np.asarray(img, np.float32) / 255 * (0.5 + 0.5 * (np.asarray(rng.random((n, n))) > 0.35))
    return rgba((0.92, 0.91, 0.86), tt.gaussian(a, 0.8) * 0.95)


def salt_line(n, rng):
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32) / n
    band = np.exp(-((yy - 0.5 - 0.03 * np.sin(xx * 9)) / 0.03) ** 2)
    grains = (np.asarray(rng.random((n, n))) > 0.6).astype(np.float32)
    return rgba((0.95, 0.94, 0.9), np.clip(band * (0.4 + 0.6 * grains), 0, 1))


def soot_writing(n, rng):
    """reading-room.lamp-writing (rooms.md): soot letters above the window."""
    W, H = n, n // 2
    img = Image.new('L', (W, H), 0)
    d = ImageDraw.Draw(img)
    lines = ['Keep the lamps lit.', 'I am sorry about the mess.', '— K. XI']
    f = ImageFont.truetype(FELL_IT, int(H * 0.2))
    y = H * 0.08
    for i, s in enumerate(lines):
        bb = d.textbbox((0, 0), s, font=f)
        x = (W - (bb[2] - bb[0])) / 2 + (W * 0.12 if i == 2 else 0)
        d.text((x, y), s, font=f, fill=255)
        y += H * 0.28
    a = np.zeros((n, n), np.float32)
    a[n // 4:n // 4 + H] = np.asarray(img, np.float32) / 255
    a = tt.gaussian(a, 1.0) * (0.55 + 0.45 * norm(noise(n, rng, 3)))
    a = np.maximum(a, soot_bloom(n, rng)[..., 3] * 0.18)
    return rgba((0.07, 0.06, 0.05), np.clip(a * 1.2, 0, 1))


# ---- the Closed Stacks (look-dev, art/concepts/closed_stacks/README.md) ----
def ash_drift(n, rng):
    """Ash Stack: soft pale-grey ash banked against a wall or under a door."""
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32) / n
    edge = 0.55 + 0.12 * np.sin(xx * 5 + 1) + (norm(noise(n, rng, 14)) - 0.5) * 0.25
    a = np.clip((yy - edge) * 5, 0, 1) * (0.6 + 0.4 * norm(noise(n, rng, 3)))
    flakes = (np.asarray(rng.random((n, n))) > 0.992) * np.clip((yy - 0.3) * 2, 0, 1)
    return rgba((0.56, 0.53, 0.50), np.clip(a + flakes * 0.6, 0, 1) * np.clip(1 - radial(n, 0.5, 0.75, 0.7, 0.6) ** 6, 0, 1))


def floor_strain(n, rng):
    """Lead Stack: hairline cracks radiating from where the floor bows."""
    img = Image.new('L', (n, n), 0)
    d = ImageDraw.Draw(img)
    for _ in range(14):
        a = rng.uniform(0, 2 * math.pi)
        x, y = n / 2, n / 2
        r = rng.uniform(0.25, 0.48) * n
        pts = [(x, y)]
        steps = 9
        for k in range(steps):
            a += rng.normal(0, 0.25)
            x += math.cos(a) * r / steps
            y += math.sin(a) * r / steps
            pts.append((x, y))
        d.line(pts, fill=255, width=max(1, n // 300))
    a = tt.gaussian(np.asarray(img, np.float32) / 255, 0.7) * 1.6
    sag = np.clip(1 - radial(n, 0.5, 0.5, 0.35, 0.35), 0, 1) ** 2 * 0.25        # the dip darkens
    return rgba((0.12, 0.12, 0.13), np.clip(a + sag, 0, 1))


def snow_sill(n, rng):
    """Loop Stack: indoor snow lying along a sill or shelf edge (lit paint)."""
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32) / n
    top = 0.42 + 0.06 * norm(noise(n, rng, 20)) + 0.02 * np.sin(xx * 11)
    a = np.clip((yy - top) * 14, 0, 1) * np.clip((0.95 - yy) * 20, 0, 1)
    a *= np.clip(1 - np.abs(xx - 0.5) * 2.1, 0, 1) ** 0.3
    sparkle = (np.asarray(rng.random((n, n))) > 0.995) * 0.3
    return rgba((0.93, 0.95, 0.98), np.clip(a * (0.85 + sparkle), 0, 1))


def frost_rime(n, rng):
    """Loop Stack: feathery frost creeping in from a window corner."""
    a = np.zeros((n, n), np.float32)
    img = Image.new('L', (n, n), 0)
    d = ImageDraw.Draw(img)

    def frond(x, y, ang, length, depth):
        if depth == 0 or length < n * 0.01:
            return
        x2, y2 = x + math.cos(ang) * length, y + math.sin(ang) * length
        d.line([(x, y), (x2, y2)], fill=255, width=1)
        for t in (0.35, 0.65):
            bx, by = x + (x2 - x) * t, y + (y2 - y) * t
            frond(bx, by, ang + 0.7, length * 0.45, depth - 1)
            frond(bx, by, ang - 0.7, length * 0.45, depth - 1)
        frond(x2, y2, ang + rng.normal(0, 0.2), length * 0.7, depth - 1)
    for _ in range(9):
        frond(rng.uniform(0, n * 0.15), rng.uniform(0, n * 0.15), rng.uniform(0.1, 1.4), n * rng.uniform(0.15, 0.3), 5)
    a = tt.gaussian(np.asarray(img, np.float32) / 255, 0.6) * 1.8
    a = np.maximum(a, np.clip(1 - radial(n, 0, 0, 0.45, 0.45), 0, 1) ** 2 * 0.5)
    return rgba((0.82, 0.89, 0.95), np.clip(a, 0, 1))


def _filings(n, rng, field):
    """Short dark strokes aligned to a direction field (iron filings)."""
    img = Image.new('L', (n, n), 0)
    d = ImageDraw.Draw(img)
    for _ in range(int(n * n / 90)):
        x, y = rng.uniform(0, n), rng.uniform(0, n)
        w, ang = field(x / n, y / n)
        if rng.random() > w:
            continue
        L = n * 0.012
        d.line([(x - math.cos(ang) * L, y - math.sin(ang) * L), (x + math.cos(ang) * L, y + math.sin(ang) * L)],
               fill=255, width=1)
    return tt.gaussian(np.asarray(img, np.float32) / 255, 0.5) * 1.5


def filings_fern(n, rng):
    """Lodestone Stack: filings combed into a fern by a book's spine (the
    spine lies along the decal's bottom edge)."""
    def field(u, v):
        dx, dy = u - 0.5, 1.0 - v
        r = math.hypot(dx, dy) + 1e-3
        w = max(0.0, 1 - r / 0.55) ** 0.8
        return w, math.atan2(dy, dx) + math.pi / 2 + 0.4 * math.sin(r * 30)
    return rgba((0.16, 0.16, 0.18), np.clip(_filings(n, rng, field), 0, 1) * 0.9)


def filings_door(n, rng):
    """Lodestone Stack, hinted puzzle: filings drawing a door's outline on a
    blank wall (rooms.md lodestone-stack H)."""
    def field(u, v):
        top = 0.2 + 0.12 * math.cos((u - 0.5) * math.pi * 1.6)
        on_side = (abs(u - 0.2) < 0.03 or abs(u - 0.8) < 0.03) and v > top
        on_arch = 0.2 < u < 0.8 and abs(v - top) < 0.03
        on_floor = abs(v - 0.97) < 0.02 and 0.2 < u < 0.8
        if on_side:
            return 1.0, math.pi / 2
        if on_arch or on_floor:
            return 1.0, 0.0
        return 0.04, rng.uniform(0, math.pi)
    return rgba((0.16, 0.16, 0.18), np.clip(_filings(n, rng, field), 0, 1) * 0.95)


DECALS = [  # name, painter, mode (0 multiply, 1 lit paint), suggested box size (x, z) in metres
    ('soot_bloom', soot_bloom, 0, (1.0, 1.4)),
    ('scorch_crescent', scorch_crescent, 0, (0.6, 0.6)),
    ('tea_ring', tea_ring, 0, (0.15, 0.15)),
    ('water_tide', water_tide, 0, (1.0, 0.5)),
    ('ink_spill', ink_spill, 0, (0.35, 0.35)),
    ('soot_writing_k11', soot_writing, 0, (1.6, 1.6)),
    ('dust_patch', dust_patch, 1, (1.5, 1.5)),
    ('paste_smear', paste_smear, 1, (0.3, 0.15)),
    ('chalk_ward', chalk_ward, 1, (1.2, 1.2)),
    ('salt_line', salt_line, 1, (1.0, 0.2)),
    # the Closed Stacks; appended so existing variant indices never move
    ('ash_drift', ash_drift, 1, (1.5, 0.6)),
    ('floor_strain', floor_strain, 0, (3.0, 3.0)),
    ('snow_sill', snow_sill, 1, (1.0, 0.25)),
    ('frost_rime', frost_rime, 1, (0.6, 0.6)),
    ('filings_fern', filings_fern, 0, (0.4, 0.3)),
    ('filings_door', filings_door, 0, (1.6, 2.6)),
]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--size', type=int, default=512)
    a = ap.parse_args()
    os.makedirs(ASSETS, exist_ok=True)
    by_mode = {0: [], 1: []}
    table = {}
    for i, (name, fn, mode, size) in enumerate(DECALS):
        rng = np.random.default_rng(1000 + i)
        img = fn(a.size, rng)
        out = f'decal_{name}.png'
        Image.fromarray((np.clip(img, 0, 1) * 255 + 0.5).astype(np.uint8), 'RGBA').save(os.path.join(ASSETS, out), optimize=True)
        mat = 'MM_Decals_Multiply' if mode == 0 else 'MM_Decals_Paint'
        table[name] = {'material': mat, 'variant': len(by_mode[mode]), 'mode': mode, 'size_m': list(size)}
        by_mode[mode].append(out)
    for mode, mat in ((0, 'MM_Decals_Multiply'), (1, 'MM_Decals_Paint')):
        json.dump({'bmat': 1, 'base_color': [1, 1, 1], 'base_maps': by_mode[mode], 'wrap': 'clamp',
                   'roughness': 0.9 if mode else 1.0, 'metallic': 0.0, 'source': 'art/tools/decals.py'},
                  open(os.path.join(ASSETS, mat + '.bmat'), 'w', encoding='utf-8'), indent=1)
    json.dump({'_doc': 'Decal name -> material, variant, Decal.mode (0 multiply, 1 lit paint), suggested size '
                       '(x, z metres; y is the projection depth). Written by art/tools/decals.py.',
               'decals': table}, open(os.path.join(ASSETS, 'decal_variants.json'), 'w', encoding='utf-8'), indent=1)
    cols = 8
    rows = (len(DECALS) + cols - 1) // cols
    sheet = Image.new('RGB', (cols * 200, rows * 220), (200, 190, 170))
    d = ImageDraw.Draw(sheet)
    for i, (name, *_r) in enumerate(DECALS):
        im = Image.open(os.path.join(ASSETS, f'decal_{name}.png')).resize((200, 200))
        x, y = (i % cols) * 200, (i // cols) * 220
        sheet.paste(im, (x, y + 20), im)
        d.text((x + 4, y + 2), name, fill=(40, 30, 20))
    sheet.save(os.path.join(ART, 'renders', 'decals_sheet.png'))
    print(f'{len(DECALS)} decals; sheet art/renders/decals_sheet.png')


if __name__ == '__main__':
    main()
