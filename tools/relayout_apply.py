#!/usr/bin/env python3
"""THE ROOM RE-LAYOUT in the scene (docs/handoffs/room-relayout-2026-12-06.md): tools/author_slice.py calls apply() on
each room's block-out before building it. For a room in tools/relayout_recipe.json's `enabled` list (written by
tools/relayout.py) it

  - takes out the kit bookcases the plan replaces (matched by mesh, block-out place and yaw; a case with a note is a
    puzzle's and is never taken: the room stays off),
  - stands the room's themed cases in their place and out on the floor: each a layout piece whose `mesh` is still its
    ROLE (SM_Bookcase_Standard / SM_Bookcase_Oversize, what game core's room code and Bays look for) and whose `design`
    is the model to place (SM_Bookcase_<Name>, art/layouts/bookcases/<Name>.json), with the plan's stratum,
  - adds art's modelled dressing (art/layouts/props/) at its picks, one variant a room.

The sidecars give each design its rows and slots (tools/design_layout.py); CARCASS gets each design's box at its
carcass depth (art's carcass_depth: the bounding box's depth counts the plinth and cornice).

MM_RELAYOUT (environment): a comma list of rooms, or "all", in place of the recipe's `enabled` (dry runs).
"""
import json
import math
import os

import design_layout
import kit_layout

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RECIPE = os.path.join(ROOT, 'tools', 'relayout_recipe.json')
SIDECARS = os.path.join(ROOT, 'art', 'layouts', 'bookcases')
ROLES = ('SM_Bookcase_Standard', 'SM_Bookcase_Oversize')

_recipe = None
LAYS = {}            # design mesh -> its design_layout() layout


def recipe():
    global _recipe
    if _recipe is None:
        _recipe = json.load(open(RECIPE, encoding='utf-8')) if os.path.exists(RECIPE) else {'enabled': [], 'rooms': {}}
    return _recipe


def enabled():
    env = os.environ.get('MM_RELAYOUT', '').strip()
    if env:
        return set(recipe()['rooms']) if env == 'all' else {r.strip() for r in env.split(',') if r.strip()}
    return set(recipe().get('enabled') or [])


def lay_of(mesh):
    """The layout (Bays.fill's rows) of a themed design, by its mesh name."""
    if mesh not in LAYS:
        name = mesh[len('SM_Bookcase_'):]
        sc = json.load(open(os.path.join(SIDECARS, name + '.json'), encoding='utf-8'))
        lay = design_layout.design_layout(sc)
        if lay['problems']:
            raise SystemExit(f'{mesh}: its sidecar has problems: {lay["problems"][:3]}')
        D = sc.get('collider_depth') or solid_depth(mesh) or sc.get('carcass_depth') or sc['depth']
        W, H = sc['width'], sc['height']
        lo, hi = kit_layout.to_engine((-W / 2, -D, 0.0)), kit_layout.to_engine((W / 2, 0.0, H))
        lay['carcass'] = (tuple(round((lo[k] + hi[k]) / 2, 4) for k in range(3)),
                          tuple(round(abs(lo[k] - hi[k]) / 2, 4) for k in range(3)))
        LAYS[mesh] = lay
    return LAYS[mesh]


def solid_depth(mesh, below=1.9):
    """How far a case's own colliders reach out from its back at body height (under `below` m): what a walker, a
    chair and the mess meet. Art's COL_ boxes reach past carcass_depth (the plinth, the ledges: a median 0.21 m on the
    216 designs, 12-06). None until tools/import_kit.py has written <mesh>.colliders.json."""
    p = os.path.join(ROOT, 'project', 'assets', mesh + '.colliders.json')
    if not os.path.exists(p):
        return None
    lo = 0.0
    for c in json.load(open(p, encoding='utf-8')).get('list', []):
        if 'half' in c and c['pos'][1] - c['half'][1] < below:
            lo = min(lo, c['pos'][2] - c['half'][2])
    return -lo or None


def footprint(pos, yaw, w, d, shrink=0.02):
    """A case's floor footprint, as tools/relayout.py's: local x in [-w/2, w/2], y in [-d, 0], turned by yaw (deg) about
    pos; its corners, each side pulled in by `shrink` (cases that only touch do not meet)."""
    a = math.radians(yaw)
    ca, sa = math.cos(a), math.sin(a)
    pts = []
    for u, v in ((-w / 2 + shrink, -d + shrink), (w / 2 - shrink, -d + shrink), (w / 2 - shrink, -shrink), (-w / 2 + shrink, -shrink)):
        pts.append((pos[0] + u * ca - v * sa, pos[1] + u * sa + v * ca))
    return pts


