#!/usr/bin/env python3
"""THINGS STAND ON WHAT HOLDS THEM, in the authored scene, as they are drawn (the .bmesh files):

1. A book with a slot of its own in a piece of furniture stands wholly on that piece's shelf: each corner of its base has the shelf
   under it, and no face of the piece's back runs through it. (The Register Case's registers hung up to 9 cm over the shelf's edge.)
2. Every lamp, prop and loose thing rests on something, its base neither over empty air nor sunk in what it stands on. (The
   Vestibule's desk lamp hung in the air inside the horseshoe desk.) Things hung on a wall or a hook are listed in HUNG.
   Nor is a loose thing balanced on a thin edge (the seven painted boards stood on theirs).
   A place in PLACES, where something is put down, has a top under it too.
3. A kit piece is drawn with all its parts. (The Still Room's salt crock was its lid alone.)

A small made-up case checks the tests themselves first. Standard library only. Exit 1 naming what is wrong and where."""
import json
import math
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, 'project', 'assets')
SCENE = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'project', 'scenes', 'slice.bscene')

OVER, SUNK = 0.012, 0.035     # m: a base this far over what holds it hovers; this far into it, it is sunk (a rug, a soft bed: less)
CELL = 2.0

# The building itself, and what is drawn elsewhere than it lies (the hands' and shelves' stand-ins, at y -100)
BUILDING = re.compile(r'SM_(Wall|Floor|Ceiling|Bookcase|Gallery|Mezzanine|Railing|Stair|Post|Column|Arch|Alcove|Window|Portal|Door|'
                      r'SnowSill|Backdrop|Trapdoor|CompassFloor|Curtain|StackHood|AshTrench|SaltGroove|FloodWater|RuledLines|Novel)|SK_|^$')
BOOK = re.compile(r'SM_(Book|Vol)_')
# Held by a wall, a hook, a hinge or another piece's frame, not by what is under them
HUNG = re.compile(r'SM_(HangingLamp|LampBracket|PictureHook|PortraitFrame|PegRail|ChartRail|WallHook|Flame_Small|FireFlames\w*|LocusLedge|'
                  r'LocusWindowPanel|ClockFace_\w+|ClockHand_Quill|BookDrop_Plate|BookDrop_HopperLid|ChairDrawer|DateWheel|LetterDial|LockDial|'
                  r'WordWheel_\d|HouseDial|Bell_Drowned|LampRoom_Lens|SmallHerbBundle|SmallOilskinCoat|SmallGarland|KeepsakeShelf|BedsideShelf|'
                  r'FiveSlotShelf|Ladder_Fixed_\w+|ShelfRibbon|GreatLectern_Lid|Globe|MapDrawer|ChairDrawer|PressPlaten|Doc_ForYouIfYouEverEat|'
                  r'Doc_TheSlotPlate|Doc_TheGoodSparesLabel|Screen_Lattice_4m|LodestoneNeedle|CageDoor|FilingsOutline|Bed_\w+|Bedspread_\w+|Plush_Calico)(-\d+)?$')
# Pieces by name: notes pencilled on a wall, a door, a pane or a grate, shown when they are found; a dial's hand
HUNG_NAMES = {'Pencil on the Clock Wall', 'Daylight (the high window)', 'Bannocks on the Girdle', 'Lamp lit (on the glass)',
              'The Eleventh Canvas (pencil)', 'Rail Card (pencil)', 'Wound Key (clock door)', 'Oh. There you are. (pencil)',
              'Orrery Season Hand'}
# Known faults, each to be taken out when it is put right:
KNOWN = set()
# Places that stand by themselves in the scene and need a table under them (the one by the kitchen range hung in the air)
PLACES = {'keepers-quarters.kitchen-table'}
places = {}
bad = []


def fail(what):
    bad.append(what)
    print('  FAIL', what)


