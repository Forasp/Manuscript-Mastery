"""ROOMS 28-31 of the slice scene (writing/rooms.md, Act IV's last and the epilogue): the Returns (the finale: the three
endings, one a turn), the Lodestone Stack (optional; its dead chain), Flett's shelves (by year, the lamp) and your
timeline's wing (the last shelf of the turn: shelving it completes the library and the wheel turns), built by
tools/author_slice.py from art's block-outs as tools/rooms_act4.py does. Object names here are
project/data/rooms/act5.json's.

  build(S, rooms, bays, slots, books_by_room, shelf_books) -> {book id: placement}
  vestibule(S, V, slots): the Returns door's own slot, in the Vestibule's drop wall (Mekhitar's A)
  FLOORS(rooms) / place_extras(S, rooms, rng, floors)
"""
from rooms_act1 import sock, card
from rooms_act3b import slot, by_note
import math
import re
import relayout_apply

ROOMS = ('returns', 'lodestone-stack', 'flett-shelves', 'own-timeline-wing')
TRAY = (('Teapot', 'teapot', 'SM_OilJar', (0.45, 0.3, 0.2)), ('Mug', 'mug', 'SM_GluePot', (0.9, 0.9, 0.85)),
        ('Cup', 'cup', 'SM_GluePot', (1.3, 1.3, 1.3)))
ART_TRAY = {'teapot': 'SM_Teapot', 'mug': 'SM_Mug', 'cup': 'SM_Cup'}       # art d2bd9c4


def marker(R, mid):
    m = next(m for m in R.L['markers'] if m['id'] == mid)
    return R.E(*m['pos']), m.get('yaw', 0)


def vestibule(S, V, slots):
    """The Returns door's face in the drop wall: its own slot, which takes your register (returns.register-lock). The
    register's home place: it counts for the Returns."""
    p = next(p for p in V.L['portals'] if p['id'] == 'vestibule.drop-wall-door')
    pos, yaw = V.E(*p['pos']), p['yaw']
    at = S.at(pos, yaw, (0.6, 1.0, -0.15))
    S.obj('returns.door-slot', at, {'MMSlot': {'rule': 'id:the-register-begun', 'room': 'returns', 'radius': 0.2}}, parent=V.root, yaw=yaw)
    slots['returns.door-slot'] = (at, yaw)


