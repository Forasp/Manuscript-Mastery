#!/usr/bin/env python3
"""Dressing hand-off for Room re-layout: per room, the new prop meshes its picks use, with their real footprints
(from art/layouts/props/<SM_Name>.json, written by fit_prop.py) and what they add to the room's budget.

    python -I art/tools/dressing_handoff.py [--round 1] [--md out.md]

Round 1 reads game core's picks (art/reviews/dressing-floor-34165985/dressing_picks.json: "mesh", "where": "disc x,z"
in engine-world coordinates); a pick's mesh SM_X maps to the variants SM_X_1, SM_X_2 fitted here. Each variant's
reserve disc is its own disc_radius (half the footprint diagonal + 0.5 m), replacing the picks' size/2 + 0.5 guess.

Budget per room (added by the new meshes only): triangles per instance, one draw call per distinct mesh (instanced),
and GPU texture memory per distinct set: 3 maps x size² x 4 B x 4/3 (mips) = 16 MiB at 1024², 4 MiB at 512².
"""
import argparse
import glob
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
PICKS = os.path.join(ART, 'reviews', 'dressing-floor-34165985', 'dressing_picks.json')
PROPS = os.path.join(ART, 'layouts', 'props')


def props():
    return {os.path.basename(p)[:-5]: json.load(open(p, encoding='utf-8')) for p in glob.glob(os.path.join(PROPS, '*.json'))}


def round1(P):
    picks = json.load(open(PICKS, encoding='utf-8'))
    rows = []
    for room, v in picks.items():
        for pk in v['picks']:
            if pk['kind'] != 'NEW':
                continue
            vs = sorted(k for k in P if k.rsplit('_', 1)[0] == pk['mesh'])
            if not vs:
                continue
            rows.append((room, pk['name'], pk['mesh'], pk['where'], [(k, P[k]) for k in vs]))
    return rows


FIT2 = os.path.join(ART, 'concepts', 'dressing', 'round2_fit.json')
AUDIT = os.path.join(ART, 'reviews', 'dressing-floor-34165985', 'floor_audit.json')


def free_discs():
    """{room: [open discs (x, z, r), largest first]} from the floor audit, less the discs round 1's picks reserved."""
    import re
    audit = json.load(open(AUDIT, encoding='utf-8'))
    picks = json.load(open(PICKS, encoding='utf-8'))
    out = {}
    for room, a in audit.items():
        used = []
        for pk in picks.get(room, {}).get('picks', []):
            nums = [float(v) for v in re.findall(r'-?\d+\.\d+', pk.get('where', ''))]
            used += list(zip(nums[0::2], nums[1::2]))
        ds = [(d['x'], d['z'], d['r']) for d in a.get('open_discs', [])
              if all((d['x'] - ux) ** 2 + (d['z'] - uz) ** 2 > 0.25 for ux, uz in used)]
        out[room] = sorted(ds, key=lambda d: -d[2])
    return out