class Mesh:
    """A mesh's triangles, filed by where they lie on the floor plan."""
    def __init__(self, tris, bin_=0.1):
        self.tris, self.bin, self.bins = tris, bin_, {}
        pts = [p for t in tris for p in t]
        self.lo = [min(p[k] for p in pts) for k in range(3)]
        self.hi = [max(p[k] for p in pts) for k in range(3)]
        self.bin = max(bin_, (self.hi[0] - self.lo[0]) / 40, (self.hi[2] - self.lo[2]) / 40)
        for i, (a, b, c) in enumerate(tris):
            det = (b[0] - a[0]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[0] - a[0])
            if abs(det) < 1e-10:
                continue
            for u in range(int((min(a[0], b[0], c[0]) - self.lo[0]) / self.bin), int((max(a[0], b[0], c[0]) - self.lo[0]) / self.bin) + 1):
                for w in range(int((min(a[2], b[2], c[2]) - self.lo[2]) / self.bin), int((max(a[2], b[2], c[2]) - self.lo[2]) / self.bin) + 1):
                    self.bins.setdefault((u, w), []).append((a, b, c, det))
        low = sorted({(round(p[0], 3), round(p[2], 3)) for p in pts if p[1] < self.lo[1] + 0.012})
        self.base = low

    def under(self, x, z, top):
        """The height of the highest face at or under `top` at (x, z); None where there is none."""
        best = None
        for a, b, c, det in self.bins.get((math.floor((x - self.lo[0]) / self.bin), math.floor((z - self.lo[2]) / self.bin)), ()):
            u = ((x - a[0]) * (c[2] - a[2]) - (z - a[2]) * (c[0] - a[0])) / det
            v = ((b[0] - a[0]) * (z - a[2]) - (b[2] - a[2]) * (x - a[0])) / det
            if u >= -1e-4 and v >= -1e-4 and u + v <= 1.0001:
                h = a[1] + u * (b[1] - a[1]) + v * (c[1] - a[1])
                if h <= top and (best is None or h > best):
                    best = h
        return best


MESHES = {}


def mesh(name):
    if name not in MESHES:
        MESHES[name] = None
        path = os.path.join(ASSETS, name + '.bmesh')
        if os.path.exists(path):
            d = open(path, 'rb').read()
            _, _, nv, ni, _ = struct.unpack('<4sIIII', d[:20])
            v = [struct.unpack_from('<3f', d, 20 + 32 * i) for i in range(nv)]
            idx = struct.unpack_from('<%dH' % ni, d, 20 + 32 * nv)
            if ni:
                MESHES[name] = Mesh([(v[idx[k]], v[idx[k + 1]], v[idx[k + 2]]) for k in range(0, ni, 3)])
    return MESHES[name]


def qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def turn(q, p):
    x, y, z, w = q
    tx, ty, tz = 2 * (y * p[2] - z * p[1]), 2 * (z * p[0] - x * p[2]), 2 * (x * p[1] - y * p[0])
    return (p[0] + w * tx + y * tz - z * ty, p[1] + w * ty + z * tx - x * tz, p[2] + w * tz + x * ty - y * tx)


class Thing:
    """An object that is drawn: its place, its parts ((mesh, size)), and the room it is in."""
    def __init__(self, name, pos, rot, room):
        self.name, self.pos, self.rot, self.room = name, pos, rot, room
        self.parts, self.item, self.slots, self.off = [], None, [], False

    def yawed(self):
        return abs(self.rot[0]) + abs(self.rot[2]) < 0.01

    def box(self):
        if not hasattr(self, '_box'):
            lo, hi = [1e9] * 3, [-1e9] * 3
            for n, s in self.parts:
                m = mesh(n)
                if not m:
                    continue
                for i in range(8):
                    p = turn(self.rot, [(m.hi if i >> k & 1 else m.lo)[k] * s for k in range(3)])
                    for k in range(3):
                        lo[k], hi[k] = min(lo[k], p[k] + self.pos[k]), max(hi[k], p[k] + self.pos[k])
            self._box = (lo, hi) if hi[0] > -1e8 else None
        return self._box

    def under(self, x, z, top):
        best = None
        back = (-self.rot[0], -self.rot[1], -self.rot[2], self.rot[3])
        for n, s in self.parts:
            m = mesh(n)
            if m:
                q = turn(back, (x - self.pos[0], 0, z - self.pos[2]))
                h = m.under(q[0] / s, q[2] / s, (top - self.pos[1]) / s)
                if h is not None:
                    h = h * s + self.pos[1]
                    best = h if best is None or h > best else best
        return best