def footprints_meet(p1, y1, w1, d1, p2, y2, w2, d2):
    """Two turned rectangles overlap (the separating axis test on their four edge normals)."""
    A, B = footprint(p1, y1, w1, d1), footprint(p2, y2, w2, d2)
    for poly in (A, B):
        for i in range(4):
            ex, ey = poly[(i + 1) % 4][0] - poly[i][0], poly[(i + 1) % 4][1] - poly[i][1]
            nx, ny = -ey, ex
            pa = [x * nx + y * ny for x, y in A]
            pb = [x * nx + y * ny for x, y in B]
            if max(pa) <= min(pb) or max(pb) <= min(pa):
                return False
    return True


SLIDE_STEP, SLIDE_MAX = 0.05, 1.6     # a left-out themed case's slide along its wall (`slide_off_kit`): its steps, its reach


def door_meets(layout, pos, yaw, w, d):
    """A case's footprint meets a portal's opening (2.8 m wide, 0.6 m to either side of the wall), as apply()'s at_door."""
    return any(abs(pos[2] - p['pos'][2]) < 1.5 and any(
        footprints_meet(pos, yaw, w, d, p['pos'], p.get('yaw', 0) + turn, 2.8, 0.6) for turn in (0, 180))
        for p in layout.get('portals', []))


def _same_yaw(a, b):
    return abs((a - b + 180) % 360 - 180) < 1.0


# ---------------------------------------------------------------- every place in reach (apply()'s reach check)
_kit_boxes = {}


def kit_box(mesh):
    """A kit piece's block-out box from its GLB (every node with a mesh): (x0, x1, y0, y1, height) in the block-out's
    local axes (glTF x, -z: a piece's front is -Y), or None when the model is not on disk (an LFS pointer)."""
    if mesh in _kit_boxes:
        return _kit_boxes[mesh]
    if mesh.startswith('SM_Trim_'):
        return None             # a room's wall trim (#252): bands along its walls at 3 m and over, never in a case's way
    b = None
    for d in ('project/assets/models/tiled', 'project/assets/models'):
        p = os.path.join(ROOT, d, mesh + '.glb')
        if not os.path.exists(p) or os.path.getsize(p) < 1000:
            continue
        data = open(p, 'rb').read()
        n = int.from_bytes(data[12:16], 'little')
        g = json.loads(data[20:20 + n])
        lo, hi = [1e9] * 3, [-1e9] * 3
        for nd in g.get('nodes', []):
            if 'mesh' not in nd or nd.get('name', '').startswith('COL_'):
                continue
            t, s = nd.get('translation', [0, 0, 0]), nd.get('scale', [1, 1, 1])
            for pr in g['meshes'][nd['mesh']]['primitives']:
                a = g['accessors'][pr['attributes']['POSITION']]
                if 'min' in a:
                    lo = [min(lo[i], a['min'][i] * s[i] + t[i]) for i in range(3)]
                    hi = [max(hi[i], a['max'][i] * s[i] + t[i]) for i in range(3)]
        if lo[0] < 1e8:
            b = (lo[0], hi[0], -hi[2], -lo[2], hi[1])
        break
    _kit_boxes[mesh] = b
    return b


def rect(pos, yaw, x0, x1, y0, y1):
    """A local rectangle [x0, x1] x [y0, y1] about a block-out piece at pos, turned by yaw (deg): its corners."""
    a = math.radians(yaw)
    ca, sa = math.cos(a), math.sin(a)
    return [(pos[0] + u * ca - v * sa, pos[1] + u * sa + v * ca) for u, v in ((x0, y0), (x1, y0), (x1, y1), (x0, y1))]


def polys_meet(A, B):
    """Two convex quads overlap (separating axes; touching is not meeting)."""
    for poly in (A, B):
        for i in range(4):
            ex, ey = poly[(i + 1) % 4][0] - poly[i][0], poly[(i + 1) % 4][1] - poly[i][1]
            nx, ny = -ey, ex
            pa = [x * nx + y * ny for x, y in A]
            pb = [x * nx + y * ny for x, y in B]
            if max(pa) <= min(pb) + 1e-6 or max(pb) <= min(pa) + 1e-6:
                return False
    return True


