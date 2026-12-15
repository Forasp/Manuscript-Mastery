#!/usr/bin/env python3
"""CLOSE A BOOKCASE'S BACK: the import step's rule for the themed bookcases (the wall showed behind their shelves).

art/blender/scripts/fit_whole_bookcase.py lays a flat back panel exactly the size of the case's opening, 3 cm off the wall.
In many designs the frame's own sides, top and bottom begin further forward, and through the slot between the two the wall
showed. Here, once a .glb has become a .bmesh, the missing strips are added: along each edge of the panel, slice by slice,
the panel is widened to just behind the case's own side, and from there a strip runs forward to where that side begins.
Nothing is added where the frame already reaches the panel.
The strips wear the panel's own wood, its picture folded forward at the edge.

tools/import_kit.py applies it to what the importer wrote, and tools/check_bmesh_fresh.py to what it compiles before it
compares, so a case imported again comes out the same. The .glb files, the colliders, the sockets, the slots and the
materials are not touched, and no vertex the compiler wrote changes. The same mesh in gives the same bytes out, and a case
already closed is left as it is. Standard library only.

    python tools/case_backs.py            # close every committed case that is not closed yet (and say which)
    python tools/case_backs.py --check    # exit 1 if any is not
"""
import json
import math
import os
import re
import sys
import struct

SLICE = 0.05            # m: a strip's length along the edge
STEP = 0.01             # m: how finely the frame's beginning is looked for
REACH = (0.03, 0.07, 0.12)   # m: a side this close outside the opening is the case's side; the nearest reach that finds one
LAP = 0.03              # m: a strip runs this far on, past the frame's edge, and further the further out the frame stands
DEEP = 0.35             # m: no strip reaches further forward than this
FAR = REACH[-1] + 0.01  # m: and a strip laid behind the furthest of them is still found
THIN = 0.003            # m: a gap beside the panel no wider than this is left
BEHIND = 0.004          # m: a strip lies this far behind the face of the case's side, so the two never share a plane
# SIDES MEANT TO BE SEEN THROUGH (the concept art: glass, lenses, iron bars, open tracery), by design, every size of it: the
# furthest a strip may reach (m). A few centimetres beside the panel hide the wall at the back corners and cover none of it;
# 0: no strips at all
SEE_THROUGH = {'Orrery_1': 0.04, 'LensRoom_1': 0.06, 'OwnTimelineWing_1': 0.04, 'LensRoom_3': 0.0, 'LeadStack_1': 0.0}

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, 'project', 'assets')
CASES = os.path.join(ROOT, 'art', 'layouts', 'bookcases')


def read(d):
    magic, ver, nv, ni, nt = struct.unpack('<4sIIII', d[:20])
    assert magic == b'BMSH'
    v = [struct.unpack_from('<8f', d, 20 + 32 * i) for i in range(nv)]
    o = 20 + 32 * nv
    idx = list(struct.unpack_from('<%dH' % ni, d, o))
    o += 2 * ni + (2 if ni % 2 else 0)
    return ver, v, idx, d[o:o + nt], d[o + nt:]


def write(ver, v, idx, tex, tail):
    out = [struct.pack('<4sIIII', b'BMSH', ver, len(v), len(idx), len(tex))]
    out += [struct.pack('<8f', *p) for p in v]
    out.append(struct.pack('<%dH' % len(idx), *idx))
    if len(idx) % 2:
        out.append(b'\0\0')
    return b''.join(out) + tex + tail


