# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""A whole themed bookcase from a Tripo model (design ruling, 2026-12-05: "one entire object", each design with its own shelves).

    blender -b --factory-startup -P art/blender/scripts/fit_whole_bookcase.py -- <src.glb> <Name> [height=2.4] [tris=3000] [--flip] [--rot90]

The design keeps its own width, height, statues, arch and shelf layout. Only its shelves are made usable:
- the opening and each board are found by raycasting the model from the front;
- each row's volume is cleared and a flat, level board laid at the design's own board height, a flat back behind;
- pigeonhole rows (short rows with dividers) get clean, evenly spaced dividers, the design's own count;
- the look is baked back from the Tripo model (1024² basecolor / normal / ORM, PNG, no compression).

Exports project/assets/models/SM_Bookcase_<Name>.glb (visual + LOD1, COL_ boxes for boards, sides, back, plinth and top,
SOCKET_Row<i> per usable row with extras form / slot_pitch / slots / clear / depth / width / kind / row, SOCKET_Rail if
the top row is above reach) and art/layouts/bookcases/<Name>.json (the same rows plus the case's size and
covers_oversize). Origin: bottom centre of the back face, front toward -Y (the kit convention).
"""
import json
import math
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm               # noqa: E402
import fit_tripo_bookcase as F        # noqa: E402  (import, orient, bounds, bake_from, decimate, box_cutter)

argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
SRC, NAME = argv[0], argv[1]
nums = [a for k, a in enumerate(argv[2:], 2) if not a.startswith('--') and not argv[k - 1] in ('--scrolls-fill', '--scrolls-band', '--trim-left')
        and not (k >= 2 and argv[k - 2] == '--trim-left')]
# --trim-left <x> <z>: drop the source's faces lying wholly left of x and below z (m, after scaling, centred), e.g. the
# stray weights at TabletVault_1's base; the case is then re-centred
TRIM_LEFT = tuple(float(v) for v in argv[argv.index('--trim-left') + 1:argv.index('--trim-left') + 3]) if '--trim-left' in argv else None
HEIGHT = float(nums[0]) if len(nums) > 0 else 2.4
TRIS = int(nums[1]) if len(nums) > 1 else 3000
OVERSIZE = '--oversize' in argv               # a folio/tablet layout of the same design (SM_Bookcase_<Name>_Oversize)
if OVERSIZE:
    NAME = NAME + '_Oversize'
# --scrolls (room re-layout, 12-06): the lowest run's large-form rows become scroll-cubby rows with real dividers
# (game core's minimums: clear 0.08, depth 0.38, cubbies at least 0.07 wide); --scrolls-fill t lays tablets above them
# (the Tablet Vault), otherwise octavo; --scrolls-band <m> is the height they take (default: two quarto rows' worth)
SCROLLS = '--scrolls' in argv
SCROLLS_FILL = argv[argv.index('--scrolls-fill') + 1] if '--scrolls-fill' in argv else 'o'
SCROLLS_BAND = float(argv[argv.index('--scrolls-band') + 1]) if '--scrolls-band' in argv else 0.665
if SCROLLS:
    NAME = NAME + '_Scrolls'
# THE TOP ROW STAYS BARE where the design's arch frames it (FP-15, the playtest 2026-12-12, shot 23: the Vestibule's
# stone arch springs from the top board, so its springers stand in front of the top row's ends and its books read as cut
# into the stone; the lead: leave that shelf empty). The board stays, a ledge under the arch; it takes no slots
EMPTY_TOP = {'Vestibule_1'}
BOARD = 0.025                     # board thickness laid
BACK = 0.012
# book forms (docs/art-bible.md §4): height, width-across-shelf, depth needed; slot pitch along the shelf
# game core's minimums (2026-12-05): clear height (book + ~20 mm lift) and depth (front edge to back: book width + 5 mm
# spine set-back + 15 mm); the slot pitch is only a guide (game core packs by each volume's thickness)
FORMS = [('f', 0.44, 0.31, 0.072), ('q', 0.32, 0.25, 0.056), ('o', 0.25, 0.17, 0.046), ('t', 0.22, 0.16, 0.036)]
SCROLL_DEPTH, SCROLL_WIDTH = 0.38, 0.07
ARCH_KEEP = 0.12                  # above the top row, a taller space than this keeps the design's own geometry
SCROLL_CLEAR = 0.085              # game core's 0.08 plus 5 mm
SCROLL_PITCH, SCROLL_DIV = 0.0775, 0.012     # one scroll's room across a cubby (kit_spec s.slot_pitch); divider


def scroll_cubbies(width):
    """The cubby count for a scroll row: the most scrolls (game core: per cubby int((cw - 0.01) // 0.0775)), ties to
    two scrolls a cubby (the pigeonhole look), every cubby at least 0.07 wide clear of its divider."""
    best = None
    for n in range(1, int(width // (SCROLL_WIDTH + SCROLL_DIV)) + 1):
        cw = width / n
        m = max(1, int((cw - 0.01) // SCROLL_PITCH))
        if m > 2:                       # a pigeonhole holds one or two scrolls, not a shelf's worth
            continue
        key = (n * m, m)
        if best is None or key > best[0]:
            best = (key, n)
    return best[1]
LAYOUT_DIR = os.path.join(mm.ART, 'layouts', 'bookcases')


def bvh_of(ob):
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    bm.transform(ob.matrix_world)
    t = BVHTree.FromBMesh(bm)
    bm.free()
    return t


def depth_from_front(bvh, x, z, y0):
    """y of the first surface hit by a ray from the front (y0, far in front) toward +Y at (x, z), or None."""
    hit = bvh.ray_cast(Vector((x, y0, z)), Vector((0, 1, 0)), 10.0)
    return hit[0].y if hit[0] is not None else None


def analyse(src):
    """Find the opening (x range), the interior back, the boards (top z, front y) and the cubby dividers."""
    lo, hi, _ = F.bounds(src)
    bvh = bvh_of(src)
    y0 = lo.y - 1.0
    W = hi.x - lo.x
    # interior back: the farthest first-hits along the central column
    zs = [lo.z + (hi.z - lo.z) * (0.1 + 0.8 * i / 120) for i in range(121)]
    mid = [depth_from_front(bvh, (lo.x + hi.x) / 2, z, y0) for z in zs]
    ys = sorted(y for y in mid if y is not None)
    back_y = ys[int(len(ys) * 0.85)] if ys else hi.y - 0.05
    front_y = lo.y
    # the threshold between board fronts and the back: the biggest gap in the central column's sorted hit depths
    # (statues or columns standing well forward of the boards must not set it)
    # board fronts: the central column's hits in front of the back panel (boards cross the central column); "deep"
    # (open shelf space) is anything clearly behind them, so a back panel that is not flat still reads as open
    mid_ys = [y for y, z in zip(mid, zs) if y is not None and lo.z + 0.15 * (hi.z - lo.z) < z < lo.z + 0.85 * (hi.z - lo.z)]
    fronts = sorted(y for y in mid_ys if y < back_y - 0.04)    # boards cross the middle; crest and plinth don't count
    board_front = fronts[len(fronts) // 2] if fronts else back_y - 0.15
    deep = min(board_front + 0.05, back_y - 0.02)
    # rows: sample the central x columns every 5 mm in z; a board is a band whose hits are shallow (near the front)
    xs = [lo.x + W * f for f in (0.35, 0.45, 0.55, 0.65)]
    step = 0.005
    nz = int((hi.z - lo.z) / step)
    shallow = []
    for i in range(nz):
        z = lo.z + i * step
        hs = [depth_from_front(bvh, x, z, y0) for x in xs]
        hs = [h for h in hs if h is not None]
        shallow.append(len(hs) >= 3 and sorted(hs)[len(hs) // 2] < deep)
    # bands of open (not shallow) z = row gaps; the board top is the bottom of each gap
    gaps, start = [], None
    for i, s in enumerate(shallow + [True]):
        if not s and start is None:
            start = i
        elif s and start is not None:
            gaps.append((lo.z + start * step, lo.z + i * step))
            start = None
    print('ANALYSE back_y %.3f front_y %.3f deep %.3f' % (back_y, front_y, deep))
    print('ANALYSE central ys', [round(y, 3) for y in ys[::6]])
    print('ANALYSE shallow runs', ''.join('#' if v else '.' for v in shallow[::4]))
    gaps = [g for g in gaps if g[1] - g[0] > 0.09]          # a usable row is at least 9 cm clear
    # opening x-range per gap (the widest deep run along x at the gap's middle)
    rows = []
    for z0, z1 in gaps:
      for frac in (0.5, 0.3, 0.7):                 # the middle first; a sconce or carving there falls back to others
        zm = z0 + (z1 - z0) * frac
        n = 200
        xs_all = [lo.x + W * (j + 0.5) / n for j in range(n)]
        hits = [depth_from_front(bvh, x, zm, y0) for x in xs_all]
        # the opening is the run round the centre that stays on the row's back plane (the back panel, or the flat
        # face Tripo sometimes paints the shelves on): stiles, pilasters and statues stand 3 cm or more in front of it
        mid_hits = sorted(h for h in hits[int(n * 0.3):int(n * 0.7)] if h is not None)
        plane_y = mid_hits[len(mid_hits) // 2] if mid_hits else deep
        deepmask = [h is not None and h > plane_y - 0.03 for h in hits]
        best, cur, bs = (0, 0), 0, 0
        for j, d in enumerate(deepmask + [False]):
            if d:
                if cur == 0:
                    bs = j
                cur += 1
            else:
                if cur > best[1] - best[0]:
                    best = (bs, bs + cur)
                cur = 0
        if best[1] - best[0] < n * 0.2 or best[0] <= 2 or best[1] >= n - 2:
            continue                      # not a shelf: too narrow, or open out to the side (a crest, a stair)
        x0, x1 = xs_all[best[0]], xs_all[best[1] - 1]
        # dividers: shallow runs strictly inside a short row's opening
        dividers = 0
        if z1 - z0 < 0.19:
            inside = [deepmask[j] for j in range(best[0], best[1])]
            # count dividers as shallow runs across the whole opening at the row middle (with the row's own x-range
            # widened to the case's opening: re-scan the central 90% of the case width)
            band = [not (h is not None and h > deep) for h in hits[int(n * 0.12):int(n * 0.88)]]
            runs = sum(1 for k in range(1, len(band)) if band[k] and not band[k - 1])
            dividers = runs
        rows.append({'z0': z0, 'z1': z1, 'x0': x0, 'x1': x1, 'dividers': dividers})
        break
    open_top = max((z for y, z in zip(mid, zs) if y is not None and y > back_y - 0.03), default=hi.z)
    return {'back_y': back_y, 'front_y': front_y, 'board_front': board_front, 'rows': rows, 'lo': lo, 'hi': hi,
            'open_top': open_top}


CLEAR_O, CLEAR_Q, CLEAR_F = 0.25, 0.32, 0.44        # game core's minimum clears (octavo, quarto, folio)


def relayout(rows):
    """Re-lay each run of ordinary shelves between the design's pigeonhole bands on its own (game core, 12-06: a run
    laid straight through a cubby band overlapped it). The larger forms go only in the lowest run."""
    rows = sorted(rows, key=lambda r: r['z0'])
    cubbies = [r for r in rows if r['dividers'] >= 2]
    segs, cur = [], []
    for r in rows:
        if r['dividers'] >= 2:
            if cur:
                segs.append(cur)
            cur = []
        else:
            cur.append(r)
    if cur:
        segs.append(cur)
    if not segs:
        return rows, [(r['z0'], r['z1']) for r in rows]
    out, spans = [], []
    for k, seg in enumerate(segs):
        # keep the run between its neighbouring pigeonhole bands, a board's thickness clear of each
        below = [c['z1'] for c in cubbies if c['z1'] <= seg[0]['z0'] + 0.05]
        above = [c['z0'] for c in cubbies if c['z0'] >= seg[-1]['z0']]
        seg = [dict(r) for r in seg]
        if below:
            seg[0]['z0'] = max(seg[0]['z0'], max(below) + BOARD)
        if above:
            seg[-1]['z1'] = min(seg[-1]['z1'], min(above) - BOARD)
        if seg[-1]['z1'] - seg[0]['z0'] < 0.2:
            continue                     # too little room left for a row
        o, sp = _relayout_seg(seg, first=(k == 0))
        out += [r for r in o if r['dividers'] < 2]
        spans.append(sp[0])
    out += cubbies
    out.sort(key=lambda r: r['z0'])
    return out, spans + [(r['z0'], r['z1']) for r in cubbies]


def _relayout_seg(rows, first=True):
    """design ruling: "clear the space above each board so books fit". The design's run of ordinary shelves (not its pigeonhole
    rows) is re-laid inside the same span: as many rows as fit at the octavo clear (never more than the design had),
    leftover height turned into quarto, then folio, rows from the bottom up. Returns (rows, cut spans)."""
    import statistics
    shelves = [r for r in rows if r['dividers'] < 2]
    cubbies = [r for r in rows if r['dividers'] >= 2]
    if shelves:
        mw = statistics.median(r['x1'] - r['x0'] for r in shelves)
        # a row much narrower than the rest (half covered by a crest, a stair, a statue) is not part of the shelf run
        shelves = [r for r in shelves if r['x1'] - r['x0'] >= 0.8 * mw]
    if not shelves:
        return rows, [(r['z0'], r['z1']) for r in rows]
    Z0, Z1 = min(r['z0'] for r in shelves), max(r['z1'] for r in shelves)
    span = Z1 - Z0
    # the bottom rows are the larger forms (game core: every room needs quarto, and folio/tablet where it shelves them):
    # standard: two quarto rows at the bottom, octavo above; --oversize: two folio rows, then tablets; then as many
    # rows as the design had (fewer if they won't fit), leftover height to the top row
    base = ([CLEAR_F, CLEAR_F] if OVERSIZE else [CLEAR_Q, CLEAR_Q]) if first else []
    fill = 0.22 if OVERSIZE else CLEAR_O
    n_scroll = 0
    if SCROLLS and first:
        n_scroll = max(1, int((min(SCROLLS_BAND, span) + BOARD) // (SCROLL_CLEAR + BOARD)))
        base = [SCROLL_CLEAR] * n_scroll
        fill = 0.22 if SCROLLS_FILL == 't' else CLEAR_O
    n = len(shelves)
    if n <= 2:              # boards painted on rather than modelled: as many rows as fit (base forms, then fill)
        n = len(base) + max(0, int((span - sum(base) - len(base) * BOARD + BOARD) // (fill + BOARD)))
    # add rows while each would otherwise carry more than 12 cm of spare height (few boards found, or widely spaced)
    def fits(k):
        c = (base + [fill] * k)[:k] if k >= len(base) else base[:k]
        return sum(c) + (k - 1) * BOARD <= span + 1e-6, c
    while True:
        ok, c = fits(n + 1)
        ok_n, c_n = fits(n)
        spare = (span - (n - 1) * BOARD - sum(c_n)) / max(n, 1) if ok_n else 0.0
        if ok and spare > 0.0:           # density (lead, 12-06): another row whenever one more fits at the minimums
            n += 1
        else:
            break
    clears = None
    while n >= 1:
        cand = (base + [fill] * n)[:n] if n >= len(base) else base[:n]
        if sum(cand) + (n - 1) * BOARD <= span + 1e-6:
            clears = cand
            break
        n -= 1
    if clears is None:                     # the run is short: octavo rows only, as many as fit
        n = max(1, int((span + BOARD) // (CLEAR_O + BOARD)))
        clears = [CLEAR_O] * n
    extra = max(span - (n - 1) * BOARD - sum(clears), 0.0)
    # game core: big books low. Leftover height goes to the upper (fill) rows evenly, each kept 5 mm under the next
    # form's clear so its tag doesn't change; what is still left goes to the bottom rows (they may step up a form)
    nxt = {0.22: CLEAR_O, CLEAR_O: CLEAR_Q, CLEAR_Q: CLEAR_F, CLEAR_F: 9.9}
    for _ in range(3):
        fill_idx = [k for k in range(n) if k >= len(base)]
        if not fill_idx or extra < 1e-4:
            break
        per = extra / len(fill_idx)
        for k in fill_idx:
            room = nxt.get(fill, 9.9) - 0.005 - clears[k]
            add = max(0.0, min(per, room))
            clears[k] += add
            extra -= add
    if extra > 1e-4 and n_scroll and n > n_scroll:    # scroll rows stay at their clear: the rest goes to the top row
        clears[-1] += extra
        extra = 0.0
    for k in range(min(len(base), n)):
        if extra < 1e-4:
            break
        clears[k] += extra / min(len(base), n)
    extra = 0.0
    x0 = statistics.median(r['x0'] for r in shelves)
    x1 = statistics.median(r['x1'] for r in shelves)
    out, z = [], Z0
    for k, c in enumerate(clears):
        out.append({'z0': z, 'z1': z + c, 'x0': x0, 'x1': x1, 'dividers': 0, 'scroll': k < n_scroll})
        z += c + BOARD
    out += cubbies
    out.sort(key=lambda r: r['z0'])
    return out, [(Z0, Z1)] + [(r['z0'], r['z1']) for r in cubbies]


def check_front(src):
    """Fail loudly if the open side is not at the front (-Y). Rays from the front, over the middle half of the width and
    the middle 60% of the height, must travel into the case much further than rays from the back do (the open shelves
    against a closed back panel). Not a guess: a measured penetration either side."""
    lo, hi, _ = F.bounds(src)
    bvh = bvh_of(src)
    pf, pb = [], []
    for i in range(9):
        for j in range(9):
            x = lo.x + (hi.x - lo.x) * (0.25 + 0.5 * i / 8)
            z = lo.z + (hi.z - lo.z) * (0.2 + 0.6 * j / 8)
            h = bvh.ray_cast(Vector((x, lo.y - 1.0, z)), Vector((0, 1, 0)), 10.0)[0]
            if h is not None:
                pf.append(h.y - lo.y)
            h = bvh.ray_cast(Vector((x, hi.y + 1.0, z)), Vector((0, -1, 0)), 10.0)[0]
            if h is not None:
                pb.append(hi.y - h.y)
    f = sum(pf) / max(len(pf), 1)
    b = sum(pb) / max(len(pb), 1)
    print('FRONT_CHECK front %.3f back %.3f' % (f, b))
    if f < b + 0.05:
        raise SystemExit(f'FRONT_CHECK FAILED for {NAME}: rays from the front reach {f:.3f} m in, from the back {b:.3f} m; '
                         'the open side is not at the front. Look at the model; rerun with --flip only if it is back to front.')


def scale_to_height(src):
    lo, hi, _ = F.bounds(src)
    s = HEIGHT / (hi.z - lo.z)
    src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, hi.y, lo.z))))
    src.data.transform(Matrix.Scale(s, 4))
    src.data.update()


def build():
    mm.reset_scene()
    coll = mm.collection(f'Bookcase_{NAME}')
    src = F.import_src()
    F.orient(src)
    scale_to_height(src)
    if TRIM_LEFT:
        tx, tz = TRIM_LEFT
        bm = bmesh.new()
        bm.from_mesh(src.data)
        kill = [f for f in bm.faces if all(v.co.x < tx and v.co.z < tz for v in f.verts)]
        bmesh.ops.delete(bm, geom=kill, context='FACES')
        loose = [v for v in bm.verts if not v.link_faces]
        bmesh.ops.delete(bm, geom=loose, context='VERTS')
        bm.to_mesh(src.data)
        bm.free()
        lo_, hi_, _ = F.bounds(src)
        src.data.transform(Matrix.Translation(Vector((-(lo_.x + hi_.x) / 2, 0, 0))))
        src.data.update()
        print('TRIM_LEFT removed', len(kill), 'faces')
    check_front(src)
    a = analyse(src)
    rows, spans = relayout(a['rows'])
    # the opening shared by all rows: the overlap of the rows' x ranges, trimmed to the common stile line
    import statistics
    ox0 = statistics.median(r['x0'] for r in rows) if rows else -0.4
    ox1 = statistics.median(r['x1'] for r in rows) if rows else 0.4
    back_y, front_y = a['back_y'], a['front_y']
    bf = a['board_front']                 # the design's own board fronts: boards and rows start here, not at the statues
    # the shelves run back to 2 cm from the case's rear face (Tripo often leaves a thick solid slab behind its back
    # panel; the rows need game core's depths: octavo 0.17, quarto 0.25, folio 0.31 m from the board front)
    back_y = max(back_y, -0.02)
    need = 0.25 + BACK                    # quarto depth (game core) behind the board front
    if (back_y - bf) < need:
        bf = max(front_y + 0.02, back_y - need)   # shelves recessed deep in a thick frame come forward, not past it
    # make the shell: copy, clear each row's volume (opening x, from just behind the board's front to the back)
    shell = src.copy()
    shell.data = src.data.copy()
    bpy.context.scene.collection.objects.link(shell)
    cutters = []
    # the clearing and the back panel reach the top of the design's opening only when little is left above the top
    # row; a tall space above it (an arch, a hood) keeps the design's own geometry, since a cut there leaves faces the
    # bake rays miss (the grey and black slab under Scriptorium_3's and CellarArchive_3's arches)
    rows_top = max(r['z1'] for r in rows)
    open_top = min(a['open_top'], a['hi'].z - 0.02)
    reach_top = open_top - rows_top <= ARCH_KEEP
    for i, (z0, z1) in enumerate(spans):
        if z1 >= max(b for _, b in spans) - 1e-6 and reach_top:   # only the topmost span's clearing reaches the top
            z1 = max(z1, open_top)
        cutters.append(F.box_cutter(f'CUT_Span{i}', (ox0, front_y - 1.0, z0), (ox1, back_y - BACK, z1)))
    for c in cutters:
        mod = shell.modifiers.new(c.name, 'BOOLEAN')
        mod.operation, mod.solver, mod.object = 'DIFFERENCE', 'EXACT', c
    bpy.context.view_layer.objects.active = shell
    for c in cutters:
        bpy.ops.object.modifier_apply(modifier=c.name)
        bpy.data.objects.remove(c, do_unlink=True)
    F.decimate(shell, int(TRIS * 0.8))
    # the laid parts: a flat board under each row, a flat back, clean cubby dividers
    bm = bmesh.new()
    cols, sockets, out_rows = [], [], []
    for i, r in enumerate(rows):
        top = r['z0']
        mm.add_box(bm, (ox0, bf, top - BOARD), (ox1, back_y - BACK, top))
        cols.append((f'Shelf{i}', (ox0, bf, top - BOARD), (ox1, back_y, top)))
        clear = r['z1'] - r['z0']
        depth = (back_y - BACK) - bf
        width = ox1 - ox0
        kind, form, pitch, n = 'shelf', None, None, 0
        if r['dividers'] >= 2 or r.get('scroll'):
            n = scroll_cubbies(width) if r.get('scroll') else r['dividers'] + 1
            pitch = width / n
            kind = 'cubby'
            form = 's' if depth >= SCROLL_DEPTH - 1e-4 and pitch >= SCROLL_WIDTH else ('t' if pitch >= 0.15 and clear >= 0.22 - 1e-4 else None)
            for c in range(1, n):
                x = ox0 + c * pitch
                mm.add_box(bm, (x - 0.006, bf, top), (x + 0.006, back_y - BACK, r['z1']))
                cols.append((f'Cubby{i}_{c}', (x - 0.006, bf, top), (x + 0.006, back_y, r['z1'])))
        else:
            for f, h, d, p in FORMS:
                if clear >= h - 1e-4 and depth >= d - 1e-4:
                    form, pitch = f, p
                    break
            n = int(width // pitch) if pitch else 0
        if r.get('scroll') and form == 's':        # game core counts scrolls side by side in each cubby
            n = n * max(1, int((pitch - 0.01) // SCROLL_PITCH))
        if i == len(rows) - 1 and NAME.split('_Oversize')[0].split('_Scrolls')[0] in EMPTY_TOP:
            form, n = None, 0
        row = {'row': i, 'kind': kind, 'form': form, 'clear': round(clear, 4), 'depth': round(depth, 4),
               'width': round(width, 4), 'slot_pitch': round(pitch, 4) if pitch else None, 'slots': n,
               'x0': round(ox0, 4), 'z': round(top, 4), 'y': round(bf, 4)}
        if kind == 'cubby':
            row['cubbies'], row['cubby_width'] = round(width / pitch), round(pitch, 4)
        out_rows.append(row)
        if form:
            sockets.append((f'SOCKET_Row{i}', (ox0, bf, top),
                            {k: v for k, v in row.items() if k not in ('x0', 'z', 'y') and v is not None}))
    # the back panel runs up to the top of the design's opening (above the top row too), so no void shows through
    back_top = max(rows_top, open_top) if reach_top else rows_top
    mm.add_box(bm, (ox0, back_y - BACK, min(r['z0'] for r in rows) - BOARD), (ox1, back_y, back_top))
    lay = bpy.data.meshes.new('LAID')
    bm.to_mesh(lay)
    bm.free()
    laid = bpy.data.objects.new('LAID', lay)
    coll.objects.link(laid)
    # colliders: back, both stiles, plinth (below the lowest board), top (above the highest row)
    lo, hi, vs = F.bounds(src)
    # each side's collider reaches only as far forward as that side's own geometry (an open door on one side, a
    # statue on the other), so a plain side doesn't block floor in front of it
    # (Room re-layout, 12-06) every box's front follows the geometry inside its own region: the sides only what stands
    # below head height (a crest overhang no longer drags a full-height box out over the floor), the plinth what is
    # below the lowest board, the top what is above the highest row (art/tools/trim_bookcase_colliders.py did the same
    # for the designs fitted before this)
    zb, zt = min(r['z0'] for r in rows) - BOARD, max(r['z1'] for r in rows)
    head = lo.z + 1.9
    yl = min((v.y for v in vs if v.x < ox0 and v.z < head), default=lo.y) - 0.005
    yr = min((v.y for v in vs if v.x > ox1 and v.z < head), default=lo.y) - 0.005
    yp = min((v.y for v in vs if ox0 <= v.x <= ox1 and v.z <= zb), default=lo.y) - 0.005
    yt = min((v.y for v in vs if ox0 <= v.x <= ox1 and v.z >= zt), default=lo.y) - 0.005
    cols += [('Back', (ox0, back_y - BACK, zb), (ox1, hi.y, zt)),
             ('SideL', (lo.x, max(yl, lo.y), lo.z), (ox0, hi.y, hi.z)), ('SideR', (ox1, max(yr, lo.y), lo.z), (hi.x, hi.y, hi.z)),
             ('Plinth', (ox0, max(yp, lo.y), lo.z), (ox1, hi.y, zb)), ('Top', (ox0, max(yt, lo.y), zt), (ox1, hi.y, hi.z))]
    # join: shell (slot 0) + laid parts; bake from the Tripo model
    shell.data.materials.clear()
    laid.data.materials.clear()
    for o in list(shell.users_collection):
        o.objects.unlink(shell)
    coll.objects.link(shell)
    bpy.ops.object.select_all(action='DESELECT')
    shell.select_set(True)
    laid.select_set(True)
    bpy.context.view_layer.objects.active = shell
    bpy.ops.object.join()
    vis = shell
    vis.name = vis.data.name = f'SM_Bookcase_{NAME}'
    F.SIZE = 1024
    F.bake_from(src, vis, vis.name)
    for nm, l, h in cols:
        mm.collider_box(f'COL_Bookcase_{NAME}_{nm}', l, h, coll)
    for sname, loc, props in sockets:
        mm.socket(sname, loc, coll, **props)
    top_row = max((r['z'] + r['clear'] for r in out_rows if r['form']), default=0)
    rail_height = None
    if top_row > 1.9:                       # game core: a row above 1.9 m needs the ladder rail to be reached
        rail_height = round(min(top_row + 0.05, 2.05), 3)
        mm.socket('SOCKET_Rail', (0, bf, rail_height), coll, mounts='SM_LadderRail')
    mm.make_lod(vis, 0.3)
    bpy.data.objects.remove(src, do_unlink=True)
    p = mm.export_glb(coll, vis.name)
    lo, hi, _ = F.bounds(vis)
    info = {'name': vis.name, 'width': round(hi.x - lo.x, 3), 'height': round(hi.z - lo.z, 3),
            'depth': round(hi.y - lo.y, 3), 'tris': mm.tri_count(vis), 'opening': [round(ox0, 3), round(ox1, 3)],
            'covers_oversize': any(r['form'] == 'f' for r in out_rows), 'rail_height': rail_height, 'rows': out_rows,
            'slots_total': sum(r['slots'] for r in out_rows if r['form'])}
    info['slots_per_m'] = round(info['slots_total'] / max(info['width'], 0.01), 1)
    # the shelf carcass without plinth, cornice or front ornament (Room re-layout plans aisles with it)
    rd = [r['depth'] for r in out_rows if r.get('depth')]
    info['carcass_depth'] = round(min(max(rd) + BACK, info['depth']), 3) if rd else info['depth']
    # set from the back renders: art/tools/set_back_finished.py re-applies art/layouts/back_finished.json
    info['back_finished'] = None
    os.makedirs(LAYOUT_DIR, exist_ok=True)
    with open(os.path.join(LAYOUT_DIR, f'{NAME}.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(info, f, indent=1)
    return info


if __name__ == '__main__':
    print('WHOLE_RESULT', json.dumps(build()))
