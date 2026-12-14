#!/usr/bin/env python3
"""Look-development boards for the Closed Stacks.

Reads art/concepts/closed_stacks/lookdev.json and draws one board per stack
(concept, signature materials, palette, decals, particles, light) to
art/renders/lookdev_<stack>.png, plus a 2x2 overview lookdev_closed_stacks.jpg.
No generations: the concepts and material sources already exist.

    python art/tools/lookdev_boards.py
"""
import json
import os
import textwrap

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
REPO = os.path.dirname(ART)
CONCEPTS = os.path.join(ART, 'concepts', 'closed_stacks')
MATS = os.path.join(ART, 'textures', 'materials')
DECALS = os.path.join(REPO, 'project', 'assets')
OUT = os.path.join(ART, 'renders')

BG, INK, DIM, RULE = (27, 24, 21), (232, 222, 200), (165, 152, 130), (70, 62, 52)


def font(name, size, weight=None):
    path = {'title': ('cinzel', 'Cinzel[wght].ttf'), 'body': ('ebgaramond', 'EBGaramond[wght].ttf'),
            'italic': ('ebgaramond', 'EBGaramond-Italic[wght].ttf')}[name]
    f = ImageFont.truetype(os.path.join(ART, 'fonts', *path), size)
    if weight:
        try:
            f.set_variation_by_axes([weight])
        except (OSError, ValueError):
            pass
    return f


def para(d, xy, text, f, width_px, fill=INK, leading=1.25):
    x, y = xy
    cw = max(1, int(width_px / (f.size * 0.47)))
    for line in textwrap.wrap(text, cw):
        d.text((x, y), line, font=f, fill=fill)
        y += int(f.size * leading)
    return y


def heading(d, xy, text):
    d.text(xy, text.upper(), font=font('title', 17, 700), fill=DIM)
    return xy[1] + 26


def board(s):
    W, H = 1600, 1000
    im = Image.new('RGB', (W, H), BG)
    d = ImageDraw.Draw(im)
    d.text((40, 24), s['name'], font=font('title', 44, 700), fill=INK)
    d.text((42, 80), f"{s['world']}  ·  handling: {s['handling']}  ·  ward: {s['ward']}", font=font('italic', 21), fill=DIM)
    c = Image.open(os.path.join(CONCEPTS, s['concept'])).convert('RGB').resize((1000, 562), Image.LANCZOS)
    im.paste(c, (40, 120))
    d.rectangle([40, 120, 1040, 682], outline=RULE)

    x0, cw = 1075, 485
    y = heading(d, (x0, 120), 'Mood')
    y = para(d, (x0, y), s['mood'], font('body', 19), cw) + 14
    y = heading(d, (x0, y), 'Light')
    y = para(d, (x0, y), s['light'], font('body', 17), cw) + 14
    y = heading(d, (x0, y), 'Books')
    para(d, (x0, y), s['books'], font('body', 17), cw)

    # materials
    y0 = 715
    heading(d, (40, y0), 'Materials')
    for i, m in enumerate(s['materials']):
        x = 40 + i * 168
        p = os.path.join(MATS, f'{m}_basecolor.png')
        sw = Image.open(p).convert('RGB').resize((150, 150), Image.LANCZOS) if os.path.exists(p) else Image.new('RGB', (150, 150), RULE)
        im.paste(sw, (x, y0 + 30))
        d.text((x, y0 + 186), m, font=font('body', 16), fill=INK)

    # palette
    px = 560
    heading(d, (px, y0), 'Palette')
    for i, (name, hx) in enumerate(s['palette']):
        x, yy = px + (i % 3) * 160, y0 + 30 + (i // 3) * 92
        d.rectangle([x, yy, x + 56, yy + 56], fill=hx, outline=RULE)
        d.text((x + 64, yy + 6), name, font=font('body', 16), fill=INK)
        d.text((x + 64, yy + 28), hx, font=font('body', 15), fill=DIM)

    # decals (on a plaster-ish ground so multiply and paint both read)
    dx = 1075
    heading(d, (dx, y0), 'Decals')
    for i, n in enumerate(s['decals'][:4]):
        x = dx + i * 122
        tile = Image.new('RGB', (112, 112), (150, 140, 124))
        p = os.path.join(DECALS, f'decal_{n}.png')
        if os.path.exists(p):
            dec = Image.open(p).convert('RGBA').resize((112, 112), Image.LANCZOS)
            tile.paste(dec, (0, 0), dec)
        im.paste(tile, (x, y0 + 30))
        d.text((x, y0 + 146), n, font=font('body', 13), fill=INK)

    # particles
    y = heading(d, (dx, y0 + 172), 'Particles')
    for name, note in s['particles']:
        y = para(d, (dx, y), f'{name}: {note}', font('body', 15), cw, leading=1.2) + 2
    return im


def main():
    spec = json.load(open(os.path.join(CONCEPTS, 'lookdev.json'), encoding='utf-8'))
    boards = []
    for s in spec['stacks']:
        im = board(s)
        p = os.path.join(OUT, f"lookdev_{s['id'].replace('-stack', '')}.png")
        im.save(p, optimize=True)
        boards.append(im)
        print('wrote', os.path.relpath(p, REPO))
    ov = Image.new('RGB', (1600, 1000), BG)
    for i, b in enumerate(boards[:4]):
        ov.paste(b.resize((800, 500), Image.LANCZOS), ((i % 2) * 800, (i // 2) * 500))
    ov.save(os.path.join(OUT, 'lookdev_closed_stacks.jpg'), quality=90)
    print('wrote art/renders/lookdev_closed_stacks.jpg')


if __name__ == '__main__':
    main()
