#!/usr/bin/env python3
"""THE ROOM RE-LAYOUT PLANNER (docs/handoffs/room-relayout-2026-12-06.md): the director's themed bookcases, room by room.

the design rulings (2026-12-04/05): every bookcase is one WHOLE themed model with its own shelves; lost wall capacity comes
back as FREESTANDING runs of themed cases out into the open floor (aisles, islands, alcoves; an island is two copies of
a design back to back); no plain bays; each room mixes its own three round-2 designs with its family's round-1 designs,
and a design under 40 slots/m is a FEATURE piece (at most once a room, never repeated along a run); art's dressing hero
pieces keep their floor; walking paths, doors and puzzle fixtures stay clear; nothing is placed with books baked in.

What it does, per room (read-only: it writes a plan, never the scene):

  1. OCCUPANCY from the authored scene (project/scenes/slice.bscene): the ground floor's tiles, and every mesh that
     stands on it (furniture, walls, puzzle fixtures) at 0.25 m, the way art's floor audit
     (art/reviews/dressing-floor-34165985/) reads it. The kit bookcases (SM_Bookcase_Standard / _Oversize) are what is
     being replaced: they are not furniture here, they are the WALL RUNS.
  2. WALL RUNS: the kit cases grouped into runs along one line (one yaw, one back line, one level, bays touching), each
     run re-filled end to end with the room's designs (most of the run's length, mixed; the feature pieces once each,
     mid-run). A case's back stays on the kit's back line; one that would stand in furniture is swapped or left out.
  3. CAPACITY, as tools/author_slice.py's Bays fills cases: a stratum's books, in call order, run through its cases
     one after another, each row packed by real thickness (spine out, 4 mm apart), a form a case has no row for on its
     octavo rows; the oversize books (folio, tablet, scroll) through the oversize cases, the rest on into free cases.
  4. FREESTANDING RUNS where the walls fall short: islands (a run of 1-4 designs, each a back-to-back pair), axis
     aligned, out in the open floor, each with 0.9 m clear before both faces and 0.7 m at its ends, off the doors (2.4 m),
     the ladders' feet (1.25 m), the puzzle fixtures (1.2 m), other furniture (0.5 m) and art's dressing picks; and
     only where, after it, every door still reaches every other and every case face (a 0.35 m keeper on the floor).
     Islands go on until every stratum and every oversize form is placed with --headroom to spare.

Outputs (build/relayout/ by default):
  plan.json      per room: the cases (design, mesh, role wall/island, block-out pos and yaw, engine pos), the kit
                 pieces they replace, capacity by form, the strata's cases, warnings
  capacity.md    per room and form: volumes, slots (nominal), cases, placed / short; the house totals
  <room>.png     the plan from above: floor grey, furniture brown, reserved (doors, dressing) pink, wall-run cases
                 blue, islands green, their face clearances pale

  python tools/relayout.py [--ref origin/claude/art-themed-d155f9 | --dir art/layouts/bookcases] [--room R ...]
                           [--scene project/scenes/slice.bscene] [--writing build/native/generated/writing_data]
                           [--out build/relayout] [--headroom 0.08] [--no-png]

Exit: 0 when every planned room holds all its volumes by form, 1 otherwise.
"""
import argparse
import collections
import json
import math
import os
import re
import struct
import subprocess
import sys
import xml.etree.ElementTree as ET

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import kit_layout          # noqa: E402
import design_layout
import relayout_apply       # noqa: E402

CELL = 0.25
FEATURE_PER_M = 40.0       # design ruling: a design under 40 slots/m is a feature piece
FACE_CLEAR = 0.9           # Bays.blocks_a_face keeps 0.8 m; a little more for the islands
END_CLEAR = 0.7
DOOR_CLEAR = 2.4
LADDER_CLEAR = 1.25
FIXTURE_CLEAR = 1.2
FURN_CLEAR = 0.5
AGENT_R = 0.35
ISLAND_GAP = 0.02          # between the two backs of an island pair
KIT_MESHES = ('SM_Bookcase_Standard', 'SM_Bookcase_Oversize')
OVER_VARIANTS = ('_Oversize', '_Scrolls')
# FOOTPRINTS GAME CORE SEATS BEFORE THE SCENE HAS THEM: (mesh, block-out x y, yaw, width, depth), kept as a fixture
# (FIXTURE_CLEAR round it). The Chapel's shrine: art's SM_ShrineAltar (1.2 x 0.6 m with its step, art fa05f6ad) on the shrine lectern's place.
RESERVE = {'chapel-of-rites': [('SM_ShrineAltar', (-13.0, -11.15), 0.0, 1.2, 0.6)]}
BOOK_MESH = re.compile(r'SM_(Vol|Book)_')    # a loose book (an MMItem like a puzzle's thing, but shelved or strewn)
PROPS = {}             # art's prop sidecars by mesh name (filled in main)
LANDINGS = {'long-stair': {1: '1.00', 2: '1.10', 3: '1.20', 4: '1.30'}}   # rooms_act1.LANDING_DIVISIONS: landing -> division
ROUND2 = {}            # art's round-2 dressing by room: [{mesh, name, r, where (engine x, z) or None}] (filled in main)
ROUND2_TABLE = 'art/layouts/props/HANDOFF_round2.md'
# (the Hearth Hall's huge carved hearth: the room keeps its own great hearth, the fire puzzle's; art 12-06 agrees)
ROUND2_SKIP = {'SM_HearthHallHugeCarvedStoneHearth'}
CLUTTER_JSON = 'art/layouts/props/surface_clutter.json'
CLUTTER = []           # art's 9 shared small pieces: [{mesh, size, mode, hosts: [{room, where}]}] (filled in main)
PROPS_DIR = 'art/layouts/props'
ART_REF = 'origin/claude/art-themed-d155f9'   # art's sidecars (the art-pipeline session's successor)
DRESSING = 'art/reviews/dressing-floor-34165985/dressing_picks.json'
# the puzzle fixtures (the handoff's list, by object name; Room.special names them), kept 1.2 m clear
FIXTURES = ('Reading Chair', 'Hopper', 'The Cage', 'Cage Door', 'Candle Mould', 'Candle Tree', 'Chart Rail',
            'The Cipher Wheel', 'Circulation Desk', 'Coat Stand', 'The Cot', 'Dipping Rack', 'The Coffer', 'Fireplace',
            'Five-Slot Shelf', 'Great Globe', 'Glue Pot', 'The Great Balance', 'Great Lectern', 'The Great Hearth',
            'Ink Rack', 'Letter Rack', 'Plan Chest', 'Portrait of Yusuf al-Warraq', 'Register Case', 'The Glass Case',
            'The Returns Model', 'Seed Press', 'Standing Press', 'Thread Cabinet', 'Strongroom Grille', 'Outer Doorway',
            'Wax Vat', 'The Grinding Bench', 'Toppled Case', 'Landing Case', 'Landing Lamp')
FAMILY = {  # art's rooms by family (dressing_picks.json carries the same; this is the fallback)
    'A': ('vestibule', 'chronicle-stacks', 'long-stair', 'own-timeline-wing', 'catalogue-hall'),
    'B': ('reading-room', 'scriptorium'),
    'C': ('chapel-of-rites',),
    'D': ('bindery', 'chandlery', 'automaton-workshop', 'still-room'),
    'E': ('cellar-archive', 'counting-house', 'tablet-vault', 'lead-stack', 'ash-stack', 'loop-stack',
          'lodestone-stack', 'returns'),
    'F': ('orrery', 'lens-room', 'map-gallery', 'cipher-cabinet'),
    'G': ('memory-theatre', 'little-theatre', 'music-room', 'dream-gallery'),
    'H': ('hearth-hall', 'keepers-quarters', 'flett-shelves', 'keepers-bedroom'),
}
NO_CASES = ('returns', 'keepers-bedroom')   # the Returns' emptiness is the point; the bedroom shelves nothing


def camel(rid):
    return ''.join(w.capitalize() for w in rid.split('-'))


# ------------------------------------------------------------------ the scene: meshes, rooms, doors
_bounds = {}


def glb_bounds(mesh):
    """A mesh's local AABB (engine axes, COL_ nodes skipped) from its GLB, or None."""
    if mesh in _bounds:
        return _bounds[mesh]
    b = None
    for d in ('project/assets/models/tiled', 'project/assets/models'):
        p = os.path.join(ROOT, d, mesh + '.glb')
        if not os.path.exists(p) or os.path.getsize(p) < 1000:      # an LFS pointer: git lfs pull
            continue
        data = open(p, 'rb').read()
        n = struct.unpack_from('<I', data, 12)[0]
        g = json.loads(data[20:20 + n])
        lo, hi = np.full(3, 1e9), np.full(3, -1e9)
        for nd in g.get('nodes', []):
            if 'mesh' not in nd or nd.get('name', '').startswith('COL_'):
                continue
            t = np.array(nd.get('translation', [0, 0, 0]))
            s = np.array(nd.get('scale', [1, 1, 1]))
            for pr in g['meshes'][nd['mesh']]['primitives']:
                a = g['accessors'][pr['attributes']['POSITION']]
                if 'min' in a:
                    lo = np.minimum(lo, np.array(a['min']) * s + t)
                    hi = np.maximum(hi, np.array(a['max']) * s + t)
        if lo[0] < 1e8:
            b = (lo, hi)
        break
    _bounds[mesh] = b
    return b


_tris = {}


def glb_tris(mesh):
    """A mesh's triangles in its Blender frame (x, y, z; Z up, front -Y; the GLB's (x, y, z) is Blender's (x, z, -y)),
    COL_ nodes skipped: an (n, 3, 3) array, or None."""
    if mesh in _tris:
        return _tris[mesh]
    out = None
    for d in ('project/assets/models/tiled', 'project/assets/models'):
        p = os.path.join(ROOT, d, mesh + '.glb')
        if not os.path.exists(p) or os.path.getsize(p) < 1000:
            continue
        data = open(p, 'rb').read()
        n = struct.unpack_from('<I', data, 12)[0]
        g = json.loads(data[20:20 + n])
        b0 = 20 + n + 8                                    # the BIN chunk's data
        def acc(i):
            a = g['accessors'][i]
            bv = g['bufferViews'][a['bufferView']]
            dt = {5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}[a['componentType']]
            k = {'SCALAR': 1, 'VEC3': 3}[a['type']]
            off = b0 + bv.get('byteOffset', 0) + a.get('byteOffset', 0)
            st = bv.get('byteStride') or np.dtype(dt).itemsize * k
            raw = np.frombuffer(data, np.uint8, count=st * (a['count'] - 1) + np.dtype(dt).itemsize * k, offset=off)
            idx = np.arange(a['count'])[:, None] * st + np.arange(np.dtype(dt).itemsize * k)[None, :]
            return raw[idx].copy().view(dt).reshape(a['count'], k)
        tris = []
        for nd in g.get('nodes', []):
            if 'mesh' not in nd or nd.get('name', '').startswith('COL_'):
                continue
            R = qmat(nd['rotation']) if 'rotation' in nd else np.eye(3)
            s, t = np.array(nd.get('scale', [1, 1, 1])), np.array(nd.get('translation', [0, 0, 0]))
            for pr in g['meshes'][nd['mesh']]['primitives']:
                v = acc(pr['attributes']['POSITION']).astype(float) * s @ R.T + t
                ix = acc(pr['indices']).ravel() if 'indices' in pr else np.arange(len(v))
                tris.append(v[ix.reshape(-1, 3)])
        if tris:
            T = np.concatenate(tris)
            out = np.stack([T[..., 0], -T[..., 2], T[..., 1]], axis=-1)
        break
    _tris[mesh] = out
    return out