def read(path):
    """(the things drawn, {item id: a book's half sizes})"""
    head = re.compile(r'<o name="([^"]*)" pos="(-?\d+) (-?\d+) (-?\d+)" rot="(-?\d+) (-?\d+) (-?\d+) (-?\d+)" scale="(-?\d+)"([^>]*)>')
    things, books, stack = [], {}, []

    def close():
        o = stack.pop()
        if o.parts and not (stack and re.fullmatch(r'~\d+', o.name)):
            things.append(o)
        elif stack and re.fullmatch(r'~\d+', o.name) and o.pos == stack[-1].pos:
            stack[-1].parts += o.parts
        elif o.parts:
            things.append(o)
    for line in open(path, encoding='utf-8'):
        s = line.strip()
        if s.startswith('<o '):
            m = head.match(s)
            pos = [int(m.group(i)) / 1000 for i in (2, 3, 4)]
            q = [int(m.group(i)) / 1000 for i in (5, 6, 7, 8)]
            n = math.sqrt(sum(c * c for c in q)) or 1.0
            q = tuple(c / n for c in q)
            if stack:
                up = stack[-1]
                pos = [a + b for a, b in zip(up.pos, turn(up.rot, pos))]
                q = qmul(up.rot, q)
            o = Thing(m.group(1), [round(c, 4) for c in pos], q, stack[0].name if stack else m.group(1))
            o.off = 'active="0"' in m.group(10) or bool(stack and stack[-1].off)
            stack.append(o)
            if s.endswith('/>'):
                close()
        elif s.startswith('</o>'):
            close()
        elif stack and 'n="MeshRenderer"' in s:
            stack[-1].parts.append((re.search(r' mesh="([^"]*)"', s).group(1), int(re.search(r' vis_scale="(-?\d+)"', s).group(1)) / 1000))
        elif stack and 'n="MMItem"' in s:
            stack[-1].item = re.search(r' item_id="([^"]*)"', s).group(1)
        elif len(stack) > 1 and 'n="Collider"' in s and stack[-1].name == 'body' and stack[-2].name == 'Book':
            books[stack[-2].item] = [int(re.search(rf' half_{a}="(-?\d+)"', s).group(1)) / 1000 for a in 'xyz']
        elif stack and stack[-1].name in PLACES and 'n="MMSlot"' in s:
            places[stack[-1].name] = stack[-1]
        elif len(stack) > 1 and 'n="MMSlot" rule="id:' in s:
            stack[-2].slots.append((stack[-1], re.search(r' rule="id:([^"]*)"', s).group(1)))
    return things, books


def off_shelf(piece, at, rot, half):
    """What is wrong with a book of these half sizes standing at this place in this piece: '' when nothing is."""
    x, y, z = half[0] - 0.003, half[1], half[2] - 0.003
    for dx, dz in ((-x, -z), (x, -z), (-x, z), (x, z)):
        c = turn(rot, (dx, 0, dz))
        h = piece.under(at[0] + c[0], at[2] + c[2], at[1] + 0.02)
        if h is None or at[1] - h > OVER:
            return 'a corner of its base is past the shelf\'s edge'
        if h - at[1] > OVER:
            return 'its base is %.1f cm inside the shelf' % ((h - at[1]) * 100)
    for dx, dz in ((0, -z), (0, z), (0, 0)):
        c = turn(rot, (dx, 0, dz))
        h = piece.under(at[0] + c[0], at[2] + c[2], at[1] + 2 * y - 0.02)
        if h is not None and h - at[1] > OVER:
            return 'the piece runs through it (%.0f cm up)' % ((h - at[1]) * 100)
    return ''


def feet(t):
    """Five points of a thing's base: its middle and its four ends, drawn in a little. (points, its height)"""
    y = t.box()[0][1]
    if t.yawed():
        pts = []
        for n, s in t.parts:
            m = mesh(n)
            if m and t.pos[1] + m.lo[1] * s < y + 0.012:
                pts += [turn(t.rot, (a * s, 0, b * s)) for a, b in m.base]
    else:
        pts = []
        for n, s in t.parts:
            m = mesh(n)
            if m:
                pts += [(p[0], 0, p[2]) for p in (turn(t.rot, [c * s for c in v]) for v in {v for f in m.tris for v in f})
                        if p[1] + t.pos[1] < y + 0.012]
    ends = [min(pts, key=lambda p: (p[0], p[2])), max(pts, key=lambda p: (p[0], p[2])),
            min(pts, key=lambda p: (p[2], -p[0])), max(pts, key=lambda p: (p[2], -p[0]))]
    mid = ((ends[0][0] + ends[1][0]) / 2, 0, (ends[2][2] + ends[3][2]) / 2)
    ends = [(mid[0] + (p[0] - mid[0]) * 0.95, 0, mid[2] + (p[2] - mid[2]) * 0.95) for p in ends]
    return [(t.pos[0] + p[0], t.pos[2] + p[2]) for p in [mid] + ends], y


