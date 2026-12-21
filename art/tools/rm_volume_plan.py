#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The Reaction Mass volumes' plan (2026-12-21): every chapter case's shelf insert, and each volume's size and place.

    python art/tools/rm_volume_plan.py <counts.json> <plan.png>   -> <plan.png> (to scale) and <plan>.json

counts.json: {"chapters": {"<Part> <n>": [{"id", "words", "unwritten"}, ...]}} in shelf order (from writing's
works/volumes.json). The rules (the author's, through the lead): no empty shelf, a case has only as many equal shelves as
its volumes fill (SM_RM_Shelves_2..6), headroom above the books rather than bare shelves; the fewest shelves that keep
volumes book-shaped (about a quarter as thick as tall, 55-120 mm); heights 0.40-0.45 m on four shelves or fewer,
0.31-0.36 on five, 0.25-0.29 on six (three classes, seeded per volume); each volume's thickness by its words (unwritten:
a seeded few %), each row scaled to close within 2 cm, rounded to 5 mm; filled from the top row, left to right. The
.json is art/layouts/reaction-mass-volumes.json; its meshes are fit_tripo_rm_book.py's SM_Vol_X_<Style>_<cm>_<mm>."""
import hashlib
import json
import math
import random
import sys

from PIL import Image, ImageDraw, ImageFont
import unicodedata
CNT = {unicodedata.normalize('NFC', k): v for k, v in json.load(open(sys.argv[1], encoding='utf-8'))['chapters'].items()}
OUT = sys.argv[2]
IW, GAP, TLO, THI, STEP = 0.94, 0.003, 45, 135, 5
PL, SH, TOP = 0.1, 0.025, 0.025
def clear(R): return round((2.135 - PL - TOP) / R - SH, 4)
HCL = {6: (0.25, 0.27, 0.29), 5: (0.31, 0.33, 0.36), 4: (0.40, 0.42, 0.45)}
STYLE = {'Baldr': 'Plated', 'Skadi': 'Strapped', 'Loki': 'Cased', 'Mimir': 'Plated', 'Fallen': 'Strapped'}   # a guess for the count
def seed(s): return int(hashlib.md5(s.encode()).hexdigest()[:8], 16)

def choose(n):
    best = None
    for R in (4, 5, 6):
        for u in range(1, R + 1):
            k = n / u
            if k < 1: continue
            t = (IW - GAP * (math.ceil(k) - 1)) / k * 1000
            sc = max(0, t - 120) * 4 + max(0, 50 - t) * 6 + (R - u) * 40 + (R - 4) * 4 + abs(t - 90) * 0.3
            if best is None or sc < best[0]: best = (sc, R, u, t)
    return best[1:]

def hcl(R): return HCL[max(4, R)]           # 4 rows or fewer: the tall books (0.40-0.45); 5: 0.31-0.36; 6: 0.25-0.29

def rows_for(n):
    """Plan 4 (Tim): no empty shelf. As many shelves as the books fill, all full; fewer, fuller shelves rather than more;
    the books book-shaped (about a quarter as thick as tall, 55-120 mm) and short enough for their shelf."""
    best = None
    for R in range(1, 7):
        t = (IW - GAP * (math.ceil(n / R) - 1)) / (n / R) * 1000
        sc = max(0, t - 120) * 6 + max(0, 55 - t) * 6 + abs(t - 250 * hcl(R)[1]) * 0.25 + R * 2
        if best is None or sc < best[0]: best = (sc, R, t)
    return best[1]

