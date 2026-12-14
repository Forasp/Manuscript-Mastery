"""Textures for the room 17-22 props (build_props_17_22.py): the faces a planar
UV puts on them. No generations.

    python art/tools/props_17_22_textures.py   -> art/textures/props/p1722_<name>.png

delft     a delft plate's face: blue rim bands, a windmill on a hill, a border of dots
score     a music score's cover sheet: hand-ruled staves with notes, a title line
record    a 78's centre label: oxblood with gilt rings, the house's own (no maker)
sleeve    a 78's paper sleeve: plain buff with the round window showing the label
letters   the sea-chest dial's 26 letters A-Z on a brass band (u = letter / 26)
whiskey   a bottle label, 'UISGE' in a plain hand on cream
port      a bottle label, 'PORT' on a pale rose ground
"""
import math
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
OUT = os.path.join(REPO, 'art', 'textures', 'props')
FONTS = os.path.join(REPO, 'art', 'fonts')


def rgb(h):
    h = h.lstrip('#')
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def font(rel, px):
    return ImageFont.truetype(os.path.join(FONTS, rel), px)


def grain(img, rng, amount=6):
    a = np.asarray(img).astype(np.float32)
    a += rng.normal(0, amount, a.shape[:2])[..., None]
    return Image.fromarray(np.uint8(np.clip(a, 0, 255)))


def delft(rng, S=512):
    img = Image.new('RGB', (S, S), rgb('#F1EEE6')); d = ImageDraw.Draw(img)
    c = S / 2
    blue = rgb('#28468C')
    for r, w in ((S * 0.49, 10), (S * 0.43, 4), (S * 0.30, 3)):
        d.ellipse((c - r, c - r, c + r, c + r), outline=blue, width=w)
    for k in range(36):                                                               # the rim's dots
        a = k * math.tau / 36
        x, y = c + S * 0.46 * math.cos(a), c + S * 0.46 * math.sin(a)
        d.ellipse((x - 5, y - 5, x + 5, y + 5), fill=blue)
    d.chord((c - 120, c + 30, c + 120, c + 170), 180, 360, fill=rgb('#8FA3CC'))       # the hill
    d.polygon([(c - 18, c + 60), (c + 18, c + 60), (c + 12, c - 10), (c - 12, c - 10)], fill=blue)   # the mill
    for k in range(4):
        a = math.radians(25 + 90 * k)
        d.line((c, c - 12, c + 60 * math.cos(a), c - 12 + 60 * math.sin(a)), fill=blue, width=6)
    img = img.filter(ImageFilter.GaussianBlur(1.0))                                  # tin glaze runs a little
    return grain(img, rng, 3)


def score(rng, W=384, H=512):
    img = Image.new('RGB', (W, H), rgb('#E6DCC2')); d = ImageDraw.Draw(img)
    ink = rgb('#2E2A26')
    d.text((40, 30), 'Air for the Ebb', font=font('imfellenglish/IMFeENrm28P.ttf', 30), fill=ink)
    y = 100
    while y < H - 60:
        for k in range(5):
            d.line((30, y + k * 8 + rng.normal(0, 0.4), W - 30, y + k * 8 + rng.normal(0, 0.4)), fill=ink, width=1)
        x = 50
        while x < W - 50:
            ny = y + rng.integers(-2, 7) * 4
            d.ellipse((x - 5, ny - 4, x + 5, ny + 4), fill=ink)
            d.line((x + 4, ny, x + 4, ny - 26), fill=ink, width=2)
            x += rng.integers(22, 40)
        y += 70
    return grain(img, rng, 5)


def record(rng, S=256):
    img = Image.new('RGB', (S, S), rgb('#111010')); d = ImageDraw.Draw(img)
    c = S / 2
    for r in range(int(S * 0.48), int(S * 0.2), -3):                                 # the grooves
        g = 18 + (r % 7)
        d.ellipse((c - r, c - r, c + r, c + r), outline=(g, g, g), width=1)
    r = S * 0.19
    d.ellipse((c - r, c - r, c + r, c + r), fill=rgb('#5A1E24'))
    for rr in (r - 4, r * 0.62):
        d.ellipse((c - rr, c - rr, c + rr, c + rr), outline=rgb('#C9A15A'), width=2)
    d.ellipse((c - 4, c - 4, c + 4, c + 4), fill=(0, 0, 0))
    return img