def rests(t, near):
    """'' when a thing rests on something: its middle or three of its ends are held. Else what is wrong."""
    pts, y = feet(t)
    gaps = []
    for x, z in pts:
        best = None
        for q in near(x, z):
            b = q.box()
            if q is t or not b or b[0][1] > y + SUNK or not (b[0][0] <= x <= b[1][0] and b[0][2] <= z <= b[1][2]):
                continue
            h = q.under(x, z, y + 0.12)
            if h is not None and (best is None or abs(y - h) < abs(y - best)):
                best = h
        gaps.append(None if best is None else y - best)
    held = [g is not None and -SUNK <= g <= OVER for g in gaps]
    if held[0] or sum(held) >= 3:
        return ''
    g = min((g for g in gaps if g is not None), key=abs, default=None)
    if g is None:
        return 'there is nothing under it'
    return f'it hangs {g * 100:.1f} cm over what is under it' if g > 0 else f'it is sunk {-g * 100:.1f} cm into what it stands on' \
        if g < -SUNK else 'most of its base is past the edge of what holds it'


def on_edge(t):
    """How thin a thing is and how high it stands, for a card, a board or a sheet with nothing but balance to keep it up; else None."""
    pts, y, top = [], t.box()[0][1], t.box()[1][1]
    for n, s in t.parts:
        m = mesh(n)
        if m:
            pts += [(p[0], p[2]) for p in (turn(t.rot, [c * s for c in v]) for v in {v for f in m.tris for v in f})]
    if len(pts) < 2:
        return None
    thin = min(max(d) - min(d) for d in ([x * math.cos(a) + z * math.sin(a) for x, z in pts] for a in (math.pi * k / 36 for k in range(36))))
    wide = max(max(d) - min(d) for d in ([x * math.cos(a) + z * math.sin(a) for x, z in pts] for a in (math.pi * k / 36 for k in range(36))))
    return (thin, top - y) if thin < 0.03 and top - y > 2 * thin and top - y > 0.03 and wide > 2 * thin else None


# the tests themselves, on a made-up shelf (0.4 deep, its top at 1 m, a back at z 0.2) and a made-up lamp
def flat(x0, x1, z0, z1, y):
    return [((x0, y, z0), (x1, y, z0), (x1, y, z1)), ((x0, y, z0), (x1, y, z1), (x0, y, z1))]


def made_up():
    MESHES['made-up shelf'] = Mesh(flat(-1, 1, -.2, .2, 1) + flat(-1, 1, .19, .2, 1.8))
    MESHES['made-up lamp'] = Mesh(flat(-.05, .05, -.05, .05, 0))
    shelf = Thing('shelf', [0, 0, 0], (0, 0, 0, 1), '')
    shelf.parts = [('made-up shelf', 1)]
    book, none = (.02, .12, .08), (0, 0, 0, 1)
    for at, want in (((0, 1, -.1), True), ((0, 1, -.18), False), ((0, 1, .13), False), ((.99, 1, 0), False), ((0, 1.05, 0), False)):
        if (off_shelf(shelf, at, none, book) == '') != want:
            fail(f'the made-up shelf: a book at {at} should {"pass" if want else "fail"}')
    for at, want in (((0, 1, 0), True), ((0, 1.02, 0), False), ((0, .9, 0), False), ((1.04, 1, 0), False), ((0, .99, 0), True), ((5, 1, 0), False)):
        lamp = Thing('lamp', list(at), none, '')
        lamp.parts = [('made-up lamp', 1)]
        if (rests(lamp, lambda x, z: [shelf, lamp]) == '') != want:
            fail(f'the made-up lamp: at {at} it should {"pass" if want else "fail"}')


    board = [((-.1, y, -.01), (.1, y, -.01), (.1, y, .01)) for y in (0, .16)] + [((-.1, y, -.01), (.1, y, .01), (-.1, y, .01)) for y in (0, .16)]
    MESHES['made-up board'] = Mesh(board)
    for rot, want in ((none, True), ((math.sqrt(.5), 0, 0, math.sqrt(.5)), False)):
        b = Thing('board', [0, 1, 0], rot, '')
        b.parts = [('made-up board', 1)]
        if bool(on_edge(b)) != want:
            fail(f'the made-up board {"on its edge" if want else "on its back"} is {"not " if want else ""}taken for one balanced on its edge')


