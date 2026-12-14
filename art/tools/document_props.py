"""Textures for the `kind: document` items (cards, labels, sheets, plates):
the physical face of each, with its text set in the ink and hand writing's
YAML describes, on paper of the right colour and size. No generations.

    python art/tools/document_props.py "writing/books/**/*.yaml"

-> art/textures/props/doc_<id>.png (longest side 1024 px) and
   art/textures/props/documents.json (id -> size_m, file, ink, paper, room, home_slot).

A hand-lettered document is set in its writer's hand (HAND_KIND below, the same
faces the reader uses: project/assets/fonts.json); printed ones in IM Fell.
"""
import argparse
import glob
import hashlib
import json
import math
import os
import random
import re
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import book_covers as bc                                    # noqa: E402  (fonts, yaml loader)

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.join(REPO, 'art', 'textures', 'props')

PAPER = {'cream': '#EDE3CB', 'buff': '#D8C29A', 'ivory': '#F0EADA', 'grey-brown': '#9A8A72', 'slate': '#8E9497',
         'horn': '#C49A55', 'gesso': '#ECE6D6', 'brass': '#9C7E44'}   # brass: a house plate, its grooves blacked
INK = {'soot': '#201C18', 'green': '#2F5A3A', 'pencil': '#5C5C60', 'brown': '#4A3220', 'black': '#1C1A18', 'lime': '#ECE8DC'}


def paper_of(colour):
    c = (colour or '').lower()
    if c.strip() == 'brass':                                      # a house plate (the slot plate, the iron-door plates)
        return 'brass'
    for k in ('horn', 'gesso', 'grey-brown', 'slate', 'ivory', 'buff', 'cream'):
        if k in c:
            return k
    return 'ivory' if 'white' in c else 'cream'


def ink_of(b):
    t = (b['physical'].get('binding', '') + ' ' + b['physical'].get('cover', '')).lower()
    if 'shell-lime' in t:
        return 'lime'
    if 'gesso' in t:                                              # a scribe's board: soot-black ink
        return 'soot'
    if 'chancery' in t:                                           # a clerk's charter: brown-black ink
        return 'brown'
    if 'printed card' in t or 'printed lines on the front' in t:   # a green line on the back doesn't make the face green
        return 'black'
    if 'green ink' in t or 'green hand' in t or 'green ink' in (b.get('author') or '').lower():
        return 'green'
    if 'brown ink' in t or 'brown-black ink' in t:
        return 'brown'
    if 'pencil' in t:
        return 'pencil'
    if 'engraved' in t or 'printed' in t:
        return 'black'
    return 'pencil'


HAND_KIND = [   # (author contains, font kind): the keepers whose hands have their own face
    ('green ink', 'hand_green'), ('flett', 'hand_flett'), ('eleventh keeper', 'hand_flett'),
    ('tull', 'hand_tull'), ('yusuf', 'hand_yusuf'), ('jaladri', 'hand_jaladri'), ('wen shuyi', 'hand_wen'),
    ('mekhitar', 'serif'),                                   # small, upright, very even
]


def kind_of(b, ink):
    """The face a document's text is set in: its writer's hand if the house knows it,
    else by ink (green ink is always the Green Hand; printed and engraved are IM Fell)."""
    if ink == 'black':
        return 'fell'
    if ink == 'lime':
        return 'uncial'
    a = (b.get('author') or '').lower()
    for key, kind in HAND_KIND:
        if key in a:
            return kind
    return 'hand_green' if ink == 'green' else 'serif_italic'


def body_text(b):
    """The lines the face shows: the document's text without italic stage
    notes. The Seventh's sheet shows its cipher (cover text), not the plain."""
    if b['id'] == 'the-seventh-sheet':
        m = re.search(r'reading as none: (.+?)\. At the foot', b['physical']['cover'])
        return [m.group(1)] if m else []
    lines = []
    for raw in (b.get('text') or '').splitlines():
        s = raw.strip()
        if not s or (s.startswith('*') and s.endswith('*') and s.count('*') == 2):
            continue
        if re.fullmatch(r'[-—–\s]+', s):                       # a rule between sections
            lines.append(''); continue
        s = re.sub(r'^#+\s*', '', s)
        s = re.sub(r'~~(.+?)~~', lambda mm: ' '.join(STRIKE + w for w in mm.group(1).split()), s)
        s = re.sub(r'[*_]', '', s).replace('{cut}', ' ' + CUT + ' ').replace('✓', TICK).replace('☐', TICK)
        lines.append(s)
    return lines


