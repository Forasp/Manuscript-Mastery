"""ROOMS 14-16 of the slice scene (writing/rooms.md: the Counting House and the Hearth Hall, the last of
Act II, and the Lens Room, the first of Act III), built by tools/author_slice.py from art's block-outs.
As tools/rooms_act1.py: the layout's pieces as art placed them, game core naming the ones the puzzles
use at their sockets. Object names here are the ones project/data/rooms/act3.json uses.

  build(S, rooms, bays, slots, books_by_room, shelf_books) -> {book id: placement}
  FLOORS(rooms) / place_extras(S, rooms, rng, floors)
"""
from rooms_act1 import sock, mark_used, card
from rooms_act2 import wheel_under

ROOMS = ('counting-house', 'hearth-hall', 'lens-room')
# the great scale's brass weights, in ducats (Mekhitar: "marked in ducats of silver"): one of each power
# of two, so the widow Prentice's 47 is one set only (32 + 8 + 4 + 2 + 1)
WEIGHTS = (1, 2, 4, 8, 16, 32)
PAN = 5                                    # the pan's places: 47 takes five weights
TALLIES = (1, 4, 1, 2)                     # the green tallies in the old ledger, the coffer's figures
COFFER_START = (6, 0, 8, 3)
GRATE = ('ash', 'kindling', 'turf', 'log')  # Heaney's order, back of the grate to front
# the festival table's eight places (writing: hearth-hall.festival-table), Blender (x, y) on the table
PLACES = (('Head', (-7.7, -1.0), 'id:hearth-hall.loaf'), ('Foot', (7.7, -1.0), 'id:hearth-hall.feast-candle'),
          ('Centre', (0.0, -1.0), 'id:hearth-hall.sword'),
          ('Corner NW', (-7.3, -0.6), 'kind:feast-lamp'), ('Corner SW', (-7.3, -1.4), 'kind:feast-lamp'),
          ('Corner NE', (7.3, -0.6), 'kind:feast-lamp'), ('Corner SE', (7.3, -1.4), 'kind:feast-lamp'),
          ('Eighth', (2.0, -1.4), 'id:hearth-hall.green-quill'))
TABLE_TOP = 0.762
LENSES = (3, 5, 6)                          # each lens's tilt at the start (face 0 is true down the bench)


def slot(S, R, slots, name, pos, yaw, rule, radius=0.12, run=None, order=0):
    """A named place that is not a shelf (room '-': it does not count toward the room's restoration)."""
    c = {'rule': rule, 'room': '-', 'radius': radius}
    if run:
        c.update(run=run, order=order)
    S.obj(name, pos, {'MMSlot': c}, parent=R.root, yaw=yaw)
    slots[name] = (pos, yaw)


def swap(S, R, old, new, name, comps=None):
    """Each layout piece `old` as `new` (a stand-in art has since replaced) under one shared name;
    the first's (pos, yaw)."""
    first = None
    for i, p in enumerate(R.L['pieces']):
        if p['mesh'] != old:
            continue
        R.used.add(i)
        pos, yaw = R.E(*p['pos']), p['yaw']
        R.piece(new, name, pos, yaw, comps=comps if first is None else None)
        first = first or (pos, yaw)
    return first