made_up()
things, books = read(SCENE)
kit = {k: v['parts'] for k, v in json.load(open(os.path.join(ROOT, 'tools', 'kit_parts.json'), encoding='utf-8')).items()
       if isinstance(v, dict) and len(v.get('parts', ())) > 1}

# 1. the books with slots of their own
seen = 0
for t in things:
    for slot, item in t.slots:
        if item not in books or t.parts[0][0].startswith('SM_LetterRack'):
            continue
        seen += 1
        why = off_shelf(t, slot.pos, slot.rot, books[item])
        if why:
            fail(f'{t.room}, {t.name}, "{slot.name}": {item}: {why}')
if not any(t.parts[0][0] == 'SM_RegisterCase' and t.slots for t in things):
    fail('the scene has no Register Case with slots: the check reads nothing')

# 2. what stands
grid, loose = {}, {}
for t in things:
    if t.off or not t.box() or t.pos[1] < -50:
        continue
    lo, hi = t.box()
    for u in range(math.floor(lo[0] / CELL), math.floor(hi[0] / CELL) + 1):
        for w in range(math.floor(lo[2] / CELL), math.floor(hi[2] / CELL) + 1):
            (loose if BOOK.match(t.parts[0][0]) else grid).setdefault((u, w), []).append(t)
stood, known = 0, set()
for t in things:
    m = t.parts[0][0]
    if (t.off or not m.startswith('SM_') or BUILDING.match(m) or BOOK.match(m) or HUNG.match(m) or t.name in HUNG_NAMES or not t.box()
            or t.pos[1] < -50):
        continue
    stood += 1
    cell = lambda x, z: (math.floor(x / CELL), math.floor(z / CELL))
    why = rests(t, lambda x, z: grid.get(cell(x, z), ()))
    if why:                                                  # (on a heap of books, then?)
        why = rests(t, lambda x, z: grid.get(cell(x, z), []) + loose.get(cell(x, z), []))
    if why and t.item:                                       # (or propped on the edge of one: it was set down by its box, not its shape)
        lo, hi = t.box()
        if any(abs(q.box()[1][1] - lo[1]) < 0.02 and q.box()[0][0] - 0.1 < hi[0] and q.box()[1][0] + 0.1 > lo[0]
               and q.box()[0][2] - 0.1 < hi[2] and q.box()[1][2] + 0.1 > lo[2] for q in loose.get(cell(t.pos[0], t.pos[2]), ())):
            why = ''
    if not why and (edge := on_edge(t)):
        why = f'it stands {edge[1] * 100:.0f} cm high on its edge, {edge[0] * 1000:.0f} mm thin, held up by nothing'
    if why and t.item in KNOWN:
        known.add(t.item)
    elif why:
        fail(f'{t.room}: {t.name} ({t.item or m}) at {t.pos}: {why}')
for k in sorted(KNOWN - known):
    fail(f'{k}: it rests on something now; take it out of KNOWN')
if stood < 1000:
    fail(f'only {stood} things that stand were found: the check reads nothing')

for name in sorted(PLACES):
    p = places.get(name)
    if not p:
        fail(f'{name}: the scene has no such place')
        continue
    x, y, z = p.pos
    tops = [q.under(x, z, y + 0.12) for q in grid.get((math.floor(x / CELL), math.floor(z / CELL)), ())]
    if not any(h is not None and -SUNK <= y - h <= OVER for h in tops):
        fail(f'{p.room}: the place {name} at {p.pos} has nothing under it')

# 3. all its parts
whole = 0
for t in things:
    want = None if re.fullmatch(r'~\d+', t.name) else kit.get(t.parts[0][0])     # (a part drawn again elsewhere: curtains at a second window)
    if want and want[0] == t.parts[0][0] and not t.parts[0][0].startswith('SK_'):
        whole += 1
        missing = [p for p in want if p not in [n for n, _ in t.parts]]
        if missing:
            fail(f'{t.room}: {t.name}: drawn without {", ".join(missing)}')
print(f'things stand: {seen} books in slots of their own, {stood} props and loose things, {whole} pieces of several parts; '
      f'{len(KNOWN)} known faults, {len(bad)} failures')
sys.exit(1 if bad else 0)
