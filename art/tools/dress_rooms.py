"""Set dressing by free floor (lead, 2026-11-28: "rooms that look barren"; the director, round 34: "barren as heck").

Reads a room's layout (art/layouts/<room>.json, the blockout's pieces, portals, markers), the kit's real bounds
(every glb in project/assets/models), and lays themed clusters of existing props where the floor is FREE:

  - not on any piece (its plan box, 0.3 m round it), a wall, a stair (1.5 m round its foot), a decal;
  - not within 1.1 m of a case's face (SM_Bookcase_*, ledger bays, cabinets: the shelving reach);
  - not within 2.2 m of a portal or its spawn, 1.0 m of a puzzle marker;
  - not on the walking lanes: 1.8 m wide from every portal to the room's centre and to every other portal.

The clusters (CLUSTERS) are arranged in their own frame and turned so their front faces the room's centre; each
room takes a theme (THEMES) and as many clusters as its free floor allows (one per ~28 m2, at most 10), spread
apart (farthest-point). Output: art/blender/scripts/dressing_auto.json {room: [[mesh, x, y, z, yaw], ...]}, which
blockout.write() lays into the layout as `note: dressing (auto)`.

    python art/tools/dress_rooms.py [room ...]        # all THEMES rooms by default; --check prints the free map
"""
import glob
import json
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
ROOT = os.path.dirname(ART)
MODELS = os.path.join(ROOT, 'project', 'assets', 'models')
LAYOUTS = os.path.join(ART, 'layouts')
OUT = os.path.join(ART, 'blender', 'scripts', 'dressing_auto.json')
CELL = 0.25

CASES = ('SM_Bookcase_', 'SM_LedgerBay', 'SM_RegisterCase', 'SM_KeeperShelf', 'SM_FiveSlotShelf', 'SM_RollingCase',
         'SM_CardDrawer', 'SM_MapChest', 'SM_MapDrawer', 'SM_DrawerCabinet', 'SM_ThreadCabinet', 'SM_InkRack', 'SM_Carrel',
         'SM_CageBay', 'SM_WardNiche', 'SM_KeepsakeShelf', 'SM_LetterRack')
SKIP_OBST = ('SM_Floor_', 'SM_Ceiling_', 'SM_HangingLamp', 'SM_Rug_', 'SM_BrassCircle', 'SM_CompassFloor', 'SM_RuledLines',
             'SM_Papers_Scatter', 'SM_Backdrop', 'SM_Curtain')

