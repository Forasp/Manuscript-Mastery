#!/usr/bin/env python3
"""REACTION MASS'S FLOOR: where each of its 909 volumes lies at New Game, as a table the scene is built from (tools/author_slice.py)
and a drawing of the same thing. The volumes have five times the bulk of the house's (art's form x: they fill their cases), so the
hub's old heaps cannot hold them (the author, 2026-12-22: all on the floor, spread into the wings, about twice as high).

  - HEAPS in the hub, uneven, to 0.95 m; BANKS along both walls of each wing's far end, uneven, to 0.75 m (the strips are 1 m wide).
    THIS ROOM ONLY: every other room's heaps keep PILE_MAX_H (tools/author_slice.py) and the check's height (tests/test_slice.cpp).
  - STREWN: books singly, in twos and in threes over the lanes, the hub and between the cases, thin by the door and the case fronts.
  - A book rests on the floor, or flat on others with its middle over the middle half of the one right under it: nothing tips.
  - Heaps and banks keep off the ways (1.3 m wide; 2.4 m from the door to the pedestal) and 0.9 m off every case front; no book
    crosses a wall, a case, a buttress, a frame or the pedestal. main() measures all of it and exits 1 on any fault.
  - The chapters are mixed: no heap gives the sorting away.

    python tools/rm_floor.py [--draw out.png]      writes art/layouts/reaction-mass-floor.json"""
import collections
import json
import math
import os
import random
import sys

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import rm_shell as S  # noqa: E402

OUT = os.path.join(ROOT, 'art', 'layouts', 'reaction-mass-floor.json')
C, X0, Y0, NX, NY = 0.05, -15.5, -7.8, 620, 316            # the grid: 5 cm cells from (X0, Y0), layout metres
WAY, DOOR_WAY, REACH, CASE_SHIFT = 1.3, 2.4, 0.9, 0.15
STREWN = 150
WALL = 0.16                                                # the walls stand on the shell's lines, 15 cm of them on the room's side
WD = {'Baldr': 180, 'Skadi': 135, 'Loki': 90, 'Mímir': 45, 'Fallen': 0}
BANKED = {'Loki': 74, 'Skadi': 66, 'Mímir': 58, 'Baldr': 50, 'Fallen': 54}      # books in each wing's banks
GAP = 0.002                                                # a book rests this far over the one under it


def grids():
    gx, gy = np.meshgrid(X0 + C / 2 + C * np.arange(NX), Y0 + C / 2 + C * np.arange(NY))
    return gx, gy


class Room:
    def __init__(self):
        lay = json.load(open(os.path.join(ROOT, 'art', 'layouts', 'reaction-mass.json'), encoding='utf-8'))
        gx, gy = self.gx, self.gy = grids()
        near = [(0, 0)] + [(WALL * math.cos(a * math.pi / 8), WALL * math.sin(a * math.pi / 8)) for a in range(16)]
        self.floor = np.array([[all(S.in_floor((x + dx, y + dy - S.DY)) for dx, dy in near) for x in gx[0]] for y in gy[:, 0]])
        self.solid, self.front, self.way = (np.zeros_like(self.floor) for _ in range(3))
        self.cases, self.frames, self.ped = [], [], None
        for p in lay['pieces']:
            n = p.get('note') or ''
            x, y = p['pos'][:2]
            if 'chapter case' in n:
                a = math.radians(WD[n.split(': ')[1].split(' ')[0]])
                x, y = x + CASE_SHIFT * math.cos(a), y + CASE_SHIFT * math.sin(a)
                self.cases.append((x, y, p['yaw']))
                self.solid |= self.box(x, y, p['yaw'], -.62, .62, -.68, .3)
                self.front |= self.box(x, y, p['yaw'], -.62, .62, -.68 - REACH, -.68)
            elif 'PortraitFrame' in p['mesh']:
                self.frames.append((x, y, p['yaw']))
                self.solid |= self.box(x, y, p['yaw'], -1.15, 1.15, -.5, .3)
                self.way |= self.box(x, y, p['yaw'], -WAY / 2, WAY / 2, -.5 - REACH, -.5)
            elif p['mesh'] == 'SM_Lectern':
                self.ped = (x, y)
                self.solid |= (np.abs(gx - x) <= .72) & (np.abs(gy - y) <= .72)
        self.ribs = []                                     # the buttress between each two cases along a wall (rooms_reaction_mass.build)
        for i, (x, y, yaw) in enumerate(self.cases):
            for x1, y1, yaw1 in self.cases[:i]:
                if yaw == yaw1 and math.hypot(x1 - x, y1 - y) <= 1.8:
                    a = math.radians(yaw)
                    self.ribs.append(((x + x1) / 2 - math.sin(a) * .06, (y + y1) / 2 + math.cos(a) * .06, yaw))
                    self.solid |= self.box(*self.ribs[-1], -.17, .17, -.38, .3)
        self.way |= np.hypot(gx - self.ped[0], gy - self.ped[1]) <= .82 + WAY
        self.way |= self.seg((0, -7.5), self.ped, DOOR_WAY) | (np.hypot(gx, gy + 7.5) <= 1.8)
        for x, y, yaw in self.frames:
            fx, fy = math.sin(math.radians(yaw)), -math.cos(math.radians(yaw))
            m = (x + fx * 7, y + fy * 7)
            self.way |= self.seg((x + fx * .7, y + fy * .7), m, WAY) | self.seg(m, self.ped, WAY)
        self.lies = self.floor & ~self.solid               # where a book may lie at all
        self.heaps_on = self.lies & ~self.way & ~self.front

    def box(self, x, y, yaw, x0, x1, y0, y1):
        a = math.radians(yaw)
        dx, dy = self.gx - x, self.gy - y
        lx, ly = dx * math.cos(a) + dy * math.sin(a), -dx * math.sin(a) + dy * math.cos(a)
        return (lx >= x0) & (lx <= x1) & (ly >= y0) & (ly <= y1)

    def seg(self, p, q, w):
        dx, dy = q[0] - p[0], q[1] - p[1]
        t = np.clip(((self.gx - p[0]) * dx + (self.gy - p[1]) * dy) / (dx * dx + dy * dy), 0, 1)
        return np.hypot(self.gx - p[0] - t * dx, self.gy - p[1] - t * dy) <= w / 2


