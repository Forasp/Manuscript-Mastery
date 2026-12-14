#!/usr/bin/env python3
"""NO OVERLAPPING CASES OR FURNITURE (the playtest 2026-11-27b #3: "many shelves are overlapping").

For every room layout (art/layouts/<room>.json), every bookcase and piece of furniture that stands on a floor is
reduced to its footprint (the union of its kit collision boxes, project/assets/<mesh>.colliders.json, or art's
footprint table when it has one: art/layouts/footprints.json, {mesh: [width_x, depth_z]} in metres), turned by its
yaw, and every pair in one room that overlaps by more than TOLERANCE in plan (and shares height) is reported.

  python tools/check_overlaps.py [--room vestibule] [--tolerance 0.02]

Exit code: the number of overlapping pairs (0 = clean), so a test can run it."""
import argparse
import glob
import json
import math
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FURNITURE = ('SM_Bookcase', 'SM_LibraryTable', 'SM_CirculationDesk', 'SM_Workbench', 'SM_Desk', 'SM_Lectern', 'SM_Cabinet',
             'SM_Press', 'SM_Chest', 'SM_MapDrawer', 'SM_Carrel', 'SM_Fireplace', 'SM_ReadingChair', 'SM_Shelf', 'SM_Rack',
             'SM_Case', 'SM_StandingPress', 'SM_ThreadCabinet', 'SM_Globe', 'SM_Orrery')
TOGETHER = {frozenset(('SM_GlobeStand', 'SM_Globe'))}   # one stands on the other, as made


def footprint(mesh, table, cache={}):
    """(cx, cz, hx, hz, y0, y1) in the piece's own frame, or None."""
    if mesh in cache:
        return cache[mesh]
    out = None
    if mesh in table:
        w, d = table[mesh][:2]
        h = table[mesh][2] if len(table[mesh]) > 2 else 2.4
        out = (0.0, 0.0, w / 2, d / 2, 0.0, h)
    else:
        p = os.path.join(ROOT, 'project', 'assets', mesh + '.colliders.json')
        if os.path.exists(p):
            boxes = [c for c in json.load(open(p, encoding='utf-8')).get('list', []) if c.get('half')]
            if boxes:
                lo = [min(c['pos'][a] - c['half'][a] for c in boxes) for a in range(3)]
                hi = [max(c['pos'][a] + c['half'][a] for c in boxes) for a in range(3)]
                # engine local frame: x, y up, z; art layouts are Blender (x, y, z up), engine (-x, z, y)
                out = ((lo[0] + hi[0]) / 2, (lo[2] + hi[2]) / 2, (hi[0] - lo[0]) / 2, (hi[2] - lo[2]) / 2, lo[1], hi[1])
    cache[mesh] = out
    return out


def corners(p, fp):
    """The footprint's four corners in the layout's plan (Blender x, y), the piece turned by its yaw."""
    cx, cz, hx, hz = fp[:4]
    a = math.radians(p.get('yaw', 0) or 0)
    ca, sa = math.cos(a), math.sin(a)
    out = []
    for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
        # engine local (x, z) -> Blender local (x, y) = (-x, z) (tools/kit_layout.py to_engine): a case's back face at
        # its origin, its front -Y
        lx, ly = -(cx + sx * hx), cz + sz * hz
        out.append((p['pos'][0] + lx * ca - ly * sa, p['pos'][1] + lx * sa + ly * ca))
    return out


def overlap(a, b, tol):
    """Separating axis test of two convex quads in plan: the overlap depth along the best axis (<= 0: apart)."""
    best = None
    for poly in (a, b):
        for i in range(4):
            x0, y0 = poly[i]
            x1, y1 = poly[(i + 1) % 4]
            nx, ny = y0 - y1, x1 - x0
            ln = math.hypot(nx, ny) or 1.0
            nx, ny = nx / ln, ny / ln
            pa = [x * nx + y * ny for x, y in a]
            pb = [x * nx + y * ny for x, y in b]
            d = min(max(pa), max(pb)) - max(min(pa), min(pb))
            if best is None or d < best:
                best = d
    return best


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--room', default='')
    ap.add_argument('--tolerance', type=float, default=0.02)
    a = ap.parse_args()
    tp = os.path.join(ROOT, 'art', 'layouts', 'footprints.json')
    table = json.load(open(tp, encoding='utf-8')) if os.path.exists(tp) else {}
    table = {k: v for k, v in table.items() if not k.startswith('_')}
    bad = 0
    for path in sorted(glob.glob(os.path.join(ROOT, 'art', 'layouts', '*.json'))):
        rid = os.path.basename(path)[:-5]
        if a.room and rid != a.room:
            continue
        try:
            L = json.load(open(path, encoding='utf-8'))
        except ValueError:
            continue
        if not isinstance(L, dict) or 'pieces' not in L:
            continue
        pieces = []
        for i, p in enumerate(L['pieces']):
            if not p['mesh'].startswith(FURNITURE):
                continue
            fp = footprint(p['mesh'], table)
            if not fp:
                continue
            z = p['pos'][2]
            pieces.append((i, p, corners(p, fp), z + fp[4], z + fp[5]))
        for x in range(len(pieces)):
            for y in range(x + 1, len(pieces)):
                i, p, ca, a0, a1 = pieces[x]
                j, q, cb, b0, b1 = pieces[y]
                if min(a1, b1) - max(a0, b0) <= 0.05:
                    continue                                   # one above the other (a gallery's case over the floor's)
                if frozenset((p['mesh'], q['mesh'])) in TOGETHER:
                    continue
                d = overlap(ca, cb, a.tolerance)
                if d > a.tolerance:
                    bad += 1
                    print(f'{rid}: {p["mesh"]} #{i} at {p["pos"]} and {q["mesh"]} #{j} at {q["pos"]} overlap by {d:.2f} m')
    print(f'overlapping pairs: {bad}')
    return bad


if __name__ == '__main__':
    sys.exit(min(main(), 125))