# ---- clusters: (mesh, x, y, on) in the cluster's frame, its front toward -y; on = a mesh it stands on (z = its top)
# (2026-12-18, the overlap check: the nook kit spaced so no two of its pieces stand in each other -- the chairs apart from
#  their side table, the lamp, footstools and atlas stand off the chair and globe; the rooms' placed copies moved the same)
CLUSTERS = {
    'nook':     [('SM_Rug_Turkey', 0, 0, None), ('SM_ArmChair', -0.55, 0.35, None, 200), ('SM_SideTable', 0.5, 0.45, None),
                 ('SM_OilLamp_Desk', 0.5, 0.45, 'SM_SideTable'), ('SM_Footstool', -0.3, -0.45, None)],
    'nook2':    [('SM_Rug_Indigo', 0, 0, None), ('SM_ReadingChair', -0.63, 0.22, None, 195), ('SM_ReadingChair', 0.62, 0.21, None, 160),
                 ('SM_SideTable', 0.0, 0.6, None), ('SM_Teapot', 0.0, 0.6, 'SM_SideTable')],
    'desk':     [('SM_ReadingDesk', 0, 0.2, None), ('SM_Chair', 0, -0.45, None, 0),     # SM_Chair faces +y at yaw 0 ('SM_Candlestick', 0.35, 0.3, 'SM_ReadingDesk'),
                 ('SM_Papers_Scatter_A', 0.5, -0.8, None, 25)],
    'scribe':   [('SM_ScribeDesk', 0, 0.2, None), ('SM_Stool', 0, -0.4, None), ('SM_Inkwell', -0.2, 0.25, 'SM_ScribeDesk'),
                 ('SM_Quill', 0.1, 0.25, 'SM_ScribeDesk', 30)],
    'chests':   [('SM_TeaChest_140', 0, 0, None, 8), ('SM_TeaChest_117_Open', 0.75, 0.1, None, -14),
                 ('SM_TeaChest_112', -0.7, 0.15, None, 20), ('SM_BookBundle_Tied_A', 0.2, -0.65, None, 35),
                 ('SM_CandleStubs', 0, 0, 'SM_TeaChest_140')],
    'boxes':    [('SM_DocumentBox', 0, 0, None), ('SM_DocumentBox', 0.0, 0.0, 'SM_DocumentBox', 6), ('SM_DocumentBox', 0.6, 0.05, None, -4),
                 ('SM_LedgerStack', -0.6, -0.1, None, 25), ('SM_BookBundle_Tied_B', 0.55, -0.55, None, -30)],
    'globe':    [('SM_GlobeStand', 0, 0.1, None), ('SM_AtlasStand', 1.03, 0.21, None, -20), ('SM_Footstool', -0.69, -0.25, None)],
    'lectern':  [('SM_Lectern', 0, 0, None), ('SM_CandleStand', 0.7, 0.2, None), ('SM_Papers_Scatter_B', -0.5, -0.6, None, -15)],
    'mess':     [('SM_Chair_Toppled', 0, 0, None, 210), ('SM_Papers_Scatter_A', 0.7, -0.3, None, 40), ('SM_LetterBundle', -0.6, 0.4, None, 70),
                 ('SM_BookBundle_Tied_B', 0.3, 0.6, None, -20)],
    'lamp':     [('SM_BayLamp_Shaded', -0.08, 0.01, None), ('SM_ReadingChair', 0.6, -0.1, None, 200), ('SM_Footstool', 0.66, -0.78, None)],
    'bench':    [('SM_Workbench', 0, 0.2, None), ('SM_Stool', -0.5, -0.45, None), ('SM_Lantern', 0.6, 0.25, 'SM_Workbench'),
                 ('SM_TeaChest_117', 1.4, 0.2, None, 10)],
    'candles':  [('SM_CandleStand', 0, 0, None), ('SM_CandleStand', 0.8, 0.0, None), ('SM_Lectern', 0.4, 0.6, None)],
    'music':    [('SM_Gramophone', 0, 0.2, 'SM_SideTable'), ('SM_SideTable', 0, 0.2, None), ('SM_RecordSleeve', 0.55, -0.2, None, 30),
                 ('SM_ScoreFolio', -0.6, -0.1, None, -10), ('SM_Chair', -0.4, -0.6, None, 20)],
    'balance':  [('SM_LedgerStand', 0, 0, None), ('SM_LedgerStack', 0.7, 0.1, None, 15), ('SM_Stool', 0, -0.55, None)],
    'lens':     [('SM_ReadingDesk', 0, 0.2, None), ('SM_LensStand', -0.3, 0.2, 'SM_ReadingDesk'),
                 ('SM_Spectacles', 0.25, 0.1, 'SM_ReadingDesk', 40), ('SM_Stool', 0, -0.4, None)],
    'study':    [('SM_LibraryTable_4m', 0, 0, None), ('SM_Chair', -1.2, -0.95, None, 0), ('SM_Chair', 0.1, -0.95, None, 8),
                 ('SM_Chair', 1.3, -0.9, None, -6), ('SM_Chair', -0.6, 0.95, None, 180), ('SM_Chair', 0.9, 0.95, None, 172),
                 ('SM_Candlestick', -1.0, 0.1, 'SM_LibraryTable_4m'), ('SM_Candlestick', 1.1, -0.05, 'SM_LibraryTable_4m'),
                 ('SM_BookBundle_Tied_A', 0.3, 0.15, 'SM_LibraryTable_4m', 20), ('SM_Papers_Scatter_B', -0.3, -0.1, 'SM_LibraryTable_4m', -10)],
    'carrel':   [('SM_Rug_Rag', 0, 0, None), ('SM_ReadingChair', -0.45, 0.2, None, 180), ('SM_SideTable', 0.4, 0.3, None),
                 ('SM_Candlestick', 0.4, 0.3, 'SM_SideTable')],
    'tea':      [('SM_SideTable', 0, 0.2, None), ('SM_TeaTray', 0, 0.2, 'SM_SideTable'), ('SM_ArmChair', -0.7, 0.0, None, 160),
                 ('SM_Rug_Rag', 0, -0.1, None)],
    'coat':     [('SM_CoatStand', 0, 0, None), ('SM_Chair_Coat', 0.7, 0.0, None, 190)],
    # the Closed Stacks, each its own doomed world (art/concepts/closed_stacks/lookdev.json; the lead, 2026-11-28):
    # the Ash Stack's salt that banks the heat and what the fire left; the Lead Stack's ledgers stacked like paving;
    # the Loop Stack's same desk, set the same way, again and again; the Lodestone Stack too tidy, square to the room
    'ash_salt': [('SM_SaltBin', 0, 0.1, None), ('SM_SaltScoop', 0.15, 0.1, 'SM_SaltBin', 20), ('SM_SaltDish', -0.55, -0.2, None),
                 ('SM_SaltDish', -0.4, -0.45, None), ('SM_HearthBrush', 0.6, -0.35, None, 40)],
    'ash_burnt': [('SM_Chair_Toppled', 0, 0, None, 160), ('SM_CandleStubs', 0.6, 0.2, None), ('SM_Papers_Scatter_B', -0.5, -0.3, None, 70),
                  ('SM_HearthBrush', 0.4, -0.5, None, -30)],
    'lead_pile': [('SM_LedgerStack', 0, 0, None), ('SM_LedgerStack', 0, 0, 'SM_LedgerStack', 3), ('SM_LedgerStack', 0.46, 0.02, None, -2),
                  ('SM_LedgerStack', 0.46, 0.02, 'SM_LedgerStack', 1), ('SM_LedgerStack', -0.46, -0.01, None, 2),
                  ('SM_LedgerStack', 0.0, 0.4, None, 90)],
    'lead_clerk': [('SM_LedgerStand', 0, 0.1, None), ('SM_Stool', 0, -0.5, None), ('SM_LedgerStack', 0.7, 0.1, None),
                   ('SM_LedgerStack', 0.7, 0.1, 'SM_LedgerStack', -2)],
    'loop_row': [(m, u + du, v, on, ry) for du in (-1.6, 0.0, 1.6) for (m, u, v, on, ry) in (
                    ('SM_ReadingDesk', 0, 0.2, None, 0), ('SM_Chair', 0, -0.45, None, 0),
                    ('SM_Candlestick', 0.35, 0.3, 'SM_ReadingDesk', 0), ('SM_LetterBundle', -0.25, 0.15, 'SM_ReadingDesk', 12))],
    'loop_candle': [('SM_CandleStand', 0, 0, None), ('SM_LetterBundle', 0.5, -0.3, None, 12), ('SM_LetterBundle', 0.62, -0.18, None, 12),
                    ('SM_Papers_Scatter_A', -0.5, -0.4, None, 0)],
    'lode_table': [('SM_ReadingDesk', 0, 0.2, None, 0), ('SM_Chair', 0, -0.45, None, 0), ('SM_Inkwell', -0.3, 0.3, 'SM_ReadingDesk', 0),
                   ('SM_Quill', -0.15, 0.3, 'SM_ReadingDesk', 0), ('SM_Lantern', 0.4, 0.3, 'SM_ReadingDesk', 0)],
    'lode_tidy': [('SM_ReadingChair', -0.65, -0.09, None, 0), ('SM_ReadingChair', 0.65, -0.09, None, 0), ('SM_SideTable', 0, 0.5, None, 0),
                  ('SM_Lantern', 0, 0.5, 'SM_SideTable', 0)],
}
# each room: its clusters, in order of preference (repeated as the floor allows)
THEMES = {
    'map-gallery': ['study', 'globe', 'nook', 'desk', 'chests', 'lectern', 'mess'],
    'orrery': ['study', 'globe', 'nook2', 'desk', 'lens', 'mess', 'boxes'],
    'still-room': ['bench', 'chests', 'desk', 'boxes', 'mess'],
    'cipher-cabinet': ['desk', 'scribe', 'boxes', 'lamp', 'mess'],
    'dream-gallery': ['study', 'nook', 'lamp', 'nook2', 'lectern', 'mess'],
    'memory-theatre': ['lectern', 'nook2', 'mess', 'boxes'],
    'counting-house': ['balance', 'study', 'desk', 'boxes', 'chests', 'mess', 'scribe'],
    'hearth-hall': ['nook', 'tea', 'chests', 'nook2', 'mess'],
    'lens-room': ['lens', 'study', 'desk', 'nook', 'boxes', 'mess'],
    'automaton-workshop': ['bench', 'chests', 'boxes', 'desk', 'mess', 'bench'],
    'chapel-of-rites': ['candles', 'study', 'lectern', 'boxes', 'mess'],
    'music-room': ['music', 'nook', 'lamp', 'mess'],
    'little-theatre': ['chests', 'coat', 'mess', 'boxes', 'lamp'],
    'catalogue-hall': ['study', 'carrel', 'study', 'desk', 'nook', 'globe', 'boxes', 'nook2', 'lectern', 'mess', 'chests', 'lamp'],
    'keepers-quarters': ['tea', 'nook', 'coat', 'desk', 'chests'],
    'cellar-archive': ['study', 'chests', 'boxes', 'bench', 'mess', 'chests', 'boxes', 'lamp'],
    'tablet-vault': ['study', 'boxes', 'chests', 'desk', 'lamp'],
    'chronicle-stacks': ['study', 'desk', 'nook', 'boxes', 'lectern', 'mess', 'chests'],
    'own-timeline-wing': ['nook2', 'lamp', 'carrel', 'nook', 'globe', 'lectern', 'lamp', 'carrel'],   # at rest: no mess
    'flett-shelves': ['nook', 'desk', 'chests', 'globe'],
    'lodestone-stack': ['lode_table', 'lode_tidy'],
    'loop-stack': ['loop_row', 'loop_candle'],
    'lead-stack': ['lead_pile', 'lead_clerk'],
    'ash-stack': ['ash_salt', 'ash_burnt'],
    'long-stair': ['lamp', 'chests', 'mess'],
    'bindery': ['chests', 'mess'],
    'scriptorium': ['scribe', 'nook', 'boxes'],
    'chandlery': ['chests', 'nook2'],
}