def top_heights(mesh, pts):
    """The highest surface of a mesh straight down at each (x, y) of pts (its Blender frame): a ray cast down onto
    the host; nan where the ray misses."""
    T = glb_tris(mesh)
    out = np.full(len(pts), np.nan)
    if T is None:
        return out
    a, e1, e2 = T[:, 0, :2], T[:, 1, :2] - T[:, 0, :2], T[:, 2, :2] - T[:, 0, :2]
    den = e1[:, 0] * e2[:, 1] - e1[:, 1] * e2[:, 0]
    ok = np.abs(den) > 1e-12
    a, e1, e2, den, Z = a[ok], e1[ok], e2[ok], den[ok], T[ok][:, :, 2]
    lo, hi = T[ok][:, :, :2].min(1), T[ok][:, :, :2].max(1)
    for k, (x, y) in enumerate(pts):
        m = (lo[:, 0] <= x) & (hi[:, 0] >= x) & (lo[:, 1] <= y) & (hi[:, 1] >= y)
        if not m.any():
            continue
        dx, dy = x - a[m, 0], y - a[m, 1]
        u = (dx * e2[m, 1] - dy * e2[m, 0]) / den[m]
        v = (e1[m, 0] * dy - e1[m, 1] * dx) / den[m]
        inside = (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)
        if inside.any():
            z = Z[m][inside]
            out[k] = float(np.max(z[:, 0] + u[inside] * (z[:, 1] - z[:, 0]) + v[inside] * (z[:, 2] - z[:, 0])))
    return out


def qmat(q):
    x, y, z, w = q
    n = math.sqrt(x * x + y * y + z * z + w * w) or 1
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def read_scene(path, titles):
    """{room id: {'meshes': [(mesh, name, lo, hi, item)], 'cases': [(mesh, name, engine pos, yaw)], 'doors': [pos],
    'named': [(name, lo, hi)]}}: each room's objects are the children of its root (the room's title)."""
    by_title = {t: rid for rid, t in titles.items()}
    out = collections.defaultdict(lambda: {'meshes': [], 'cases': [], 'doors': [], 'named': []})
    root = ET.parse(path).getroot()

    def walk(el, R, t, rid, top_name, in_item):
        for o in el.findall('o'):
            p = np.array([float(v) / 1000 for v in o.get('pos', '0 0 0').split()])
            q = [float(v) / 1000 for v in o.get('rot', '0 0 0 1000').split()]
            R2, t2 = R @ qmat(q), t + R @ p
            name = o.get('name') or ''
            r2 = rid if rid else by_title.get(name)
            comps = {c.get('n'): c for c in o.findall('c')}
            item = in_item or 'MMItem' in comps
            if r2:
                room = out[r2]
                if 'MMDoor' in comps:
                    room['doors'].append(t2.copy())
                mr = comps.get('MeshRenderer')
                if mr is not None and t2[1] > -50:
                    mesh = mr.get('mesh')
                    if mesh in KIT_MESHES and not item:
                        yaw = math.degrees(2 * math.atan2(q[1], q[3]))
                        room['cases'].append((mesh, name, t2.copy(), round(yaw, 3)))
                    else:
                        b = glb_bounds(mesh) if not re.search(r'-\d+$', mesh or '') else None
                        if b is not None:
                            sc = np.array([float(mr.get(k, '1000')) / 1000 for k in ('scale_x', 'scale_y', 'scale_z')])
                            lo, hi = b
                            cs = np.array([[x, y, z] for x in (lo[0], hi[0]) for y in (lo[1], hi[1])
                                           for z in (lo[2], hi[2])]) * sc
                            w = cs @ R2.T + t2
                            room['meshes'].append((mesh, name, w.min(0), w.max(0), item))
                            if not item and any(name.startswith(f) for f in FIXTURES):
                                room['named'].append((name, w.min(0), w.max(0)))
            walk(o, R2, t2, r2, top_name, item)

    walk(root, np.eye(3), np.zeros(3), None, None, False)
    return out


