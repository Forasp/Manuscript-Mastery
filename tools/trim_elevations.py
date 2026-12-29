"""Elevation pages of the wall trim (tools/trim_plan.py), one PNG per room: every face over 3 m seen from inside, its wall pieces,
openings, portal surrounds and decks, and the bands as the builder will make them (green string courses, red cornice)."""
import json, os
from PIL import Image, ImageDraw, ImageFont
from trim_plan import LAY, SKIP, room_plan, cls, opening


def draw(names, out):
    os.makedirs(out, exist_ok=True)
    f = ImageFont.truetype('arial.ttf', 12); fb = ImageFont.truetype('arialbd.ttf', 16)
    SIDE = {0: 'north', 180: 'south', 90: 'west', 270: 'east'}
    index = []
    for room in names:
        path = os.path.join(LAY, room + '.json')
        try: L = json.load(open(path, encoding='utf-8'))
        except Exception: continue
        if 'pieces' not in L or 'size_m' not in L or room in SKIP: continue
        top, faces = room_plan(L)
        if not faces: continue
        PX, M = 24, 44
        tiles = []
        for fc in sorted(faces, key=lambda q: (q['yaw'], q['off'])):
            lo, hi = fc['lo'], fc['hi']
            W = int((hi - lo) * PX + 2 * M); H = int(top * PX + M + 40)
            im = Image.new('RGB', (W, H), 'white'); d = ImageDraw.Draw(im)
            X = lambda s: M + (s - lo) * PX; Y = lambda z: 30 + (top - z) * PX
            axn = 'y' if fc['ax'] == 0 else 'x'
            d.text((M, 6), f"{SIDE.get(fc['yaw'], fc['yaw'])} face, {axn} = {fc['off']}", fill='black', font=f)
            for z in range(3, int(top) + 1, 3): d.text((4, Y(z) - 7), f'{z}', fill='gray', font=f)
            for a, b, z0, z1, p in fc['segs']:
                d.rectangle([X(a), Y(z1), X(b), Y(z0)], outline=(175, 175, 175))
                m = p['mesh']; c = cls(m); s = (a + b) / 2
                if c:
                    ow, sill, oh = opening(c)
                    d.rectangle([X(s - ow / 2), Y(z0 + sill + oh), X(s + ow / 2), Y(z0 + sill)], fill=(200, 225, 255) if c.startswith('W') else (232, 212, 182), outline='black')
                if 'Portal' in m:
                    d.rectangle([X(s - 1.75), Y(z0 + 4.1), X(s + 1.75), Y(z0)], outline=(120, 90, 60), width=2)
                    d.rectangle([X(s - 1.2), Y(z0 + 3.4), X(s + 1.2), Y(z0)], fill=(232, 212, 182), outline='black')
            for a, b, z in fc['decks']:
                d.rectangle([X(a), Y(z + 0.05), X(b), Y(z - 0.3)], fill=(150, 120, 90))
            for r in fc['runs']:
                d.line([X(r['s'][0]), Y(r['z']), X(r['s'][1]), Y(r['z'])], fill=(200, 0, 0) if r['kind'] == 'cornice' else (0, 130, 0), width=4)
            tiles.append(im)
        # pack tiles into rows of max width 1600
        rows, row, w = [], [], 0
        for t in tiles:
            if row and w + t.width > 1600: rows.append(row); row, w = [], 0
            row.append(t); w += t.width
        if row: rows.append(row)
        Wp = max(sum(t.width for t in r) for r in rows); Hp = sum(max(t.height for t in r) for r in rows) + 70
        page = Image.new('RGB', (max(Wp, 900), Hp), 'white'); d = ImageDraw.Draw(page)
        nruns = sum(len(fc['runs']) for fc in faces); metres = sum(r['s'][1] - r['s'][0] for fc in faces for r in fc['runs'])
        d.text((10, 8), f"{L.get('title', room)} ({room}), {top:g} m tall: {len(faces)} faces over 3 m, {nruns} runs, {metres:.0f} m of trim", fill='black', font=fb)
        d.text((10, 30), 'green = string course   red = cornice   brown = gallery deck   blue = window   tan = door/arch/portal (outline: surround)   walls seen from inside, 1 m = 24 px', fill='black', font=f)
        y = 60
        for r in rows:
            x = 0
            for t in r: page.paste(t, (x, y)); x += t.width
            y += max(t.height for t in r)
        page.save(os.path.join(out, f'{room}.png'))
        index.append((room, len(faces), nruns, round(metres)))
        json.dump({'top': top, 'faces': [{k: v for k, v in fc.items() if k != 'segs'} for fc in faces]}, open(os.path.join(out, f'{room}.json'), 'w'), indent=1)
    return index
