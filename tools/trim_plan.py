#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 Forasp
"""WALL TRIM FROM THE LAYOUTS (#252): each room's string courses and cornice, worked out from its layout alone, so the trim stops at
openings and runs the full length of the walls. The bands were baked into the tall wall pieces, and so they crossed the lancets'
glass, vanished over the portals and stopped short where a 3 m piece topped up a 6 m one.

For every straight wall face whose stack rises past 3 m:
  - a string course at each storey line (3, 6, 9 ... m) the stack rises 0.5 m past, and a cornice under the ceiling (the room's
    height, size_m), the full length of the face;
  - a band stops at a window or door opening and its 12 cm frame (art/kit_spec.json openings), at a portal's stone surround
    (+-1.75 m, to 4.15 m over its foot), at a gallery deck, mezzanine or landing along the face at that height, and at a column,
    post or ladder within 1.2 m of it; it runs on above an opening lower than it; pieces under 0.6 m are left out.
Round walls get none (they never had bands), nor does Reaction Mass (its own look).

    python -I tools/trim_plan.py [--draw DIR] [room ...]      the runs as JSON (stdout), and an elevation page per room with --draw
art/blender/scripts/build_trim.py builds SM_Trim_<Room> from plan(); tools/trim_layouts.py puts it into the layout."""

import json, glob, os, math, re, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LAY = os.path.join(ROOT, 'art', 'layouts')
SPEC = json.load(open(os.path.join(ROOT, 'art', 'kit_spec.json'), encoding='utf-8'))['architecture']['openings']
FRAME = 0.12
SKIP = {'reaction-mass'}
def cls(m):
    for k in ('Lancet_W4', 'Clerestory_W3', 'Door_D1', 'Door_D2', 'Arch_A2G', 'Arch_A2', 'Window_W1', 'Window_W2', 'Arch_A1'):
        if k in m: return k.split('_')[-1]
def size(m):
    if 'Round' in m: return None
    w = 2.0 if '_2m' in m else 4.0
    if m.endswith('_9'): h = 9.0
    elif 'Portal' in m or 'Door_D2_4m' in m or m.endswith('_6') or 'Tall' in m: h = 6.0
    else: h = 3.0
    return w, h
def opening(c):
    o = SPEC[c]; return o['width'], o['sill'], o['height']
