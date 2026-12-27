"""ROOMS 9-13 of the slice scene (writing/rooms.md, Act II: The Keeper), built by tools/author_slice.py
from art's block-outs: the Orrery, the Still Room, the Cipher Cabinet, the Dream Gallery and the
Memory Theatre. As tools/rooms_act1.py: the layout's pieces as art placed them, game core naming the
ones the puzzles use at their sockets. Object names here are the ones project/data/rooms/act2.json
uses.

  build(S, rooms, bays, slots, books_by_room, shelf_books) -> {book id: placement}
  FLOORS(rooms) / place_extras(S, rooms, rng, floors)
"""
import math

import rooms_act1 as A1
from rooms_act1 import sock, mark_used, strata_by_floor, card, hidden_item

ROOMS = ('orrery', 'still-room', 'cipher-cabinet', 'dream-gallery', 'memory-theatre')
# the bell-ringers' own order (writing/books: alphabet-of-the-bell-ringers): drawer n takes BELL[n - 1]
BELL = 'GOUEALRNMIDTHBKWSFCPVYXQZJ'
# 2 November 1937, Greenwich noon (nautical-almanac-1937): Mercury 228, Venus 165, Earth 40, Mars 337,
# Jupiter 302 degrees; each arm's dial shows the twelve houses (30 degrees): the house it points into
ARMS = [int(d // 30) for d in (228, 165, 40, 337, 302)]
# Jaladri's number-words (of-number-words), one tile face each; the year is netra samudra turangga bumi
WORDS = ['sirna', 'bumi', 'netra', 'geni', 'samudra', 'rasa', 'turangga', 'naga']
JALADRI = [WORDS.index(w) for w in ('netra', 'samudra', 'turangga', 'bumi')]
LOCI = ['lamp', 'key', 'ship', 'bell', 'thread', 'gate', 'hand']   # Sarto's speech, tier 1 to 7
TIER_H = 2.6     # the Memory Theatre's tiers apart (art 8548316a: 2.3 m clear under each deck; was 1.5, 1.2 m: no room to stand)


def wheel_under(S, parent, local, name, group, faces, answer, start, mesh='SM_DateWheel', face0=0.0):
    """A dial (SM_DateWheel, or art's own drum: SM_HouseDial, SM_WordWheel) as a CHILD of `parent` at a local point:
    hidden and shown with it. face0: the turn (degrees about its +X) that shows face 0 (art's socket extras)."""
    if mesh not in S.KIT:
        mesh, face0 = 'SM_DateWheel', 0.0
    ref = S.newref(name)
    S.obj(name, local, {'MeshRenderer': {'mesh': S.KIT[mesh]['parts'][0]},
                        'MMUse': {'use': group, 'kind': 2, 'faces': faces, 'answer': answer, 'start': start, 'face0': face0, 'radius': 0.08}},
          parent=parent, ref=ref)
    for i, part in enumerate(S.KIT[mesh]['parts'][1:], 1):
        S.obj(f'~{i}', (0, 0, 0), {'MeshRenderer': {'mesh': part}}, parent=ref)
    return ref


def ladder_h(S, R, door, piece_index, rise, name):
    """A ladder as a portal within the room, from its foot up `rise` metres."""
    p = R.L['pieces'][piece_index]
    R.used.add(piece_index)
    lad, lady = R.E(*p['pos']), p['yaw']
    # a portal, never climbed: no collider (the stacked 3.9 m ladders ran up through the tier above and boxed in the
    # keeper standing at each head; only the top tier, with no ladder over it, could be walked)
    R.piece(p['mesh'], f'{name} ladder', lad, lady, colliders=False)
    foot = S.at(lad, lady, (0, 0, -0.9))
    # its head on the 1.54 m gallery past its railing: the door's 0.5 m spawn comes back toward the room, so 1.6 m beyond
    # the ladder lands the keeper 1.1 m past it (art 8548316a: the ladder at y 5.892, the railing at 6.39, the gallery's
    # back edge at 7.85: the keeper at about 7.0, the middle of the deck)
    top = S.at(lad, lady, (0, rise, 1.6))
    # its foot: on the ground, the keeper lands just in front of it; standing on a tier, the ladder is in front of that
    # tier's railing, so he lands on the deck behind it, 1.1 m past the ladder where the head below lands him too (game
    # core's arrivals survey: 0.6 m in front of the ladder was over the drop, 2.6 to 12.8 m)
    spawn = 0.3 if p['pos'][2] < 0.5 else 2.0
    S.obj(f'{name} (foot)', foot, {'MMDoor': {'door': door, 'end': 0, 'spawn': spawn, 'radius': 1.2, 'face': (lady + 180) % 360}},
          parent=R.root, yaw=(lady + 180) % 360)
    S.obj(f'{name} (top)', top, {'MMDoor': {'door': door, 'end': 1, 'spawn': 0.5, 'radius': 1.2, 'face': lady % 360}},
          parent=R.root, yaw=lady)


def cover_strata(R, books, strata):
    """Every stratum the room's books need has a case: one the layout lacks takes the last case of
    the largest group (the Cipher Cabinet's block-out has no Stratum III case)."""
    have = {}
    for i, s in sorted(strata.items()):
        have.setdefault(s, []).append(i)
    for b in books:
        s = S_call(b)
        if s in have:
            continue
        big = max(have, key=lambda k: len(have[k]))
        i = have[big].pop()
        strata[i] = s
        have[s] = [i]
    return strata


def S_call(b):
    return b['call'].split('·')[0].strip().rstrip('h')


# ============================================================================ 9. THE ORRERY
def orrery(S, R, bays, slots, books, special):
    # on the circle (hidden until it is pushed there), its five arms' dials; shoved aside under a case
    oi, opos, oyaw = R.find('SM_Orrery')
    R.used.add(oi)
    oref = R.piece('SM_Orrery', 'The Orrery', opos, oyaw, comps={'MMReveal': {'shown_at_start': 0}})
    # the outer ring as the house's season dial (writing #5, approved): once the orrery has turned, the sim
    # turns this ring a quarter a season (src/mm_library.cpp season_ring_tick). Art: SM_Orrery_SeasonRing, its
    # pivot at the orrery's centre, spring's mark down -Z; until then a gilt hand on the base marks the season
    ring = S.newref('Orrery Season Ring')
    S.obj('Orrery Season Ring', (0, 0.12, 0), None, parent=oref, ref=ring)
    S.obj('Orrery Season Hand', (0, 0, -0.95), {'MeshRenderer': {'mesh': S.KIT['SM_Quill']['parts'][0], 'vis_scale': 5,
                                                               'tint_r': 1.3, 'tint_g': 1.0, 'tint_b': 0.4}}, parent=ring, yaw=90)
    for n, (ans, start) in enumerate(zip(ARMS, (2, 9, 6, 4, 1)), 1):
        if 'SM_HouseDial' in S.KIT:                    # art's house dials (art round 22: the orrery showed none)
            wheel_under(S, oref, sock('SM_Orrery', f'SOCKET_HouseDial_{n}'), f'Orrery Arm {n}', 'orrery.arms', 12, ans, start,
                        mesh='SM_HouseDial', face0=165.0)
        else:
            wheel_under(S, oref, sock('SM_Orrery', f'SOCKET_Planet_{n}'), f'Orrery Arm {n}', 'orrery.arms', 12, ans, start)
    R.piece('SM_Orrery', 'The Orrery (shoved aside)', R.E(-7.6, -6.6, 0), 20,
            comps={'MMUse': {'use': 'orrery.push', 'kind': 0, 'radius': 1.8}, 'MMReveal': {'shown_at_start': 1}})
    _, cpos, _ = R.find('SM_BrassCircle_6m')
    S.obj('Orrery Skylight (clear)', (cpos[0], 8.0, cpos[2]), {'PointLight': {'on': 1, 'intensity': 2.0, 'col_r': 0.9, 'col_g': 0.92,
                                                                               'col_b': 1.0, 'range': 14, 'flicker': 0, 'shadows': 0, 'bounce': 0.4},
                                                                'MMReveal': {'shown_at_start': 0}}, parent=R.root)
    clock = next(p for p in R.L['portals'] if p['id'] == 'orrery.clock-door')
    card(S, R, 'Wound Key (clock door)', S.at(R.E(*clock['pos']), clock['yaw'], (0.5, 1.1, -0.2)), clock['yaw'], False, tint=(1.3, 1.05, 0.5))
    R.lights({})
    R.portals({'orrery.west-door': 'Map Gallery Door (globe end)', 'orrery.dome-stair': 'Lens Room Stair', 'orrery.clock-door': 'Automaton Workshop Door'})
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 10. THE STILL ROOM
def still_room(S, R, bays, slots, books, special):
    al = sorted(((i, p) for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Alembic'), key=lambda ip: ip[1]['pos'][0])
    for i, _ in al:
        R.used.add(i)
    places = [R.E(*p['pos']) for _, p in al]                          # writing's three, west to east (the middle one cracked)
    if len(places) == 2:
        places.insert(0, R.E(-4.6, 5.9, 0))                            # an older block-out with two: the third west of them
    for n, pos in enumerate(places, 1):
        name = f'Alembic {n}'
        comps = {'MMUse': {'use': 'still-room.mend-alembic', 'kind': 0, 'radius': 0.9}} if n == 2 else None
        aref = R.piece('SM_Alembic', name, pos, 0, comps=comps)
        R.lamp(f'Alembic Fire {n}', S.at(pos, 0, sock('SM_Alembic', 'SOCKET_Flame')), fuel='kindle', lit=0, flame_mesh='SM_Flame_Small',
               light={'intensity': 1.2, 'range': 3, 'col_r': 1.0, 'col_g': 0.54, 'col_b': 0.24, 'flicker': 0.3})
        if n == 2:
            S.obj('The Still', S.at(pos, 0, sock('SM_Alembic', 'SOCKET_Receiver')), {'MMUse': {'use': 'still', 'kind': 1, 'radius': 0.7}},
                  parent=R.root)
            R.still_at = pos
            S.decal('Alembic Crack', (pos[0], 0.9, pos[2] - 0.32), [-0.7071, 0, 0, 0.7071], 'MM_Decals_Multiply', 5, (0.25, 0.3, 0.5),
                    parent=R.root, reveal=1)
    # the lemon-juice writing on the plaster above the range (north wall), shown by the three fires
    S.decal('Lemon-Juice Writing', R.E(0, 6.85, 2.7), [-0.7071, 0, 0, 0.7071], 'MM_Decals_Multiply', 5, (3.0, 0.4, 0.9),
            parent=R.root, reveal=0)
    # the drawer wall: four cabinets, four keepers' hands
    for k, (who, herb) in enumerate((('Yusuf', 'rue'), ('Quist', 'tansy'), ('Wen', 'comfrey'), ('Green', 'balm'))):
        cr, cpos, cyaw = R.special('SM_DrawerCabinet_1m', f'Drawer Wall {k + 1}', n=k)
        dx, _, dz = sock('SM_DrawerCabinet_1m', 'SOCKET_Drawer')
        d = S.at(cpos, cyaw, (dx, 0.9, dz - 0.05))                       # at the drawer's front
        nm = f'Drawer: {who}'
        S.obj(nm, d, {'MMSlot': {'rule': f'id:still-room.herb-{herb}', 'radius': 0.3}}, parent=R.root, yaw=cyaw)
        slots[nm] = (d, cyaw)
    R.special('SM_StandingPress', 'Seed Press', comps={'MMUse': {'use': 'still-room.seed-press', 'kind': 0, 'radius': 0.9}})
    _, tpos, tyaw = R.find('SM_LibraryTable_4m')
    S.obj('Drying Racks', S.at(tpos, tyaw, (-1.2, 0.95, 0)), {'MMUse': {'use': 'still-room.racks', 'kind': 0, 'radius': 0.8}}, parent=R.root)
    crock = S.newref('Salt Crock')
    S.obj('Salt Crock', S.at(tpos, tyaw, (1.2, 0.76, 0)), {'MeshRenderer': {'mesh': S.KIT['SM_OilJar']['parts'][0], 'vis_scale': 0.6},
                                                          'MMUse': {'use': 'still-room.salt', 'kind': 0, 'radius': 0.8}}, parent=R.root, ref=crock)
    S.rest_of(crock, 'SM_OilJar', {'vis_scale': 0.6})
    A1.ladder(S, R, 'still-room.loft-ladder')
    R.lights({})
    R.portals({'still-room.range-door': 'Chandlery Flue Door'})
    bays.room(R, books, strata=strata_by_floor(R))
    R.build_rest()


# ============================================================================ 11. THE CIPHER CABINET
def cipher_cabinet(S, R, bays, slots, books, special):
    vr, vpos, vyaw = R.special('SM_VaultDoor', "Jaladri's Door", comps={'MMReveal': {'shown_at_start': 1}})
    lw = S.at(vpos, vyaw, sock('SM_VaultDoor', 'SOCKET_LockWheel'))
    lock = S.newref("Jaladri's Lock")
    if 'SM_LockDial' in S.KIT:                         # art's lock dial on the door's face (art round 22: a bare vault door)
        S.obj("Jaladri's Lock", lw, {'MeshRenderer': {'mesh': S.KIT['SM_LockDial']['parts'][0]}}, parent=R.root, ref=lock, yaw=vyaw)
        for i, part in enumerate(S.KIT['SM_LockDial']['parts'][1:], 1):
            S.obj(f'~{i}', (0, 0, 0), {'MeshRenderer': {'mesh': part}}, parent=lock)
        for n, (ans, start) in enumerate(zip(JALADRI, (5, 0, 3, 7)), 1):
            wheel_under(S, lock, sock('SM_LockDial', f'SOCKET_Tile_{n}'), f'Jaladri Tile {n}', 'cipher-cabinet.jaladri', 8, ans, start,
                        mesh=f'SM_WordWheel_{(n - 1) % 3 + 1}')       # (art's three word wheels)
    else:
        S.obj("Jaladri's Lock", lw, parent=R.root, ref=lock, yaw=vyaw)
        for n, (ans, start) in enumerate(zip(JALADRI, (5, 0, 3, 7)), 1):
            wheel_under(S, lock, (0, 0.15 - 0.1 * n, 0), f'Jaladri Tile {n}', 'cipher-cabinet.jaladri', 8, ans, start)
    # the desk: the cipher wheel, the Seventh's sheet, the chair nobody sits in
    R.special('SM_CipherWheel', 'The Cipher Wheel', colliders=False,
              comps={'MMUse': {'use': 'cipher-cabinet.wheel', 'kind': 2, 'faces': 26, 'answer': 0, 'start': 9, 'face0': 0, 'radius': 0.15}})
    _, dpos, dyaw = R.find('SM_ReadingDesk')
    sheet = S.at(dpos, dyaw, (0.3, 0.764, 0.1))
    S.obj('Desk (the sheet)', sheet, {'MMSlot': {'rule': 'id:the-seventh-sheet', 'radius': 0.2}}, parent=R.root, yaw=dyaw)
    slots['Desk (the sheet)'] = (sheet, dyaw)
    special['the-seventh-sheet'] = ('cipher-cabinet', 'slot', 'Desk (the sheet)')
    ci, cpos, cyaw = R.find('SM_Chair')
    R.used.add(ci)
    R.piece('SM_Chair', 'The Chair Nobody Sits In', cpos, cyaw, comps={'MMReveal': {'shown_at_start': 1}})
    R.piece('SM_Chair', 'The Chair (pushed in)', S.at(dpos, dyaw, (0, 0, -0.35)), cyaw, colliders=False, comps={'MMReveal': {'shown_at_start': 0}})
    # the drawer wall: 26 drawers (art's SM_DrawerCabinet_1m, numbered in the layout), filed in the
    # bell-ringers' order
    drawers = {}
    for i, p in enumerate(R.L['pieces']):
        if p['mesh'] == 'SM_DrawerCabinet_1m' and p.get('note', '').startswith('drawer '):
            drawers[int(p['note'].split()[1])] = i
    dx, _, dz = sock('SM_DrawerCabinet_1m', 'SOCKET_Drawer')
    for n in sorted(drawers):
        i = drawers[n]
        p = R.L['pieces'][i]
        R.used.add(i)
        pos, yaw = R.E(*p['pos']), p['yaw']
        R.piece('SM_DrawerCabinet_1m', 'Drawer Cabinet', pos, yaw)
        d = S.at(pos, yaw, (dx, 0.9 if p['pos'][2] < 1 else 0.3, dz - 0.05))   # at the drawer's front (the upper row lower, in reach)
        nm = f'Drawer {n}'
        S.obj(nm, d, {'MMSlot': {'rule': f'id:cipher-cabinet.card-{BELL[n - 1]}', 'run': 'cipher-cabinet.drawers', 'order': n - 1,
                                 'radius': 0.3}}, parent=R.root, yaw=yaw - 90)
        slots[nm] = (d, yaw - 90)
    R.lights({})
    R.portals({'cipher-cabinet.panel-door': 'Scriptorium Press Door'})
    strata = {i: p['stratum'] for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard' and p.get('stratum') is not None}
    bays.room(R, books, strata=cover_strata(R, books, strata))
    R.build_rest()


# ============================================================================ 12. THE DREAM GALLERY
def dream_gallery(S, R, bays, slots, books, special):
    if 'SM_DisplayCase' in S.KIT:                      # art's display case (art 2228e9a9; lighting and art round 22)
        gi, gpos, gyaw = R.find('SM_RegisterCase')
        R.used.add(gi)
        gr = R.piece('SM_DisplayCase', 'The Glass Case', gpos, gyaw)
        # its lid, shut, its own object with its origin on the hinge: the sleeping lock's to swing open (+100 about its X)
        R.piece('SM_DisplayCase_Lid', 'Glass Case Lid', S.at(gpos, gyaw, sock('SM_DisplayCase', 'SOCKET_LidHinge')), gyaw)
        inside = S.at(gpos, gyaw, sock('SM_DisplayCase', 'SOCKET_Book'))
    else:
        gr, gpos, gyaw = R.special('SM_RegisterCase', 'The Glass Case')
        inside = S.at(gpos, gyaw, (0, 0.66, -0.18))
    special['the-book-of-the-still-hour'] = ('dream-gallery', 'at', inside, gyaw - 90, {'extra': {'MMReveal': {'shown_at_start': 0}}})
    for k in (1, 3):
        ci, cpos, cyaw = R.find('SM_Cot', k - 1 if k == 1 else 2)
        R.used.add(ci)
        comps = None                                      # the daybeds are scenery (no nap: the director, 2026-11-26)
        R.piece('SM_Cot', f'Daybed (alcove {k})', cpos, cyaw, comps=comps)
    door = next(p for p in R.L['portals'] if p['id'] == 'dream-gallery.twelfth-panel-door')
    dp = R.E(*door['pos'])
    S.decal('Painted Panel (twelfth)', (dp[0] - 2.5, R.L['size_m'][2] - 0.1, dp[2]), [1, 0, 0, 0], 'MM_Decals_Paint', 2, (3.0, 0.4, 3.0),
            parent=R.root, reveal=0)
    R.lights({})
    R.portals({'dream-gallery.stair-door': 'Long Stair Landing 4 Door', 'dream-gallery.twelfth-panel-door': 'Twelfth Panel Door'})
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 13. THE MEMORY THEATRE
def memory_theatre(S, R, bays, slots, books, special):
    doors = {}
    for i, p in enumerate(R.L['pieces']):
        if p['mesh'] == 'SM_Door_D1' and 'locus' in p.get('note', ''):
            doors[(round(p['pos'][0], 1), round(p['pos'][2], 1))] = (i, p)

    def locus(name, bx, tier, rule):
        i, p = doors[(bx, round(TIER_H * tier, 1))]
        # on the painted door itself: the middle of its leaf (its origin is the hinge, the leaf 1.19 m), the ledge's back against
        # its face (5.6 cm into the room). Half a metre out and turned a quarter, ledge and image hung in the air, edge on
        pos = R.E(p['pos'][0] + 0.593, p['pos'][1] - 0.095, p['pos'][2] + 0.9)
        S.obj(name, pos, {'MMSlot': {'rule': rule, 'radius': 0.3}}, parent=R.root, yaw=p['yaw'])
        slots[name] = (pos, p['yaw'])
        # the locus, seen (fp-art-ui 2026-12-08, SM_LocusLedge: a gilt ledge and an empty frame where the image stands):
        # the slots hung in the air before plain doors
        if 'SM_LocusLedge' in S.KIT:
            R.piece('SM_LocusLedge', f'{name} (ledge)', pos, p['yaw'], colliders=False)   # (facing the tier (art's front is -Y, engine local -Z: tools/kit_layout.to_engine))
        # the window painted on the seventh tier's door (writing's rooms.md: "the window-painted door"), over its ledge
        if name == 'The Window Locus' and 'SM_LocusWindowPanel' in S.KIT:
            R.piece('SM_LocusWindowPanel', 'The Window Locus (painted window)', S.at(pos, p['yaw'], (0, 0.28, 0.03)), p['yaw'],
                    colliders=False)

    for t, image in enumerate(LOCI, 1):            # one image a tier, lowest first; tier 7's at its east door
        locus(f'Locus {t}', -4.6 if t < 7 else 3.4, t, f'id:memory-theatre.image-{image}')
    locus('The Window Locus', -4.6, 7, 'id:where-id-put-you')
    S.obj('The Empty Locus', R.E(3.4, 7.35, TIER_H * 4 + 0.9), parent=R.root)   # tier 4, the door that is not there: nothing holds
    st = R.E(2.0, 0.0, 1.0)
    S.obj('The Stage', R.E(2.0, -6.0, 1.0), parent=R.root)   # the middle of the deck (4 x 8 m, its top at 1 m), not the pit before it
    card(S, R, 'The Speech (on the stage)', (st[0], 0.0, st[2] - 1.0), 0, False, tint=(1.4, 1.3, 0.9), flat=True)
    lads = sorted((i for i, p in enumerate(R.L['pieces']) if p['mesh'].startswith('SM_Ladder_Fixed')), key=lambda i: R.L['pieces'][i]['pos'][2])
    for k, i in enumerate(lads, 1):
        ladder_h(S, R, f'memory-theatre.ladder-{k}', i, TIER_H, f'Tier Ladder {k}')
    R.lights({})
    R.portals({'memory-theatre.stage-door': 'Dream Gallery Door (stage)'})
    # art fecd6530 labels the cases (0 in the west bay, I and II east, III in the pit): the layout's strata win;
    # a block-out without them falls back to the ground floor's cases in order
    lay = {i: p['stratum'] for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard' and p.get('stratum') is not None}
    bays.room(R, books, strata=cover_strata(R, books, lay) if lay else strata_by_floor(R))
    R.build_rest()


def build(S, rooms, bays, slots, books_by_room, shelf_books):
    special = {}
    for rid, fn in (('orrery', orrery), ('still-room', still_room), ('cipher-cabinet', cipher_cabinet),
                    ('dream-gallery', dream_gallery), ('memory-theatre', memory_theatre)):
        fn(S, rooms[rid], bays, slots, shelf_books(rid), special)
    return special


def FLOORS(rooms):
    out = {}
    for rid in ROOMS:
        R = rooms[rid]
        w, d = R.L['size_m'][0], R.L['size_m'][1]
        out[rid] = (R.ox - w / 2 + 1.5, -d / 2 + 1.5, R.ox + w / 2 - 1.5, d / 2 - 1.5)
    return out


def place_extras(S, rooms, rng, floors):
    """The rooms' things that are not books, in the mess: the herbs, the letter-cards, the images."""
    SR, CC, MT = rooms['still-room'], rooms['cipher-cabinet'], rooms['memory-theatre']
    for herb, name in (('rue', 'A Bundle of Rue'), ('tansy', 'A Bundle of Tansy'), ('comfrey', 'A Bundle of Comfrey'), ('balm', 'A Bundle of Lemon Balm')):
        p = S.scatter(rng, SR, floors[SR.id], 1)[0]
        S.rigid_item(SR, name, f'still-room.herb-{herb}', 'SM_CandleBundle', {'mesh': 'SM_CandleBundle', 'tint_r': 0.5, 'tint_g': 0.9, 'tint_b': 0.4},
                     p, rng.uniform(0, 360), (0.06, 0.03, 0.12), 0.05, radius=0.12)
    # THE LENS-SPIRIT, FOUND (the director, 2026-12-26: no findable thing is crafted): a stoppered flask at the cracked alembic's foot,
    # toward the room (still-room.lens-spirit solves as it is taken up)
    sa = getattr(SR, 'still_at', None)
    if sa is not None:
        S.rigid_item(SR, 'A Flask of Lens-Spirit', 'still-room.lens-spirit-flask', 'SM_OilJar',
                     {'mesh': 'SM_OilJar', 'tint_r': 0.85, 'tint_g': 0.95, 'tint_b': 1.05},
                     (sa[0] + 0.45, S.FLOOR_LIFT, sa[2] - 0.7), 0, (0.05, 0.08, 0.05), 0.3, radius=0.12)
    for letter, p in zip(sorted(BELL), S.scatter(rng, CC, floors[CC.id], 26)):
        S.rigid_item(CC, f'Letter-card {letter}', f'cipher-cabinet.card-{letter}', 'SM_CatalogueCard', {'mesh': 'SM_CatalogueCard'},
                     p, rng.uniform(0, 360), S.CARD, 0.01, radius=0.1, flat=True)
    st = MT.E(2.0, 0.0, 1.0)
    for k, image in enumerate(LOCI):
        # (the ring turned and drawn in a little, so that each board lies clear of the books about it)
        a = 2 * math.pi * k / len(LOCI) + math.radians(28)
        # (on the pit's floor: the stage's deck is 4 m south of here, 1 m up and railed)
        p = (st[0] + 1.1 * math.cos(a), S.FLOOR_LIFT, st[2] + 1.1 * math.sin(a))
        # THE PAINTED IMAGES (fp-art-ui 2026-12-08, SM_ImageBoard_<Image>: "a lamp too bright to look at, painted on a board"):
        # each its own painted board, the catalogue card's size and frame, so the collider and vis_scale stay
        board = f'SM_ImageBoard_{image.capitalize()}'
        mr = {'mesh': board, 'vis_scale': 2.0} if board in S.KIT else             {'mesh': 'SM_CatalogueCard', 'tint_r': 1.2, 'tint_g': 1.0, 'tint_b': 0.7, 'vis_scale': 2.0}
        # (a board 22 x 16.5 cm and 16 mm thick, made standing: laid on its back, its picture up, each turned its own way)
        S.rigid_item(MT, f'An Image: a {image.capitalize()}', f'memory-theatre.image-{image}', mr['mesh'], mr,
                     p, rng.uniform(0, 360), (0.11, 0.0825, 0.008), 0.1, radius=0.15, flat=True)
