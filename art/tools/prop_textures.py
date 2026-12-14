#!/usr/bin/env python3
"""Small textures for room props, made from generated sources or the fonts.

  house_dial.png    brass drum strip, the twelve houses I-XII in Cinzel, one per band
                    (the Orrery's arm dials; SM_HouseDial UVs band i = face i = house i+1)
  cage_plate.png    the Cage's engraved brass plate, OPENS TO ITS OWN CALL NUMBER (SM_CageBay)
  date_wheel.png    brass drum strip, digits 0-9 in Cinzel, one per band
                    (the Map Gallery globe's date wheels; SM_DateWheel UVs
                    put band i on face i)
  chart_1..5.jpg    the coastline panorama cut into five charts that line up
                    when hung in order (map-gallery silent puzzle)
  globe_map.jpg     the globe's equirectangular map, seam-blended
  word_wheel_1..3.png  the Reading Room lectern-case wheels: 8 bands (one
                    per drum face, face 0 = the answer) from writing's
                    writing/word_wheels.json, Cinzel on brass. 256x1024 so a
                    band has the drum face's aspect (6 x 2.6 cm)

Sources: art/textures/cover_art/coastline_panorama.jpg, globe_map_src.jpg
Output:  art/textures/props/
"""
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import texture_tool as tt  # noqa: E402

OUT = os.path.join(ART, 'textures', 'props')
SRC = os.path.join(ART, 'textures', 'cover_art')


def date_wheel(size=512, labels=tuple(str(i) for i in range(10)), out='date_wheel.png', face_aspect=None):
    """Horizontal bands (one per drum face), a label centred in each. The strip
    is stretched across a face whose width/height is `face_aspect` (default:
    SM_DateWheel, 35 mm wide, r 30 mm, 10 faces), so each label is drawn at
    that aspect and then stretched to the band: it reads unsquashed on the drum."""
    n = len(labels)
    if face_aspect is None:
        face_aspect = 0.035 / (2 * 0.03 * math.sin(math.pi / 10))
    brass = tt.load_rgb(os.path.join(ART, 'textures', 'materials', 'brass_basecolor.png'))
    im = Image.fromarray((brass * 255).astype(np.uint8)).resize((size, size)).convert('RGB')
    bh = size // n
    fpx = int(bh * 0.7)
    f = ImageFont.truetype(os.path.join(ART, 'fonts', 'cinzel', 'Cinzel[wght].ttf'), fpx * 4)
    try:
        f.set_variation_by_axes([700])
    except (OSError, ValueError):
        pass
    bw = int(round(bh * face_aspect))
    for i in range(n):
        y0 = int(round(i * size / n))
        y1 = int(round((i + 1) * size / n))
        lab = Image.new('L', (bw * 4, (y1 - y0) * 4), 0)                  # the face at its true aspect, 4x
        ld = ImageDraw.Draw(lab)
        bb = ld.textbbox((0, 0), labels[i], font=f)
        tw, th = bb[2] - bb[0], bb[3] - bb[1]
        k = min(1.0, lab.width * 0.86 / tw)                                 # wide labels (VIII) shrink to fit
        if k < 1.0:
            f2 = ImageFont.truetype(f.path, int(fpx * 4 * k))
            try:
                f2.set_variation_by_axes([700])
            except (OSError, ValueError):
                pass
            bb = ld.textbbox((0, 0), labels[i], font=f2); tw, th = bb[2] - bb[0], bb[3] - bb[1]
        else:
            f2 = f
        ld.text(((lab.width - tw) / 2 - bb[0], (lab.height - th) / 2 - bb[1]), labels[i], font=f2, fill=255)
        mask = lab.resize((size, y1 - y0), Image.LANCZOS)                   # stretched across the strip
        im.paste(Image.new('RGB', mask.size, (34, 24, 12)), (0, y0), mask)
        ImageDraw.Draw(im).line([(0, y0), (size, y0)], fill=(60, 44, 20), width=2)
    im.save(os.path.join(OUT, out))


def house_dial():
    """The Orrery's arm dials: twelve houses, I to XII (SM_HouseDial: 40 mm wide, r 40 mm)."""
    date_wheel(labels=('I', 'II', 'III', 'IV', 'V', 'VI', 'VII', 'VIII', 'IX', 'X', 'XI', 'XII'), out='house_dial.png',
               face_aspect=0.04 / (2 * 0.04 * math.sin(math.pi / 12)))