def cell(x, y):
    return int((y - Y0) / C), int((x - X0) / C)


def foot(x, y, yaw, h, w):
    c, s = math.cos(yaw), math.sin(yaw)
    return (x, y, (c, s), (-s, c), h, w)


def spots(f):                                              # a footprint's points, 5 cm apart at most
    n, m = max(2, math.ceil(2 * f[4] / C) + 1), max(2, math.ceil(2 * f[5] / C) + 1)
    for i in range(n):
        a = -f[4] + 2 * f[4] * i / (n - 1)
        for j in range(m):
            b = -f[5] + 2 * f[5] * j / (m - 1)
            yield f[0] + a * f[2][0] + b * f[3][0], f[1] + a * f[2][1] + b * f[3][1]


def on(mask, f, edge_only=False):
    for x, y in spots(f):
        i, j = cell(x, y)
        if not (0 <= i < NY and 0 <= j < NX) or not mask[i, j]:
            return False
    return True


def meet(a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    for ax in (a[2], a[3], b[2], b[3]):
        ra = a[4] * abs(a[2][0] * ax[0] + a[2][1] * ax[1]) + a[5] * abs(a[3][0] * ax[0] + a[3][1] * ax[1])
        rb = b[4] * abs(b[2][0] * ax[0] + b[2][1] * ax[1]) + b[5] * abs(b[3][0] * ax[0] + b[3][1] * ax[1])
        if abs(dx * ax[0] + dy * ax[1]) > ra + rb:
            return False
    return True


def over(f, x, y, k):
    dx, dy = x - f[0], y - f[1]
    return abs(dx * f[2][0] + dy * f[2][1]) <= f[4] * k and abs(dx * f[3][0] + dy * f[3][1]) <= f[5] * k


class Floor:
    """The books laid so far, by place."""
    def __init__(self):
        self.at, self.laid = collections.defaultdict(list), []

    def near(self, x, y):
        a, b = int(x // .5), int(y // .5)
        return [e for i in (-1, 0, 1) for j in (-1, 0, 1) for e in self.at[(a + i, b + j)]]

    def rest(self, f):
        """The height it would rest at, or None: its middle over nothing that holds it."""
        u = [e for e in self.near(f[0], f[1]) if meet(e[0], f)]
        if not u:
            return 0.0
        top = max(e[1] for e in u)
        return top + GAP if any(abs(e[1] - top) < .001 and over(e[0], f[0], f[1], .5) for e in u) else None

    def lay(self, f, z, t, book, kind):
        e = (f, z + t, z, book, kind)
        self.at[(int(f[0] // .5), int(f[1] // .5))].append(e)
        self.laid.append(e)


def fill(room, floor, lim, books, n, rng, kind, tries=140):
    """Up to n of `books` under the height field `lim`: each where the most height is left to fill."""
    ii = np.argwhere(lim > 0)
    done = 0
    k = 0
    while k < len(books) and done < n:
        b = books[k]
        best = None
        for _ in range(tries):
            i, j = ii[rng.randrange(len(ii))]
            x, y = X0 + C * (j + rng.random()), Y0 + C * (i + rng.random())
            f = foot(x, y, rng.uniform(0, 2 * math.pi), b['h'] / 2, .11)
            z = floor.rest(f)
            if z is None:
                continue
            room_left = lim[i, j] - z - b['t']
            if room_left < 0 or (best and room_left <= best[0]) or not on(room.heaps_on, f):
                continue
            best = (room_left, f, z)
        if best:
            floor.lay(best[1], best[2], b['t'], b, kind)
            books.pop(k)
            done += 1
        else:
            k += 1
    return done


def lobes(room, rng, at, r, top):
    """A heap that is no cone: two to four slumped humps run together."""
    lim = np.zeros_like(room.gx)
    for q in range(rng.randint(2, 4)):
        a, d = rng.uniform(0, 2 * math.pi), (0 if q == 0 else rng.uniform(.3, .75) * r)
        rx, ry, h = rng.uniform(.6, .95) * r, rng.uniform(.5, .85) * r, top * (1 if q == 0 else rng.uniform(.4, .85))
        dx, dy = room.gx - at[0] - d * math.cos(a), room.gy - at[1] - d * math.sin(a)
        t = rng.uniform(0, math.pi)
        e = np.hypot((dx * math.cos(t) + dy * math.sin(t)) / rx, (-dx * math.sin(t) + dy * math.cos(t)) / ry)
        lim = np.maximum(lim, np.where(e < 1, np.maximum(.13, h * np.minimum(1, 1.45 * (1 - e) + .1)), 0))
    return np.where(room.heaps_on, lim, 0)


def bank(room, rng, wing):
    """Both sides of a wing's far end: heights wandering along the wall, highest against it."""
    a = math.radians(WD[wing])
    ux, uy = math.cos(a), math.sin(a)
    f = next(f for f in room.frames if (f[0] * ux + (f[1] + (5.85 if wing in ('Baldr', 'Fallen') else 7.5)) * uy) > 6 and
             abs(-f[0] * uy + (f[1] + (5.85 if wing in ('Baldr', 'Fallen') else 7.5)) * ux) < 1.0)
    s, t = -((room.gx - f[0]) * ux + (room.gy - f[1]) * uy), -(room.gx - f[0]) * uy + (room.gy - f[1]) * ux   # back from the frame; across
    lim = np.zeros_like(room.gx)
    for side in (-1, 1):
        ks = [rng.choice((.16, .3, .45, .6, .75)) for _ in range(9)]
        h = np.interp(s, [.45 * k for k in range(9)], ks)
        d = np.clip(1.65 - side * t, 0, 1.2)                 # from the wall
        lim = np.where((side * t > 0) & (s > 0) & (s < 3.9), np.maximum(.13, h * np.clip(1.25 - 1.0 * d, .15, 1)), lim)
    return np.where(room.heaps_on, lim, 0)


def strew(room, floor, books, n, rng, single=False):
    """Singly, in twos and in threes, over everything a book may lie on; thin by the door and before the cases."""
    ii = np.argwhere(room.lies)
    done = 0
    while done < n:
        i, j = ii[rng.randrange(len(ii))]
        x, y = X0 + C * (j + .5), Y0 + C * (i + .5)
        keep = .25 if math.hypot(x, y + 7.5) < 2.2 else .4 if room.front[i, j] else .6 if math.hypot(x - room.ped[0], y - room.ped[1]) < 1.7 else 1
        if rng.random() > keep or any(math.hypot(e[0][0] - x, e[0][1] - y) < .8 for e in floor.laid if e[4] == 'strewn'):
            continue
        for q in range(1 if single else min(n - done, rng.choices((1, 2, 3), (6, 3, 1.5))[0])):
            for _ in range(60):
                b = books[0]
                px, py = (x, y) if q == 0 else (x + rng.uniform(-.38, .38), y + rng.uniform(-.38, .38))
                f = foot(px, py, rng.uniform(0, 2 * math.pi), b['h'] / 2, .11)
                z = floor.rest(f)
                if z is None or (q == 0 and z > 0) or z > .25 or not on(room.lies, f):
                    continue
                floor.lay(f, z, b['t'], books.pop(0), 'strewn')
                done += 1
                break


def build(seed=0):
    room, floor = Room(), Floor()
    rng = random.Random('reaction-mass floor 2026-12-22' + (f' {seed}' if seed else ''))
    vols = json.load(open(os.path.join(ROOT, 'art', 'layouts', 'reaction-mass-volumes.json'), encoding='utf-8'))['volumes']
    books = [dict(id=v['id'], h=v['height_m'], t=v['thickness_mm'] / 1000, part=v['chapter'].split()[0]) for v in vols]
    rng.shuffle(books)
    for wing, n in BANKED.items():
        got = fill(room, floor, bank(room, rng, wing), books, n, rng, wing)
        print(f'  {wing}: {got} of {n} banked')
    hub = [((2.85, -6.1), 1.4, .95), ((-2.75, -6.15), 1.3, .8), ((-2.5, -.65), 1.25, .9), ((2.35, -.75), 1.25, .7), ((-5.9, -3.5), 1.1, .75),
           ((6.0, -3.45), 1.1, .95), ((-5.2, -6.6), 1.05, .55), ((5.35, -6.55), 1.15, .7)]
    lim = np.zeros_like(room.gx)
    for at, r, top in hub:
        lim = np.maximum(lim, lobes(room, rng, at, r * 1.08, top))
    want = len(books) - STREWN
    got = fill(room, floor, lim, books, want, rng, 'hub', 200)
    print(f'  hub: {got} of {want} heaped')
    strew(room, floor, books, len(books), rng)
    print(f'  {thin(room, floor, rng)} books taken off heaps no wider than tall and strewn')
    return room, floor


def narrow(floor):
    """The heaps no wider than they are tall (the house's rule, tests/test_slice.cpp check_mess: books within 40 cm of each other
    are one heap of four or more; its height is its top above the floor plus 3 cm, its width the most between two middles plus
    20 cm; 5 cm kept in hand), each as its books."""
    laid = floor.laid
    grp = list(range(len(laid)))
    def root(i):
        while grp[i] != i:
            grp[i] = grp[grp[i]]
            i = grp[i]
        return i
    for i in range(len(laid)):
        for j in range(i):
            if math.hypot(laid[i][0][0] - laid[j][0][0], laid[i][0][1] - laid[j][0][1]) <= .4:
                grp[root(i)] = root(j)
    heaps = collections.defaultdict(list)
    for i, e in enumerate(laid):
        heaps[root(i)].append(e)
    return [h for h in heaps.values() if len(h) >= 4 and
            max(e[1] for e in h) + .03 >= max(math.hypot(a[0][0] - b[0][0], a[0][1] - b[0][1]) for a in h for b in h) + .15]


def thin(room, floor, rng):
    """Each heap no wider than tall loses its top book, strewn elsewhere, until none is left."""
    moved = 0
    while True:
        tops = [max(h, key=lambda e: e[1]) for h in narrow(floor)]
        if not tops:
            return moved
        for e in tops:
            floor.laid.remove(e)
            floor.at[(int(e[0][0] // .5), int(e[0][1] // .5))].remove(e)
        strew(room, floor, [e[3] for e in tops], len(tops), rng, single=True)
        moved += len(tops)


def faults(room, floor):
    bad = collections.Counter()
    for f, top, z, b, kind in floor.laid:
        if not on(room.floor, f):
            bad['across a wall'] += 1
        elif not on(room.lies, f):
            bad['in a case, a buttress, a frame or the pedestal'] += 1
        elif kind != 'strewn' and not on(room.heaps_on, f):
            bad['a heap on a way or before a case'] += 1
    bad['a heap no wider than it is tall'] += len(narrow(floor))
    if not bad['a heap no wider than it is tall']:
        del bad['a heap no wider than it is tall']
    ids = [e[3]['id'] for e in floor.laid]
    if len(set(ids)) != len(ids) or len(ids) != 909:
        bad[f'{len(set(ids))} books of 909'] += 1
    return dict(bad)


def main():
    room, floor = build()
    bad = faults(room, floor)
    n = collections.Counter(e[4] for e in floor.laid)
    top = {k: max(e[1] for e in floor.laid if e[4] == k) for k in n}
    print('  ' + ', '.join(f'{k} {v} (to {top[k]:.2f} m)' for k, v in n.items()))
    rows = [dict(id=e[3]['id'], x=round(e[0][0], 3), y=round(e[0][1], 3), z=round(e[2], 3),
                 yaw=round(math.degrees(math.atan2(e[0][2][1], e[0][2][0])), 1), at=e[4]) for e in floor.laid]
    with open(OUT, 'w', encoding='utf-8', newline='\n') as out:
        out.write('{"_doc": "GENERATED by tools/rm_floor.py: where each volume lies at New Game. x, y: its middle (layout m); z: its under side; '
                  'yaw: its height\'s direction, degrees from east; at: strewn, hub or the wing whose bank it is in",\n "volumes": [\n')
        out.write(',\n'.join('  ' + json.dumps(r, ensure_ascii=False) for r in sorted(rows, key=lambda r: r['id'])) + '\n ]}\n')
    if '--draw' in sys.argv:
        draw(room, floor, sys.argv[sys.argv.index('--draw') + 1], n, top)
    print('reaction mass floor:', bad or 'no fault')
    return 1 if bad else 0


def draw(room, floor, path, n, top):
    from PIL import Image, ImageDraw, ImageFont
    K, T = 52, 150
    F = lambda s, b=0: ImageFont.truetype('arialbd.ttf' if b else 'arial.ttf', s)
    P = lambda x, y: (20 + (x - X0) * K, T + (8 - y) * K)
    im = Image.new('RGB', (int(31 * K) + 40, int(15.8 * K) + T + 80), '#f7f5ef')
    d = ImageDraw.Draw(im)
    rgb = np.full(room.floor.shape + (3,), (247, 245, 239), np.uint8)
    rgb[room.floor] = (228, 226, 219)
    rgb[(room.way | room.front) & room.floor] = (205, 228, 205)
    rgb[room.solid & room.floor] = (120, 104, 84)
    im.paste(Image.fromarray(rgb[::-1]).resize((int(NX * C * K), int(NY * C * K)), Image.NEAREST), (20, int(T + (8 - (Y0 + NY * C)) * K)))
    e = room.floor & ~(np.roll(room.floor, 1, 0) & np.roll(room.floor, -1, 0) & np.roll(room.floor, 1, 1) & np.roll(room.floor, -1, 1))
    for i, j in np.argwhere(e):
        x, y = P(X0 + j * C, Y0 + i * C)
        d.rectangle((x - 2, y - 3, x + 4, y + 3), fill='#333')
    for f, t, z, b, kind in sorted(floor.laid, key=lambda e: e[2]):
        k = min(1, t / .95)
        d.polygon([P(f[0] + a * f[4] * f[2][0] + c * f[5] * f[3][0], f[1] + a * f[4] * f[2][1] + c * f[5] * f[3][1])
                   for a, c in ((-1, -1), (1, -1), (1, 1), (-1, 1))], fill=(int(70 + 185 * k), int(96 + 90 * k), int(150 - 90 * k)), outline=(40, 40, 50))
    x, y = P(0, -7.5)
    d.rectangle((x - 62, y - 4, x + 62, y + 8), fill='#7a3db8')
    d.text((x, y + 22), 'DOOR', font=F(18, 1), fill='#7a3db8', anchor='mm')
    d.text(P(*room.ped), 'pedestal\n+ note', font=F(14, 1), fill='white', anchor='mm', align='center')
    for w, (x, y) in {'Baldr': (-14.2, -3.4), 'Skadi': (-11.9, 4.7), 'Loki': (3.6, 6.6), 'Mímir': (11.7, 4.7), 'Fallen': (14.1, -3.4)}.items():
        d.text(P(x, y), f'{w.upper()}\n{n[w]} banked,\nto {top[w]:.1f} m', font=F(18, 1), fill='#222', anchor='mm', align='center')
    d.text((20, 10), f'Reaction Mass: where the {len(floor.laid)} bigger books start', font=F(30, 1), fill='#111')
    d.text((20, 50), f'Hub heaps: {n["hub"]} books, to {top["hub"]:.2f} m. Wing banks: {sum(n[w] for w in WD)}. Strewn singly, in twos and threes: {n["strewn"]}. '
           'Today\'s heaps: 0.45 m.', font=F(20), fill='#333')
    d.text((20, 78), 'Green: no heap stands here (ways 1.3 m wide or more, 2.4 m from the door to the pedestal, 0.9 m before every case); only strewn books lie on it.',
           font=F(18), fill='#2a6a2a')
    d.text((20, 102), 'Each shape is a real book at its real size; the lighter, the higher. The chapters are mixed.', font=F(18), fill='#333')
    h = im.size[1]
    d.line((20, h - 28, 20 + 5 * K, h - 28), fill='#111', width=4)
    d.text((28 + 5 * K, h - 40), '5 m', font=F(18, 1), fill='#111')
    im.save(path)


if __name__ == '__main__':
    sys.exit(main())