def round2_md(P):
    """Round 2: no picks yet (Room re-layout places them); per room, each fitted piece with its footprint and disc."""
    fit = json.load(open(FIT2, encoding='utf-8'))
    out = ['# Dressing hand-off, round 2 (art)', '',
           'Per room: each hero piece fitted so far (art/concepts/dressing/round2_fit.json), its real footprint and reserve',
           'disc radius. Blender x0..x1 / y0..y1 from the origin (bottom centre of the footprint; --wall pieces: of the back',
           'face, back at y = 0). Engine (kit_layout.to_engine): Blender (x, y, z) is (-x, z, y). Placement ("where") is Room',
           "re-layout's; 'where' proposes the largest free disc of the 34165985 floor audit (open_discs, less round 1's",
           "pick discs) that holds the piece's reserve radius, biggest pieces first, in engine-world x,z like round 1's picks.",
           '',
           '| Room | Piece | Mesh | W x D x H m | footprint x0,x1,y0,y1 | wall | tris | tex | disc r | where (proposed) |',
           '|---|---|---|---|---|---|---:|---:|---:|---|']
    budget = {}
    discs = free_discs()
    fitted = sorted((f for f in fit if f['mesh'] in P), key=lambda f: -P[f['mesh']]['disc_radius'])
    where = {}
    for f in fitted:                                 # the biggest pieces take the biggest free discs first
        p = P[f['mesh']]
        if f['room'] == 'shared':
            where[f['mesh']] = 'surface clutter (kit-style, on tables and shelves)'
        elif p['wall']:
            where[f['mesh']] = 'wall: against a free wall run'
        else:
            free = discs.get(f['room'], [])
            ok = [d for d in free if d[2] >= p['disc_radius']]
            if ok:
                d = ok[0]
                free.remove(d)
                where[f['mesh']] = f'disc {d[0]:.2f},{d[1]:.2f}'
            else:
                where[f['mesh']] = 'no free audit disc: your pick'
    for f in fit:
        p = P.get(f['mesh'])
        if not p:
            continue
        out.append(f"| {f['room']} | {f['piece']} | {f['mesh']} | {p['width']:.2f} x {p['depth']:.2f} x {p['height']:.2f} | "
                   f"{', '.join(f'{v:.2f}' for v in p['footprint'])} | {'yes' if p['wall'] else ''} | {p['tris']} | "
                   f"{p.get('texture_set', 1024)} | {p['disc_radius']:.2f} | {where[f['mesh']]} |")
        b = budget.setdefault(f['room'], [0, 0, 0.0])
        b[0] += 1
        b[1] += p['tris']
        t = p.get('texture_set', 1024)
        b[2] += 3 * t * t * 4 * 4 / 3 / 2 ** 20
    r1 = {}
    for room, name, mesh, wh, vs in round1(P):        # round 1: one variant per pick, 16 MiB each at 1024²
        r1[room] = r1.get(room, 0.0) + 3 * 1024 * 1024 * 4 * 4 / 3 / 2 ** 20
    out += ['', '## Added per room (one of each round-2 piece, plus one variant of each round-1 pick)', '',
            '| Room | Round-2 meshes (draw calls) | Round-2 tris | Round-2 MiB | Round-1 MiB | Total MiB (information; no per-room cap) |',
            '|---|---:|---:|---:|---:|---:|']
    for room, (n, t, m) in sorted(budget.items()):
        tot = m + r1.get(room, 0.0)
        out.append(f"| {room} | {n} | {t} | {m:.1f} | {r1.get(room, 0.0):.1f} | {tot:.1f} |")
    return '\n'.join(out) + '\n'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--md', default=None)
    ap.add_argument('--round', type=int, default=1)
    a = ap.parse_args()
    P = props()
    if a.round == 2:
        text = round2_md(P)
        if a.md:
            open(a.md, 'w', encoding='utf-8', newline='\n').write(text)
        print(text)
        return
    rows = round1(P)
    out = ['# Dressing hand-off, round 1 (art, 2026-12-06)', '',
           'Footprints are Blender x0..x1 (width) and y0..y1 (depth, front toward -Y) from the origin, the bottom centre of',
           'the footprint (wall pieces: of the back face). In the engine (kit_layout.to_engine) Blender (x, y, z) is',
           '(-x, z, y): front toward -Z. disc r = the reserve radius to use at the pick\'s "where".', '',
           '| Room | Pick | Variants (W x D x H m, tris, disc r) | where |', '|---|---|---|---|']
    budget = {}
    for room, name, mesh, where, vs in rows:
        cells = '; '.join(f"{k} {p['width']:.2f}x{p['depth']:.2f}x{p['height']:.2f}, {p['tris']}, r {p['disc_radius']:.2f}" for k, p in vs)
        out.append(f'| {room} | {name} | {cells} | {where} |')
        b = budget.setdefault(room, {'meshes': set(), 'tris_each': []})
        for k, p in vs:
            b['meshes'].add((k, p.get('texture_set', 1024)))
            b['tris_each'].append(p['tris'])
    out += ['', '## Added budget per room (if both variants of each pick are used)', '',
            '| Room | New meshes (draw calls) | Tris per instance (max) | Texture MiB (with mips) |', '|---|---:|---:|---:|']
    for room, b in sorted(budget.items()):
        n = len(b['meshes'])
        mib = sum(3 * t * t * 4 * 4 / 3 / 2 ** 20 for _, t in b['meshes'])    # 3 maps, RGBA8, with mips
        out.append(f"| {room} | {n} | {max(b['tris_each'])} | {mib:.1f} |")
    text = '\n'.join(out) + '\n'
    if a.md:
        open(a.md, 'w', encoding='utf-8', newline='\n').write(text)
    print(text)


if __name__ == '__main__':
    main()