def plan(name, vols):
    n = len(vols)
    R = u = rows_for(n)
    counts = [n // u + (1 if r < n % u else 0) for r in range(u)]
    ws = [math.sqrt(v['words']) for v in vols if v['words']]
    mean = sum(ws) / len(ws) if ws else 1
    rows, k = [], 0
    for c in counts:
        rv = vols[k:k + c]; k += c
        wt = []
        for v in rv:
            if v['words']: wt.append(0.6 + 0.4 * math.sqrt(v['words']) / mean)
            else: wt.append(1 + random.Random(seed(v['id'])).uniform(-0.12, 0.12))
        avail = (IW - GAP * (c - 1)) * 1000
        for _ in range(20):
            s = sum(wt); t = [avail * w / s for w in wt]
            if all(TLO <= x <= THI for x in t): break
            wt = [min(max(x, TLO), THI) * s / avail for x in t]
        t = [min(max(x, TLO), THI) for x in t]
        target = round(sum(t) / STEP); fl = [int(x // STEP) for x in t]
        for i in sorted(range(c), key=lambda i: -(t[i] / STEP - fl[i]))[:max(0, target - sum(fl))]: fl[i] += 1
        q = [f * STEP for f in fl]
        hs = [hcl(R)[random.Random(seed(v['id']) + 7).randrange(3)] for v in rv]
        rows.append((rv, q, hs, sum(q) / 1000 + GAP * (c - 1)))
    return R, u, rows

S = 160
F = ImageFont.truetype('arialbd.ttf', 15); f2 = ImageFont.truetype('arial.ttf', 13); f3 = ImageFont.truetype('arial.ttf', 9)
PARTS = ['Baldr', 'Skadi', 'Loki', 'Mimir', 'Fallen']
CW, CH = int(1.28 * S) + 24, int(2.45 * S) + 64
img = Image.new('RGB', (5 * CW + 40, 5 * (CH + 24) + 110), 'white'); d = ImageDraw.Draw(img)
for i, t in enumerate(['Reaction Mass, plan 4: the 22 chapter cases to scale (160 px = 1 m). Counts and words: RM\'s reaction-mass-volume-counts.json (ce6e23d5).',
                       'No empty shelf (Tim): each case has only as many equal shelves as its books fill (2-6: SM_RM_Shelves_<n>), headroom above the books instead.',
                       'Fewest shelves that keep books 55-120 mm and book-shaped (about 1/4 as thick as tall). Heights 0.40-0.45 m (<= 4 shelves), 0.31-0.36 (5), 0.25-0.29 (6).',
                       'Filled from the top row down, left to right; every row closes within 2 cm. Light = written, dark = unwritten; spine numbers: thickness mm.']):
    d.text((20, 8 + 19 * i), t, fill='black', font=F)
combos = {}; rep = []
y0 = 92
for part in PARTS:
    x0 = 20
    for key in [k for k in CNT if k.split(' ')[0] == part]:
        vols = CNT[key]; R, u, rows = plan(key, vols)
        gaps = [IW - r[3] for r in rows]
        allt = [t for r in rows for t in r[1]]
        rep.append((key, len(vols), R, u, min(allt), max(allt), round(max(gaps) * 100, 1)))
        d.text((x0, y0), f"{key}: {len(vols)} vols, {R} rows{' (' + str(u) + ' filled)' if u < R else ''}", fill='black', font=f2)
        d.text((x0, y0 + 15), f"{min(allt)}-{max(allt)} mm, gap <= {max(gaps) * 100:.1f} cm", fill=(90, 90, 90), font=f2)
        oy = y0 + 34; base = oy + int(2.44 * S)
        d.rectangle((x0, oy, x0 + int(1.28 * S), base), outline=(120, 120, 120), width=2)
        ix = x0 + int(0.17 * S); c = clear(R)
        d.rectangle((ix, base - int(2.135 * S), ix + int(IW * S), base - int(PL * S)), fill=(40, 42, 44))
        shelf = [PL + i * (SH + c) for i in range(R)]
        for z in shelf + [2.135 - TOP]:
            d.rectangle((ix, base - int((z + SH) * S), ix + int(IW * S), base - int(z * S)), fill=(150, 150, 150))
        for r, (rv, q, hs, fill) in enumerate(rows):
            z = shelf[R - 1 - r] + SH; bx = 0.0
            for v, t, h in zip(rv, q, hs):
                combos.setdefault(STYLE[part], set()).add((t, h))
                col = (170, 150, 120) if v['words'] else (70, 70, 80)
                x1 = ix + int(bx * S); x2 = ix + int((bx + t / 1000) * S) - 1
                d.rectangle((x1, base - int((z + h) * S), x2, base - int(z * S) - 1), fill=col, outline=(15, 15, 15))
                d.text((x1 + 1, base - int((z + h / 2) * S)), str(t), fill=(255, 255, 255) if not v['words'] else (0, 0, 0), font=f3)
                bx += t / 1000 + GAP
        x0 += CW
    y0 += CH + 24
img.save(OUT)
table = []
for part in PARTS:
    for key in [k for k in CNT if k.split(' ')[0] == part]:
        R, u, rows = plan(key, CNT[key])
        for r, (rv, q, hs, fill) in enumerate(rows):
            xl = -IW / 2
            for sl, (v, t, h) in enumerate(zip(rv, q, hs)):
                xc = round(xl + t / 2000, 4); xl += t / 1000 + GAP
                table.append({'chapter': key, 'shelves': f'SM_RM_Shelves_{R}', 'socket': f'SOCKET_Row{R - 1 - r}', 'row': r, 'slot': sl,
                              'x': xc, 'id': v['id'],
                              'mesh': f'SM_Vol_X_{STYLE[part]}_{round(h * 100)}_{t}', 'thickness_mm': t, 'height_m': h})
json.dump({'_doc': 'RM volumes, plan 3: each volume\'s mesh and place. row 0 = the TOP row of its insert (socket: its SOCKET_Row, counted from the bottom); slot from the left; x: the volume\'s centre across the bay (m, the bay\'s own x: 0 its middle, the opening -0.47..0.47), packed with 3 mm gaps; a volume\'s origin is its base centre, spine to -Y, standing on the row\'s board',
           'volumes': table}, open(OUT.replace('.png', '.json'), 'w', encoding='utf-8'), indent=0, ensure_ascii=False)
sizes = {}
for e in table: sizes.setdefault(e['mesh'].split('_')[3], set()).add((e['thickness_mm'], round(e['height_m'] * 100)))
for k, v in sizes.items(): print('SIZES', k, ','.join(f'{t}:{h}' for t, h in sorted(v)))
for r in rep: print(r)
tot = sum(len(v) for v in combos.values())
print('meshes (if styles per part as guessed):', {k: len(v) for k, v in combos.items()}, tot)