def glb_bounds(path):
    """(lo, hi) in Blender axes of a glb's drawn meshes (not COL_ or SOCKET_ nodes)."""
    data = open(path, 'rb').read()
    n = struct.unpack_from('<I', data, 12)[0]
    g = json.loads(data[20:20 + n])
    lo, hi = [1e9] * 3, [-1e9] * 3
    for node in g.get('nodes', []):
        if 'mesh' not in node or node.get('name', '').startswith(('COL_', 'SOCKET_')):
            continue
        t = node.get('translation', [0, 0, 0])
        for prim in g['meshes'][node['mesh']]['primitives']:
            acc = g['accessors'][prim['attributes']['POSITION']]
            mn, mx = acc['min'], acc['max']
            # glTF (x, y, z) = Blender (x, z, -y)
            bl = [(mn[0] + t[0], mx[0] + t[0]), (-(mx[2] + t[2]), -(mn[2] + t[2])), (mn[1] + t[1], mx[1] + t[1])]
            for i in range(3):
                lo[i], hi[i] = min(lo[i], bl[i][0]), max(hi[i], bl[i][1])
    return (lo, hi) if lo[0] < 1e8 else None


_B = {}


def bounds(mesh):
    if mesh not in _B:
        p = os.path.join(MODELS, mesh + '.glb')
        _B[mesh] = glb_bounds(p) if os.path.exists(p) else None
    return _B[mesh]