# ============================================================================ 14. THE COUNTING HOUSE
def counting_house(S, R, bays, slots, books, special):
    # the great scale: the widow's debt in its left pan (five places, any weight in any)
    br, bpos, byaw = R.special('SM_GreatBalance', 'The Great Balance')
    px, py, pz = sock('SM_GreatBalance', 'SOCKET_PanL')
    for n, (dx, dz) in enumerate(((0, 0), (-0.14, -0.1), (0.14, -0.1), (-0.14, 0.1), (0.14, 0.1)), 1):
        slot(S, R, slots, f'Pan Weight {n}', S.at(bpos, byaw, (px + dx, py + (0.02 if dx else 0.0), pz + dz)), byaw, 'kind:weight', radius=0.1)
    # the strongroom: its door (the grille) until the scale balances; the coffer behind it
    R.special('SM_VaultDoor', 'Strongroom Grille', comps={'MMReveal': {'shown_at_start': 1}})
    if 'SM_Coffer' in S.KIT:                           # art's coffer (its four drums on SOCKET_Drum_1..4, art round 22)
        ci, cpos, cyaw = R.find('SM_DocumentBox')
        R.used.add(ci)
        cr = R.piece('SM_Coffer', 'The Coffer', cpos, cyaw)
        for n, (ans, start) in enumerate(zip(TALLIES, COFFER_START), 1):
            wheel_under(S, cr, sock('SM_Coffer', f'SOCKET_Drum_{n}'), f'Coffer Figure {n}', 'counting-house.coffer', 10, ans, start)
    else:
        cr, cpos, cyaw = R.special('SM_DocumentBox', 'The Coffer')
        for n, (ans, start) in enumerate(zip(TALLIES, COFFER_START), 1):
            wheel_under(S, cr, (-0.18 + 0.12 * n, 0.12, -0.2), f'Coffer Figure {n}', 'counting-house.coffer', 10, ans, start)
    card(S, R, 'A Loose Leaf (ruled)', S.at(cpos, cyaw, (0, 0.344, 0)), cyaw, False, tint=(1.1, 1.1, 1.0), flat=True)
    # the counting tables' splayed ledgers (no proxies: they are flat on the boards)
    for k in range(2):
        _, tpos, tyaw = R.find('SM_LibraryTable_4m', k)
        R.piece('SM_LedgerStack', 'Ledgers', S.at(tpos, tyaw, (0.8 - 1.6 * k, 0.76, 0.1)), tyaw + 15, colliders=False)
    # the floor's one ledger that will not move: the Survey folio (Stratum IV), where it fell
    special['the-survey-folio'] = ('counting-house', 'at', R.E(2.5, 1.5, S.FLOOR_LIFT), 30)
    R.avoid.append((R.ox - 3.5, 0.5, R.ox - 1.5, 2.5))
    R.lights({})
    R.portals({'counting-house.ledger-door': 'Chronicle Stacks Door (ledger)'})
    # the II bay's first place, earlier than all its surveys, is the Survey's (1086): it stays empty
    bays.room(R, books, lead={'II': ('The Earliest Place', 'id:the-survey-folio')})
    # the glow before the Earliest Place itself (the re-layout: the 4th standard case is another case now, elsewhere)
    cpos, cyaw, loc = bays.lead_at['The Earliest Place']
    S.obj('Earliest Place Glow', S.at(cpos, cyaw, (loc[0], loc[1] + 0.15, loc[2] - 0.6)),
          {'PointLight': {'on': 1, 'intensity': 0.8, 'col_r': 0.75, 'col_g': 0.85, 'col_b': 1.0, 'range': 2.5, 'flicker': 0,
                          'shadows': 0, 'bounce': 0.2},
           'MMReveal': {'shown_at_start': 0}}, parent=R.root)
    R.build_rest()