def sleeve(rng, S=512):
    img = Image.new('RGB', (S, S), rgb('#B79D72')); d = ImageDraw.Draw(img)
    r = S * 0.17
    d.ellipse((S / 2 - r, S / 2 - r, S / 2 + r, S / 2 + r), fill=rgb('#5A1E24'))
    d.ellipse((S / 2 - r, S / 2 - r, S / 2 + r, S / 2 + r), outline=rgb('#8A7450'), width=4)
    img = grain(img, rng, 7)
    return img


def letters(rng, size=1024, n=26, face_aspect=0.03 / (2 * 0.035 * math.sin(math.pi / 26))):
    """SM_LetterDial's strip, as SM_DateWheel's (art's puzzle pass, 2026-11-28: the letters ran side by side round the
    drum, so each read on its side): one horizontal band per face, A at the top, each letter drawn at the face's own
    aspect (30 mm across the drum, 8.5 mm round it) and then stretched to its band, so it reads upright and
    unsquashed on the drum. The dial's UVs put band k on face k, its top edge toward +Z when the face is at -Y."""
    img = Image.new('RGB', (size, size), rgb('#B08A3E'))
    f = font('imfellenglish/IMFeENrm28P.ttf', 200)
    for k, ch in enumerate('ABCDEFGHIJKLMNOPQRSTUVWXYZ'[:n]):
        y0, y1 = int(round(k * size / n)), int(round((k + 1) * size / n))
        bh = y1 - y0
        cell = Image.new('L', (int(round(bh * face_aspect * 4)), bh * 4), 0)      # the face at its true aspect, 4x
        cd = ImageDraw.Draw(cell)
        bb = cd.textbbox((0, 0), ch, font=f)
        tw, th = bb[2] - bb[0], bb[3] - bb[1]
        s = min(cell.height * 0.78 / th, cell.width * 0.5 / tw)
        f2 = font('imfellenglish/IMFeENrm28P.ttf', max(8, int(200 * s)))
        bb = cd.textbbox((0, 0), ch, font=f2)
        cd.text(((cell.width - (bb[2] - bb[0])) / 2 - bb[0], (cell.height - (bb[3] - bb[1])) / 2 - bb[1]), ch, font=f2, fill=255)
        mask = cell.resize((size, bh), Image.LANCZOS)
        img.paste(Image.new('RGB', (size, bh), rgb('#2E2412')), (0, y0), mask)
        ImageDraw.Draw(img).line((0, y0, size, y0), fill=rgb('#7A5E24'), width=2)
    return grain(img, rng, 4)


def label(rng, text, ground, W=256, H=320):
    img = Image.new('RGB', (W, H), rgb(ground)); d = ImageDraw.Draw(img)
    d.rectangle((10, 10, W - 11, H - 11), outline=rgb('#3A2E22'), width=3)
    f = font('imfellenglishsc/IMFeENsc28P.ttf', 56)
    w = d.textlength(text, font=f)
    d.text(((W - w) / 2, H / 2 - 40), text, font=f, fill=rgb('#3A2E22'))
    return grain(img, rng, 5)


def main():
    os.makedirs(OUT, exist_ok=True)
    rng = np.random.default_rng(1722)
    jobs = {'delft': delft, 'score': score, 'record': record, 'sleeve': sleeve, 'letters': letters,
            'whiskey': lambda r: label(r, 'UISGE', '#E8DDC2'), 'port': lambda r: label(r, 'PORT', '#E2C9C2')}
    for k, fn in jobs.items():
        im = fn(rng)
        im.save(os.path.join(OUT, f'p1722_{k}.png'))
        print(k, im.size)


if __name__ == '__main__':
    main()