def cage_plate(w=768, h=256, lines=('OPENS TO ITS OWN', 'CALL NUMBER')):
    """The Cage's brass plate (chronicle-stacks.cage, writing's own words: "a brass plate: OPENS TO ITS OWN CALL
    NUMBER"), engraved in Cinzel with a ruled border; SM_CageBay's plate is 0.24 x 0.08 m, the same 3:1."""
    brass = tt.load_rgb(os.path.join(ART, 'textures', 'materials', 'brass_basecolor.png'))
    im = Image.fromarray((brass * 255).astype(np.uint8)).resize((w, h)).convert('RGB')
    d = ImageDraw.Draw(im)
    ink = (40, 28, 14)
    d.rectangle((10, 10, w - 11, h - 11), outline=ink, width=5)
    d.rectangle((22, 22, w - 23, h - 23), outline=ink, width=2)
    lab = Image.new('L', (w * 4, h * 4), 0)
    ld = ImageDraw.Draw(lab)
    f = ImageFont.truetype(os.path.join(ART, 'fonts', 'cinzel', 'Cinzel[wght].ttf'), int(h * 4 * 0.27))
    try:
        f.set_variation_by_axes([700])
    except (OSError, ValueError):
        pass
    for i, t in enumerate(lines):
        bb = ld.textbbox((0, 0), t, font=f)
        tw, th = bb[2] - bb[0], bb[3] - bb[1]
        cy = h * 4 * (0.33 + 0.34 * i)
        ld.text(((w * 4 - tw) / 2 - bb[0], cy - th / 2 - bb[1]), t, font=f, fill=255)
    im.paste(Image.new('RGB', (w, h), ink), (0, 0), lab.resize((w, h), Image.LANCZOS))
    im.save(os.path.join(OUT, 'cage_plate.png'))
    return im


WHEELS = os.path.join(os.path.dirname(ART), 'writing', 'word_wheels.json')


def word_wheels(w=256, h=1024):
    """One strip per wheel of reading-room.lectern-case; band k (top down)
    is drum face k. Words are pressed in: dark ink with a light lower edge."""
    import json
    spec = json.load(open(WHEELS, encoding='utf-8'))['reading-room.lectern-case']
    brass = tt.load_rgb(os.path.join(ART, 'textures', 'materials', 'brass_basecolor.png'))
    base = Image.fromarray((brass * 255).astype(np.uint8)).resize((w, h)).convert('RGB')
    fpath = os.path.join(ART, 'fonts', 'cinzel', 'Cinzel[wght].ttf')
    for wi, words in enumerate(spec, 1):
        n = len(words)
        bh = h / n
        im = base.copy()
        d = ImageDraw.Draw(im)
        size = int(bh * 0.5)
        while True:                                       # one size per wheel: the longest word fits 88%
            f = ImageFont.truetype(fpath, size)
            try:
                f.set_variation_by_axes([700])
            except (OSError, ValueError):
                pass
            widest = max(d.textbbox((0, 0), word, font=f)[2] - d.textbbox((0, 0), word, font=f)[0] for word in words)
            if widest <= w * 0.88 or size <= 12:
                break
            size -= 2
        for k, word in enumerate(words):
            y0 = k * bh
            d.line([(0, y0), (w, y0)], fill=(60, 44, 20), width=3)
            bb = d.textbbox((0, 0), word, font=f)
            x = (w - (bb[2] - bb[0])) / 2 - bb[0]
            y = y0 + (bh - (bb[3] - bb[1])) / 2 - bb[1]
            d.text((x, y + 2), word, font=f, fill=(222, 190, 120))   # lit lower lip of the engraving
            d.text((x, y), word, font=f, fill=(34, 24, 12))
        im.save(os.path.join(OUT, f'word_wheel_{wi}.png'))


def charts(n=5):
    src = os.path.join(SRC, 'coastline_panorama.jpg')
    if not os.path.exists(src):
        return
    pano = Image.open(src).convert('RGB')
    w, h = pano.size
    for i in range(n):
        pano.crop((int(w * i / n), 0, int(w * (i + 1) / n), h)).save(os.path.join(OUT, f'chart_{i + 1}.jpg'), quality=92)