def panel(v, idx, opening):
    """The laid back panel: (x0, x1, y0, y1, z, uv(x, y)) from its front face, or None."""
    best = None
    for k in range(0, len(idx), 3):
        a, b, c = (v[i] for i in idx[k:k + 3])
        z = (a[2] + b[2] + c[2]) / 3
        if z > 0.06 or z < 0.0 or max(abs(p[2] - z) for p in (a, b, c)) > 1e-3 or min(p[5] for p in (a, b, c)) < 0.97:
            continue
        area = abs((b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])) / 2
        x0, x1 = min(p[0] for p in (a, b, c)), max(p[0] for p in (a, b, c))
        y0, y1 = min(p[1] for p in (a, b, c)), max(p[1] for p in (a, b, c))
        if abs(x0 - opening[0]) > 0.006 or abs(x1 - opening[1]) > 0.006:
            continue                                    # (the panel's two triangles each span the whole opening)
        if best is None or (round(z, 3), area) > (round(best[0], 3), best[1]):
            best = (z, area, x0, x1, y0, y1, a, b, c)
    if not best:
        return None
    z, _, x0, x1, y0, y1, a, b, c = best
    det = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])

    def uv(x, y):
        s = ((x - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (y - a[1])) / det
        t = ((b[0] - a[0]) * (y - a[1]) - (x - a[0]) * (b[1] - a[1])) / det
        return (a[6] + s * (b[6] - a[6]) + t * (c[6] - a[6]), a[7] + s * (b[7] - a[7]) + t * (c[7] - a[7]))
    return x0, x1, y0, y1, z, uv


def strips_of(data, opening, reach=DEEP):
    """The strips a case's full mesh needs: [(four vertices, two triangles' corners)], none when it is closed. reach: see
    SEE_THROUGH."""
    ver, v, idx, _, _ = read(data)
    out = []
    if ver != 1:
        return out
    # (the compiler turns a model half round, its front to -z: worked in the model's own frame here, the new corners turned back)
    w0 = [(-p[0], p[1], -p[2], -p[3], p[4], -p[5], p[6], p[7]) for p in v]
    P = panel(w0, idx, opening)
    if not P:
        return out
    x0, x1, y0, y1, pz, uv = P
    tris = [tuple(w0[i][:3] for i in idx[k:k + 3]) for k in range(0, len(idx), 3)]

    front = []                                          # faces at the panel's depth that look forward: the panel widened
    for t in tris:
        (ax_, ay, az), (bx, by, bz), (cx, cy, cz) = t
        if min(az, bz, cz) > -0.001 and max(az, bz, cz) < pz + 0.02 and (bx - ax_) * (cy - ay) - (cx - ax_) * (by - ay) > 1e-12:
            front.append(t)

    def edge(ax, at, sign, lo, hi):
        """One edge of the panel: ax 0 = a side (at x = `at`, slices along y), ax 1 = the top or bottom (slices along x).
        For each slice: how far forward its strip runs (0: none), and how far outside the edge it lies (0: nothing to add)."""
        o = 1 - ax
        near = []                                       # the triangles a ray from this edge can meet within REACH
        for t in tris:
            q = [p[ax] * sign for p in t]
            if max(q) < at * sign - 1e-4 or min(q) > at * sign + FAR:
                continue
            if min(p[2] for p in t) > pz + DEEP or max(p[2] for p in t) < pz:
                continue
            near.append(t)

        turn = sign if ax == 1 else -sign               # (which way round a face looks back along this ray)

        def side(s, z):
            """How far outside the edge the case's side is there (along the slice, off the wall): None when there is none."""
            best = None
            for a, b, c in near:                        # a ray along ax through (o = s, z): where it meets the triangle
                d = (b[o] - a[o]) * (c[2] - a[2]) - (c[o] - a[o]) * (b[2] - a[2])
                if d * turn <= 1e-12:                   # (edge on, or its back: not drawn from inside the case)
                    continue
                m = ((s - a[o]) * (c[2] - a[2]) - (c[o] - a[o]) * (z - a[2])) / d
                n = ((b[o] - a[o]) * (z - a[2]) - (s - a[o]) * (b[2] - a[2])) / d
                if m < -1e-6 or n < -1e-6 or m + n > 1 + 1e-6:
                    continue
                w = (a[ax] + m * (b[ax] - a[ax]) + n * (c[ax] - a[ax]) - at) * sign
                if -1e-4 <= w <= FAR and (best is None or w < best):
                    best = w
            return best

        def backed(s, w):
            """Whether the gap between the panel's edge and a side w outside it has something behind it already."""
            if w <= THIN:
                return True
            p = [0.0, 0.0]
            p[ax], p[o] = at + sign * w / 2, s
            for a, b, c in front:
                k = [(q[0] - p[0]) * (r[1] - p[1]) - (r[0] - p[0]) * (q[1] - p[1]) for q, r in ((a, b), (b, c), (c, a))]
                if min(k) >= -1e-9:
                    return True
            return False

        n = max(1, round((hi - lo) / SLICE))
        cut = []
        for i in range(n):
            f, out_, found = 0.0, 0.0, False
            for u in (0.1, 0.5, 0.9):                   # the furthest the slot runs forward in this slice
                s_ = lo + (hi - lo) * (i + u) / n
                w = side(s_, pz + 0.004)
                if w is not None and backed(s_, w):     # (closed)
                    found = True
                    continue
                first = None                            # the side's first depth, at the nearest reach that finds one
                ws = {0: w}
                for out_to in REACH if reach == DEEP else REACH[:1]:      # (an open design: its frame, not its rings or bars)
                    for k in range(int(round(DEEP / STEP))):
                        if k not in ws:
                            ws[k] = side(s_, pz + 0.004 + k * STEP)
                        if ws[k] is not None and ws[k] <= out_to:
                            first = (k, ws[k], out_to)
                            break
                    if first:
                        break
                if first:
                    k, w, out_to = first
                    found = True
                    out_ = max(out_, w + BEHIND)
                    if k:
                        f = max(f, k * STEP + 0.004 + (out_to - REACH[0]))
                elif reach < DEEP and ax == 0:          # (a see-through side: its few centimetres all the same)
                    f, out_ = max(f, reach), max(out_, BEHIND)
            cut.append((round(min(f, reach), 3), math.ceil(out_ * 200 - 1e-6) / 200) if found or f else None)
        got = list(cut)                                 # no side at all in a slice: as its neighbours, when both have a strip,
        for i in [i for i in range(n) if got[i] is None]:     # or as the one it has, for up to two slices at a corner
            a = next(((i - m, got[m]) for m in range(i - 1, -1, -1) if got[m] is not None), None)
            b = next(((m - i, got[m]) for m in range(i + 1, n) if got[m] is not None), None)
            a, b = a or (b and i + b[0] <= 2 and b), b or (a and n - 1 - i + a[0] <= 2 and a)
            cut[i] = (max(a[1][0], b[1][0]), max(a[1][1], b[1][1])) if a and b and a[1][0] and b[1][0] else (0.0, 0.0)
        return cut

    def quad(corners, n, uvs):
        four = [(-p[0], p[1], -p[2], -n[0] + 0.0, n[1] + 0.0, -n[2] + 0.0, *uv(*q)) for p, q in zip(corners, uvs)]
        a, b, c = four[:3]
        e1, e2 = [b[m] - a[m] for m in range(3)], [c[m] - a[m] for m in range(3)]
        cr = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
        # (wound to its front, as the compiled corners lie: a mesh is drawn from its front alone)
        out.append((four, (0, 1, 2, 0, 2, 3) if sum(cr[m] * a[3 + m] for m in range(3)) > 0 else (0, 2, 1, 0, 3, 2)))

    def lay(ax, at, sign, lo, hi, cut, before, after):
        """An edge's strips: slices alike are one. The panel widened to just behind the side, and from there the strip forward;
        the first and last run on by `before` and `after`, to meet the strips round the corner."""
        n, i = len(cut), 0
        across = (x1 - x0) if ax == 0 else (y1 - y0)
        while i < n:
            j = i
            while j < n and cut[j] == cut[i]:
                j += 1
            f, w = cut[i]
            if w > 0:
                s0 = lo - before if i == 0 else lo + (hi - lo) * i / n
                s1 = hi + after if j == n else lo + (hi - lo) * j / n

                def at_(s, w_, z):                      # a corner, and where its wood is taken: the panel's, folded at the edge
                    p, q, g = [0.0, 0.0, z], [0.0, 0.0], min(w_ + z - pz, across)
                    p[ax], p[1 - ax] = at + sign * w_, s
                    q[ax], q[1 - ax] = at - sign * g, min(max(s, lo), hi)
                    return p, q
                c = [at_(s0, 0.0, pz), at_(s1, 0.0, pz), at_(s1, w, pz), at_(s0, w, pz)]
                quad([p for p, _ in c], (0.0, 0.0, 1.0), [q for _, q in c])
                if f > 0:
                    zf = min(pz + f + LAP, pz + reach + 0.012)
                    c = [at_(s0, w, pz), at_(s1, w, pz), at_(s1, w, zf), at_(s0, w, zf)]
                    quad([p for p, _ in c], (-float(sign), 0.0, 0.0) if ax == 0 else (0.0, -float(sign), 0.0), [q for _, q in c])
                    for m, s, way in ((i - 1, s0, 1.0), (j, s1, -1.0)):    # the step to a neighbour that lies nearer in
                        w2 = cut[m][1] if 0 <= m < n else w
                        if w2 < w:
                            c = [at_(s, w2, pz), at_(s, w, pz), at_(s, w, zf), at_(s, w2, zf)]
                            quad([p for p, _ in c], (0.0, way, 0.0) if ax == 0 else (way, 0.0, 0.0), [q for _, q in c])
            i = j

    left, right = edge(0, x0, -1, y0, y1), edge(0, x1, 1, y0, y1)
    top, bottom = edge(1, y1, 1, x0, x1), edge(1, y0, -1, x0, x1)
    lay(0, x0, -1, y0, y1, left, bottom[0][1], top[0][1])
    lay(0, x1, 1, y0, y1, right, bottom[-1][1], top[-1][1])
    lay(1, y1, 1, x0, x1, top, left[-1][1], right[-1][1])
    lay(1, y0, -1, x0, x1, bottom, left[0][1], right[0][1])
    return out


def with_strips(data, strips):
    """A .bmesh with the strips after its own vertices and triangles, which stay as they are."""
    ver, v, idx, tex, tail = read(data)
    for four, order in strips:
        idx.extend(len(v) + m for m in order)
        v.extend(four)
    return write(ver, v, idx, tex, tail) if strips else data


def reach_of(name):
    """How far a strip may reach in this case, by its design (Orrery_1_Gallery is the Orrery_1 design)."""
    for design, reach in SEE_THROUGH.items():
        if name == design or name.startswith(design + '_'):
            return reach
    return DEEP


def close_case(folder, name, cases=CASES, write_out=True):
    """A themed bookcase's .bmesh in `folder`, and its lower levels, closed in place: how many strips, 0 for any other mesh.
    The lower levels are simplified and keep no clean panel to measure: they take the full mesh's strips (one atlas)."""
    path, j = os.path.join(folder, name + '.bmesh'), os.path.join(cases, name[len('SM_Bookcase_'):] + '.json')
    if not name.startswith('SM_Bookcase_') or not os.path.exists(j) or not os.path.exists(path):
        return 0
    opening, reach = json.load(open(j, encoding='utf-8')).get('opening'), reach_of(name[len('SM_Bookcase_'):])
    if not opening or reach <= 0:
        return 0
    strips = strips_of(open(path, 'rb').read(), opening, reach)
    if strips and write_out:
        for f in sorted(os.listdir(folder)):
            if f == name + '.bmesh' or re.match(re.escape(name) + r'_LOD\d+\.bmesh$', f):
                p = os.path.join(folder, f)
                data = with_strips(open(p, 'rb').read(), strips)
                open(p, 'wb').write(data)
    return len(strips)


def main():
    check = '--check' in sys.argv[1:]
    todo = [(n, close_case(ASSETS, 'SM_Bookcase_' + n, write_out=not check)) for n in sorted(f[:-5] for f in os.listdir(CASES) if f.endswith('.json'))]
    todo = [(n, k) for n, k in todo if k]
    for n, k in todo if check else []:
        print(f'  SM_Bookcase_{n}: {k} strips missing')
    print(f'case backs: {len(todo)} cases ' + ('not closed' if check else 'closed') + f', {sum(k for _, k in todo)} strips')
    return 1 if check and todo else 0


if __name__ == '__main__':
    sys.exit(main())