def plan_box(x, y, yaw, lo, hi, pad=0.0):
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    pts = [(x + u * c - v * s, y + u * s + v * c) for u in (lo[0] - pad, hi[0] + pad) for v in (lo[1] - pad, hi[1] + pad)]
    return min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts)


class Grid:
    def __init__(self, W, D):
        self.W, self.D = W, D
        self.nx, self.ny = int(W / CELL), int(D / CELL)
        self.free = [[True] * self.nx for _ in range(self.ny)]

    def ij(self, x, y):
        return int((x + self.W / 2) / CELL), int((y + self.D / 2) / CELL)

    def block_box(self, x0, y0, x1, y1):
        i0, j0 = self.ij(x0, y0)
        i1, j1 = self.ij(x1, y1)
        for j in range(max(0, j0), min(self.ny, j1 + 1)):
            for i in range(max(0, i0), min(self.nx, i1 + 1)):
                self.free[j][i] = False

    def block_disc(self, x, y, r):
        self.block_box(x - r, y - r, x + r, y + r)

    def block_lane(self, a, b, half):
        L = math.hypot(b[0] - a[0], b[1] - a[1])
        n = max(1, int(L / (CELL / 2)))
        for k in range(n + 1):
            t = k / n
            self.block_disc(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, half)

    def table(self):
        """A summed-area table of the blocked cells, for is_free."""
        self.sat = [[0] * (self.nx + 1) for _ in range(self.ny + 1)]
        for j in range(self.ny):
            row = 0
            for i in range(self.nx):
                row += 0 if self.free[j][i] else 1
                self.sat[j + 1][i + 1] = self.sat[j][i + 1] + row

    def is_free(self, x0, y0, x1, y1):
        if x0 < -self.W / 2 + 0.45 or y0 < -self.D / 2 + 0.45 or x1 > self.W / 2 - 0.45 or y1 > self.D / 2 - 0.45:
            return False
        i0, j0 = self.ij(x0, y0)
        i1, j1 = self.ij(x1, y1)
        i1, j1 = min(i1, self.nx - 1), min(j1, self.ny - 1)
        S = self.sat
        return S[j1 + 1][i1 + 1] - S[j0][i1 + 1] - S[j1 + 1][i0] + S[j0][i0] == 0