STAND = 0.75          # the strip before a case's face the keeper stands in
STRAIGHT_STAIRS = ('SM_Stair_Straight', 'SM_Stair_Grand_3m')
CLIMB_CLEAR = 1.0     # a straight stair blocks a face where its climb is above this (its foot is stood on)
WALKS = ('SM_Gallery', 'SM_Mezzanine', 'SM_Floor')


def stand_strip(pos, yaw, w, d):
    return rect(pos, yaw, -w / 2 + 0.05, w / 2 - 0.05, -d - STAND, -d)


def stair_before(layout, pos, yaw, w, d):
    """A straight stair at the case's level climbs (more than CLIMB_CLEAR) through the strip before its face."""
    strip = stand_strip(pos, yaw, w, d)
    for p in layout['pieces']:
        if p['mesh'] not in STRAIGHT_STAIRS or abs(p['pos'][2] - pos[2]) > 0.5:
            continue
        b = kit_box(p['mesh'])
        if not b:
            continue
        x0, x1, y0, y1, h = b
        # (art's straight stairs rise away from their origin, their foot at local y 0, along +Y)
        y_clear = max(y0, 0.0) + (y1 - max(y0, 0.0)) * min(1.0, CLIMB_CLEAR / max(h, 0.01))
        if polys_meet(strip, rect(p['pos'], p.get('yaw', 0), x0, x1, y_clear, y1)):
            return True
    return False


def on_stair(layout, quad, z):
    """A floor-level footprint (its corners) meets a straight stair's flight at its level (FP-4's scan, the playtest
    2026-12-12: the Reading Room's reading pod, the Scriptorium's bookwheel, the Orrery's armillary, a case of the
    Automaton Workshop's and the Catalogue Hall's card island stood inside a grand stair's solid flight, a step or ten
    over them). A stair whose model is not on disk meets nothing."""
    for p in layout['pieces']:
        if p['mesh'] not in STRAIGHT_STAIRS or abs(p['pos'][2] - z) > 0.5:
            continue
        b = kit_box(p['mesh'])
        if b and polys_meet(quad, rect(p['pos'], p.get('yaw', 0), b[0] + 0.02, b[1] - 0.02, b[2] + 0.02, b[3] - 0.02)):
            return True
    return False


def floor_before(layout, pos, yaw, w, d):
    """Something walkable at the case's level (a gallery, a mezzanine, a floor: within 0.3 m of its height) under the
    middle of the strip before its face. A walk whose model is not on disk counts as there (never a false 'no floor')."""
    a = math.radians(yaw)
    v = -d - 0.5                                   # 0.5 m out from the face, its middle
    px, py = pos[0] - v * math.sin(a), pos[1] + v * math.cos(a)
    for p in layout['pieces']:
        if not p['mesh'].startswith(WALKS) or abs(p['pos'][2] - pos[2]) > 0.3:
            continue
        b = kit_box(p['mesh'])
        if not b:
            return True
        x0, x1, y0, y1, _h = b
        q = rect(p['pos'], p.get('yaw', 0), x0 - 0.05, x1 + 0.05, y0 - 0.05, y1 + 0.05)
        if polys_meet([(px - 0.01, py - 0.01), (px + 0.01, py - 0.01), (px + 0.01, py + 0.01), (px - 0.01, py + 0.01)], q):
            return True
    return False


def floor_clear(layout, pieces, take, themed, props, c, w, d):
    """A case brought down to the floor stands clear there: in the room, off the doorways, its footprint and the strip
    before its face meeting no standing case, no themed case placed so far and no other piece standing on the floor
    (furniture, dressing, stairs: their model's box), and over a floor."""
    pos, yaw = c['pos'], c['yaw']
    if door_meets(layout, pos, yaw, w, d):
        return False
    if 'size_m' in layout:
        hx, hy = layout['size_m'][0] / 2 + 0.01, layout['size_m'][1] / 2 + 0.01
        if any(abs(x) > hx or abs(y) > hy for x, y in footprint(pos, yaw, w, d, 0)):
            return False
    if not floor_before(layout, pos, yaw, w, d):
        return False
    mine = rect(pos, yaw, -w / 2 + 0.02, w / 2 - 0.02, -d - STAND, -0.02)
    for i, p in enumerate(pieces):
        if i in take or abs(p['pos'][2]) > 0.5 or p['mesh'].startswith(WALKS) or p['mesh'].startswith(('SM_Wall', 'SM_Window',
                                                                                                         'SM_Portal', 'SM_Ceiling')):
            continue
        b = kit_box(mesh_of(p)) if p.get('design') is None else None
        if p.get('design'):
            lay = LAYS.get(p['design']) or lay_of(p['design'])
            q = footprint(p['pos'], p.get('yaw', 0), lay['width'], 2 * lay['carcass'][1][2])
        elif b:
            q = rect(p['pos'], p.get('yaw', 0), b[0], b[1], b[2], b[3])
        else:
            continue
        if polys_meet(mine, q):
            return False
    for o in themed:
        if abs(o['pos'][2]) > 0.5:
            continue
        lay = LAYS[o['design']]
        if polys_meet(mine, footprint(o['pos'], o['yaw'], lay['width'], 2 * lay['carcass'][1][2])):
            return False
    for pr in props:
        b = kit_box(pr['mesh'])
        if b and polys_meet(mine, rect(pr['pos'], pr['yaw'], b[0], b[1], b[2], b[3])):
            return False
    return True