def globe():
    src = os.path.join(SRC, 'globe_map_src.jpg')
    if not os.path.exists(src):
        return
    a = np.asarray(Image.open(src).convert('RGB'), np.float32) / 255.0
    # blend the left/right seam over 3% of the width so the sphere has no seam
    h, w = a.shape[:2]
    band = int(w * 0.03)
    t = np.linspace(0, 1, band)[None, :, None]
    left, right = a[:, :band].copy(), a[:, -band:].copy()
    mix = right * (1 - t) + left * t
    a[:, :band] = left * t + mix * (1 - t)
    a[:, -band:] = mix
    Image.fromarray((a * 255).astype(np.uint8)).save(os.path.join(OUT, 'globe_map.jpg'), quality=92)


def backdrop(w=2048, h=1280, seed=7):
    """The Little Theatre's painted backdrop (rooms.md 20, S puzzle): a
    lighthouse at dusk, scene-painter style: broad gradient sky, banded sea,
    a dark headland, the tower and its beam. Procedural, no generation."""
    rng = np.random.default_rng(seed)
    y = np.linspace(0, 1, h)[:, None]
    top, mid, low = np.array([38, 40, 78]), np.array([196, 120, 92]), np.array([236, 182, 110])
    sky = np.where(y < 0.45, top + (mid - top) * (y / 0.45), mid + (low - mid) * ((y - 0.45) / 0.17).clip(0, 1))
    img = np.repeat(sky[:, None, :], w, axis=1).reshape(h, w, 3).astype(np.float32)
    horizon = int(h * 0.62)
    sea = np.linspace(0, 1, h - horizon)[:, None, None]
    img[horizon:] = (np.array([70, 74, 96]) * (1 - sea) + np.array([24, 30, 48]) * sea)
    stroke = rng.normal(0, 1, (h // 16, w // 16))
    from PIL import ImageFilter
    stroke = Image.fromarray(np.uint8(np.clip(128 + stroke * 30, 0, 255))).resize((w, h), Image.BICUBIC).filter(ImageFilter.GaussianBlur(10))
    img += (np.asarray(stroke).astype(np.float32) - 128)[..., None] * 0.5
    im = Image.fromarray(np.uint8(img.clip(0, 255)))
    d = ImageDraw.Draw(im, 'RGBA')
    for k in range(40):                                        # glints on the water
        yy = horizon + rng.uniform(6, h - horizon - 6)
        xx = rng.uniform(w * 0.45, w * 0.95)
        d.line((xx, yy, xx + rng.uniform(20, 90), yy), fill=(236, 182, 110, int(rng.uniform(40, 110))), width=3)
    pts = [(0, horizon - 40), (w * 0.12, horizon - 150), (w * 0.28, horizon - 210), (w * 0.38, horizon - 120),
           (w * 0.46, horizon - 30), (w * 0.5, horizon + 10), (0, horizon + 10)]
    d.polygon(pts, fill=(28, 26, 34, 255))                    # the headland
    tx, tb, tt_ = w * 0.27, horizon - 200, horizon - 560
    for k in range(6):                                         # the tower, banded
        y0 = tb - (tb - tt_) * k / 6
        y1 = tb - (tb - tt_) * (k + 1) / 6
        half0 = 46 - 14 * k / 6
        half1 = 46 - 14 * (k + 1) / 6
        d.polygon([(tx - half0, y0), (tx + half0, y0), (tx + half1, y1), (tx - half1, y1)],
                  fill=(232, 226, 210, 255) if k % 2 == 0 else (150, 50, 44, 255))
    d.rectangle((tx - 30, tt_ - 60, tx + 30, tt_), fill=(255, 236, 170, 255))  # the lamp room
    d.polygon([(tx - 38, tt_ - 60), (tx + 38, tt_ - 60), (tx, tt_ - 110)], fill=(40, 36, 44, 255))
    d.polygon([(tx + 20, tt_ - 40), (w * 0.98, tt_ - 210), (w * 0.98, tt_ + 90)], fill=(255, 236, 170, 46))  # the beam
    d.rectangle((0, 0, w - 1, h - 1), outline=(60, 44, 30, 255), width=10)
    im.save(os.path.join(OUT, 'theatre_backdrop.jpg'), quality=90)
    return im


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    backdrop()
    date_wheel()
    house_dial()
    cage_plate()
    word_wheels()
    charts()
    globe()
    print('wrote', sorted(os.listdir(OUT)))