# ------------------------------------------------------------------ a room's grid (block-out plan: x east, y north)
class Grid:
    def __init__(self, x0, y0, w, h):
        self.x0, self.y0, self.w, self.h = x0, y0, w, h
        cx = x0 + (np.arange(w) + 0.5) * CELL
        cy = y0 + (np.arange(h) + 0.5) * CELL
        self.X, self.Y = np.meshgrid(cx, cy)

    def zeros(self):
        return np.zeros((self.h, self.w), bool)

    def rect(self, cx, cy, yaw, lx0, lx1, ly0, ly1, grow=0.0):
        """Cells inside a rectangle given in a frame at (cx, cy) turned by yaw (deg): local x in [lx0, lx1], y in
        [ly0, ly1], grown by `grow` on every side."""
        a = math.radians(yaw)
        ca, sa = math.cos(a), math.sin(a)
        dx, dy = self.X - cx, self.Y - cy
        u = dx * ca + dy * sa          # into the local frame (the inverse turn)
        v = -dx * sa + dy * ca
        return (u >= lx0 - grow) & (u <= lx1 + grow) & (v >= ly0 - grow) & (v <= ly1 + grow)

    def disc(self, cx, cy, r):
        return (self.X - cx) ** 2 + (self.Y - cy) ** 2 <= r * r

    def box(self, bx0, by0, bx1, by1, grow=0.0):
        return (self.X >= bx0 - grow) & (self.X <= bx1 + grow) & (self.Y >= by0 - grow) & (self.Y <= by1 + grow)

    def cell(self, x, y):
        i, j = int((y - self.y0) // CELL), int((x - self.x0) // CELL)
        return (min(max(i, 0), self.h - 1), min(max(j, 0), self.w - 1))


def dilate(mask, r):
    """Cells within r metres of a True cell (a disc structuring element, by shifts)."""
    k = int(math.ceil(r / CELL))
    out = mask.copy()
    h, w = mask.shape
    for di in range(-k, k + 1):
        for dj in range(-k, k + 1):
            if (di * di + dj * dj) * CELL * CELL > r * r + 1e-9 or (di == 0 and dj == 0):
                continue
            src = mask[max(0, -di):h - max(0, di), max(0, -dj):w - max(0, dj)]
            out[max(0, di):h - max(0, -di), max(0, dj):w - max(0, -dj)] |= src
    return out


def flood(free, seeds):
    """The cells of `free` 4-connected to any seed cell."""
    seen = np.zeros_like(free)
    stack = [s for s in seeds if free[s]]
    for s in stack:
        seen[s] = True
    h, w = free.shape
    while stack:
        i, j = stack.pop()
        for a, b in ((i + 1, j), (i - 1, j), (i, j + 1), (i, j - 1)):
            if 0 <= a < h and 0 <= b < w and free[a, b] and not seen[a, b]:
                seen[a, b] = True
                stack.append((a, b))
    return seen


# ------------------------------------------------------------------ the books, as Bays fills them
class Books:
    def __init__(self, writing):
        import author_slice as A          # its tables: thickness, call order, forms
        import rooms_act4
        self.A = A
        A.load_book_tables()
        self.by_room = A.load_books(writing)
        self.closed = rooms_act4.CLOSED

    def shelf_books(self, rid):
        """build()'s shelf_books: a room's home books with a call mark (not the registers, not Wen's threads)."""
        A = self.A
        home = [b for bs in self.by_room.values() for b in bs if b.get('room') == rid]
        return [b for b in home if b.get('call') and (not b.get('forbidden') or rid in self.closed)
                and not b['id'].startswith('register-of-keepers-') and not b['id'].startswith('wens-five-threads-')]

    def split(self, rid):
        """(strata {s: [books in call order]}, oversize [books in call order]) as Bays.room splits them."""
        A = self.A
        books = self.shelf_books(rid)
        over = sorted([b for b in books if A.row_form(b) in ('f', 't', 's')], key=A.call_key)
        strata = collections.defaultdict(list)
        for b in books:
            if A.row_form(b) not in ('f', 't', 's'):
                strata[A.call_parts(b['call'])[0].rstrip('h')].append(b)
        return {s: sorted(v, key=A.call_key) for s, v in sorted(strata.items())}, over

    def pack(self, lay, books):
        """Bays.fill without the scene: the books (in order) that do NOT fit this case. A form with no row goes on the
        octavo rows; each row holds as many as their thickness (+4 mm) allows in its slots' length; scrolls one a slot."""
        A = self.A
        forms = {r['form'] for r in lay['rows']}
        left = []
        def row_for(b):
            # STRICT by what fits: each form on its own rows; a tablet with no tablet row on the octavo rows (it is
            # shorter and shallower); a folio, scroll or quarto with no row of its own is not placed in this case
            f = A.row_form(b)
            return f if f in forms else ('o' if f == 't' and 'o' in forms else None)
        for fk in sorted(forms, key=lambda f: 'qofts'.index(f)):
            these = [b for b in books if row_for(b) == fk]
            k = 0
            for r in [r for r in lay['rows'] if r['form'] == fk]:
                n = len(r['slot_positions'])
                if not n:
                    continue
                if fk == 's':
                    k = min(len(these), k + n)
                    continue
                room, used = n * r['slot_pitch'], 0.0
                while k < len(these) and used + A.book_thickness(these[k]) <= room + 1e-6:
                    used += A.book_thickness(these[k]) + 0.004
                    k += 1
            left += these[k:]
        left += [b for b in books if row_for(b) is None]
        order = {id(b): i for i, b in enumerate(books)}
        return sorted(left, key=lambda b: order[id(b)])


def simulate(books, strata, oversize, std_lays, over_lays):
    """Bays.room's pass over a plan: each stratum through the standard cases in order, as many as it needs; the
    oversize books through the oversize cases, then on into the free standard cases. Returns (used {s: n cases},
    over_used, short {form: n}, free standard cases left)."""
    A = books.A
    i, used, short = 0, {}, collections.Counter()
    for s, bs in strata.items():
        n, left = 0, bs
        while left and i < len(std_lays):
            left = books.pack(std_lays[i], left)
            i += 1
            n += 1
        used[s] = n
        for b in left:
            short[A.row_form(b)] += 1
    left, j = oversize, 0
    while left and j < len(over_lays):
        left = books.pack(over_lays[j], left)
        j += 1
    while left and i < len(std_lays):                   # the overflow, on into free standard cases
        nxt = books.pack(std_lays[i], left)
        if len(nxt) == len(left):
            break
        left = nxt
        i += 1
    for b in left:
        short[A.row_form(b)] += 1
    return used, j, short, len(std_lays) - i


def nominal(lays):
    c = collections.Counter()
    for lay in lays:
        for r in lay['rows']:
            c[r['form']] += len(r['slot_positions'])
    return c


# ------------------------------------------------------------------ designs
class Palette:
    def __init__(self, sidecars, rid, family):
        spec = kit_layout.load_spec()
        self.lays = {}
        for name, sc in sidecars.items():
            lay = design_layout.design_layout(sc, spec)
            # THE CARCASS DEPTH ON THE FLOOR (art, 12-06): the sidecar's `depth` is the whole mesh's bounding box
            # (plinth, cornice, front ornament); the carcass is about its deepest row's front edge plus 0.02 m, until
            # art's post-pass writes `carcass_depth`
            rows_y = [-r['y'] for r in sc.get('rows') or [] if r.get('y') is not None]
            lay['bbox_depth'] = lay['depth']
            # ... and since the import, its colliders at body height, which reach further (relayout_apply.solid_depth)
            lay['depth'] = sc.get('collider_depth') or relayout_apply.solid_depth(lay['mesh']) or sc.get('carcass_depth') or                 (min(lay['depth'], max(rows_y) + 0.02) if rows_y else lay['depth'])
            if not lay['problems']:
                self.lays[name] = lay
        own = [n for n in sorted(self.lays) if re.fullmatch(camel(rid) + r'_\d+', n)]
        fam = [n for n in sorted(self.lays) if re.fullmatch(f'Family_{family}\\d+', n)]
        self.own_landed = bool(own)
        names = own + fam
        def per_m(n):
            return sum(len(r['slot_positions']) for r in self.lays[n]['rows']) / self.lays[n]['width']
        self.feature = [n for n in names if per_m(n) < FEATURE_PER_M]
        self.std = [n for n in names if n not in self.feature]
        # an oversize variant is worth its place by its folio, tablet and scroll rows
        # (art's _Scrolls variants, 12-06: a scroll-cubby band under tablet or octavo rows, stood as oversize cases)
        self.over = [n + v for n in names for v in OVER_VARIANTS if n + v in self.lays]
        self.skipped = sorted(set(n for n in sidecars if re.fullmatch(camel(rid) + r'_\d+(_Oversize|_Scrolls)?', n))
                              - set(self.lays))

    def w(self, n):
        return self.lays[n]['width']

    def d(self, n):
        return self.lays[n]['depth']

    def best_over(self, need):
        """The oversize variant whose f/t/s rows best match what is still needed ({form: n})."""
        def score(n):
            c = nominal([self.lays[n]])
            return sum(min(c.get(f, 0), need.get(f, 0)) for f in 'fts') / self.w(n)
        return max(self.over, key=score) if self.over else None


def fill_run(length, names, widths, rot):
    """Designs to stand side by side in `length` m: start from the palette turned by `rot` and take each in turn that
    still fits, then let a small knapsack top up the rest. Returns the list of names."""
    if not names:
        return []
    order = names[rot % len(names):] + names[:rot % len(names)]
    seq, left = [], length
    k = 0
    while True:
        fit = [n for n in order[k:] + order[:k] if widths[n] <= left + 1e-6]
        if not fit:
            break
        n = fit[0]
        seq.append(n)
        left -= widths[n]
        k = (order.index(n) + 1) % len(order)
        if len(seq) > 60:
            break
    # top up: swap the last one or two for the combination that fills best
    best = (left, seq)
    for drop in (1, 2):
        if len(seq) < drop:
            break
        base, room = seq[:-drop], left + sum(widths[n] for n in seq[-drop:])
        for a in names:
            for b in [None] + names:
                ws = widths[a] + (widths[b] if b else 0)
                if ws <= room + 1e-6 and room - ws < best[0] - 1e-6:
                    best = (room - ws, base + [a] + ([b] if b else []))
    return best[1]


# ------------------------------------------------------------------ one room
class Plan:
    def __init__(self, rid, title, layout, scene_room, palette, books, dressing, ox, warn):
        self.rid, self.title, self.L, self.S, self.P, self.B = rid, title, layout, scene_room, palette, books
        self.ox = ox
        self.warn = warn
        self.landing_short = {}
        self.cases = []          # {design, mesh, role, pos (block-out x, y, z), yaw, run}
        self.replaced = []
        self.dressing = dressing

    # block-out <-> engine
    def to_b(self, e):
        return (self.ox - e[0], e[2], e[1])

    def to_e(self, b):
        return (self.ox - b[0], b[2], b[1])

    def landing_strata(self):
        """THE LONG STAIR'S LANDINGS (Bays.landings, game core 12-06): a landing's cases are grouped by (landing =
        round(z / 3), stratum), each group holding that landing's division of its stratum. So each landing's themed cases
        are dealt to its strata in turn, as many as that stratum's books there need (Books.pack); the rest free."""
        A = self.B.A
        books = [b for b in self.B.shelf_books(self.rid) if A.row_form(b) not in ('f', 't', 's')]
        for L, d in LANDINGS[self.rid].items():
            cases = [c for c in self.cases if not c['oversize'] and int(round(c['pos'][2] / 3.0)) == L]
            k = 0
            for st in ('0', 'I', 'II', 'III', 'IV'):
                left = sorted([b for b in books if A.call_parts(b['call'])[0].rstrip('h') == st and
                               A.call_parts(b['call'])[1] == d], key=A.call_key)
                if not left:
                    continue
                while left and k < len(cases):
                    cases[k]['stratum'] = st
                    left = self.B.pack(self.P.lays[cases[k]['design']], left)
                    k += 1
                if left:
                    self.landing_short[(L, st)] = len(left)
                    self.warn.append(f'landing {L} stratum {st}: {len(left)} books past its {len(cases)} cases')
            for c in cases[k:]:
                c['stratum'] = None

    def place_props2(self):
        """ART'S ROUND-2 DRESSING (art/layouts/props/HANDOFF_round2.md), after the islands the books need: each piece on
        its proposed disc when that is still clear of the cases, their faces, furniture, doors and what is reserved; else
        (and for "your pick") on the most open floor that holds its reserve disc; biggest pieces first, each walk-checked
        (no door or face cut off) and its front turned to the room's middle. Islands placed after keep clear of it."""
        G = self.G
        self.props2 = []
        faces = [self.face_zone(c['design'], c['pos'], c['yaw'], 0.8) for c in self.cases if c['on_floor']]
        mx, my = float(G.X[self.floor].mean()), float(G.Y[self.floor].mean())
        for row in sorted(ROUND2.get(self.rid, []), key=lambda r: -r['r']):
            rad = row['r']
            if row.get('wall'):
                self.place_wall_prop(row, faces)
                continue
            occupied = (self.case_mask | self.face_mask | self.reserved | dilate(self.furn, 0.3) | self.fixture |
                        self.door_zone | ~self.floor | dilate(self.ladder, LADDER_CLEAR))
            cands = []
            if row['where']:
                x, y = self.ox - row['where'][0], row['where'][1]
                if not (G.disc(x, y, rad) & occupied).any():
                    cands.append((x, y))
            free = self.floor & ~dilate(occupied, rad)
            if free.any():
                dist = np.zeros(free.shape)
                m = ~occupied
                k = 0
                while m.any() and k < 60:
                    dist[m] += 1
                    m = m & ~dilate(~m, CELL)
                    k += 1
                sc = np.where(free, dist, -1).ravel()
                for idx in np.argsort(-sc)[:400:25]:
                    if sc[idx] < 0:
                        break
                    i, j = np.unravel_index(idx, free.shape)
                    cands.append((float(G.X[i, j]), float(G.Y[i, j])))
            pt = None
            for x, y in cands:
                body = G.disc(x, y, max(0.3, rad - 0.5))
                ok, _ = self.reach_ok(self.walkable(body), faces)
                if ok:
                    pt = (x, y)
                    break
            if pt is None:
                self.warn.append(f'{row["mesh"]}: no open floor holds its {rad:.2f} m disc with the walks kept: not placed')
                continue
            if row['where'] and pt != cands[0]:
                self.warn.append(f'{row["mesh"]}: its proposed disc is taken by the re-layout: moved')
            d = G.disc(pt[0], pt[1], rad)
            self.reserved |= d
            self.blocked |= d
            self.furn |= G.disc(pt[0], pt[1], max(0.3, rad - 0.5))
            self.furn_nowall |= G.disc(pt[0], pt[1], max(0.3, rad - 0.5))
            yaw = math.degrees(math.atan2(mx - pt[0], -(my - pt[1])))     # its front (local -Y: (sin yaw, -cos yaw)) inward
            self.props2.append({'mesh': row['mesh'], 'name': row['name'], 'pos': [round(pt[0], 3), round(pt[1], 3),
                                round(float(self.y_floor), 3)], 'yaw': round(yaw % 360, 1), 'r': rad})

    def place_wall_prop(self, row, faces):
        """A round-2 WALL piece (its origin the bottom centre of its back face, front -Y): its back to a free stretch of
        wall (floor ends behind it), its footprint and 0.9 m before it clear of cases, faces, furniture, doors and
        reserves; the most open such stretch (nearest art's proposed disc, if any), walk-checked."""
        G = self.G
        W, D = row['w'], row['d']
        occupied = (self.case_mask | self.face_mask | self.reserved | dilate(self.furn_nowall, 0.1) | self.fixture |
                    self.door_zone | dilate(self.ladder, LADDER_CLEAR))
        cands = []
        ii, jj = np.nonzero(self.floor)
        for nx, ny in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            yaw = math.degrees(math.atan2(nx, -ny)) % 360   # front (sin yaw, -cos yaw) = the inward normal
            for i, j in zip(ii, jj):
                x, y = float(G.X[i, j]), float(G.Y[i, j])
                bi, bj = G.cell(x - nx * CELL, y - ny * CELL)
                if self.floor[bi, bj]:
                    continue                                 # no wall right behind this cell
                bx, by = x - nx * CELL / 2, y - ny * CELL / 2    # the wall's face
                body = G.rect(bx, by, yaw, -W / 2, W / 2, -D, 0.0)
                zone = G.rect(bx, by, yaw, -W / 2, W / 2, -D - 0.9, 0.0)
                if (zone & (occupied | ~self.floor)).any() or body.sum() < 2:
                    continue
                d = math.dist((bx, by), (self.ox - row['where'][0], row['where'][1])) if row['where'] else 0.0
                cands.append((d, bx, by, yaw, body))
        cands.sort(key=lambda c: c[0])
        for _, bx, by, yaw, body in cands[:40]:
            ok, _ = self.reach_ok(self.walkable(body), faces)
            if ok:
                self.reserved |= G.rect(bx, by, yaw, -W / 2, W / 2, -D - 0.9, 0.0)
                self.blocked |= G.rect(bx, by, yaw, -W / 2 - 0.3, W / 2 + 0.3, -D - 0.9, 0.0)
                self.furn |= body
                self.furn_nowall |= body
                # ITS BACK TO THE WALL'S FACE (the grid's edge is the wall's middle line: walls are 0.3 m thick)
                nx, ny = round(math.sin(math.radians(yaw))), round(-math.cos(math.radians(yaw)))
                bx, by = self.wall_face(bx, by, nx, ny, W, 0.0, 0.5, holes=False) or (bx, by)
                self.props2.append({'mesh': row['mesh'], 'name': row['name'], 'pos': [round(bx, 3), round(by, 3),
                                    round(float(self.y_floor), 3)], 'yaw': round(yaw, 1), 'r': row['r']})
                return
        self.warn.append(f'{row["mesh"]}: no free stretch of wall {W:.2f} m wide with the walks kept: not placed')

    # ------------------------------------------------------------ art's shared surface clutter (SURFACE_CLUTTER.md)
    def place_clutter(self):
        """ART'S SHARED SURFACE CLUTTER (art/layouts/props/surface_clutter.json), on the round-2 dressing just placed:
          surface: on the host's top, a ray cast down onto its mesh (a flat patch the piece's footprint fits, 0.3-1.5 m
                   up); two on a host three pieces wide;
          hang:    its back (origin: the bottom centre of its back face) to a free stretch of wall near the host (the
                   door, the room's middle), hung from the given height (its top there): no bookcase, door, fixture or
                   other hung piece behind or under it, furniture under it only if lower; on a coat stand, on its pole;
          floor:   against a free stretch of wall near what it goes with (the coat it stands under, the host), or on open
                   floor beside a freestanding host; footprint clear, walk-checked.
        Each turned a little (within 15 degrees, by its name) so repeats do not read as copies. A host the room does
        not have (\"any work table\"): not placed, with a warning."""
        self.clutter = []
        self.hung = self.G.zeros()
        rows = [(c, h) for c in CLUTTER for h in c['hosts'] if h['room'] == self.rid]
        order = {'surface': 0, 'hang': 1, 'floor': 2}          # the boots go under the coat
        for c, h in sorted(rows, key=lambda r: order.get(r[0]['mode'], 3)):
            hosts = re.findall(r'SM_\w+', h['where'])
            placed = [p for p in self.props2 if p['mesh'] in hosts]
            if hosts and not placed:
                self.warn.append(f'{c["mesh"]}: its host {hosts[0]} is not in the room: not placed')
                continue
            if not hosts and c['mode'] == 'surface':
                self.warn.append(f'{c["mesh"]}: "{h["where"]}" names no host this room has: not placed')
                continue
            hz = re.search(r'at ([\d.]+) m', h['where'])
            hz = float(hz.group(1)) if hz else None
            ok = False
            if c['mode'] == 'surface':
                for p in placed:
                    ok = self.clutter_surface(c, p) or ok
            elif c['mode'] == 'hang' and 'hook' in h['where'] and placed:
                ok = self.clutter_on_stand(c, placed[0])
            elif c['mode'] == 'hang':
                ok = self.clutter_wall(c, h, placed[0] if placed else None, hz or 1.7, hang=True)
            else:
                ok = self.clutter_wall(c, h, placed[0] if placed else None, 0.0, hang=False)
            if not ok:
                self.warn.append(f'{c["mesh"]}: no place for it ({h["where"]}): not placed')

    def wall_face(self, bx, by, nx, ny, W, z0, z1, holes=True):
        """The inner face of a plain straight wall behind (bx, by) (block-out; (nx, ny) the inward normal) along the
        piece's whole width, as the point on it: None where there is none, or a window, door or opening is within 0.3 m
        of the piece (z0-z1 m up) or the wall is round."""
        if not hasattr(self, '_walls'):
            self._walls, self._holes = [], []
            for m, n, lo, hi, _ in self.S['meshes']:
                b = (self.ox - hi[0], lo[2], self.ox - lo[0], hi[2], lo[1], hi[1])   # x0, y0, x1, y1, z0, z1
                if re.search(r'Window|Door|Portal|Arch|Opening|Gate', m):
                    self._holes.append(b)
                if m.startswith('SM_Wall_') and 'Round' not in m:
                    self._walls.append((b, bool(re.search(r'Window|Arch|Opening', m))))
        tx, ty = -ny, nx                                       # along the wall
        # each end's and the middle's wall face (the ends may be on two walls). Hung clutter (holes=True): plain walls
        # all along; a round-2 piece (already placed by the grid, holes=False): any straight wall behind any of them
        pts = [(bx - nx * 0.1 + tx * s * W / 2, by - ny * 0.1 + ty * s * W / 2) for s in (-1, 0, 1)]
        fs = []
        for ex, ey in pts:
            f = None
            for b, holed in self._walls:
                if (holed and holes) or (b[2] - b[0] if nx else b[3] - b[1]) > 0.6:  # not straight across this normal
                    continue
                if b[0] - 1e-3 <= ex <= b[2] + 1e-3 and b[1] - 1e-3 <= ey <= b[3] + 1e-3 and b[4] <= z0 + 0.01 and b[5] >= z1:
                    f = (b[2] if nx > 0 else b[0]) if nx else (b[3] if ny > 0 else b[1])
                    break
            fs.append(f)
        if holes and None in fs:
            return None
        fs = [f for f in fs if f is not None]
        if not fs or max(fs) - min(fs) > 0.02:
            return None
        f = max(fs) if (nx or ny) > 0 else min(fs)
        best = (f, by) if nx else (bx, f)
        x0, x1 = sorted((best[0] - tx * (W / 2 + 0.3) - nx * 0.5, best[0] + tx * (W / 2 + 0.3) + nx * 0.3))
        y0, y1 = sorted((best[1] - ty * (W / 2 + 0.3) - ny * 0.5, best[1] + ty * (W / 2 + 0.3) + ny * 0.3))
        for h in (self._holes if holes else []):
            if h[0] < x1 and h[2] > x0 and h[1] < y1 and h[3] > y0 and h[4] < z1 + 0.3 and h[5] > z0 - 0.3:
                return None
        return best

    def _jitter(self, mesh, k):
        import zlib
        return (zlib.crc32(f'{self.rid}:{mesh}:{k}'.encode()) % 31) - 15

    def _put(self, c, x, y, z, yaw, k=0):
        name = re.sub(r'(?<!^)([A-Z])', r' \1', c['mesh'][len('SM_Small'):]).lower()
        p = {'mesh': c['mesh'], 'name': name, 'pos': [round(x, 3), round(y, 3), round(float(z), 3)],
             'yaw': round(yaw % 360, 1), 'r': 0.0}
        self.props2.append(p)
        self.clutter.append(p)
        return p

    def clutter_surface(self, c, host):
        """On a host's flat top: candidates every 4 cm over its top, each the piece's footprint (grown 3 cm) all
        within 2 cm of one height; the one in the widest flat patch first, a second one on a host three pieces wide."""
        T = glb_tris(host['mesh'])
        if T is None:
            return False
        W, D = c['size'][0], c['size'][1]
        lo, hi = T[:, :, :2].reshape(-1, 2).min(0), T[:, :, :2].reshape(-1, 2).max(0)
        xs = np.arange(lo[0] + W / 2, hi[0] - W / 2 + 1e-6, 0.04)
        ys = np.arange(lo[1] + D / 2, hi[1] - D / 2 + 1e-6, 0.04)
        if not len(xs) or not len(ys):
            return False
        su, sv = np.linspace(-W / 2 - 0.03, W / 2 + 0.03, 5), np.linspace(-D / 2 - 0.03, D / 2 + 0.03, 3)
        cand = [(x, y) for x in xs for y in ys]
        samp = np.array([(x + u, y + v) for x, y in cand for u in su for v in sv])
        H = top_heights(host['mesh'], samp).reshape(len(cand), -1)
        good = []
        for (x, y), h in zip(cand, H):
            if np.isnan(h).any() or h.max() - h.min() > 0.02 or not 0.3 <= h.max() <= 1.5:
                continue
            good.append((x, y, float(h.max())))
        if not good:
            return False
        P = np.array([(g[0], g[1]) for g in good])
        nb = [int(((np.abs(P[:, 0] - x) <= W / 2 + 0.05) & (np.abs(P[:, 1] - y) <= D / 2 + 0.05)).sum()) for x, y, _ in good]
        first = max(range(len(good)), key=lambda i: (nb[i], -math.hypot(good[i][0], good[i][1])))
        picks = [good[first]]
        if hi[0] - lo[0] >= 3 * W:
            far = [g for g in good if abs(g[0] - good[first][0]) >= W + 0.15 and abs(g[2] - good[first][2]) < 0.05]
            if far:
                picks.append(max(far, key=lambda g: abs(g[0] - good[first][0])))
        a = math.radians(host['yaw'])
        ca, sa = math.cos(a), math.sin(a)
        for k, (u, v, h) in enumerate(picks):
            self._put(c, host['pos'][0] + u * ca - v * sa, host['pos'][1] + u * sa + v * ca, host['pos'][2] + h,
                      host['yaw'] + self._jitter(c['mesh'], k), k)
        return True

    def clutter_on_stand(self, c, host):
        """On a coat stand's pole: its back to the pole, hung from 0.15 m under the stand's top."""
        T = glb_tris(host['mesh'])
        top = float(T[:, :, 2].max()) if T is not None else PROPS.get(host['mesh'], {}).get('height', 1.9)
        fx, fy = math.sin(math.radians(host['yaw'])), -math.cos(math.radians(host['yaw']))
        self._put(c, host['pos'][0] + fx * 0.06, host['pos'][1] + fy * 0.06,
                  host['pos'][2] + max(0.05, top - 0.15 - c['size'][2]), host['yaw'])
        return True

    def clutter_wall(self, c, h, host, hz, hang):
        """Against a free stretch of wall, nearest the host (or the coat it goes under, or a door, or the room's
        middle). Hung: nothing behind or under it but lower furniture; on the floor: its footprint and 0.4 m before it
        clear, walk-checked."""
        G = self.G
        W, D, Hh = c['size']
        if host is not None:
            target = host['pos'][:2]
        elif 'under the coat' in h['where'] and any(p['mesh'] == 'SM_SmallOilskinCoat' for p in self.clutter):
            target = next(p for p in self.clutter if p['mesh'] == 'SM_SmallOilskinCoat')['pos'][:2]
        elif 'door' in h['where'] and self.doors:
            mx, my = float(G.X[self.floor].mean()), float(G.Y[self.floor].mean())
            target = min(self.doors, key=lambda d: math.dist(d[:2], (mx, my)))[:2]
        else:
            target = (float(G.X[self.floor].mean()), float(G.Y[self.floor].mean()))
        bottom = hz - Hh if hang else 0.0
        if hang:
            low = G.zeros()
            for p in self.props2:
                if p in self.clutter or p['mesh'] not in PROPS:
                    continue
                if PROPS[p['mesh']].get('height', 9) < bottom + 0.02:
                    fp = PROPS[p['mesh']].get('footprint') or [-0.5, 0.5, -0.5, 0.5]
                    low |= G.rect(p['pos'][0], p['pos'][1], p['yaw'], fp[0], fp[1], fp[2], fp[3], 0.3)
            occupied = (self.case_mask | self.door_zone | self.fixture | dilate(self.ladder, LADDER_CLEAR) | self.hung |
                        (self.furn_nowall & ~low))
            front = 0.0
        else:
            occupied = (self.case_mask | self.face_mask | self.reserved | dilate(self.furn_nowall, 0.1) | self.fixture |
                        self.door_zone | dilate(self.ladder, LADDER_CLEAR))
            front = 0.4
        faces = [self.face_zone(q['design'], q['pos'], q['yaw'], 0.8) for q in self.cases if q['on_floor']]
        cands = []
        ii, jj = np.nonzero(self.floor)
        for nx, ny in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            yaw = math.degrees(math.atan2(nx, -ny)) % 360
            for i, j in zip(ii, jj):
                x, y = float(G.X[i, j]), float(G.Y[i, j])
                bi, bj = G.cell(x - nx * CELL, y - ny * CELL)
                if self.floor[bi, bj]:
                    continue
                bx, by = x - nx * CELL / 2, y - ny * CELL / 2
                body = G.rect(bx, by, yaw, -W / 2, W / 2, -max(D, CELL), 0.0)
                zone = G.rect(bx, by, yaw, -W / 2, W / 2, -D - front, 0.0)
                if (zone & (occupied | ~self.floor)).any() or body.sum() < 1:
                    continue
                face = self.wall_face(bx, by, nx, ny, W, bottom, bottom + Hh)
                if face is None:
                    continue
                bx, by = face
                cands.append((math.dist((bx, by), target), bx, by, yaw, body))
        cands.sort(key=lambda q: q[0])
        for _, bx, by, yaw, body in cands[:40]:
            if not hang:
                ok, _ = self.reach_ok(self.walkable(body), faces)
                if not ok:
                    continue
                self.furn |= body
                self.furn_nowall |= body
                self.reserved |= G.rect(bx, by, yaw, -W / 2, W / 2, -D - front, 0.0)
                self.blocked |= G.rect(bx, by, yaw, -W / 2, W / 2, -D - front, 0.0)
            else:
                self.hung |= G.rect(bx, by, yaw, -W / 2 - 0.15, W / 2 + 0.15, -max(D, CELL), 0.0)
            self._put(c, bx, by, float(self.y_floor) + bottom, yaw + (0 if hang else self._jitter(c['mesh'], 0)))
            return True
        return False

    def note_of(self, c):
        """A kit case's block-out note, if it is a puzzle's (not art's dressing): matched by mesh and place."""
        for p in self.L.get('pieces', []):
            if p['mesh'] == c['mesh'] and math.dist(p['pos'][:2], c['pos'][:2]) < 0.05 and abs(p['pos'][2] - c['pos'][2]) < 0.3:
                n = p.get('note') or ''
                return n if n and 'dressing' not in n else None
        return None

    def footprint(self, design, pos, yaw, grow=0.0):
        lay = self.P.lays[design]
        W, D = lay['width'], lay['depth']
        return self.G.rect(pos[0], pos[1], yaw, -W / 2, W / 2, -D, 0.0, grow)

    def face_zone(self, design, pos, yaw, clear=FACE_CLEAR):
        lay = self.P.lays[design]
        W, D = lay['width'], lay['depth']
        return self.G.rect(pos[0], pos[1], yaw, -W / 2 - 0.3, W / 2 + 0.3, -D - clear, -D)

    def build_grid(self):
        S = self.S
        boxes = [(m, n, lo, hi, it) for m, n, lo, hi, it in S['meshes']]
        floors = [b for b in boxes if b[0].startswith(('SM_Floor_', 'SM_CompassFloor'))]
        area = collections.Counter()
        for b in floors:
            area[round(float(b[3][1]), 1)] += (b[3][0] - b[2][0]) * (b[3][2] - b[2][2])
        self.y_floor = max(area, key=area.get) if area else 0.0
        floors = [b for b in floors if abs(round(float(b[3][1]), 1) - self.y_floor) < 0.15]
        xs = [self.to_b(lo)[0] for _, _, lo, hi, _ in floors] + [self.to_b(hi)[0] for _, _, lo, hi, _ in floors]
        ys = [lo[2] for _, _, lo, hi, _ in floors] + [hi[2] for _, _, lo, hi, _ in floors]
        if not xs:
            raise RuntimeError('no floor tiles')
        x0, x1, y0, y1 = min(xs) - 0.5, max(xs) + 0.5, min(ys) - 0.5, max(ys) + 0.5
        G = self.G = Grid(x0, y0, int(math.ceil((x1 - x0) / CELL)), int(math.ceil((y1 - y0) / CELL)))
        self.floor = G.zeros()
        for _, _, lo, hi, _ in floors:
            bx = sorted((self.to_b(lo)[0], self.to_b(hi)[0]))
            self.floor |= G.box(bx[0], lo[2], bx[1], hi[2], grow=-0.01)
        self.furn = G.zeros()
        self.fixture = G.zeros()
        self.ladder = G.zeros()
        yf = self.y_floor
        # A KIT CASE THAT HOLDS A PUZZLE'S THING stays as it is (game core seats it on the kit's shelves: the Keepers'
        # Study's lamp-room key on Bay 0's third shelf), a fixture the islands keep clear of; a puzzle's thing on the
        # floor (Flett's chair) is furniture
        self.kept = []
        things = [(name, (lo + hi) / 2) for mesh, name, lo, hi, item in boxes if item and not BOOK_MESH.match(mesh or '')]
        for c in list(self.S['cases']):
            mesh, name, epos, yaw = c
            (cx, cy, cz), (hx, hy, hz) = CARCASS[mesh]
            t = math.radians(yaw)
            ax, dp = (math.cos(t), -math.sin(t)), (math.sin(t), math.cos(t))
            for tn, m in things:
                dx, dz = m[0] - epos[0], m[2] - epos[2]
                u, v = dx * ax[0] + dz * ax[1] - cx, dx * dp[0] + dz * dp[1] - cz
                if abs(u) <= hx and abs(v) <= hz + 0.05 and epos[1] <= m[1] <= epos[1] + 2 * hy + 0.1:
                    self.kept.append(c)
                    self.warn.append(f'{name} kept as the kit case (it holds {tn})')
                    break
        if self.kept:
            self.S = dict(self.S, cases=[c for c in self.S['cases'] if not any(c is k for k in self.kept)])
            for mesh, name, epos, yaw in self.kept:
                b = self.to_b(epos)
                (cx, _, cz), (hx, _, hz) = CARCASS[mesh]
                self.fixture |= G.rect(b[0], b[1], yaw, -hx, hx, -2 * hz, 0.0)
        self.things = G.zeros()
        self.furn_nowall = G.zeros()                       # a puzzle's thing on the floor: no case within a cell of it
        for mesh, name, lo, hi, item in boxes:
            if item and BOOK_MESH.match(mesh or ''):
                continue
            if item and hi[1] >= yf + 0.3 and lo[1] <= yf + 2.0:
                bx = sorted((self.to_b(lo)[0], self.to_b(hi)[0]))
                self.things |= G.box(bx[0], lo[2], bx[1], hi[2], grow=0.2)    # (cells are 0.25 m)
            if mesh.startswith(('SM_Floor_', 'SM_CompassFloor', 'SM_Ceiling')):
                continue
            if hi[1] < yf + 0.3 or lo[1] > yf + 2.0:
                continue
            bx = sorted((self.to_b(lo)[0], self.to_b(hi)[0]))
            m = G.box(bx[0], lo[2], bx[1], hi[2])
            self.furn |= m
            if not mesh.startswith(('SM_Wall', 'SM_Arch', 'SM_Post', 'SM_Column')):
                self.furn_nowall |= m          # (what a wall piece's stretch must be clear of: not the wall itself)
            if 'Ladder' in mesh:
                self.ladder |= m
        for name, lo, hi in S['named']:
            bx = sorted((self.to_b(lo)[0], self.to_b(hi)[0]))
            if hi[1] >= yf - 0.2 and lo[1] <= yf + 2.5:
                self.fixture |= G.box(bx[0], lo[2], bx[1], hi[2])
        for mesh, (x, y), yaw, w, d in RESERVE.get(self.rid, []):     # a piece game core seats that the scene lacks yet
            self.fixture |= G.rect(x, y, yaw, -w / 2, w / 2, -d, d)
        self.doors = [self.to_b(d) for d in S['doors'] if abs(d[1] - yf) < 1.0]
        self.door_zone = G.zeros()
        for d in self.doors:
            self.door_zone |= G.disc(d[0], d[1], DOOR_CLEAR)
        self.reserved = G.zeros()
        self.picks = []
        for pk in (self.dressing or {}).get('picks', []):
            where = pk.get('where') or ''
            pts = [(float(a), float(b)) for a, b in re.findall(r'(-?\d+\.?\d*)\s*,\s*(-?\d+\.?\d*)', where)]
            if not pts or not where.startswith('disc'):
                continue
            size = pk.get('size') or [1, 1]
            r = max(size[0], size[1]) / 2 + 0.5
            # art's modelled props (art/layouts/props/<mesh>_N.json) carry their own reserve: half the footprint's
            # diagonal + 0.5 m; the widest variant's, so either may stand there
            real = [v['disc_radius'] for k, v in PROPS.items()
                    if re.fullmatch(re.escape(pk.get('mesh') or '?') + r'_\d+', k) and v.get('disc_radius')]
            if real:
                r = max(real)
            bpts = [(self.ox - ex, ez) for ex, ez in pts]
            if ' to ' in where and len(bpts) == 2:             # a runner: the line between its two discs
                (ax, ay), (bx, by) = bpts
                n = max(2, int(math.hypot(bx - ax, by - ay) / 0.5))
                bpts = [(ax + (bx - ax) * t / n, ay + (by - ay) * t / n) for t in range(n + 1)]
                r = min(size[0], size[1]) / 2 + 0.6
            for x, y in bpts:
                self.reserved |= G.disc(x, y, r)
            self.picks.append((pk.get('name'), bpts, r))
        # what an island may not stand on, or in front of
        self.blocked = (~self.floor) | dilate(self.furn, FURN_CLEAR) | dilate(self.fixture, FIXTURE_CLEAR) | \
            dilate(self.ladder, LADDER_CLEAR) | self.door_zone | self.reserved

    # ---------------------------------------------------------- wall runs
    def wall_runs(self):
        """The kit cases as runs: one yaw, one back line, one level, bays touching (within 0.2 m)."""
        bays = []
        for mesh, name, epos, yaw in self.S['cases']:
            b = self.to_b(epos)
            (cx, _, cz), (hx, _, hz) = CARCASS[mesh]
            a = math.radians(yaw)
            axis, front = (math.cos(a), math.sin(a)), (math.sin(a), -math.cos(a))
            bays.append({'mesh': mesh, 'name': name, 'pos': b, 'yaw': yaw, 'w': 2 * hx,
                         'along': b[0] * axis[0] + b[1] * axis[1], 'line': b[0] * front[0] + b[1] * front[1]})
        groups = collections.defaultdict(list)
        for c in bays:
            groups[(round(c['yaw'] % 360) % 360, round(c['pos'][2], 1), round(c['line'] * 4) / 4)].append(c)
        runs = []
        for key, cs in sorted(groups.items()):
            cs.sort(key=lambda c: c['along'])
            cur = [cs[0]]
            for c in cs[1:]:
                p = cur[-1]
                if c['along'] - c['w'] / 2 - (p['along'] + p['w'] / 2) > 0.2:
                    runs.append(cur)
                    cur = [c]
                else:
                    cur.append(c)
            runs.append(cur)
        # each run may grow into free floor at its ends (a lone 1 m kit bay in a stack row, a short run between
        # piers): up to 0.6 m an end, half the gap to the next run on its line, and only over floor with nothing on it
        line_of = collections.defaultdict(list)
        for r in runs:
            line_of[(round(r[0]['yaw'] % 360) % 360, round(r[0]['pos'][2], 1), round(r[0]['line'] * 4) / 4)].append(r)
        near_door = self.G.zeros()
        for d in self.doors:
            near_door |= self.G.disc(d[0], d[1], 1.2)
        solid = self.furn | self.fixture | near_door | ~self.floor
        for key, rs in line_of.items():
            spans = sorted((r[0]['along'] - r[0]['w'] / 2, r[-1]['along'] + r[-1]['w'] / 2, id(r)) for r in rs)
            for k, r in enumerate(sorted(rs, key=lambda r: r[0]['along'])):
                lo, hi, _ = spans[k]
                gap_lo = lo - spans[k - 1][1] if k else 9.0
                gap_hi = spans[k + 1][0] - hi if k + 1 < len(spans) else 9.0
                ext = []
                for end, gap in ((-1, gap_lo), (1, gap_hi)):
                    got = 0.0
                    on_floor = abs(r[0]['pos'][2] - self.y_floor) < 0.5
                    if not on_floor:                  # (a gallery's floor is not read here: no growing up there ...)
                        # (... but a landing's run grows into the open wall between it and the next run on its line, the
                        # Long Stair's, so each landing holds its division: half the gap, less 0.1 m, at most 0.6 m)
                        if self.rid in LANDINGS and gap < 9.0:
                            got = min(0.6, (gap - 0.2) / 2)
                        ext.append(max(0.0, got))
                        continue
                    mine = self.G.zeros()
                    for c in r:
                        (_, _, _), (hx, _, hz) = CARCASS[c['mesh']]
                        mine |= self.G.rect(c['pos'][0], c['pos'][1], c['yaw'], -hx, hx, -2 * hz, 0.0)
                    for e in (0.6, 0.4, 0.2):
                        if e > (gap - 0.2) / 2:
                            continue
                        if on_floor:
                            c = r[0] if end < 0 else r[-1]
                            a0 = (-c['w'] / 2 - e, -c['w'] / 2) if end < 0 else (c['w'] / 2, c['w'] / 2 + e)
                            probe = self.G.rect(c['pos'][0], c['pos'][1], c['yaw'], a0[0], a0[1], -0.6, 0.0)
                            if (probe & (solid | self._kit_mask()) & ~mine).sum() > 1:
                                continue
                        got = e
                        break
                    ext.append(got)
                r[0]['ext'] = tuple(ext)
        return runs

    def place_walls(self):
        P = self.P
        widths = {n: P.w(n) for n in P.lays}
        runs = self.wall_runs()
        self.case_mask = self.G.zeros()        # every new case's footprint (on the ground floor)
        self.face_mask = self.G.zeros()        # and the clear zone before each face
        # A FREESTANDING KIT STACK (no wall behind it: the Chronicle Stacks' rows, the Ash Stack's) is not swapped case for
        # case: the themed designs are 0.65-1.1 m deep against the kit's 0.39, and its aisles would close. Its cases go,
        # and its floor (self.stack_mask) is re-laid as islands with full clearance
        self.stack_mask = self.G.zeros()
        backed = []
        for run in runs:
            on_floor = abs(run[0]['pos'][2] - self.y_floor) < 0.5
            behind = self.G.zeros()
            for c in run:
                (_, _, _), (hx, _, hz) = CARCASS[c['mesh']]
                behind |= self.G.rect(c['pos'][0], c['pos'][1], c['yaw'], -hx, hx, 0.05, 0.45)
            wall = (behind & (self.furn | ~self.floor) & ~self._kit_mask()).sum() >= 0.4 * max(1, behind.sum())
            # A FREESTANDING RUN THAT HOLDS A PUZZLE'S CASE (its block-out note: the Catalogue Hall's ring pulled toward
            # the centre, the wing's class bays, the Memory Theatre's pit pair) stays the kit's, a fixture the islands keep
            # clear of; a noted case in a backed run is swapped and its note goes to the themed case on its place
            # (relayout_apply.apply)
            notes = [self.note_of(c) for c in run]
            if on_floor and not wall and any(notes):
                m = self.G.zeros()
                for c in run:
                    (_, _, _), (hx, _, hz) = CARCASS[c['mesh']]
                    m |= self.G.rect(c['pos'][0], c['pos'][1], c['yaw'], -hx, hx, -2 * hz, 0.0)
                self.fixture |= m
                self.blocked |= dilate(m, FIXTURE_CLEAR)
                self.warn.append(f'a freestanding run of {len(run)} kit cases kept ("{next(n for n in notes if n)}")')
                continue
            if on_floor and not wall:
                for c in run:
                    (_, _, _), (hx, _, hz) = CARCASS[c['mesh']]
                    self.stack_mask |= self.G.rect(c['pos'][0], c['pos'][1], c['yaw'], -hx, hx, -2 * hz, 0.0)
                self.replaced += [{'mesh': c['mesh'], 'name': c['name'], 'pos': [round(float(v), 3) for v in c['pos']],
                                   'yaw': float(c['yaw']), 'as': 'stack'} for c in run]
                self.stack_yaws = getattr(self, 'stack_yaws', collections.Counter())
                self.stack_yaws[round(run[0]['yaw'] % 180)] += len(run)
            else:
                backed.append(run)
        runs = backed
        self.n_over_kit = sum(1 for r in runs for c in r if c['mesh'] == 'SM_Bookcase_Oversize')
        features = list(P.feature)
        runs.sort(key=lambda r: -sum(c['w'] for c in r))
        over_need = collections.Counter(self.B.A.row_form(b) for b in self.oversize)
        for k, run in enumerate(runs):
            a = math.radians(run[0]['yaw'])
            axis = (math.cos(a), math.sin(a))
            ext = run[0].get('ext', (0.0, 0.0))
            start = run[0]['along'] - run[0]['w'] / 2 - ext[0]
            end = run[-1]['along'] + run[-1]['w'] / 2 + ext[1]
            length = end - start
            line_pt = run[0]['pos']
            off = line_pt[0] * axis[0] + line_pt[1] * axis[1]
            base = (line_pt[0] - axis[0] * off, line_pt[1] - axis[1] * off)   # the line's point at along 0
            z = run[0]['pos'][2]
            # the oversize cases this run had keep an oversize design (at the run's start), while oversize is needed
            seq = []
            for c in run:
                if c['mesh'] == 'SM_Bookcase_Oversize' and sum(over_need.values()) > 0 and P.over:
                    n = P.best_over(over_need)
                    seq.append(n)
                    for f, v in nominal([P.lays[n]]).items():
                        if f in over_need:
                            over_need[f] = max(0, over_need[f] - v)
            rest = length - sum(widths[n] for n in seq)
            feat = []
            if features and rest > 4.0:
                f = features.pop(0)
                if widths[f] <= rest:
                    feat = [f]
                    rest -= widths[f]
            names = P.std
            if self.rid in LANDINGS and abs(z - self.y_floor) > 0.5:
                # (a landing's run holds that landing's whole division: its densest designs, by slots a metre)
                dens = {n: sum(len(r['slot_positions']) for r in P.lays[n]['rows']) / P.w(n) for n in P.std}
                names = sorted(P.std, key=lambda n: -dens[n])[:2]
            body = fill_run(rest, names, widths, k)
            mid = len(body) // 2
            seq = seq + body[:mid] + feat + body[mid:]
            used = sum(widths[n] for n in seq)
            t = start + (length - used) / 2
            for n in seq:
                along = t + widths[n] / 2
                pos = (base[0] + axis[0] * along, base[1] + axis[1] * along, z)
                self.add_case(n, pos, run[0]['yaw'], 'wall', f'wall{k}')
                t += widths[n]
            self.replaced += [{'mesh': c['mesh'], 'name': c['name'], 'pos': [round(float(v), 3) for v in c['pos']],
                               'yaw': float(c['yaw'])} for c in run]
        self.runs = runs

    def add_case(self, design, pos, yaw, role, run):
        on_floor = bool(abs(pos[2] - self.y_floor) < 0.5)
        fp = self.footprint(design, pos, yaw)
        if on_floor:
            hit = fp & (self.furn | self.fixture) & ~dilate(self._kit_mask(), 0.01)
            if (hit.sum() > 2 or (fp & self.things).any()) and role == 'wall':
                # stands in furniture: the shallowest design of this width or less that does not
                W = self.P.w(design)
                for alt in sorted([n for n in self.P.std if self.P.w(n) <= W + 1e-6], key=self.P.d):
                    fa = self.footprint(alt, pos, yaw)
                    if not (fa & (self.furn | self.fixture)).sum() > 2 and not (fa & self.things).any():
                        self.warn.append(f'{run}: {design} at {fmt(pos)} meets furniture; {alt} instead')
                        design = alt
                        fp = self.footprint(alt, pos, yaw)
                        break
                else:
                    self.warn.append(f'{run}: {design} at {fmt(pos)} meets furniture: left out')
                    return False
            if role == 'wall':
                # NOT INTO ANOTHER CASE, NOR BEFORE ITS FACE, NOR WITH ANOTHER IN FRONT OF THIS ONE (a corner of two runs,
                # a pier between): the shallowest design that keeps clear, else none
                def clash(n):
                    f = self.footprint(n, pos, yaw)
                    return ((f & dilate(self.case_mask, 0.01)).sum() > 1 or (f & self.face_mask).sum() > 1 or
                            (self.face_zone(n, pos, yaw, 0.8) & self.case_mask).sum() > 1 or
                            (f & (self.furn | self.fixture) & ~dilate(self._kit_mask(), 0.01)).sum() > 2 or
                            (f & self.things).any())
                if clash(design):
                    W = self.P.w(design)
                    alts = [n for n in sorted(self.P.std, key=self.P.d) if self.P.w(n) <= W + 1e-6 and not clash(n)]
                    if not alts:
                        self.warn.append(f'{run}: {design} at {fmt(pos)} clashes with a case or its face: left out')
                        return False
                    self.warn.append(f'{run}: {design} at {fmt(pos)} clashes; {alts[0]} instead')
                    design = alts[0]
                    fp = self.footprint(design, pos, yaw)
            self.case_mask |= fp
            self.face_mask |= self.face_zone(design, pos, yaw, 0.8)
        self.cases.append({'design': design, 'mesh': self.P.lays[design]['mesh'], 'role': role, 'run': run,
                           'pos': [round(float(v), 4) for v in pos], 'yaw': round(float(yaw), 3),
                           'engine': [round(float(v), 4) for v in self.to_e(pos)],
                           'oversize': design.endswith(OVER_VARIANTS), 'on_floor': on_floor})
        return True

    def _kit_mask(self):
        if not hasattr(self, '_km'):
            m = self.G.zeros()
            for mesh, name, epos, yaw in self.S['cases']:
                b = self.to_b(epos)
                (cx, _, cz), (hx, _, hz) = CARCASS[mesh]
                m |= self.G.rect(b[0], b[1], yaw, -hx, hx, -2 * hz, 0.0)
            self._km = m
        return self._km

    # ---------------------------------------------------------- capacity
    def lays(self):
        std = [self.P.lays[c['design']] for c in self.cases if not c['oversize']]
        over = [self.P.lays[c['design']] for c in self.cases if c['oversize']]
        return std, over

    def check(self):
        std, over = self.lays()
        return simulate(self.B, self.strata, self.oversize, std, over)

    # ---------------------------------------------------------- islands
    def walkable(self, extra_cases=None, extra_face=None):
        solid = self.furn | self.fixture | self.case_mask | (~self.floor)
        if extra_cases is not None:
            solid = solid | extra_cases
        return ~dilate(solid, AGENT_R)

    def door_seeds(self, walk):
        seeds = []
        for d in self.doors:
            i, j = self.G.cell(d[0], d[1])
            # the nearest walkable cell to the door end (it stands in the wall's line)
            near = np.argwhere(walk & self.G.disc(d[0], d[1], 1.6))
            seeds.append(tuple(near[np.argmin((near[:, 0] - i) ** 2 + (near[:, 1] - j) ** 2)]) if len(near) else None)
        return seeds

    def reach_state(self, walk, faces):
        """Which doors each door reaches, and which faces any door reaches."""
        seeds = self.door_seeds(walk)
        doors, any_reach = [], np.zeros_like(walk)
        for s in seeds:
            if s is None:
                doors.append(frozenset())
                continue
            r = flood(walk, [s])
            any_reach |= r
            doors.append(frozenset(k for k, t in enumerate(seeds) if t is not None and r[t]))
        return doors, [bool((fz & any_reach).any()) for fz in faces]

    def reach_ok(self, walk, faces):
        """Nothing the room could reach before is cut off: every door still reaches the doors it reached, every face
        reached before (the first len(self.base_faces)) still is, and every new face is reached."""
        doors, fr = self.reach_state(walk, faces)
        for k, (a, b) in enumerate(zip(self.base_doors, doors)):
            if not a <= b:
                return False, f'door {k} cut off'
        nb = len(self.base_faces)
        if any(was and not now for was, now in zip(self.base_faces, fr[:nb])):
            return False, 'a case face cut off'
        if self.doors and not all(fr[nb:]):
            return False, 'its own faces out of reach'
        return True, None

    def island_candidates(self, k_max, oversize=False, need=None):
        """Island runs to try: (designs, length, depth), longest first. Oversize: the oversize and scroll variants,
        best for what is still needed first."""
        P = self.P
        out = []
        if oversize:
            names = sorted(P.over, key=lambda o: -sum(min(nominal([P.lays[o]]).get(f, 0), (need or {}).get(f, 0))
                                                      for f in 'fts') / P.w(o))[:2]
        else:
            names = P.std or []
        for k in range(k_max, 0, -1):
            for rot in range(len(names)):
                seq = [names[(rot + i) % len(names)] for i in range(k)]
                out.append((seq, sum(P.w(n) for n in seq), max(P.d(n) for n in seq)))
        return out

    def place_island(self, seq_choices, oversize=False, within=None, yaws=(0.0, 90.0)):
        G = self.G
        base_block = self.blocked | dilate(self.case_mask, 0.05) | self.face_mask
        # openness: distance (cells) from anything blocked, for the score
        open_ = ~(self.blocked | self.case_mask)
        dist = np.zeros(open_.shape)
        m = open_.copy()
        r = 0
        while m.any() and r < 40:
            dist[m] += 1
            m = m & ~dilate(~m, CELL)
            r += 1
        faces_now = [self.face_zone(c['design'], c['pos'], c['yaw'], 0.8) for c in self.cases if c['on_floor']]
        sat = np.zeros((G.h + 1, G.w + 1), np.int32)     # summed-area table of the blocked cells
        sat[1:, 1:] = base_block.astype(np.int32).cumsum(0).cumsum(1)
        best = None
        for seq, L, D in seq_choices:
            if best is not None and len(seq) < best[0][0]:
                break                                     # (longest runs first: a shorter one never beats a found longer)
            for yaw in yaws:
                hx = L / 2 + END_CLEAR                    # the clear zone's half extents along the island and across it
                hy = D + ISLAND_GAP / 2 + FACE_CLEAR
                ex, ey = (hx, hy) if yaw == 0.0 else (hy, hx)
                kx, ky = int(math.ceil(ex / CELL - 0.5)), int(math.ceil(ey / CELL - 0.5))   # cells each side of the centre
                if 2 * kx + 1 > G.w or 2 * ky + 1 > G.h:
                    continue
                i0, i1 = ky, G.h - ky - 1
                j0, j1 = kx, G.w - kx - 1
                ii, jj = np.mgrid[i0:i1 + 1, j0:j1 + 1]
                cnt = sat[ii + ky + 1, jj + kx + 1] - sat[ii - ky, jj + kx + 1] - sat[ii + ky + 1, jj - kx] + sat[ii - ky, jj - kx]
                ok = cnt == 0
                if within is not None:
                    ok &= within[i0:i1 + 1, j0:j1 + 1]
                if not ok.any():
                    continue
                sc = np.where(ok, dist[i0:i1 + 1, j0:j1 + 1], -1)
                k = np.unravel_index(np.argmax(sc), sc.shape)
                score = (len(seq), float(sc[k]))
                if best is None or score > best[0]:
                    ci, cj = k[0] + i0, k[1] + j0
                    best = (score, seq, float(G.X[ci, cj]), float(G.Y[ci, cj]), yaw, L, D)
        if best is None:
            return None
        _, seq, cx, cy, yaw, L, D = best
        a = math.radians(yaw)
        ux, uy = math.cos(a), math.sin(a)
        nx, ny = -uy, ux
        z = self.y_floor
        placed = []
        t = -L / 2
        for n in seq:
            name = n
            along = t + self.P.w(n) / 2
            # face A (its front toward -n: yaw as the island's), its back on the island's middle line
            pa = (cx + ux * along + nx * ISLAND_GAP / 2, cy + uy * along + ny * ISLAND_GAP / 2, z)
            # face B, turned 180, back to back
            pb = (cx + ux * along - nx * ISLAND_GAP / 2, cy + uy * along - ny * ISLAND_GAP / 2, z)
            placed.append((name, pa, yaw))
            placed.append((name, pb, (yaw + 180) % 360))
            t += self.P.w(n)
        # the walk check, with the island in
        extra = G.zeros()
        faces = list(faces_now)
        for name, p, y in placed:
            extra |= self.footprint(name, p, y)
            faces.append(self.face_zone(name, p, y, 0.8))
        ok, why = self.reach_ok(self.walkable(extra), faces)
        if not ok:
            # rule this spot out and try again
            self.blocked |= G.disc(cx, cy, max(L, 2 * D) / 2 + 0.5)
            self.warn.append(f'island at ({cx:.1f}, {cy:.1f}) refused: {why}')
            return 'retry'
        k = len([c for c in self.cases if c['role'] == 'island']) // 2
        for name, p, y in placed:
            self.add_case(name, p, y, 'island', f'island{len(self.islands)}')
        self.islands.append({'centre': [round(cx, 3), round(cy, 3)], 'yaw': yaw, 'length': round(L, 3),
                             'designs': [n for n, _, _ in placed[::2]]})
        return True

    def run(self, headroom):
        strata, over = self.B.split(self.rid)
        self.strata, self.oversize = strata, over
        self.build_grid()
        self.place_walls()
        self.islands = []
        faces0 = [self.face_zone(c['design'], c['pos'], c['yaw'], 0.8) for c in self.cases if c['on_floor']]
        self.base_doors, self.base_faces = self.reach_state(self.walkable(), faces0)
        cut = [k for k, d in enumerate(self.base_doors) if len(d) < len(self.doors)]
        if cut:
            self.warn.append(f'before any island, doors {cut} do not all reach each other on the floor (stairs, galleries)')
        if not all(self.base_faces):
            self.warn.append(f'{self.base_faces.count(False)} wall-run faces out of reach on the floor before any island')
        tries = 0
        while tries < 60:
            used, over_used, short, free = self.check()
            n_std = sum(1 for c in self.cases if not c['oversize'])
            spare_target = max(1, int(math.ceil(headroom * max(1, sum(used.values())))))
            # a form no design of the palette has a row for: islands cannot help (art's to add)
            have = set(f for n in self.P.std + self.P.over for f in nominal([self.P.lays[n]]))
            have |= {'t'} if 'o' in have else set()
            for f in [f for f in short if f not in have]:
                msg = f'{short[f]} {FORM_NAME[f]} with no row for them in any design of the palette'
                if msg not in self.warn:
                    self.warn.append(msg)
            short = {f: n for f, n in short.items() if f in have}
            short_over = {f: n for f, n in short.items() if f in 'fts'}
            if not short and free >= spare_target:
                break
            tries += 1
            if short_over and self.P.over:
                res = self.place_island(self.island_candidates(2, True, short_over), oversize=True)
            else:
                res = self.place_island(self.island_candidates(4))
            if res is None:
                self.warn.append('no open floor left for another island')
                break
        if self.rid in LANDINGS:
            self.landing_strata()
        # ART'S ROUND-2 DRESSING after the islands the books need (the books first), before the stacks' re-fill
        self.place_props2()
        self.place_clutter()
        # THE STACKS STAY STACKS: the floor the kit's freestanding stacks stood on is re-laid with islands (free capacity
        # past what the books need) until no more fit there, along the stacks' own direction first
        if self.stack_mask.any():
            region = dilate(self.stack_mask, 1.0)
            yaws = [float(y) for y, _ in self.stack_yaws.most_common()]
            yaws = [0.0 if y == 0 else 90.0 for y in yaws] + [y for y in (0.0, 90.0) if y not in yaws]
            n0 = len(self.islands)
            for _ in range(200):
                res = self.place_island(self.island_candidates(4), within=region, yaws=tuple(dict.fromkeys(yaws)))
                if res is None:
                    break
            self.stack_islands = len(self.islands) - n0
        self.result = self.check()
        self.cross_check()

    def cross_check(self):
        """Every pair of new cases on the floor: footprints overlapping (more than a cell), or one standing in the 0.8 m
        before another's face (Bays.blocks_a_face). Islands' own pairs stand back to back, so only faces count."""
        fl = [c for c in self.cases if c['on_floor']]
        fps = [self.footprint(c['design'], c['pos'], c['yaw']) for c in fl]
        fzs = [self.face_zone(c['design'], c['pos'], c['yaw'], 0.8) for c in fl]
        n_over = n_face = 0
        for i in range(len(fl)):
            for j in range(len(fl)):
                if i == j or fl[i]['run'] == fl[j]['run']:        # side by side in one run, or an island's pair
                    continue
                if i < j and (fps[i] & fps[j]).sum() > 1:
                    n_over += 1
                    self.warn.append(f"{fl[i]['run']} {fl[i]['design']} and {fl[j]['run']} {fl[j]['design']} overlap "
                                     f"at {fmt(fl[i]['pos'][:2])}")
                if (fps[i] & fzs[j]).sum() > 1:
                    n_face += 1
                    self.warn.append(f"{fl[i]['run']} {fl[i]['design']} stands before {fl[j]['run']}'s face at "
                                     f"{fmt(fl[j]['pos'][:2])}")
        self.n_conflicts = n_over + n_face

    # ---------------------------------------------------------- outputs
    def summary(self):
        used, over_used, short, free = self.result
        std, over = self.lays()
        A = self.B.A
        vols = collections.Counter(A.row_form(b) for bs in self.strata.values() for b in bs)
        vols.update(A.row_form(b) for b in self.oversize)
        return {'room': self.rid, 'title': self.title, 'designs_landed': self.P.own_landed,
                'palette': {'standard': self.P.std, 'feature': self.P.feature, 'oversize': self.P.over},
                'volumes': dict(vols), 'slots': dict(nominal(std + over)),
                'cases': {'wall': sum(1 for c in self.cases if c['role'] == 'wall'),
                          'island': sum(1 for c in self.cases if c['role'] == 'island'),
                          'oversize': len(over), 'kit_replaced': len(self.replaced)},
                'strata_cases': used, 'oversize_cases_used': over_used, 'free_cases': free,
                'short': dict(short, **({'landings': sum(self.landing_short.values())} if self.landing_short else {})),
                'islands': self.islands, 'cases_list': self.cases,
                'replaced': self.replaced, 'warnings': self.warn, 'props2': getattr(self, 'props2', []),
                'dressing_reserved': [{'name': n, 'at': [[round(x, 2), round(y, 2)] for x, y in pts], 'r': r}
                                      for n, pts, r in self.picks]}

    def png(self, path):
        from PIL import Image
        G = self.G
        img = np.zeros((G.h, G.w, 3), np.uint8)
        img[:] = (30, 30, 34)
        img[self.floor] = (150, 150, 150)
        img[self.reserved & self.floor] = (220, 170, 190)
        img[self.door_zone & self.floor] = (230, 210, 120)
        img[self.furn] = (120, 85, 55)
        img[self.fixture] = (200, 60, 60)
        img[self._kit_mask()] = (70, 70, 80)
        faces = G.zeros()
        for c in self.cases:
            if c['on_floor']:
                faces |= self.face_zone(c['design'], c['pos'], c['yaw'], 0.8)
        img[faces & self.floor & ~self.furn] = (175, 200, 175)
        for c in self.cases:
            if not c['on_floor']:
                continue
            m = self.footprint(c['design'], c['pos'], c['yaw'])
            img[m] = (60, 110, 200) if c['role'] == 'wall' else (40, 160, 70)
            if c['oversize']:
                img[m] = (img[m] * 0.6 + np.array([160, 60, 160]) * 0.4).astype(np.uint8)
        im = Image.fromarray(img[::-1])          # north up
        im = im.resize((G.w * 4, G.h * 4), Image.NEAREST)
        im.save(path)


def fmt(p):
    return '(' + ', '.join(f'{v:.2f}' for v in p) + ')'


CARCASS = {}
FORM_NAME = {'o': 'octavos', 'q': 'quartos', 'f': 'folios', 't': 'tablets', 's': 'scrolls'}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--ref', default=None)
    ap.add_argument('--dir', default=None)
    ap.add_argument('--room', action='append')
    ap.add_argument('--scene', default=os.path.join(ROOT, 'project', 'scenes', 'slice.bscene'))
    ap.add_argument('--writing', default=os.path.join(ROOT, 'build', 'native', 'generated', 'writing_data'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'build', 'relayout'))
    ap.add_argument('--headroom', type=float, default=0.08)
    ap.add_argument('--no-png', action='store_true')
    a = ap.parse_args()
    if not a.ref and not a.dir and not os.path.isdir(os.path.join(ROOT, design_layout.SIDECARS)):
        a.ref = ART_REF
    sidecars = design_layout.load_sidecars(a.dir, a.ref)
    books = Books(a.writing)
    A = books.A
    spec = kit_layout.load_spec()
    for mesh, kind in (('SM_Bookcase_Standard', 'standard'), ('SM_Bookcase_Oversize', 'oversize')):
        lay = kit_layout.bay_layout(spec, kind)
        lo = [min(c['centre'][k] - c['half'][k] for c in lay['colliders']) for k in range(3)]
        hi = [max(c['centre'][k] + c['half'][k] for c in lay['colliders']) for k in range(3)]
        CARCASS[mesh] = (tuple((lo[k] + hi[k]) / 2 for k in range(3)), tuple((hi[k] - lo[k]) / 2 for k in range(3)))
    picks = {}
    for ref in ([a.ref] if a.ref else []) + [ART_REF, 'origin/claude/art-pipeline-e69adf']:
        try:
            picks = json.loads(subprocess.run(['git', '-C', ROOT, 'show', f'{ref}:{DRESSING}'], capture_output=True,
                                              check=True).stdout.decode('utf-8'))
            break
        except subprocess.CalledProcessError:
            continue
    for ref in ([a.ref] if a.ref else []) + [ART_REF]:
        ls = subprocess.run(['git', '-C', ROOT, 'ls-tree', '--name-only', f'{ref}:{PROPS_DIR}'], capture_output=True)
        if ls.returncode:
            continue
        for f in ls.stdout.decode('utf-8').split():
            if f.endswith('.json'):
                PROPS[f[:-5]] = json.loads(subprocess.run(['git', '-C', ROOT, 'show', f'{ref}:{PROPS_DIR}/{f}'],
                                                          capture_output=True, check=True).stdout.decode('utf-8'))
        break
    if not PROPS and os.path.isdir(os.path.join(ROOT, PROPS_DIR)):
        for f in os.listdir(os.path.join(ROOT, PROPS_DIR)):
            if f.endswith('.json'):
                PROPS[f[:-5]] = json.load(open(os.path.join(ROOT, PROPS_DIR, f), encoding='utf-8'))
    for ref in ([a.ref] if a.ref else []) + [ART_REF]:
        t = subprocess.run(['git', '-C', ROOT, 'show', f'{ref}:{ROUND2_TABLE}'], capture_output=True)
        if t.returncode:
            continue
        for line in t.stdout.decode('utf-8').splitlines():
            c = [x.strip() for x in line.strip().strip('|').split('|')]
            if len(c) < 10 or c[0] in ('Room', 'shared') or not c[2].startswith('SM_'):
                continue
            m = re.match(r'disc (-?[\d.]+),\s*(-?[\d.]+)', c[9])
            if c[2] in ROUND2_SKIP:
                continue
            wd = re.match(r'([\d.]+) x ([\d.]+)', c[3])
            ROUND2.setdefault(c[0], []).append({'mesh': c[2], 'name': c[1], 'r': float(c[8]),
                                                'w': float(wd.group(1)), 'd': float(wd.group(2)),
                                                'wall': c[5] == 'yes' or c[9].startswith('wall'),
                                                'where': (float(m.group(1)), float(m.group(2))) if m else None})
        break
    for ref in ([a.ref] if a.ref else []) + [ART_REF]:
        t = subprocess.run(['git', '-C', ROOT, 'show', f'{ref}:{CLUTTER_JSON}'], capture_output=True)
        if not t.returncode:
            CLUTTER[:] = json.loads(t.stdout.decode('utf-8'))
            break
    if not CLUTTER and os.path.exists(os.path.join(ROOT, CLUTTER_JSON)):
        CLUTTER[:] = json.load(open(os.path.join(ROOT, CLUTTER_JSON), encoding='utf-8'))
    if not picks and os.path.exists(os.path.join(ROOT, DRESSING)):
        picks = json.load(open(os.path.join(ROOT, DRESSING), encoding='utf-8'))
    print('reading the scene ...', flush=True)
    scene = read_scene(a.scene, A.TITLES)
    os.makedirs(a.out, exist_ok=True)
    fam_of = {r: f for f, rs in FAMILY.items() for r in rs}
    plans, failed = {}, []
    for rid in A.ROOM_ORDER:
        if a.room and rid not in a.room:
            continue
        if rid in NO_CASES:
            continue
        fam = (picks.get(rid) or {}).get('family') or fam_of.get(rid)
        pal = Palette(sidecars, rid, fam)
        layout = A.rooms_bedroom.layout() if rid == A.rooms_bedroom.ROOM else \
            json.load(open(os.path.join(ROOT, 'art', 'layouts', rid + '.json'), encoding='utf-8'))
        warn = []
        if not pal.own_landed:
            warn.append(f"its own round-2 designs ({camel(rid)}_1-3) have not landed: family {fam}'s only")
        if pal.skipped:
            warn.append(f'designs left out for problems: {", ".join(pal.skipped)}')
        P = Plan(rid, A.TITLES[rid], layout, scene[rid], pal, books, picks.get(rid), A.ROOM_X[rid], warn)
        try:
            P.run(a.headroom)
        except RuntimeError as e:
            print(f'{rid}: {e}')
            failed.append(rid)
            continue
        s = P.summary()
        plans[rid] = s
        if s['short']:
            failed.append(rid)
        if not a.no_png:
            P.png(os.path.join(a.out, f'{rid}.png'))
        print(f"{rid:20s} wall {s['cases']['wall']:3d} island {s['cases']['island']:3d} (over {s['cases']['oversize']}) "
              f"free {s['free_cases']:2d}  vols {sum(s['volumes'].values()):5d}  "
              f"short {s['short'] or '-'}", flush=True)
    json.dump(plans, open(os.path.join(a.out, 'plan.json'), 'w', encoding='utf-8'), indent=1)
    if not a.room:
        write_recipe(plans, picks, a, A, failed)
    write_report(plans, os.path.join(a.out, 'capacity.md'))
    print(f'wrote {a.out}/plan.json and capacity.md; {len(failed)} rooms short: {failed}')
    return 1 if failed else 0


RECIPE = os.path.join(ROOT, 'tools', 'relayout_recipe.json')


def write_recipe(plans, picks, a, A, failed):
    """THE RECIPE tools/author_slice.py reads (tools/relayout_apply.py): per room, the kit cases to take out (by their
    block-out place), the themed cases to stand (design, block-out place, yaw, stratum) and art's modelled dressing.
    Rooms are switched on one by one in its `enabled` list, which a re-plan keeps."""
    old = json.load(open(RECIPE, encoding='utf-8')) if os.path.exists(RECIPE) else {}
    ref = a.ref or ART_REF
    sha = subprocess.run(['git', '-C', ROOT, 'rev-parse', '--short=8', ref], capture_output=True).stdout.decode().strip()
    out = {'_doc': 'tools/relayout.py writes this; tools/relayout_apply.py applies it to the rooms in `enabled` '
                   '(docs/handoffs/room-relayout-2026-12-06.md)',
           'art': f'{ref} {sha}' if not a.dir else a.dir, 'enabled': old.get('enabled', []),
           'extras': old.get('extras', {}), 'gallery_variants': old.get('gallery_variants', False),
           'slide_off_kit': old.get('slide_off_kit', False), 'rooms': {}}
    for rid, s in plans.items():
        if rid in failed:
            continue
        # strata in the order the plan filled them (simulate: each stratum through the standard cases in order)
        order = [k for k, n in s['strata_cases'].items() for _ in range(n)]
        cases, k = [], 0
        for c in s['cases_list']:
            st = None
            if not c['oversize']:
                st = order[k] if k < len(order) else None
                k += 1
                if 'stratum' in c:
                    st = c['stratum']                       # (dealt by its place: the Long Stair's landings)
            cases.append({'design': c['mesh'], 'role': 'oversize' if c['oversize'] else 'standard', 'as': c['role'],
                          'pos': [round(float(v), 3) for v in c['pos']], 'yaw': round(float(c['yaw']), 2), 'stratum': st})
        props = []
        z = min((c['pos'][2] for c in s['cases_list'] if c['on_floor']), default=0.0)
        for pk in (picks.get(rid) or {}).get('picks', []):
            variants = sorted(n for n in PROPS if re.fullmatch(re.escape(pk.get('mesh') or '?') + r'_\d+', n))
            where = pk.get('where') or ''
            pts = re.findall(r'(-?\d+\.?\d*)\s*,\s*(-?\d+\.?\d*)', where)
            if not variants or not where.startswith('disc') or ' to ' in where:
                continue
            for n, (ex, ez) in enumerate(pts):
                # ONE VARIANT A ROOM (art: each 1024 set is 16 MiB with mips; both would be 32): the first
                props.append({'mesh': variants[0], 'name': pk.get('name'), 'pos': [round(A.ROOM_X[rid] - float(ex), 3),
                              round(float(ez), 3), round(float(z), 3)], 'yaw': 0.0})
        props += [{k: p[k] for k in ('mesh', 'name', 'pos', 'yaw')} for p in s.get('props2', [])]
        out['rooms'][rid] = {'replaced': [{'mesh': r['mesh'], 'pos': r['pos'], 'yaw': r['yaw']} for r in s['replaced']],
                             'cases': cases, 'props': props}
    open(RECIPE, 'w', encoding='utf-8', newline='\n').write(json.dumps(out, indent=1) + '\n')
    print(f'wrote {RECIPE} ({len(out["rooms"])} rooms; enabled {out["enabled"]})')


def write_report(plans, path):
    house_v, house_s = collections.Counter(), collections.Counter()
    lines = ['# Capacity by room and form (tools/relayout.py)', '',
             'Volumes are each room\'s home books (as `build()` shelves them); slots are nominal (by pitch; rows are '
             'packed by real thickness). "Placed" is the Bays simulation: every stratum through its cases in order, '
             'oversize through oversize cases. "Free" is standard cases no stratum needs (free capacity). Nominal slots '
             'understate octavos: their volumes are 20-36 mm against a 46 mm pitch.', '',
             '| Room | Cases (wall + island, oversize) | Free | ' +
             ' | '.join(f'{f} vols / slots' for f in 'oqfts') + ' | Short |', '|---|---|---|' + '---|' * 5 + '---|']
    for rid, s in plans.items():
        v, sl = s['volumes'], s['slots']
        house_v.update(v)
        house_s.update(sl)
        cells = [f"{v.get(f, 0)} / {sl.get(f, 0)}" for f in 'oqfts']
        c = s['cases']
        short = ', '.join(f'{f} {n}' for f, n in s['short'].items()) or 'none'
        lines.append(f"| {s['title']} | {c['wall']} + {c['island']}, {c['oversize']} | {s['free_cases']} | "
                     + ' | '.join(cells) + f' | {short} |')
    lines.append(f"| **House** | | | " + ' | '.join(f"{house_v.get(f, 0)} / {house_s.get(f, 0)}" for f in 'oqfts')
                 + f" | {sum(house_v.values())} volumes shelved, {sum(house_s.values())} slots |")
    lines += ['', '## Warnings', '']
    for rid, s in plans.items():
        for w in s['warnings']:
            lines.append(f'- {s["title"]}: {w}')
    open(path, 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    sys.exit(main())