def apply(rid, layout, carcass):
    """Re-lay this room's block-out in place (layout['pieces']) if the recipe switches it on; carcass: author_slice's
    CARCASS, given each design's box. Returns True when the room was re-laid."""
    extras(rid, layout)
    r = recipe().get('rooms', {}).get(rid)
    if rid not in enabled():
        return False
    if not r:
        raise SystemExit(f'{rid}: switched on for the re-layout but the recipe has no plan for it (tools/relayout.py)')
    pieces = layout['pieces']
    take = set()
    for rp in r['replaced']:
        hits = [i for i, p in enumerate(pieces) if p['mesh'] == rp['mesh'] and i not in take and _same_yaw(p.get('yaw', 0), rp['yaw'])
                and math.dist(p['pos'], rp['pos']) < 0.05]
        if not hits:
            print(f'  {rid}: re-layout: no block-out {rp["mesh"]} at {rp["pos"]} (a case the room code adds): left as it is')
            continue
        take.add(hits[0])
    # A ROOM WHOSE CASES CARRY NO STRATUM (the Chandlery, the Still Room, the Chapel: game core's strata_by_floor and
    # cover_strata deal its ground-floor cases out itself): its themed cases carry none either
    kit_std = [pieces[i] for i in take if pieces[i]['mesh'] == 'SM_Bookcase_Standard']
    no_strata = bool(kit_std) and all(p.get('stratum') is None for p in kit_std)
    themed = []
    kept_kit = 0
    gallery_n = [0]
    reach_n = {'stair': 0, 'lowered': 0, 'no floor': 0, 'in a stair': 0}
    for c in r['cases']:
        lay = lay_of(c['design'])
        carcass[c['design']] = lay['carcass']
        # EVERY PLACE IN REACH (the lead, 728c7f72's batch gate: 195 shelf places unreachable). A case stands where the
        # keeper can stand before it: not behind a stair's climb (the Reading Room's gallery stair, art's block-out, ran
        # up in front of three gallery cases), and not up on a wall with no gallery before it (the Map Gallery's four
        # oversize cases at 3 m on its east wall, past the mezzanine's end). A gallery case with no floor before it comes
        # down to the floor when it stands clear there; else it is not placed. Its kit cases stay out either way.
        if recipe().get('reach_check', True):
            w0, d0 = lay['width'], 2 * lay['carcass'][1][2]
            if c['pos'][2] > 0.5 and stair_before(layout, c['pos'], c['yaw'], w0, d0):     # (a gallery's: on the floor, the gate finds none)
                reach_n['stair'] += 1
                print(f'  {rid}: re-layout: {c["design"]} at {c["pos"]} not placed: a stair climbs before its face')
                continue
            if c['pos'][2] > 0.5 and not floor_before(layout, c['pos'], c['yaw'], w0, d0):
                low = dict(c, pos=[c['pos'][0], c['pos'][1], 0.0])
                if floor_clear(layout, pieces, take, themed, r.get('props', []), low, w0, d0):
                    reach_n['lowered'] += 1
                    print(f'  {rid}: re-layout: {c["design"]} at {c["pos"]}: no floor before it up there; down to the floor')
                    c = low
                else:
                    reach_n['no floor'] += 1
                    print(f'  {rid}: re-layout: {c["design"]} at {c["pos"]} not placed: no floor before it, none clear below')
                    continue
            if c['pos'][2] <= 0.5 and on_stair(layout, footprint(c['pos'], c['yaw'], w0, d0), c['pos'][2]):
                reach_n['in a stair'] += 1
                print(f'  {rid}: re-layout: {c["design"]} at {c["pos"]} not placed: it stands in a stair\'s flight')
                continue
        # A GALLERY KEEPS ITS WALKWAY (game core, 2026-12-08; round 43's gate: the Chronicle Stacks' and the Orrery's gallery
        # walks stopped short, 173 Reading Room gallery places had no room to stand). The planner (tools/relayout.py
        # add_case) checks a case against furniture, other cases and their faces only on the floor; off it, a themed case
        # of any depth took a kit case's place -- 0.5 to 1.4 m deep where the kit's was 0.39 (oversize 0.53) on a gallery
        # built for the kit's. Off the floor, a themed case deeper than the kit case it replaces (+5 cm) is not placed:
        # the kit cases it would have taken stand, as art's block-out had them.
        # A DOORWAY STAYS OPEN (game core, 2026-12-08; round 43's gate: the Memory Theatre's case stood 8 cm into the
        # portal curtain, the places at its end with nowhere to stand): a themed case whose footprint meets a portal's
        # opening (2.8 m wide, 0.6 m to either side of the wall) is not placed either; the kit case it would take stands
        at_door = any(abs(c['pos'][2] - d['pos'][2]) < 1.5 and any(
            footprints_meet(c['pos'], c['yaw'], lay['width'], 2 * lay['carcass'][1][2],
                            d['pos'], d.get('yaw', 0) + turn, 2.8, 0.6) for turn in (0, 180))
            for d in layout.get('portals', []))
        if c['pos'][2] > 0.5 or at_door:
            kit_mesh = ROLES[c['role'] == 'oversize']
            kit_d = 2 * carcass[kit_mesh][1][2] if kit_mesh in carcass else 0.53
            # THE GALLERY VARIANT (fp-art-ui, 2026-12-08; the recipe's `gallery_variants`): the design pressed shallow along
            # its depth only (art/tools/gallery_variants.py: SM_Bookcase_<Name>_Gallery, the same front, rows and slots,
            # 0.42 m in all) stands where the design itself is too deep for the gallery. Not in a doorway: that stays open
            gal = c['design'] + '_Gallery'
            if (not at_door and recipe().get('gallery_variants') and 2 * lay['carcass'][1][2] > kit_d + 0.05
                    and os.path.exists(os.path.join(SIDECARS, gal[len('SM_Bookcase_'):] + '.json'))):
                glay = lay_of(gal)
                if 2 * glay['carcass'][1][2] <= kit_d + 0.05:
                    carcass[gal] = glay['carcass']
                    c, lay = dict(c, design=gal), glay
                    gallery_n[0] += 1
            if at_door or 2 * lay['carcass'][1][2] > kit_d + 0.05:
                half_w = lay['width'] / 2 if 'width' in lay else lay['carcass'][1][0]
                back = [i for i in take if pieces[i]['mesh'] in ROLES and _same_yaw(pieces[i].get('yaw', 0), c['yaw'])
                        and abs(pieces[i]['pos'][2] - c['pos'][2]) < 0.3
                        and math.dist(pieces[i]['pos'][:2], c['pos'][:2]) <= half_w + 0.55]
                for i in back:
                    take.discard(i)
                    # ITS STRATUM COMES WITH IT (fp-art-ui's re-author 03854e71: slots 32,635 -> 28,660, the Reading Room
                    # 1,056 -> 17): art's gallery kit cases carry no stratum -- the planner gave each themed case its
                    # stratum -- so a kit case standing again was nobody's, and Bays shelved nothing on it
                    if not no_strata and c.get('stratum') is not None and pieces[i].get('stratum') is None:
                        pieces[i]['stratum'] = c['stratum']
                    # AND ITS ROLE (the Bindery's gallery: art's six oversize kit cases, the plan's two oversize and three
                    # standard there, stratum III's two among them; back as six oversize, stratum III lost 181 places):
                    # standing in for a standard themed case, the kit case is the standard one (as wide, shallower)
                    if c['role'] != 'oversize' and pieces[i]['mesh'] == ROLES[True]:
                        pieces[i]['mesh'] = ROLES[False]
                kept_kit += len(back)
                continue
        themed.append({'mesh': ROLES[c['role'] == 'oversize'], 'design': c['design'], 'pos': list(c['pos']), 'yaw': c['yaw'],
                       'stratum': None if no_strata else c['stratum'], 'note': f're-layout ({c["as"]})'})
    if any(reach_n.values()):
        print(f'  {rid}: re-layout: in reach: {reach_n["stair"]} cases behind a stair and {reach_n["no floor"]} with no floor '
              f'before them not placed, {reach_n["lowered"]} brought down to the floor, {reach_n["in a stair"]} standing in a stair\'s '
              f'flight not placed')
    if gallery_n[0]:
        print(f'  {rid}: re-layout: {gallery_n[0]} gallery variants (pressed to the kit depth) in place of designs too deep for a gallery')
    if kept_kit:
        print(f'  {rid}: re-layout: {len(r["cases"]) - len(themed)} cases too deep for a gallery or in a doorway: {kept_kit} kit cases kept')
    # A PUZZLE'S CASE (its block-out note: the Catalogue Hall's ring, Flett's rings, the wing's class bays, the pit pair):
    # its note, and the kit case's stratum if it had one, go to the themed case standing where it stood (the same yaw,
    # its middle within the themed case's width); with none there, the kit case stays. Game core's room code finds it by
    # its note as before, and places relayout_apply.mesh_of(p) with Bays.lay_of(p)'s rows.
    kept = []
    for i in sorted(take):
        p = pieces[i]
        if not p.get('note') or 'dressing' in p['note']:
            continue
        best = None
        for q in themed:
            if q.get('kit_note') not in (None, p['note']) or not _same_yaw(q['yaw'], p.get('yaw', 0)) or abs(q['pos'][2] - p['pos'][2]) > 0.3:
                continue
            d = math.dist(q['pos'][:2], p['pos'][:2])
            if d <= LAYS[q['design']]['width'] / 2 + 0.1 and (best is None or d < best[0]):
                best = (d, q)
        if best:
            q = best[1]
            q['kit_note'] = q['note'] = p['note']
            if p.get('stratum') is not None and not no_strata:
                q['stratum'] = p['stratum']
        else:
            take.discard(i)
            kept.append(i)
            print(f'  {rid}: re-layout: the case "{p["note"]}" at {p["pos"]} has no themed case on its place: kept')
    # A KIT CASE THAT STANDS STANDS ALONE (game core, 2026-12-08; round 43's gate: 244 of your timeline's wing's shelf places and
    # 20 of the Keepers' Study's "boxed in", their slots inside a themed case's colliders). A puzzle's kit case with no
    # themed case on its place was kept, but the themed cases planned beside and over it stayed too: the wing's Bay 1
    # and Bay 8's cases stood 0.2-0.4 m inside a themed free case. A themed case whose span along the wall reaches into a
    # kept kit case (the same height and turn) is not placed.
    def overlaps(q, k):
        if abs(q['pos'][2] - k['pos'][2]) > 0.3:
            return False
        lay = LAYS[q['design']]
        kd = 0.53 if k['mesh'] == ROLES[True] else 0.39
        return footprints_meet(q['pos'], q['yaw'], lay['width'], 2 * lay['carcass'][1][2],
                               k['pos'], k.get('yaw', 0), 1.05, kd)
    standing = [pieces[i] for i in range(len(pieces)) if i not in take and pieces[i]['mesh'] in ROLES]
    if standing:                                  # (kept above, kept for a gallery, or never planned out: a room's own)
        before = len(themed)
        clear = [q for q in themed if not any(overlaps(q, k) for k in standing)]
        # SLID ALONG ITS WALL, NOT LEFT OUT (fp-art-ui, 2026-12-08; the recipe's `slide_off_kit`): a themed case over a kit
        # case that stands moves along its own wall (its local x) by the least step, up to SLIDE_MAX, that clears every
        # standing kit case, every themed case already placed and every doorway -- the wing's class bays keep their kit
        # side cases and get their themed back-wall cases back between them. The same case, rows and stratum: only its
        # place along the wall changes. One that no step clears is left out, as before.
        slid = 0
        if recipe().get('slide_off_kit'):
            placed = list(clear)
            for q in themed:
                if q in clear:
                    continue
                w, d = LAYS[q['design']]['width'], 2 * LAYS[q['design']]['carcass'][1][2]
                a = math.radians(q['yaw'])
                for s in sorted((k * SLIDE_STEP * sgn for k in range(1, int(SLIDE_MAX / SLIDE_STEP) + 1) for sgn in (1, -1)), key=abs):
                    q2 = dict(q, pos=[q['pos'][0] + s * math.cos(a), q['pos'][1] + s * math.sin(a), q['pos'][2]])
                    if any(overlaps(q2, k) for k in standing):
                        continue
                    if any(abs(o['pos'][2] - q2['pos'][2]) < 0.3 and footprints_meet(
                            q2['pos'], q2['yaw'], w, d, o['pos'], o['yaw'], LAYS[o['design']]['width'],
                            2 * LAYS[o['design']]['carcass'][1][2]) for o in placed):
                        continue
                    if door_meets(layout, q2['pos'], q2['yaw'], w, d):
                        continue
                    if 'size_m' in layout:        # (and stays in the room: a slide round a corner went through the wall)
                        hx, hy = layout['size_m'][0] / 2 + 0.01, layout['size_m'][1] / 2 + 0.01
                        if any(abs(x) > hx or abs(y) > hy for x, y in footprint(q2['pos'], q2['yaw'], w, d, 0)):
                            continue
                    q2['note'] = q['note'] + f' slid {s:+.2f} m'
                    placed.append(q2)
                    slid += 1
                    break
            clear = placed
        themed = clear
        if slid:
            print(f'  {rid}: re-layout: {slid} themed cases slid along their wall off a kit case that stands')
        if len(themed) < before:
            print(f'  {rid}: re-layout: {before - len(themed)} themed cases left out over a kit case that stands')
    new = [p for i, p in enumerate(pieces) if i not in take] + themed
    in_stair = 0
    for pr in r.get('props', []):
        b = kit_box(pr['mesh'])
        if (recipe().get('reach_check', True) and b and pr['pos'][2] <= 0.5
                and on_stair(layout, rect(pr['pos'], pr['yaw'], b[0], b[1], b[2], b[3]), pr['pos'][2])):
            in_stair += 1
            print(f'  {rid}: re-layout: the prop {pr["name"]} at {pr["pos"]} not placed: it stands in a stair\'s flight')
            continue
        new.append({'mesh': pr['mesh'], 'pos': list(pr['pos']), 'yaw': pr['yaw'], 'note': f'dressing (re-layout): {pr["name"]}'})
    # THE CUT (#250: a big room's ~1,100 books spread thin over a hundred cases, the bare ones never tagged): the recipe's
    # `cut` -- cases by their final place (block-out metres, within 0.1 m and on the same level) -- are not built at all,
    # themed or kit, so the room's books spread over the cases that stay (Bays.room). Its `props` stand in some of them
    n_cut = 0
    for k in r.get('cut', []):
        hit = [q for q in new if (q['mesh'] in ROLES or q['mesh'].startswith('SM_Bookcase')) and abs(q['pos'][2] - k['pos'][2]) < 0.3
               and math.dist(q['pos'][:2], k['pos'][:2]) < 0.1]
        if not hit:
            print(f'  {rid}: re-layout: no case at {k["pos"]} to cut')
            continue
        new.remove(min(hit, key=lambda q: math.dist(q['pos'][:2], k['pos'][:2])))
        n_cut += 1
    layout['pieces'] = new
    print(f'  {rid}: re-layout: {len(take)} kit cases out, {len(themed)} themed cases and {len(r.get("props", [])) - in_stair} props in'
          + (f', {n_cut} cases cut' if n_cut else ''))
    return True


def extras(rid, layout):
    """The recipe's `extras` for this room, whether or not its cases are re-laid: pieces and lights the layout asks
    for (the Little Theatre's portrait corridor lamps, game core and art 12-06)."""
    x = recipe().get('extras', {}).get(rid)
    if not x or layout.get('_extras'):
        return
    layout['_extras'] = True
    layout['pieces'] = layout['pieces'] + [dict(p) for p in x.get('pieces', [])]
    layout['lights'] = layout.get('lights', []) + [dict(l) for l in x.get('lights', [])]


def mesh_of(p):
    """The model a layout piece places: its design, else its mesh."""
    return p.get('design') or p['mesh']


def lay_for(p, kit_lay, kit_over):
    """Bays.fill's rows for a layout piece: its design's, else the kit bay's."""
    if p.get('design'):
        return lay_of(p['design'])
    return kit_over if p['mesh'] == 'SM_Bookcase_Oversize' else kit_lay