def room_grid(lay):
    W, D, H = lay['size_m']
    g = Grid(W, D)
    for p in lay['pieces']:
        if p.get('note') == 'dressing (auto)':
            continue
        m = p['mesh']
        x, y, z = p['pos']
        if z > 1.2 or m.startswith(SKIP_OBST):
            continue
        b = bounds(m)
        if not b:
            g.block_disc(x, y, 0.6)
            continue
        lo, hi = b
        if z + lo[2] > 1.8:
            continue
        pad = 1.5 if m.startswith(('SM_Stair', 'SM_Landing', 'SM_Ladder', 'SM_LadderRail', 'SM_RollingLadder')) else 0.3
        g.block_box(*plan_box(x, y, p['yaw'], lo, hi, pad))
        if m.startswith(CASES):                              # the reach in front of its face (-y in its frame)
            g.block_box(*plan_box(x, y, p['yaw'], (lo[0], lo[1] - 1.1, 0), (hi[0], lo[1], 0)))
    for d in lay.get('decals', []):
        if d.get('on', 'floor') == 'floor':
            sx, sy = d.get('size_m', [2, 2])
            g.block_box(d['pos'][0] - sx / 2, d['pos'][1] - sy / 2, d['pos'][0] + sx / 2, d['pos'][1] + sy / 2)
    ports = []
    for p in lay.get('portals', []):
        if p['pos'][2] > 1.0:
            continue
        ports.append((p['pos'][0], p['pos'][1]))
        g.block_disc(p['pos'][0], p['pos'][1], 2.2)
        sp = p.get('spawn')
        if sp:
            g.block_disc(sp[0], sp[1], 1.6)
    for mk in lay.get('markers', []):
        if mk['pos'][2] < 1.6:
            g.block_disc(mk['pos'][0], mk['pos'][1], 1.0)
    for a in ports:                                          # walking lanes: to the centre and between the doors
        g.block_lane(a, (0, 0), 0.9)
        for b in ports:
            if a < b:
                g.block_lane(a, b, 0.9)
    return g