STRIKE, TICK, CUT = '', '', ''   # struck word, pencil tick, a hole cut out of the paper


def _plain(t):
    return t.replace(STRIKE, '').replace(TICK, 'MM').replace(CUT, 'MMMMMM')


def draw_line(d, x, y, ln, fnt, px, fill):
    """One wrapped line, word by word: ~~struck~~ words get a firm stroke through,
    a tick is drawn as one, {cut} is a name-sized hole (dark, as the board shows through)."""
    sp = d.textlength(' ', font=fnt)
    words = ln.split(' ')
    for i, wd in enumerate(words):
        struck = wd.startswith(STRIKE)
        wd = wd.replace(STRIKE, '')
        if wd == TICK:
            a = (x + px * 0.1, y + px * 0.62); b = (x + px * 0.38, y + px * 0.92); c = (x + px * 0.95, y + px * 0.2)
            d.line((a, b, c), fill=fill, width=max(2, px // 9), joint='curve')
            adv = px * 1.1
        elif wd == CUT:
            adv = d.textlength('MMMMMM', font=fnt)
            d.rounded_rectangle((x, y + px * 0.12, x + adv, y + px * 1.05), radius=px * 0.08, fill=(34, 26, 20, 255))
        else:
            d.text((x, y), wd, font=fnt, fill=fill)
            adv = d.textlength(wd, font=fnt)
        nxt_struck = i + 1 < len(words) and words[i + 1].startswith(STRIKE)
        if struck:
            ex = adv + (sp if nxt_struck else 0)
            d.line((x - px * 0.05, y + px * 0.62, x + ex + px * 0.05, y + px * 0.58), fill=fill, width=max(2, px // 12))
        x += adv + sp


def wrap(draw, text, fnt, width):
    out, cur = [], ''
    for w in text.split():
        t = (cur + ' ' + w).strip()
        if draw.textlength(_plain(t), font=fnt) <= width or not cur:
            cur = t
        else:
            out.append(cur); cur = w
    if cur:
        out.append(cur)
    return out


def grain(img, rng, amount=10):
    a = np.asarray(img).astype(np.float32)
    n = rng.normal(0, amount, a.shape[:2])[..., None]
    fib = np.asarray(Image.fromarray(np.uint8(np.clip(rng.normal(128, 40, (a.shape[0] // 4, a.shape[1] // 4)), 0, 255)))
                     .resize((a.shape[1], a.shape[0]), Image.BICUBIC)).astype(np.float32)[..., None] - 128
    return Image.fromarray(np.uint8(np.clip(a + n * 0.4 + fib * 0.08, 0, 255)))


def foxing(draw, w, h, rng, n=14):
    for _ in range(n):
        x, y, r = rng.uniform(0, w), rng.uniform(0, h), rng.uniform(1.5, 6) * w / 600
        draw.ellipse((x - r, y - r, x + r, y + r), fill=(150, 110, 70, int(rng.uniform(30, 80))))


def render(b, rng):
    ph = b['physical']
    W, H = ph['dimensions_cm'][0], ph['dimensions_cm'][1]
    if W > 3 * H:                                            # a strip: write down its length, then turn it
        b2 = dict(b, physical=dict(ph, dimensions_cm=[H, W, ph['dimensions_cm'][2]]))
        img, size, paper, ink, n, px = render(b2, rng)
        return img.rotate(90, expand=True), (W / 100.0, H / 100.0, size[2]), paper, ink, n, px
    scale = 1024 / max(W, H)
    w, h = int(round(W * scale)), int(round(H * scale))
    paper, ink = paper_of(ph.get('colour')), ink_of(b)
    img = Image.new('RGB', (w, h), PAPER[paper])
    img = grain(img, rng, 9 if paper != 'slate' else 14)
    over = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(over)
    cover = ph.get('cover', '').lower() + ' ' + ph.get('binding', '').lower()
    m = int(min(w, h) * 0.08)
    # ruled faces: the rules are drawn after the text is fitted, one under each line of it
    # (at the text's own pitch), so writing sits on them instead of being struck through
    ruled = None
    if 'ruled in faint blue' in cover or 'catalogue card' in cover:
        ruled = ((120, 150, 190, 90), max(1, w // 400))
        d.line((m * 0.5, m + (h - 2 * m) / 12 - 6, w - m * 0.5, m + (h - 2 * m) / 12 - 6), fill=(180, 60, 50, 140), width=max(1, w // 300))
    if 'ruled in red' in cover:
        ruled = ((190, 90, 80, 70), max(1, w // 450))
    if 'foxed' in cover or 'foxing' in cover:
        foxing(d, w, h, rng)
    if 'folded in three' in cover or 'creased into thirds' in cover or 'folded twice' in cover:
        for k in (1, 2):
            if w > h:
                x = w * k / 3; d.line((x, 0, x, h), fill=(110, 100, 85, 70), width=max(2, w // 250))
            else:
                y = h * k / 3; d.line((0, y, w, y), fill=(110, 100, 85, 70), width=max(2, w // 250))
    if 'watermark' in cover or 'open hand' in cover:
        cx, cy, r = w * 0.5, h * 0.86, min(w, h) * 0.06
        d.ellipse((cx - r * 0.7, cy - r * 0.2, cx + r * 0.7, cy + r * 1.0), fill=(255, 255, 255, 26))
        for k in range(5):
            a = math.radians(-60 + 30 * k)
            d.line((cx, cy + r * 0.3, cx + math.sin(a) * r * 1.4, cy - math.cos(a) * r * 1.2), fill=(255, 255, 255, 26), width=int(r * 0.25))
    if 'brass' in cover and ('edges bound' in cover or 'strip of brass' in cover):
        bw = max(6, w // 60)
        d.rectangle((0, 0, w - 1, h - 1), outline=(138, 108, 52, 255), width=bw)
    if 'gilt border' in cover or 'border of gilt' in cover:
        bw = max(6, w // 50)
        d.rectangle((bw, bw, w - 1 - bw, h - 1 - bw), outline=(201, 162, 58, 255), width=bw)
    # the text
    lines = body_text(b)
    col = bc.hex_rgb(INK[ink]) * 255
    fill = tuple(int(c) for c in col) + (235 if ink != 'pencil' else 190,)
    kind = kind_of(b, ink)
    top = m + ((h - 2 * m) / 12 * 1.6 if 'catalogue card' in cover else 0)
    if b['id'] == 'the-seventh-sheet':
        box_h = (h - 2 * m) * 0.4
    else:
        box_h = h - top - m
    px = int(min(w, h) * 0.09)
    for _ in range(40):                                       # fit the text to the face
        fnt = bc.font(kind, px)
        wrapped = [ln for t in lines for ln in (wrap(d, t, fnt, w - 2 * m) or [''])]
        lh = px * 1.28
        if len(wrapped) * lh <= box_h or px <= 9:
            break
        px = int(px * 0.92)
    if ink == 'lime':                                        # the shrine's script: rounded wave strokes, seven lines
        sw = max(3, w // 90)
        for k in range(7):
            yy = top + (k + 0.5) * box_h / 7
            x = m
            while x < w - m - px:
                gw = rng.uniform(0.6, 1.4) * px
                pts = [(x + gw * t / 8, yy + math.sin(t / 8 * math.pi * rng.choice((1, 2))) * px * 0.25) for t in range(9)]
                d.line(pts, fill=fill, width=sw, joint='curve')
                x += gw + px * 0.35
        wrapped = ['~'] * 7
        img = Image.alpha_composite(img.convert('RGBA'), over).convert('RGB')
        return img, (W / 100.0, H / 100.0, ph['dimensions_cm'][2] / 100.0), paper, ink, 7, px
    if ruled:
        ry = top + px * 1.12
        while ry < h - m * 0.5:
            d.line((m * 0.5, ry, w - m * 0.5, ry), fill=ruled[0], width=ruled[1])
            ry += lh
    y = top
    for ln in wrapped:
        jitter = rng.uniform(-0.6, 0.6) if ink in ('pencil', 'green', 'brown', 'soot') else 0
        draw_line(d, m + jitter * 2, y + jitter, ln, fnt, px, fill)
        y += lh
    if ink == 'pencil':
        over = over.filter(ImageFilter.GaussianBlur(0.6))
    img = Image.alpha_composite(img.convert('RGBA'), over).convert('RGB')
    return img, (W / 100.0, H / 100.0, ph['dimensions_cm'][2] / 100.0), paper, ink, len(wrapped), px


def projection(b, out):
    """A note a lamp throws on a wall (the-longest-note): its green marginalia, set in the
    Green Hand in a soft oblong of honey light, RGBA, for a decal or a light cookie.
    The notes surface on their own flags; this is the whole note, lit."""
    W, H = 2048, 1024
    img = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    glow = Image.new('L', (W, H), 0)
    ImageDraw.Draw(glow).ellipse((W * 0.03, H * 0.04, W * 0.97, H * 0.96), fill=255)
    glow = glow.filter(ImageFilter.GaussianBlur(W * 0.035))
    light = Image.new('RGBA', (W, H), (236, 200, 128, 0))
    light.putalpha(glow.point(lambda v: int(v * 0.62)))
    img = Image.alpha_composite(img, light)
    over = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(over)
    paras = [re.sub(r'[*_]', '', m['text']) for m in b.get('marginalia') or [] if m.get('hand') == 'green']
    m = int(W * 0.12)
    px = 64
    for _ in range(40):
        fnt = bc.font('hand_green', px)
        wrapped = []
        for t in paras:
            wrapped += wrap(d, t, fnt, W - 2 * m) + ['']
        lh = px * 1.22
        if len(wrapped) * lh <= H - 2 * int(H * 0.12) or px <= 14:
            break
        px = int(px * 0.94)
    y = (H - len(wrapped) * lh) / 2
    for ln in wrapped:
        d.text((m, y), ln, font=fnt, fill=(47, 90, 58, 235))
        y += lh
    over = over.filter(ImageFilter.GaussianBlur(1.6))                  # thrown through a lens: soft
    img = Image.alpha_composite(img, over)
    img.save(out)
    return os.path.relpath(out, REPO).replace(os.sep, '/'), px


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('yaml', nargs='+')
    a = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)
    index, seen = {}, set()
    for pat in a.yaml:
        for p in sorted(glob.glob(pat, recursive=True)):
            b = bc.load_book(p)
            if b.get('kind') != 'document' or b['id'] in seen:
                continue
            seen.add(b['id'])
            rng = np.random.default_rng(int(hashlib.md5(b['id'].encode()).hexdigest()[:8], 16))
            img, size, paper, ink, n, px = render(b, rng)
            f = os.path.join(OUT, f"doc_{b['id']}.png")
            img.save(f)
            index[b['id']] = dict(file=os.path.relpath(f, REPO).replace('\\', '/'), size_m=[round(s, 4) for s in size],
                                  paper=paper, ink=ink, face=kind_of(b, ink), room=b.get('room'), home_slot=b.get('home_slot'),
                                  lines=n, px=px)
            if 'far wall' in b['physical'].get('binding', ''):          # a lamp throws it: the projected note
                rel, ppx = projection(b, os.path.join(OUT, f"proj_{b['id']}.png"))
                index[b['id']]['projection'] = dict(file=rel, px=ppx, hand='green')
            print(f"{b['id']:32s} {paper:10s} {ink:7s} {kind_of(b, ink):12s} {n:3d} lines @ {px}px")
    with open(os.path.join(OUT, 'documents.json'), 'w', encoding='utf-8', newline='\n') as fh:
        json.dump({'_doc': 'Document props: id -> face texture, size (w, h, thickness m), paper, ink. Written by art/tools/document_props.py.',
                   'documents': index}, fh, indent=1)


if __name__ == '__main__':
    main()