def room_plan(L):
    top = float(L['size_m'][2])
    F = {}
    for p in L['pieces']:
        m = p['mesh']; x, y, z = p['pos']
        if not m.startswith('SM_Wall') or z < -0.01 or z >= top or size(m) is None: continue
        yaw = round(p['yaw']) % 360
        if yaw % 90: continue
        ax = 0 if yaw in (0, 180) else 1
        F.setdefault((ax, round(y if ax == 0 else x, 2), yaw), []).append(p)
    faces = []
    for (ax, off, yaw), ps in F.items():
        segs = []
        for p in ps:
            w, h = size(p['mesh']); s = p['pos'][0] if ax == 0 else p['pos'][1]; z0 = p['pos'][2]
            segs.append((s - w / 2, s + w / 2, z0, z0 + h, p))
        if max(z1 for *_, z1, _ in segs) <= 3.01: continue
        lo, hi = min(a for a, *_ in segs), max(b for _, b, *_ in segs)
        lines = [3.0 * k for k in range(1, int(math.ceil(top / 3.0))) if 3.0 * k < top - 0.4] + [top]
        cuts = {}
        def cut(z, a, b): cuts.setdefault(round(z, 2), []).append((a, b))
        for a, b, z0, z1, p in segs:
            m = p['mesh']; s = (a + b) / 2; c = cls(m)
            if c:
                ow, sill, oh = opening(c)
                for z in lines:
                    if z0 + sill - FRAME <= z <= z0 + sill + oh + FRAME + (0.3 if SPEC[c].get('round_top') or c == 'W4' else 0): cut(z, s - ow / 2 - FRAME, s + ow / 2 + FRAME)
            if 'Portal' in m:
                for z in lines:
                    if z0 - 0.01 <= z <= z0 + 4.15: cut(z, s - 1.75, s + 1.75)
        decks = []
        for p in L['pieces']:
            m = p['mesh']; x, y, z = p['pos']
            dist = abs((y if ax == 0 else x) - off)
            s = x if ax == 0 else y
            if m.startswith(('SM_Gallery', 'SM_Landing', 'SM_Mezzanine')) and 'Round' not in m and dist < 2.6:
                if (round(p['yaw']) % 180 == 0) != (ax == 0): continue          # a deck along this face, not one meeting it
                mw = re.search(r'_(\d+)p(\d+)m', m) or re.search(r'_(\d+)m', m)
                w = float(mw.group(1) + ('.' + mw.group(2) if mw.lastindex == 2 else '')) if mw else 4.0
                decks.append((s - w / 2, s + w / 2, z)); cut(z, s - w / 2, s + w / 2)
            elif any(k in m for k in ('Column', 'Ladder', 'SM_Post_', 'Pilaster')) and dist < 1.2:
                tall = 6.0 if '6m' in m else 3.0
                for zz in lines:
                    if z - 0.01 <= zz <= z + tall + 0.1: cut(zz, s - 0.35, s + 0.35)
        runs = []
        step = 0.05; n = int(round((hi - lo) / step))
        for z in lines:
            kind = 'cornice' if z == top else 'string'
            cur = None
            for i in range(n + 1):
                s = lo + i * step
                stack = max([z1 for a, b, z0, z1, _ in segs if a - 1e-6 <= s <= b + 1e-6] or [0])
                ok = (stack >= z - 1e-6) if kind == 'cornice' else (stack >= z + 0.5)
                ok = ok and not any(a <= s <= b for a, b in cuts.get(round(z, 2), []))
                if ok and cur is None: cur = s
                if (not ok or i == n) and cur is not None:
                    e = s if ok else s - step
                    if e - cur >= 0.6: runs.append({'kind': kind, 'z': z, 's': [round(cur, 2), round(e, 2)]})
                    cur = None
        faces.append({'ax': ax, 'off': off, 'yaw': yaw, 'lo': lo, 'hi': hi, 'segs': segs, 'decks': decks, 'runs': runs})
    return top, faces


def plan(room):
    """The room's band runs for the builder: each with its face (ax, the axis along it; n, the normal into the room; off, the
    face's place along n), its kind and height, and its span s along ax. [] for a room with none."""
    if room in SKIP:
        return []
    try:
        L = json.load(open(os.path.join(LAY, room + '.json'), encoding='utf-8'))
    except (OSError, ValueError):
        return []
    if not isinstance(L, dict) or 'pieces' not in L or 'size_m' not in L:
        return []
    _, faces = room_plan(L)
    out = []
    for fc in faces:
        a = math.radians(fc['yaw'])
        n = (round(math.sin(a), 6), round(-math.cos(a), 6), 0.0)         # a wall's room side is its local -y
        ax = (1.0, 0.0, 0.0) if fc['ax'] == 0 else (0.0, 1.0, 0.0)
        face = fc['off'] + 0.15 * (n[1] if fc['ax'] == 0 else n[0])        # the room face, half a wall in from its line
        off = face * (n[1] if fc['ax'] == 0 else n[0])
        for r in fc['runs']:
            out.append(dict(r, ax=list(ax), n=list(n), off=round(off, 4)))
    return out


def limewash(room):
    L = json.load(open(os.path.join(LAY, room + '.json'), encoding='utf-8'))
    return any('Limewash' in p['mesh'] for p in L['pieces'])


def rooms():
    return sorted(f[:-5] for f in os.listdir(LAY) if f.endswith('.json') and f[:-5] not in SKIP)


if __name__ == '__main__':
    args = sys.argv[1:]
    draw = args[args.index('--draw') + 1] if '--draw' in args else None
    names = [a for a in args if not a.startswith('--') and a != draw] or rooms()
    if draw:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import trim_elevations
        trim_elevations.draw(names, draw)
    print(json.dumps({r: plan(r) for r in names}, indent=1))
