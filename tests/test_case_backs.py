#!/usr/bin/env python3
"""NO WALL SHOWS BEHIND A BOOKCASE'S SHELVES (tools/case_backs.py). On a small made-up case: a frame that starts 10 cm in
front of the back panel gets a strip on each of its four edges, facing in; one that shows its back there gets none, since a
mesh is drawn from its front alone; the strips come after what was there, and a closed case stays as it is. Then every
committed bookcase: no edge of its panel still lacks a strip, and its lower levels carry the same ones. Exit 1 otherwise."""
import json
import os
import re
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'tools'))
import case_backs as C   # noqa: E402

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAIL', what)


def quad(v, idx, corners, n):
    """A rectangle facing n, as the compiler writes one (the case turned half round)."""
    base = len(v)
    v.extend((-x, y, -z, -n[0], n[1], -n[2], 0.0, 0.0) for x, y, z in corners)
    a, b, c = corners[:3]
    e, g = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
    cr = (e[1] * g[2] - e[2] * g[1], e[2] * g[0] - e[0] * g[2], e[0] * g[1] - e[1] * g[0])
    idx.extend(base + i for i in ((0, 1, 2, 0, 2, 3) if sum(p * q for p, q in zip(cr, n)) > 0 else (0, 2, 1, 0, 3, 2)))


def toy(face):
    """A 1 x 2 m panel and a frame round it from 10 cm in front of it, facing in (1) or out (-1)."""
    v, idx = [], []
    quad(v, idx, [(-.5, 0, .03), (.5, 0, .03), (.5, 2, .03), (-.5, 2, .03)], (0, 0, 1))
    for s in (-1, 1):
        quad(v, idx, [(s * .51, -.2, .13), (s * .51, -.2, .5), (s * .51, 2.2, .5), (s * .51, 2.2, .13)], (-s * face, 0, 0))
    for y, s in ((2.01, 1), (-.01, -1)):
        quad(v, idx, [(-.7, y, .13), (.7, y, .13), (.7, y, .5), (-.7, y, .5)], (0, -s * face, 0))
    return C.write(1, v, idx, b'', b'')


shut, back = toy(1), toy(-1)
strips = C.strips_of(shut, (-.5, .5))
check(sorted({tuple(round(c) for c in f[0][3:6]) for f, _ in strips}) == [(-1, 0, 0), (0, -1, 0), (0, 0, -1), (0, 1, 0), (1, 0, 0)],
      'a frame 10 cm off its panel: the panel widened to it, and a strip on each edge facing in')
closed = C.with_strips(shut, strips)
_, v0, i0, _, _ = C.read(shut)
_, v1, i1, _, _ = C.read(closed)
check(v1[:len(v0)] == v0 and i1[:len(i0)] == i0, 'the strips come after the vertices and triangles that were there')
check(not C.strips_of(closed, (-.5, .5)), 'a closed case gets no more strips')
check(not C.strips_of(back, (-.5, .5)), 'a frame seen from its back does not count as a side')

cases = lower = 0
for f in sorted(os.listdir(C.CASES)):
    name = 'SM_Bookcase_' + f[:-5]
    path = os.path.join(C.ASSETS, name + '.bmesh')
    if not f.endswith('.json') or not os.path.exists(path):
        continue
    cases += 1
    check(C.close_case(C.ASSETS, name, write_out=False) == 0, name + ': its back is open (python tools/case_backs.py closes it)')
    # what was added is the end of the mesh, four vertices a strip, and a lower level ends in the same ones
    ver, v, idx, tex, tail = C.read(open(path, 'rb').read())
    opening = json.load(open(os.path.join(C.CASES, f), encoding='utf-8'))['opening']
    for g in sorted(os.listdir(C.ASSETS)):
        if re.match(re.escape(name) + r'_LOD\d+\.bmesh$', g):
            low = C.read(open(os.path.join(C.ASSETS, g), 'rb').read())[1]
            n = 0
            while n < min(len(v), len(low)) and low[-1 - n] == v[-1 - n]:
                n += 1
            n //= 4
            bare = C.write(ver, v[:len(v) - 4 * n], idx[:len(idx) - 6 * n], tex, tail)
            lower += 1
            check(len(C.strips_of(bare, opening, C.reach_of(f[:-5]))) == n if C.reach_of(f[:-5]) > 0 else n == 0, g + ': its strips differ')
print(f'case backs: {cases} bookcases, {lower} lower levels with the same strips, {len(bad)} failures')
sys.exit(1 if bad else 0)