def cluster_pieces(name, x, y, yaw):
    out = []
    tops = {}
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    for item in CLUSTERS[name]:
        mesh, u, v, on = item[:4]
        ry = item[4] if len(item) > 4 else 0
        b = bounds(mesh)
        if not b:
            return None
        z = 0.0
        if on:
            ob = bounds(on)
            z = tops.get((on, round(u, 2), round(v, 2)), ob[1][2] if ob else 0.75)
        if mesh == 'SM_DocumentBox' and on == 'SM_DocumentBox':
            z = b[1][2]
        out.append([mesh, round(x + u * c - v * s, 3), round(y + u * s + v * c, 3), round(z, 3), round((yaw + ry) % 360, 1)])
        tops[(mesh, round(u, 2), round(v, 2))] = z + b[1][2]
    return out


def place(room, lay):
    g = room_grid(lay)
    W, D = lay['size_m'][:2]
    free_cells = sum(sum(r) for r in g.free)
    cap = 4 if room in ('ash-stack', 'lead-stack', 'loop-stack', 'lodestone-stack', 'long-stair', 'bindery', 'chandlery') else 14
    area = free_cells * CELL * CELL
    cap = 22 if cap == 14 and area > 450 else cap               # the great halls take more
    want = min(cap, max(1, int(area / 20)))
    chosen, pieces = [], []
    theme = THEMES[room]
    k = 0
    tries = 0
    while len(chosen) < want and tries < len(theme) * 3:
        g.table()
        name = theme[k % len(theme)]
        k += 1
        tries += 1
        best = None
        for j in range(g.ny):
            for i in range(g.nx):
                if not g.free[j][i] or (i + j) % 2:
                    continue
                x, y = -W / 2 + (i + 0.5) * CELL, -D / 2 + (j + 0.5) * CELL
                face = math.degrees(math.atan2(-x, -y)) if (x or y) else 0      # front (-y) toward the centre
                yaw = round(-face / 90) * 90 + 180
                ps = cluster_pieces(name, x, y, yaw)
                if ps is None:
                    break
                boxes = [plan_box(p[1], p[2], p[4], *bounds(p[0]), 0.25) for p in ps]
                if not all(g.is_free(*bx) for bx in boxes):
                    continue
                dmin = min([math.hypot(x - cx, y - cy) for cx, cy in chosen] or [99])
                wall = min(W / 2 - abs(x), D / 2 - abs(y))
                score = min(dmin, 12)                                 # spread out
                if best is None or score > best[0]:
                    best = (score, x, y, ps, boxes)
        if best is None:
            continue
        _, x, y, ps, boxes = best
        chosen.append((x, y))
        pieces += ps
        for bx in boxes:
            g.block_box(bx[0] - 0.4, bx[1] - 0.4, bx[2] + 0.4, bx[3] + 0.4)
    return pieces, want, free_cells * CELL * CELL


def main():
    rooms = [a for a in sys.argv[1:] if not a.startswith('--')] or list(THEMES)
    out = json.load(open(OUT, encoding='utf-8')) if os.path.exists(OUT) else {}
    for room in rooms:
        lay = json.load(open(os.path.join(LAYOUTS, room + '.json'), encoding='utf-8'))
        ps, want, area = place(room, lay)
        out[room] = ps
        print(f'{room}: {area:.0f} m2 free, {want} wanted, {len(ps)} pieces')
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(out, f, indent=0, sort_keys=True)
        f.write('\n')


if __name__ == '__main__':
    main()
