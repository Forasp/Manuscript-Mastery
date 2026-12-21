#!/usr/bin/env python3
"""Reaction Mass's shell, re-tiled so nothing overlaps (the author on v0.1.23: "lots of z-fighting in the walls and overlapping
geometry"). Rewrites only the walls, floors and ceilings of art/layouts/reaction-mass.json; everything else is kept.

The first layout spread 4 m wall pieces evenly over each wall, so neighbours overlapped (0.7 m on a wing's side, 1.7 m on the
entrance wall) 2 cm apart, and the wing floors and ceilings lay over the hub's 3 mm apart: coplanar faces, z-fighting. Here:
  - every wall is the kit's plain SM_Wall_Plaster_2m_Tall (2 x 6 m, 0.3 m thick: no cornice), laid end to end from the end a
    player sees (a wing's mouth, the door's edge), the last piece running on past the wall's far end, behind the wall it meets
    (out of the room); a wing's end wall is centred (3.9 m in two pieces, 5 cm past each side wall's outer face);
  - walls on one line (the entrance wall and the Baldr and Fallen wings' south walls) are one run;
  - floors and ceilings are one 4 m grid, axis-aligned, every cell the room's floor touches, no two overlapping.
The numbers are the approved plan's (reaction_mass_plan.py in the notes): A 8, W 3.3, L 7, T 0.3; the layout's origin DY -7.5.

    python tools/rm_shell.py [art/layouts/reaction-mass.json]
"""
import json
import math
import os
import sys

A, W, L, T, DY = 8.0, 3.3, 7.0, 0.3, -7.5
S = 2 * A * math.tan(math.pi / 8)
PIECE = 2.0
WINGS = {'Fallen': 0, 'Mímir': 45, 'Loki': 90, 'Skadi': 135, 'Baldr': 180}
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def v(x, y): return (float(x), float(y))
def add(p, q, k=1.0): return (p[0] + q[0] * k, p[1] + q[1] * k)
def sub(p, q): return (p[0] - q[0], p[1] - q[1])
def dot(p, q): return p[0] * q[0] + p[1] * q[1]
def norm(p): return math.hypot(*p)


def walls():
    """(anchor, toward, length, name, inward, centred): each run of wall, laid from `anchor` along `toward` for `length`."""
    out = []
    hub = [v(A, 0), v(A, S / 2), v(S / 2, A), v(-S / 2, A), v(-A, S / 2), v(-A, 0)]
    names = ['Fallen', 'Mímir', 'Loki', 'Skadi', 'Baldr']
    for fi, (p, q) in enumerate(zip(hub[:-1], hub[1:])):
        name = names[fi]
        a = math.radians(WINGS[name]); u = v(math.cos(a), math.sin(a)); vv = v(-u[1], u[0])
        flen = norm(sub(q, p)); d = (sub(q, p)[0] / flen, sub(q, p)[1] / flen)
        if fi in (0, 4):
            lo = v(A if fi == 0 else -A, 0.0); start = add(lo, vv, (W / 2) * (1 if fi == 0 else -1))
        else:
            start = ((p[0] + q[0]) / 2, (p[1] + q[1]) / 2)
        inward_face = v(-d[1], d[0])                  # the hub's faces run counter-clockwise: the room is on their left
        t_open = dot(sub(start, p), d)
        a0, a1 = t_open - W / 2, t_open + W / 2
        if a0 > 0.05:                                 # from the wing's mouth back toward the face's start
            out.append((add(p, d, a0), (-d[0], -d[1]), a0, f'hub face {fi} a', inward_face, False))
        if a1 < flen - 0.05:
            out.append((add(p, d, a1), d, flen - a1, f'hub face {fi} b', inward_face, False))
        for sgn in (1, -1):
            off = (vv[0] * sgn * (W / 2 + T / 2), vv[1] * sgn * (W / 2 + T / 2))
            s0 = add(start, off)
            if abs(s0[1] + T / 2) < 1e-6:            # on the entrance wall's line: laid with it, below
                continue
            out.append((s0, u, L + T, f'{name} wing side {"L" if sgn > 0 else "R"}', (-vv[0] * sgn, -vv[1] * sgn), False))
        e0 = add(add(start, u, L + T / 2), vv, -(W / 2 + T))
        out.append((e0, vv, W + 2 * T, f'{name} wing end', (-u[0], -u[1]), True))
    # the entrance wall's line, from each side of the door out to the outer face of that end's wing end wall
    for sgn, wing in ((-1, 'Baldr'), (1, 'Fallen')):
        out.append((v(2.0 * sgn, -T / 2), v(sgn, 0), (A + L + T) - 2.0, f'entrance wall {"W" if sgn < 0 else "E"} and the {wing} wing\'s south wall',
                    v(0, 1), False))
    return out