# ============================================================================ 28. THE RETURNS
def returns(S, R, bays, slots, books, special):
    pi, ppos, pyaw = R.find('SM_BookDrop_Plate')
    R.used.add(pi)
    R.piece('SM_BookDrop_Plate', 'The Slot', ppos, pyaw, comps={'MMUse': {'use': 'returns.slot-flap', 'kind': 0, 'radius': 0.5}})
    # the slot's lip (Hold the wheel: the ribboned rite set there), the plate over it, the ledge beside it
    slot(S, R, slots, "The Slot's Lip", S.at(ppos, pyaw, (0, -0.12, -0.12)), pyaw, 'id:the-return-rite', radius=0.14, counted=False)
    slot(S, R, slots, 'returns.slot-plate', S.at(ppos, pyaw, (0, 0.35, -0.05)), pyaw, 'id:the-slot-plate', radius=0.12)
    special['the-slot-plate'] = ('returns', 'slot', 'returns.slot-plate')
    slot(S, R, slots, 'returns.slot-ledge', S.at(ppos, pyaw, (0.55, -0.1, -0.12)), pyaw, 'id:the-last-green-card', radius=0.12)
    card(S, R, 'Oh. There you are. (pencil)', S.at(ppos, pyaw, (0.75, -0.05, -0.02)), pyaw, False, tint=(0.75, 0.75, 0.72))
    # the ledger stand by the slot: the ledger's place, and where the endings that are pages are laid
    stand = S.at(ppos, pyaw, (-1.1, -1.0, -0.6))
    stand_mesh = 'SM_LedgerStand' if 'SM_LedgerStand' in S.KIT else 'SM_Lectern'
    if stand_mesh == 'SM_LedgerStand':                  # (art's own stand by the slot is this one: not a second in it, the overlap check 2026-12-18)
        R.used.add(R.find('SM_LedgerStand')[0])
    lr = R.piece(stand_mesh, 'The Ledger Stand', stand, pyaw + 180)
    rest = sock('SM_LedgerStand', 'SOCKET_Ledger') if stand_mesh == 'SM_LedgerStand' else (0, 1.12, 0)
    slot(S, R, slots, 'returns.ledger-stand', S.at(stand, pyaw + 180, rest), pyaw + 180, 'id:the-ledger-of-returns', radius=0.15)
    S.obj('The Ledger: Your Last Page', S.at(stand, pyaw + 180, (-0.2, 1.2, 0.05)),
          {'MMUse': {'use': 'returns.lay-last-page', 'kind': 0, 'radius': 0.12}}, parent=R.root)
    S.obj('The Ledger: Your Whole Book', S.at(stand, pyaw + 180, (0.2, 1.2, 0.05)),
          {'MMUse': {'use': 'returns.lay-whole-book', 'kind': 0, 'radius': 0.12}, 'MMReveal': {'shown_at_start': 0}}, parent=R.root)
    card(S, R, 'It came. (pencil, beside your page)', S.at(stand, pyaw + 180, (0, 1.198, 0.2)), pyaw + 180, False, tint=(0.75, 0.75, 0.72), flat=True)
    # Turn together's beat (writing's endings check G14: "So this is where you're from.", in Flett's pencil): hidden
    # here; at the Turning it stands at the last shelf filled (src/mm_library.cpp FX_TURNING), as Write back's does
    card(S, R, 'turn-together.beat', S.at(stand, pyaw + 180, (0.3, 1.198, 0.2)), pyaw + 180, False, tint=(0.75, 0.75, 0.72), flat=True)
    # the chair facing the slot, a little to one side; the tray beside it
    ci, cpos, cyaw = R.find('SM_Chair')
    R.used.add(ci)
    seat = (cpos[0] + 0.8, 0.0, cpos[2])
    slot(S, R, slots, 'Chair Facing the Slot', seat, cyaw, 'id:returns.chair-item', radius=0.6)
    slot(S, R, slots, 'returns.chair', (seat[0], 0.48, seat[2]), cyaw, 'id:a-card-on-the-chair', radius=0.12)
    R.chair = (cpos, cyaw)
    S.obj("Novel's Place", (seat[0] + 0.55, 0.0, seat[2] + 0.2), None, parent=R.root, yaw=180)   # by the chair, facing the slot
    tray = (seat[0] + 0.8, 0.02, seat[2])
    if 'SM_TeaTray' in S.KIT:                         # art's tin tray: the pot, the mug and the cup on its sockets
        R.piece('SM_TeaTray', 'The Tea Tray', (tray[0], 0.0, tray[2]), 0)
        for what, iid, _, _ in TRAY:
            slot(S, R, slots, f'Tray: {what}', S.at((tray[0], 0.0, tray[2]), 0, sock('SM_TeaTray', f'SOCKET_{what}')), 0, f'id:returns.{iid}',
                 radius=0.08)
    else:
        for k, (what, iid, _, _) in enumerate(TRAY):
            slot(S, R, slots, f'Tray: {what}', (tray[0], 0.02, tray[2] - 0.2 + 0.2 * k), 0, f'id:returns.{iid}', radius=0.1)
    card(S, R, 'The Clean Cup, Poured', (tray[0] + 0.1, 0.006, tray[2] + 0.1), 0, False, tint=(0.6, 0.4, 0.25), flat=True)
    R.tray = tray
    # the ruled lines hanging in the air the length of the room (art 289d5ce: an 8 m sheet, no collider), either side of it
    if 'SM_RuledLines_8m' in S.KIT:
        for bx in (-3.0, 3.0):
            R.piece('SM_RuledLines_8m', 'The Ruled Lines', R.E(bx, 0.0, 0.0), 90, colliders=False)
    # the light (rooms.md 28): the Margin's paper-white, from nowhere in particular: two broad soft fills under the ceiling
    for k, dz in enumerate((-3.0, 3.0)):
        S.obj('Returns Paper Light', R.E(0.0, dz, 6.5), {'PointLight': {'on': 1, 'intensity': 2.4, 'range': 16, 'col_r': 0.96, 'col_g': 0.95,
                                                                        'col_b': 0.9, 'flicker': 0, 'shadows': 0, 'bounce': 0.5}}, parent=R.root)
    R.lights({})
    R.portals({'returns.the-only-door': 'The Only Door'})
    R.build_rest()


