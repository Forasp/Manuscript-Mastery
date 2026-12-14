"""Top-down maps of each room's strewn books (footprints, turned as they lie, shaded by height) and its doors, to
judge "a handful of piles plus scatter" against a carpet of books. One sheet of all rooms."""
import json, math, sys
import numpy as np
from PIL import Image, ImageDraw

d = json.load(open(sys.argv[1]))
OUT = sys.argv[2]
rooms = d['rooms']


def room_of(p):
    best = None
    for k, r in rooms.items():
        c, h = r['pos'], r['half']
        if all(abs(p[i] - c[i]) <= h[i] + 0.05 for i in range(3)):
            v = h[0] * h[1] * h[2]
            if best is None or v < best[1]:
                best = (k, v)
    return best[0] if best else None


by = {}
for it in d['items']:
    if not (it['mesh'] or '').startswith(('SM_Vol_', 'SM_Book_')):
        continue
    rm = room_of(it['pos'])
    if rm:
        by.setdefault(rm, []).append(it)
tiles = []
S = 14
for rm in sorted(by):
    r = rooms[rm]
    c, h = r['pos'], r['half']
    W, H = int(2 * h[0] * S) + 2, int(2 * h[2] * S) + 2
    if W > 900:
        s = 900 / W
    else:
        s = 1.0
    im = Image.new('RGB', (int(W * s) + 4, int(H * s) + 22), (24, 22, 20))
    dr = ImageDraw.Draw(im)
    tx = lambda x, z: (2 + (x - (c[0] - h[0])) * S * s, 20 + (z - (c[2] - h[2])) * S * s)
    dr.rectangle([tx(c[0] - h[0], c[2] - h[2]), tx(c[0] + h[0], c[2] + h[2])], outline=(90, 90, 90))
    for it in by[rm]:
        p, R, hf = it['pos'], np.array(it['R']), it['half'] or [0.02, 0.115, 0.077]
        corners = []
        for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            # the footprint: the two most horizontal local axes
            up = np.abs(R[1])
            axes = [i for i in range(3) if i != int(np.argmax(up))]
            v = np.array(p, float)
            v = v + R[:, axes[0]] * hf[axes[0]] * sx + R[:, axes[1]] * hf[axes[1]] * sz
            corners.append(tx(v[0], v[2]))
        y = p[1]
        shade = int(max(0, min(1, y / 1.2)) * 200)
        dr.polygon(corners, fill=(200, 160 - shade // 2, 90 + shade // 2), outline=(60, 40, 30))
    for drr in d['doors']:
        q = drr['pos']
        if room_of(q) == rm:
            x, z = tx(q[0], q[2])
            dr.ellipse([x - 5, z - 5, x + 5, z + 5], fill=(230, 40, 40))
    dr.text((4, 3), f'{rm}  {len(by[rm])} books', fill=(230, 220, 200))
    tiles.append(im)
cols = 4
rows_ = [tiles[i:i + cols] for i in range(0, len(tiles), cols)]
Wt = max(sum(t.width for t in r) for r in rows_)
Ht = sum(max(t.height for t in r) for r in rows_)
sheet = Image.new('RGB', (Wt, Ht), (0, 0, 0))
y = 0
for r in rows_:
    x = 0
    for t in r:
        sheet.paste(t, (x, y)); x += t.width
    y += max(t.height for t in r)
sheet.save(OUT, quality=85)
print(sheet.size, len(tiles))