def yaw_facing(f):                                    # a piece facing f (into the room): the kit's yaw (north wall 0, east -90)
    return round(math.degrees(math.atan2(f[0], -f[1])), 2)


def in_floor(p):
    """On the room's floor: the hub (inside the half octagon, north of the entrance wall) or a wing's hallway."""
    x, y = p
    if 0 <= y <= A and abs(x) <= A and (abs(x) + y) * math.cos(math.pi / 4) <= A:   # the hub: inside the half octagon
        return True
    hub = [v(A, 0), v(A, S / 2), v(S / 2, A), v(-S / 2, A), v(-A, S / 2), v(-A, 0)]
    names = ['Fallen', 'Mímir', 'Loki', 'Skadi', 'Baldr']
    for fi, (p0, q0) in enumerate(zip(hub[:-1], hub[1:])):
        a = math.radians(WINGS[names[fi]]); u = v(math.cos(a), math.sin(a)); vv = v(-u[1], u[0])
        if fi in (0, 4):
            start = add(v(A if fi == 0 else -A, 0.0), vv, (W / 2) * (1 if fi == 0 else -1))
        else:
            start = ((p0[0] + q0[0]) / 2, (p0[1] + q0[1]) / 2)
        r = sub(p, start)
        if -0.01 <= dot(r, u) <= L and abs(dot(r, vv)) <= W / 2:
            return True
    return False


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'art', 'layouts', 'reaction-mass.json')
    lay = json.load(open(path, encoding='utf-8'))
    keep = [p for p in lay['pieces'] if not p['mesh'].startswith(('SM_Wall_Plaster', 'SM_Floor_', 'SM_Ceiling_'))]
    shell = []
    for anchor, d, length, name, inward, centred in walls():
        k = max(1, math.ceil(length / PIECE - 1e-6))
        first = (length - k * PIECE) / 2 if centred else 0.0      # (a centred run: as much past each end)
        for j in range(k):
            t = first + PIECE * (j + 0.5)
            c = add(anchor, d, t)
            shell.append(dict(mesh='SM_Wall_Plaster_2m_Tall', pos=[round(c[0], 3), round(c[1] + DY, 3), 0.0], yaw=yaw_facing(inward),
                              note=f'{name} (end to end, 2 m pieces: no overlaps)'))
    cells = []
    for cx in range(-14, 15, 4):
        for cy in range(2, 17, 4):
            pts = [(cx + dx, cy + dy) for dx in (-1.9, -1, 0, 1, 1.9) for dy in (-1.9, -1, 0, 1, 1.9)]
            if any(in_floor(q) for q in pts):
                cells.append((cx, cy))
    for cx, cy in cells:
        shell.append(dict(mesh='SM_Floor_Stone_4m', pos=[float(cx), cy + DY, 0.0],
                          yaw=90.0 if abs(cx) <= 2 and cy + DY > 0.5 else 0.0,      # (Loki's wing runs north: the deck's red line along it)
                          note='floor (one 4 m grid: no overlaps)'))
        shell.append(dict(mesh='SM_Ceiling_Limewash_4m', pos=[float(cx), cy + DY, 6.0], yaw=0.0, note='ceiling (one 4 m grid: no overlaps)'))
    lay['pieces'] = shell + keep
    lay.setdefault('notes', [])
    note = ('The shell re-tiled by tools/rm_shell.py (the author on v0.1.23, z-fighting): walls end to end in 2 m pieces from the '
            'side a player sees, floors and ceilings on one 4 m grid; no two coplanar pieces overlap.')
    if isinstance(lay['notes'], list) and note not in lay['notes']:
        lay['notes'].append(note)
    open(path, 'w', encoding='utf-8', newline='\n').write(json.dumps(lay, indent=1, ensure_ascii=False) + '\n')
    print(f'reaction-mass shell: {sum(1 for p in shell if p["mesh"].startswith("SM_Wall"))} wall pieces, {len(cells)} floor and ceiling cells')


if __name__ == '__main__':
    main()