# ============================================================================ 15. THE HEARTH HALL
def hearth_hall(S, R, bays, slots, books, special):
    hr, hpos, hyaw = R.special('SM_Hearth_Great', 'The Great Hearth')
    fx, fy, fz = sock('SM_Hearth_Great', 'SOCKET_Fire')
    # the grate: a place for each layer, raked ash at the back to the log at the front
    for k, what in enumerate(GRATE):
        slot(S, R, slots, f'Grate: {what.capitalize()}', S.at(hpos, hyaw, (fx, fy + 0.02 + 0.05 * k, fz + 0.12 * (k - 1.5))), hyaw,
             f'id:hearth-hall.{what}', radius=0.12, run='hearth-hall.grate', order=k)
    # (art fa05f6ad: SM_FireFlames was the small fireplace's, ~0.3 m across, teardrops in the great hearth (bot chunk 3, 005);
    #  SM_FireFlames_Great is 1.4 m of logs and tongues. Until it is imported, the small one)
    S.SPECIAL_LAMPS.setdefault('Hearth Fire', {'fuel': 'kindle', 'flame': 'SM_FireFlames_Great' if 'SM_FireFlames_Great' in S.KIT else 'SM_FireFlames',
                                               'flame_at': (0, -0.7, 0),
                                               'light': {'col_r': 1, 'col_g': 0.6, 'col_b': 0.24, 'flicker': 0.3,
                                                         'flicker_speed': 5, 'shadows': 1}})
    # the girdle on the hob: a station; the meal and the buttermilk set down by it
    ox_, oy_, oz_ = sock('SM_Hearth_Great', 'SOCKET_Hob')
    # (fp-art-ui 2026-12-29, SM_Girdle: the girdle was a use with no mesh, the bannocks a slab in the air over the fire bed.
    #  It hangs from the crane bar (1.60 m, the hob's 0.3 m back) by its pot-hook, its face at 0.90 m: SOCKET_Bar is where
    #  the bar sits in the hook, 0.712 m over the plate's foot and 0.032 m toward the plate's +z)
    gz = oz_ - 0.032
    gy = 1.6 - 0.712
    if 'SM_Girdle' in S.KIT:
        R.piece('SM_Girdle', 'The Girdle (iron)', S.at(hpos, hyaw, (ox_, gy, gz)), hyaw)
    S.obj('The Girdle', S.at(hpos, hyaw, (ox_, gy + 0.012, gz)), {'MMUse': {'use': 'girdle', 'kind': 1, 'radius': 1.4}}, parent=R.root)
    card(S, R, 'Bannocks on the Girdle', S.at(hpos, hyaw, (ox_ + 0.3, 0.95, oz_ - 0.35)), hyaw, False, tint=(1.3, 1.0, 0.6))
    R.girdle_at = S.at(hpos, hyaw, (ox_ - 0.03, gy + 0.012, gz))       # (the bannocks, found on its face: place_extras)
    # the buttery: its shelves (art's stand-in, now the kit's drawer cabinet), the salt bin, the hook
    bpos, byaw = R.buttery = swap(S, R, 'SM_ThreadCabinet', 'SM_DrawerCabinet_1m', 'Buttery Shelves')
    R.piece('SM_SaltBin', 'Salt Bin', S.at(bpos, byaw, (1.3, 0, -0.3)), byaw,
            comps={'MMUse': {'use': 'hearth-hall.salt-bin', 'kind': 0, 'radius': 0.9}})
    hook = S.at(bpos, byaw, (-0.9, 1.5, -0.1))
    slot(S, R, slots, 'Buttery Hook', hook, byaw - 90, 'id:for-you-if-you-ever-eat', radius=0.15)
    # the hook itself (fp-art-ui 2026-12-08, SM_WallHook: its crook at the slot, its plate behind): the card hung in the air
    if 'SM_WallHook' in S.KIT:
        R.piece('SM_WallHook', 'Buttery Hook (iron)', hook, byaw, colliders=False)
    special['for-you-if-you-ever-eat'] = ('hearth-hall', 'slot', 'Buttery Hook', None, {'mesh': 'SM_Doc_ForYouIfYouEverEat'})
    # the festival table: eight places, each with its custom's object; the eighth chair
    for name, (bx, by), rule in PLACES:
        slot(S, R, slots, f'Place: {name}', R.E(bx, by, TABLE_TOP), 0, rule, radius=0.14)
    ci, cpos, cyaw = R.find('SM_Chair', 4)
    R.used.add(ci)
    R.piece('SM_Chair', 'The Eighth Chair', cpos, cyaw, comps={'MMReveal': {'shown_at_start': 1}})
    R.piece('SM_Chair', 'The Eighth Chair (turned out)', (cpos[0] - 0.3, cpos[1], cpos[2] - 0.5), cyaw + 35, colliders=False,
            comps={'MMReveal': {'shown_at_start': 0}})
    R.lights({'the hearth': 'Hearth Fire'})
    R.portals({'hearth-hall.kitchen-door': 'Chronicle Stacks Door (kitchen)', 'hearth-hall.hearth-alcove-door': 'Chapel of Rites Door'})
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 16. THE LENS ROOM
def lens_room(S, R, bays, slots, books, special):
    gr, gpos, gyaw = R.special('SM_Workbench', 'The Grinding Bench')
    S.obj('The Lens Bench', S.at(gpos, gyaw, sock('SM_Workbench', 'SOCKET_Bench')), {'MMUse': {'use': 'lens-bench', 'kind': 1, 'radius': 1.4}},
          parent=R.root)
    if 'SM_GrindingKit' in S.KIT:                      # art's grinding kit on the bench (art round 22: the bench read bare)
        R.piece('SM_GrindingKit', 'Grinding Kit', S.at(gpos, gyaw, sock('SM_Workbench', 'SOCKET_Bench')), gyaw, colliders=False)
    # the lenses down the bench: three that tilt (wheels), the fourth cracked in its stand
    stands = sorted((i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_LensStand'), key=lambda i: R.L['pieces'][i]['pos'][0])
    for k, i in enumerate(stands):
        p = R.L['pieces'][i]
        R.used.add(i)
        pos, yaw = R.E(*p['pos']), p['yaw']
        if k < len(LENSES):
            R.piece('SM_LensStand', f'Lens {k + 1}', pos, yaw, colliders=False,
                    comps={'MMUse': {'use': 'lens-room.lenses', 'kind': 2, 'faces': 8, 'answer': 0, 'start': LENSES[k],
                                     'face0': 0, 'radius': 0.3}})
        else:
            R.piece('SM_LensStand', 'The Cracked Lens', pos, yaw + 20, colliders=False)
    # the dark room's white wall (east): what the aligned lenses throw on it
    S.decal('The Projection', R.E(7.85, -2.0, 1.6), [0, 0, -0.7071, 0.7071], 'MM_Decals_Paint', 3, (1.8, 0.4, 0.45),
            parent=R.root, reveal=0)
    # the lens store (shallow drawers): the glass blank on top
    R.store = swap(S, R, 'SM_ThreadCabinet', 'SM_DrawerCabinet_1m', 'Lens Store')
    R.lights({})
    R.portals({'lens-room.bench-door': 'Orrery Door (dome stair)'})
    strata = {i: p['stratum'] for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard' and p.get('stratum') is not None}
    ribboned = False
    for i, p in enumerate(R.L['pieces']):
        if p['mesh'] == 'SM_Bookcase_Standard' and p.get('stratum') is None:
            strata[i] = 'III'                          # the case on the south wall: Quist's ribboned shelf
            q = R.E(*p['pos'])
            # ONE RIBBON (game core's save lint, 2026-12-11): the re-layout made the south wall's case an island, two
            # cases back to back, and both wore "Quist's Ribbon": two of one name, and the shelf's solve hid only the
            # first (entity_named). The first such case wears it
            if ribboned:
                continue
            ribboned = True
            if 'SM_ShelfRibbon' in S.KIT:              # art's ribbon on the shelf's lip (art round 22)
                rib = S.newref("Quist's Ribbon")
                S.obj("Quist's Ribbon", S.at(q, p['yaw'], (0, 1.1, -0.365)),
                      {'MeshRenderer': {'mesh': S.KIT['SM_ShelfRibbon']['parts'][0]}, 'MMReveal': {'shown_at_start': 1}},
                      parent=R.root, yaw=p['yaw'], ref=rib)
                S.rest_of(rib, 'SM_ShelfRibbon')
            else:
                S.obj("Quist's Ribbon", S.at(q, p['yaw'], (0, 1.1, -0.25)),
                      {'MeshRenderer': {'mesh': S.KIT['SM_Bookmark']['parts'][0], 'vis_scale': 8, 'tint_r': 0.55, 'tint_g': 0.65, 'tint_b': 0.8},
                       'MMReveal': {'shown_at_start': 1}}, parent=R.root, yaw=p['yaw'])
    bays.room(R, books, strata=strata)
    R.build_rest()


def build(S, rooms, bays, slots, books_by_room, shelf_books):
    special = {}
    for rid, fn in (('counting-house', counting_house), ('hearth-hall', hearth_hall), ('lens-room', lens_room)):
        fn(S, rooms[rid], bays, slots, shelf_books(rid), special)
    return special


def FLOORS(rooms):
    """The main floors' open rects: the strongroom, the kitchen and the buttery, the dark room take no mess."""
    out = {}
    for rid in ROOMS:
        R = rooms[rid]
        w, d = R.L['size_m'][0], R.L['size_m'][1]
        out[rid] = (R.ox - w / 2 + 1.5, -d / 2 + 1.5, R.ox + w / 2 - 1.5, d / 2 - 1.5)
    R = rooms['lens-room']
    out['lens-room'] = (R.ox - 5.5, -6.5, R.ox + 6.5, 6.5)
    return out


def place_extras(S, rooms, rng, floors):
    """The rooms' things that are not books: the weights on the counting floor, the hearth's makings and
    the feast's objects in the hall's mess, the buttery's stores, the glass blank in the lens store."""
    CH, HH, LR = rooms['counting-house'], rooms['hearth-hall'], rooms['lens-room']
    for w, p in zip(WEIGHTS, S.scatter(rng, CH, floors[CH.id], len(WEIGHTS))):
        S.rigid_item(CH, f'A Brass Weight ({w})', f'counting-house.weight-{w}', 'SM_OilJar',
                     {'mesh': 'SM_OilJar', 'tint_r': 1.3, 'tint_g': 1.0, 'tint_b': 0.45, 'vis_scale': round(0.25 + 0.05 * len(bin(w)), 2)},
                     p, rng.uniform(0, 360), (0.05, 0.05, 0.05), 0.2 + 0.03 * w, radius=0.12)
    things = (('A Pan of Raked Ash', 'hearth-hall.ash', 'SM_GluePot', (0.55, 0.55, 0.55), (0.08, 0.05, 0.08), 0.8),
              ('A Bundle of Kindling', 'hearth-hall.kindling', 'SM_CandleBundle', (0.8, 0.6, 0.4), (0.06, 0.03, 0.12), 0.3),
              ('A Turf', 'hearth-hall.turf', 'SM_LeatherOffcut', (0.35, 0.25, 0.15), (0.12, 0.03, 0.08), 0.6),
              ('A Log', 'hearth-hall.log', 'SM_Book_Scroll', (0.6, 0.45, 0.3), (0.06, 0.06, 0.25), 1.5),
              ('A Harvest Loaf', 'hearth-hall.loaf', 'SM_GluePot', (1.3, 0.95, 0.55), (0.1, 0.06, 0.1), 0.5),
              ('A Feast Candle', 'hearth-hall.feast-candle', 'SM_Candle', (1, 1, 1), (0.03, 0.12, 0.03), 0.2),
              ("A Smith's Sword", 'hearth-hall.sword', 'SM_BindersKnife', (0.85, 0.85, 0.9), (0.04, 0.02, 0.45), 1.2),
              ('A Green Quill', 'hearth-hall.green-quill', 'SM_Quill', (0.5, 1.4, 0.5), (0.02, 0.01, 0.15), 0.02))
    spots = S.scatter(rng, HH, floors[HH.id], len(things) + 4)
    for (name, item, mesh, t, half, mass), p in zip(things, spots):
        mr = {'mesh': mesh, 'tint_r': t[0], 'tint_g': t[1], 'tint_b': t[2]}
        if item == 'hearth-hall.sword':
            mr['vis_scale'] = 3.5
        S.rigid_item(HH, name, item, mesh, mr, p, rng.uniform(0, 360), half, mass, radius=0.15)
    for n, p in enumerate(spots[len(things):], 1):
        S.rigid_item(HH, 'A Feast Lamp', f'hearth-hall.feast-lamp-{n}', 'SM_OilLamp_Desk', {'mesh': 'SM_OilLamp_Desk'},
                     p, rng.uniform(0, 360), (0.06, 0.12, 0.06), 0.5, radius=0.12)
    # THE BANNOCKS, FOUND ON THE GIRDLE (the director, 2026-12-26: no findable thing is crafted; hearth-hall.bannocks solves as they are
    # taken up -- "a gift, not a key")
    ga = getattr(HH, 'girdle_at', None)
    if ga is not None:
        bm_ = 'SM_Bannocks' if 'SM_Bannocks' in S.KIT else 'SM_LeatherOffcut'      # (fp-art-ui 2026-12-29: three oatcakes)
        S.rigid_item(HH, 'Bannocks', 'hearth-hall.bannock-round', bm_,
                     {'mesh': bm_} if bm_ == 'SM_Bannocks' else {'mesh': bm_, 'tint_r': 1.3, 'tint_g': 1.0, 'tint_b': 0.6}, ga, 0,
                     (0.10, 0.02, 0.09), 0.3, radius=0.15)   # (no draw from rng: every later placement keeps its place)
    # the buttery's stores, on the floor at its foot (round 41: laid for the 1.5 m thread cabinet's top, they stood 0.18 m
    # inside the 2.25 m drawer cabinet art put there instead -- a solid box, no shelf inside to hold them)
    sp, sy = HH.buttery
    for k, (name, item, mesh, t) in enumerate((('A Sack of Bere Meal', 'hearth-hall.bere-meal', 'SM_LeatherOffcut', (0.9, 0.8, 0.6)),
                                               ('A Jug of Buttermilk', 'hearth-hall.buttermilk', 'SM_OilJar', (1.4, 1.4, 1.3)),
                                               ('A Block of Solingen Tallow', 'hearth-hall.solingen-tallow', 'SM_CandleBundle', (0.6, 1.1, 1.0)))):
        S.rigid_item(HH, name, item, mesh, {'mesh': mesh, 'tint_r': t[0], 'tint_g': t[1], 'tint_b': t[2]},
                     S.at(sp, sy, (-0.3 + 0.3 * k, 0.0, 0.15)), sy, (0.08, 0.06, 0.08), 0.6, radius=0.15)
    # (the cabinet's middle is 0.3 m behind its origin, along -z: its open face is at z 0)
    spos, syaw = LR.store                             # (the same drawer cabinet: the blank at its foot)
    S.rigid_item(LR, 'A Glass Blank', 'lens-room.glass-blank', 'SM_Spectacles', {'mesh': 'SM_Spectacles', 'tint_r': 0.8, 'tint_g': 0.9, 'tint_b': 1.0},
                 S.at(spos, syaw, (0, 0.0, 0.12)), syaw, (0.05, 0.01, 0.05), 0.2, radius=0.12)