# ============================================================================ 29. THE LODESTONE STACK (optional)
def lodestone_stack(S, R, bays, slots, books, special):
    # (design ruling, 2026-11-27: no anterooms; #17: no dead chain, Quell dispels) the Commissioner's desk just inside the filings door
    li, lpos, lyaw = by_note(R, 'SM_ReadingDesk', "the Commissioner's desk")
    R.used.add(li)
    R.piece('SM_ReadingDesk', "The Commissioner's Desk", lpos, lyaw)
    dpos, dyaw = marker(R, 'lodestone-stack.desk')
    slot(S, R, slots, 'lodestone-stack.desk', (dpos[0], 0.764, dpos[2]), dyaw, 'id:the-commissioners-minority-report', radius=0.15)
    # the compass floor: the north point's reading stand
    fi, fpos, fyaw = R.find('SM_CompassFloor_8m')
    north = S.at(fpos, fyaw, sock('SM_CompassFloor_8m', 'SOCKET_North'))
    if 'SM_LodestoneNeedle' in S.KIT:                 # the iron needle on its pivot, north and south (art 289d5ce; floor-thin)
        R.piece('SM_LodestoneNeedle', 'The Needle', fpos, fyaw, colliders=False)
    special['the-last-directive'] = ('lodestone-stack', 'at', (north[0], 0.006, north[2] - 0.4), 0)
    R.lights({})
    R.portals({'lodestone-stack.filings-door': 'The Filings Door (stack)'})
    # Novel's place (writing/novel.md, design ruling 2026-11-28: ears flat at the filings): just inside the filings door, facing in
    fd = next((p for p in R.L['portals'] if p['id'] == 'lodestone-stack.filings-door'), None)
    if fd is not None:
        S.obj("Novel's Place", R.E(fd['pos'][0], fd['pos'][1] + 1.2, 0.0), None, parent=R.root, yaw=(fd.get('yaw', 0) + 180) % 360)
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 30. FLETT'S SHELVES
def flett_shelves(S, R, bays, slots, books, special):
    R.round = 8.9                                     # inside its round wall: nothing strewn in the floor's corners beyond it
    li, lpos, lyaw = by_note(R, 'SM_Lectern', 'the logbook lectern')
    R.used.add(li)
    R.piece('SM_Lectern', 'The Logbook Lectern', lpos, lyaw)
    slot(S, R, slots, 'flett-shelves.lectern', S.at(lpos, lyaw, (0, 1.12, 0)), lyaw, 'id:the-record-of-the-eleventh-world', radius=0.15)
    # the spiral: 22 cases in three rings, the earliest year at the floor's ring to the last at the top, each year on its case
    # SHELF IDS (the director, 2026-12-21: "manually specify which book goes into which spot on the shelf"): each case is one shelf row,
    # flett-shelves.<n> (n its place in the climb), its books in year order and call order within a year, each a spot of its own
    # (Bays.shelf_row: rule id:<book>, the row's run and order). Mark Shelf, the row's outline and reading along work as on any
    # shelf; nothing reads the books' call numbers to place them. The list is made here from each book's shelf_year
    # THE CLIMB'S ORDER (the director's "1901 to 1937 climb", ruled 2026-12-21): round the floor's ring, then ring 2, then ring 3,
    # each ring from where its stair comes up, the way a keeper walks it: the long way round to the stair that leaves it, since the short
    # arc between the two stairs is where they stand (ring 2's west arc can't be walked). The top ring, with no stair leaving it, keeps
    # the ring below's turn. (The case list was the layout's order, which after the relayout mixed the rings.)
    cases = [i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard']
    ang = lambda p: math.atan2(p['pos'][1], p['pos'][0])
    steps = sorted((p for p in R.L['pieces'] if 'Stair' in p['mesh'] or 'Spiral' in p['mesh']), key=lambda p: p['pos'][2])
    rings = sorted({round(R.L['pieces'][i]['pos'][2]) for i in cases})
    walk, d = {}, 1.0
    # (where a landing-bridge comes on to a ring from the one spiral, the ring is come up on at the bridge's far end, not at the post)
    def bridge_end(b):
        L = float(re.search(r'_(\d+)p(\d+)m$', b['mesh']).group(0)[1:-1].replace('p', '.'))
        t = math.radians(b['yaw'] + 180)              # (a layout yaw turns a piece's +X to the bearing yaw + 180: engine x = ox - x)
        return math.atan2(b['pos'][1] + L * math.sin(t), b['pos'][0] + L * math.cos(t))
    bridges = [p for p in R.L['pieces'] if p['mesh'].startswith('SM_Landing_Bridge')]
    for r in rings:
        come = ang(max((s for s in steps if s['pos'][2] < r - 0.5), key=lambda s: s['pos'][2], default=steps[0]))
        come = next((bridge_end(b) for b in bridges if abs(b['pos'][2] - r) < 0.5), come)
        leave = [s for s in steps if r - 0.5 <= s['pos'][2] < r + 0.5]
        if leave:                                     # anticlockwise if that is the long way to the stair that leaves
            d = 1.0 if (ang(leave[0]) - come) % math.tau > math.pi else -1.0
        walk[r] = (come, d)
    cases.sort(key=lambda i: (round(R.L['pieces'][i]['pos'][2]),
                              (walk[round(R.L['pieces'][i]['pos'][2])][1] * (ang(R.L['pieces'][i]) - walk[round(R.L['pieces'][i]['pos'][2])][0])) % math.tau))
    # each year on its mark between the room's FIRST and LAST years (from a fixed 1901 the first case took 1901 alone, and held nothing)
    years = [b.get('shelf_year') or 1937 for b in books]
    y_lo, y_hi = min(years), max(years)
    by_case = {}
    for b in books:
        y = b.get('shelf_year') or 1937
        by_case.setdefault(min(len(cases) - 1, max(0, round((y - y_lo) / max(1, y_hi - y_lo) * (len(cases) - 1)))), []).append(b)
    # (a case its years overfill passes the rest on to the next case up, before that case's own: the climb's order kept)
    carry = []
    for n in range(len(cases)):
        mine = carry + sorted(by_case.get(n, []), key=lambda b: (b.get('shelf_year') or 1937, S.call_key(b), b['id']))
        if not mine:                                  # the director dislikes an empty case: none is left so
            raise SystemExit(f"author_slice: flett-shelves: case {n} of {len(cases)} has no books; nothing saved")
        i = cases[n]
        p = R.L['pieces'][i]
        y0 = mine[0].get('shelf_year') or 1937
        ref = R.piece(relayout_apply.mesh_of(p), f"Flett's Shelves: {y0}s", R.E(*p['pos']), p['yaw'])
        R.used.add(i)
        carry = bays.shelf_row(ref, bays.lay_of(p), mine, f'flett-shelves.{n}')
        held = len(mine) - len(carry)
        print(f"  flett-shelves.{n}: ring {rings.index(round(p['pos'][2])) + 1}, {math.degrees(ang(p)):.0f} deg, "
              f"{y0}-{mine[held - 1].get('shelf_year') or 1937 if held else '-'}, {held} books" + (f", {len(carry)} passed on" if carry else ''))
    if carry:
        raise SystemExit(f"author_slice: flett-shelves: {len(carry)} books past the top case; nothing saved")
    for i in cases:
        if i not in R.used:
            R.used.add(i)
            p = R.L['pieces'][i]
            R.piece(relayout_apply.mesh_of(p), "Flett's Shelves case", R.E(*p['pos']), p['yaw'], colliders='box')
    # its beam (rooms.md 30: the great lens turns and the beam sweeps the room, round and round): a SpotLight the sim turns
    S.SPECIAL_LAMPS.setdefault('The Lamp-Room Lamp', {'fuel': 'kindle', 'light': {'col_r': 1.0, 'col_g': 0.85, 'col_b': 0.6},
                                                      'beam': {'range': 16}})
    R.lights({'the lamp-room light': 'The Lamp-Room Lamp'})
    R.portals({'flett-shelves.entrance': 'The Study Door (shelves)'})
    R.build_rest()


# ============================================================================ 31. YOUR TIMELINE'S WING (the epilogue)
def own_timeline_wing(S, R, bays, slots, books, special):
    # ten class bays: each class's books in its bay's first case, in the Keeper's Order (one run a class)
    P = R.L['pieces']
    mine_of, hits_of = {}, {}
    for c in range(10):
        hits = [i for i, p in enumerate(P) if p['mesh'] == 'SM_Bookcase_Standard' and p.get('note') == f'class {c} bay']
        if hits:
            hits_of[c] = hits
            mine_of[c] = sorted([b for b in books if b.get('call') and S.call_parts(b['call'])[1][:1] == str(c)], key=S.call_key)
    # A CLASS'S BOOKS OVER ALL ITS BAY (#250: the wing's bays held their books in their first few cases, the rest bare): each class's
    # books spread over its own eleven cases (Bays.share). A bay keeps to its class, and the unfinished end stays empty, waiting
    frac_of, cases_of = bays.share(R, hits_of, mine_of, [])
    for c in range(10):
        if c not in hits_of:
            continue
        cases = cases_of.get(c, hits_of[c])
        # THE BAY'S CASES IN TURN (round 39's quick check: 619 of the wing's 1,044 volumes had no home -- only each bay's
        # first case was filled, and fill's leftovers were dropped): one run a class, its order carried case to case
        left, order = list(mine_of[c]), {}
        for k, i in enumerate(cases):
            if k > 0 and not left:
                break
            R.used.add(i)
            p = P[i]
            pos, yaw = R.E(*p['pos']), p['yaw']
            # (a given case shares its bay's name: the scene's string table)
            name = f'Wing Bay {c}' if k == 0 else f'Wing Bay {c} case {k + 1}' if i in hits_of[c] else f'Wing Bay {c} case'
            ref = R.piece(relayout_apply.mesh_of(p), name, pos, yaw)
            if left:
                left = bays.fill(name, ref, pos, yaw, left, bays.lay_of(p), lambda f, c=c: f'shelf:own-timeline-wing/0/{f}/{c}',
                                 lambda f, c=c: f'own-timeline-wing.c{c}.{f}', order=order,
                                 frac=1.0 if k == len(cases) - 1 else frac_of.get(c, 1.0))
        if left:
            print(f'  own-timeline-wing: class {c} bay short of cases: {len(left)} books with no slot')
    R.lights({})
    R.portals({'own-timeline-wing.entrance': 'The Outer Doors (wing)'})
    R.build_rest()


def build(S, rooms, bays, slots, books_by_room, shelf_books):
    special = {}
    vestibule(S, rooms['vestibule'], slots)
    for rid, fn in (('returns', returns), ('lodestone-stack', lodestone_stack), ('flett-shelves', flett_shelves),
                    ('own-timeline-wing', own_timeline_wing)):
        fn(S, rooms[rid], bays, slots, shelf_books(rid) if rid != 'returns' else [], special)
    return special


def FLOORS(rooms):
    out = {}
    for rid in ROOMS:
        R = rooms[rid]
        w, d = R.L['size_m'][0], R.L['size_m'][1]
        out[rid] = (R.ox - w / 2 + 1.5, -d / 2 + 1.5, R.ox + w / 2 - 1.5, d / 2 - 1.5)
    return out


def place_extras(S, rooms, rng, floors):
    """The chair on its side and the upset tray."""
    RT = rooms['returns']
    K = S.KIT
    cpos, cyaw = RT.chair
    S.rigid_item(RT, 'The Chair', 'returns.chair-item', 'SM_Chair', {'mesh': K['SM_Chair']['parts'][0]}, (cpos[0] - 0.6, 0.0, cpos[2] + 0.8),
                 cyaw + 95, (0.25, 0.45, 0.25), 6.0, radius=0.6)
    tx, _, tz = RT.tray
    for k, (what, iid, mesh, t) in enumerate(TRAY):
        mr = {'mesh': K[mesh]['parts'][0], 'tint_r': t[0], 'tint_g': t[1], 'tint_b': t[2]}
        if ART_TRAY[iid] in K:
            mesh = ART_TRAY[iid]
            mr = {'mesh': K[mesh]['parts'][0]}
        S.rigid_item(RT, f'The {what}', f'returns.{iid}', mesh, mr,
                     (tx - 1.5 + rng.uniform(-0.5, 0.5), S.FLOOR_LIFT, tz + 1.2 + rng.uniform(-0.5, 0.5)), rng.uniform(0, 360), (0.06, 0.07, 0.06), 0.3,
                     radius=0.12)
