"""ROOMS 17-22 of the slice scene (writing/rooms.md, Act III): the Automaton Workshop, the Chapel of Rites, the
Music Room, the Little Theatre, the Catalogue Hall and the Keepers' Study, built by tools/author_slice.py from
art's block-outs. As tools/rooms_act3.py: the layout's pieces as art placed them, game core naming the ones the
puzzles use and adding their places and props. Object names here are project/data/rooms/act3b.json's.

On hold (design ruling, 2026-11-26; writing/README.md For the director): #9, Mekhitar's clockwork reader (the reader's desk stays
scenery: no automaton-workshop.reader), #12 the calling (the circle's cases are still put back; it is the text that waits).

  build(S, rooms, bays, slots, books_by_room, shelf_books) -> {book id: placement}
  FLOORS(rooms) / place_extras(S, rooms, rng, floors)
"""
import math

from rooms_act1 import sock, mark_used, card, hidden_item, strata_by_floor, ladder

ROOMS = ('automaton-workshop', 'chapel-of-rites', 'music-room', 'little-theatre', 'catalogue-hall', 'keepers-quarters')
CLOCKS_START = (3, 7, 0, 11, 5)            # each wall clock's hour at the start; the answer is the thirteenth (face 12 of 13)
OFFERINGS = (('Water', 'water'), ('Salt', 'salt'), ('Blank Page', 'blank-page'), ('Lit Wick', 'wick'), ('Closed Book', 'closed-book'))
BELLS = (('Grandmother', 1.3), ('Ebb', 1.05), ('Morrow', 0.85), ('Small', 0.65))   # greatest to least; ring answers 0..3
KEYS = (('C', 'c'), ('G', 'g'), ('D', 'd'), ('A', 'a'), ('E', 'e'), ('B', 'b'), ('F Sharp', 'fsharp'))
SELVAR = 'SELVAR'
CHEST_START = (0, 0, 0, 0, 0, 0)


def slot(S, R, slots, name, pos, yaw, rule, radius=0.15, counted=True, run=None, order=0):
    c = {'rule': rule, 'radius': radius}
    if not counted:
        c['room'] = '-'
    if run:
        c.update(run=run, order=order)
    S.obj(name, pos, {'MMSlot': c}, parent=R.root, yaw=yaw)
    slots[name] = (pos, yaw)


def by_note(R, mesh, text, n=0):
    hits = [(i, p) for i, p in enumerate(R.L['pieces']) if p['mesh'] == mesh and text in (p.get('note') or '')]
    i, p = hits[n]
    return i, R.E(*p['pos']), p['yaw']


def hand_wheel(S, parent, local, name, group, faces, answer, start, tint=(1.2, 1.0, 0.5), mesh='SM_ClockHand_Quill'):
    """A dial hand (a word wheel turning about its local X), pointing up its local Y: art's gilt quill (c80da0e), or a
    letter dial (SM_LetterDial, A at face 0); without them the old stand-in, a writing quill turned upright."""
    ref = S.newref(name)
    # (a letter dial is a drum turning about the row's own axis, art's fixed SM_LetterDial: not turned a quarter as a clock
    #  hand is)
    S.obj(name, local, {'MMUse': {'use': group, 'kind': 2, 'faces': faces, 'answer': answer, 'start': start, 'face0': 0, 'radius': 0.2}},
          parent=parent, ref=ref, yaw=0 if mesh == 'SM_LetterDial' else 90)
    if mesh in S.KIT:
        # a clock hand turns about its own Z (the dial's normal: the wheel's X once it is yawed back); a letter dial about X
        hand = S.newref(f'{name} Hand')
        S.obj(f'{name} Hand', (0, 0, 0), {'MeshRenderer': {'mesh': S.KIT[mesh]['parts'][0]}}, parent=ref, ref=hand,
              yaw=0 if mesh == 'SM_LetterDial' else -90)
        S.rest_of(hand, mesh)
    else:
        S.obj(f'{name} Hand', (0, 0.12, 0), {'MeshRenderer': {'mesh': S.KIT['SM_Quill']['parts'][0], 'vis_scale': 2.5, 'tint_r': tint[0],
                                                              'tint_g': tint[1], 'tint_b': tint[2]}}, parent=ref, rot=[0.7071, 0, 0, 0.7071])
    return ref


# ============================================================================ 17. THE AUTOMATON WORKSHOP
def automaton_workshop(S, R, bays, slots, books, special):
    mr, mpos, myaw = R.special('SM_ReturnsDoorModel', 'The Returns Model',
                               comps={'MMUse': {'use': 'automaton-workshop.model-latch', 'kind': 0, 'radius': 0.9}})
    slot(S, R, slots, 'automaton-workshop.returns-model', S.at(mpos, myaw, sock('SM_ReturnsDoorModel', 'SOCKET_Card')), myaw,
         'id:the-returns-model-card', radius=0.15)
    card(S, R, "Flett's Line (the model)", S.at(mpos, myaw, (0.1, 0.08, 0.2)), myaw, False, tint=(0.75, 0.75, 0.72), flat=True)
    # the clocks wall: each clock's hour hand a dial of thirteen hours (the thirteenth: "the hour after the last")
    clocks = [i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_ClockFace_Wall']
    for k, i in enumerate(clocks):
        p = R.L['pieces'][i]
        R.used.add(i)
        pos, yaw = R.E(*p['pos']), p['yaw']
        face = 'SM_ClockFace_Thirteen' if 'SM_ClockFace_Thirteen' in S.KIT else 'SM_ClockFace_Wall'   # art's 13-hour dial (c80da0e)
        cr = R.piece(face, f'Wall Clock {k + 1}', pos, yaw)
        hand_wheel(S, cr, sock(face, 'SOCKET_Hand' if face == 'SM_ClockFace_Thirteen' else 'SOCKET_HourHand'), f'Wall Clock {k + 1} Hour',
                   'automaton-workshop.clocks', 13, 12,
                   CLOCKS_START[k % len(CLOCKS_START)])
    first = R.L['pieces'][clocks[0]]
    cpos, cyaw = R.E(*first['pos']), first['yaw']
    slot(S, R, slots, 'automaton-workshop.clock-wall', S.at(cpos, cyaw, (0, -0.6, -0.1)), cyaw, 'id:the-twelve-clocks', radius=0.2)
    card(S, R, 'Pencil on the Clock Wall', S.at(cpos, cyaw, (0.8, 0.0, -0.05)), cyaw, False, tint=(0.75, 0.75, 0.72))
    R.lights({})
    R.portals({'automaton-workshop.gear-door': 'Orrery Door (gear)'})
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 18. THE CHAPEL OF RITES
def chapel_of_rites(S, R, bays, slots, books, special):
    si, spos, syaw = by_note(R, 'SM_Lectern', 'the shrine')
    R.used.add(si)
    # THE ALTAR (art fa05f6ad, SM_ShrineAltar: a level mensa at 1.0 m on a lectern's footprint, its back to the wall): the
    # offerings on its five sockets, the plaque at its front edge. (Bot chunk 3, shot 019: over the lectern's slanted 0.55 m
    # top the five, 0.64 m end to end at 1.12 m, floated against the wall.) Until the altar is imported, the lectern
    altar = 'SM_ShrineAltar' in S.KIT
    R.piece('SM_ShrineAltar' if altar else 'SM_Lectern', 'The Shrine', spos, syaw)
    for k, (what, _) in enumerate(OFFERINGS):
        at = sock('SM_ShrineAltar', f'SOCKET_Offering_{len(OFFERINGS) - k}') if altar else (-0.32 + 0.16 * k, 1.12, -0.05)
        slot(S, R, slots, f'Offering: {what}', S.at(spos, syaw, at), syaw,
             f'id:chapel-of-rites.{OFFERINGS[k][1]}', radius=0.09, run='chapel-of-rites.offerings', order=k)
    plaque = sock('SM_ShrineAltar', 'SOCKET_Plaque') if altar else (0, 1.0, 0.25)
    slot(S, R, slots, 'chapel-of-rites.shrine', S.at(spos, syaw, plaque), syaw, 'id:the-shrine-plaque', radius=0.2)
    S.SPECIAL_LAMPS.setdefault('Shrine Lamp', {'fuel': '', 'light': {'col_r': 1, 'col_g': 0.8, 'col_b': 0.5}})
    R.lamp('Shrine Lamp', S.at(spos, syaw, (0, 1.5, 0.1)), fuel='', lit=0, light={'col_r': 1, 'col_g': 0.8, 'col_b': 0.5, 'intensity': 1.6})
    fork = ('SM_TuningFork', {'mesh': 'SM_TuningFork'}, (0.01, 0.005, 0.07)) if 'SM_TuningFork' in S.KIT else \
        ('SM_BindersKnife', {'mesh': 'SM_BindersKnife', 'tint_r': 1.2, 'tint_g': 1.1, 'tint_b': 0.7}, (0.02, 0.01, 0.08))   # art 289d5ce
    S.rigid_item(R, 'The Tuning Fork', 'chapel-of-rites.tuning-fork', fork[0], fork[1], S.at(spos, syaw, (0.3, 1.01, -0.18) if altar else (0.2, 1.12, 0.15)), syaw,
                 fork[2], 0.1, radius=0.12, extra={'MMReveal': {'shown_at_start': 0}})
    # the empty cenotaph: the south chapel's plinth (2.7)
    ci, cpos, cyaw = by_note(R, 'SM_Lectern', 'side chapel for 2.7')
    R.used.add(ci)
    # (fp-art-ui 2026-12-08, SM_CenotaphPlinth: an empty tomb's plinth, its bed at 1.12 m, the slot's height, where the lectern stood in)
    R.piece('SM_CenotaphPlinth' if 'SM_CenotaphPlinth' in S.KIT else 'SM_Lectern', 'The Cenotaph Plinth', cpos, cyaw)
    slot(S, R, slots, 'Cenotaph Plinth', S.at(cpos, cyaw, (0, 1.12, 0)), cyaw, 'id:chapel-of-rites.flett-bookmark', radius=0.14)
    card(S, R, 'Cenotaph Inscription', S.at(cpos, cyaw, (0, 1.12, 0.15)), cyaw, False, tint=(0.8, 0.8, 0.8), flat=True)
    # the memorial candles: the eleven of the registers (lamps), and the first of the long unlit row, which lights green
    lit = [i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_CandleStand' and 'lit' in (p.get('note') or '') and 'unlit' not in p['note']]
    row = [i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_CandleStand' and 'unlit' in (p.get('note') or '')]
    for k, i in enumerate(lit):
        p = R.L['pieces'][i]
        R.used.add(i)
        pos = R.E(*p['pos'])
        R.piece('SM_CandleStand', f'Memorial Stand {k + 1}', pos, p['yaw'])
        R.lamp(f'Memorial Candle {k + 1}', (pos[0], pos[1] + 1.2, pos[2]), fuel='candle', lit=0,
               light={'intensity': 0.9, 'range': 3, 'flicker': 0.3})
    if row:
        p = R.L['pieces'][row[0]]
        R.used.add(row[0])
        pos = R.E(*p['pos'])
        R.piece('SM_CandleStand', 'The Next Stand', pos, p['yaw'])
        R.lamp('The Next Candle', (pos[0], pos[1] + 1.2, pos[2]), fuel='kindle', lit=0,
               light={'intensity': 1.0, 'range': 3, 'col_r': 0.35, 'col_g': 0.9, 'col_b': 0.45, 'flicker': 0.2})
    R.lights({})
    R.portals({'chapel-of-rites.west-porch': 'Hearth Hall Door (porch)', 'chapel-of-rites.bell-door': 'Music Room Door (bell)'})
    bays.room(R, books, strata=strata_by_floor(R))            # art's nave cases carry no stratum: four runs
    R.build_rest()


# ============================================================================ 19. THE MUSIC ROOM
def music_room(S, R, bays, slots, books, special):
    fi, fpos, fyaw = R.find('SM_BellFrame')
    bi, bpos, byaw = R.find('SM_Bell_Drowned')
    R.used.add(bi)
    # four bells on the beam, the greatest at the middle-left (art hung one: the frame takes four)
    for k, (name, scale) in enumerate(BELLS):
        pos = S.at(fpos, fyaw, (-1.65 + 1.1 * k, 4.2, 0))
        R.piece('SM_Bell_Drowned', name, pos, byaw, colliders=False, mr={'vis_scale': scale},
                comps={'MMUse': {'use': 'music-room.peal', 'kind': 4, 'answer': k, 'radius': 0.9}})
    S.obj('The Bell Ropes', S.at(fpos, fyaw, (0, 1.4, -0.6)), {'MMUse': {'use': 'music-room.ropes', 'kind': 0, 'radius': 0.9}}, parent=R.root)
    # the gramophone: its turntable a place for a record, the crank a use
    gi, gpos, gyaw = R.find('SM_Gramophone')
    slot(S, R, slots, 'Gramophone Turntable', S.at(gpos, gyaw, sock('SM_Gramophone', 'SOCKET_Record')), gyaw, 'id:music-room.record-k3417',
         radius=0.16, counted=False)
    S.obj('Gramophone Crank', S.at(gpos, gyaw, (0.25, 0.2, 0)), {'MMUse': {'use': 'music-room.gramophone', 'kind': 0, 'radius': 0.4}}, parent=R.root)
    slot(S, R, slots, 'music-room.gramophone-nook', S.at(gpos, gyaw, (-0.35, 0.0, 0.1)), gyaw, 'id:the-test-pressing', radius=0.18)
    # the instrument store: the viola's case keeps the test pressing's sleeve until the peal is rung
    ii, ipos, iyaw = R.find('SM_ThreadCabinet')
    # (round 41: given at 1.1 m it appeared 0.14 m inside the cabinet's solid collider and was shoved out; at its foot)
    special['the-test-pressing'] = ('music-room', 'at', S.at(ipos, iyaw, (0, 0.0, -0.4)), iyaw, {'extra': {'MMReveal': {'shown_at_start': 0}}})
    # the music rack: seven clips on the dais (the dais's own reading desk stand-in)
    di, dpos, dyaw = R.find('SM_ReadingDesk')
    rack = R.E(0, -2.0, 0.0)
    R.piece('SM_ReadingDesk', 'The Music Rack', rack, 180)
    for k, (key, _) in enumerate(KEYS):
        slot(S, R, slots, f'Rack Clip: {key}', S.at(rack, 180, (-0.42 + 0.14 * k, 0.764, 0.05)), 180,
             f'id:music-room.score-{KEYS[k][1]}', radius=0.08, counted=False, run='music-room.rack', order=k)
    R.lights({})
    R.portals({'music-room.south-door': 'Chapel Door (south)', 'music-room.green-room-door': 'Little Theatre Door (green room)'})
    R.avoid.append((rack[0] - 1.5, rack[2] - 1.0, rack[0] + 1.5, rack[2] + 1.0))
    R.music_rack = rack
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 20. THE LITTLE THEATRE
def little_theatre(S, R, bays, slots, books, special):
    # the stage set for the Widow's Wake: the dresser, the table, the mantel clock (a dial at a quarter past four)
    # (issue 142: the dresser and the range faced the back wall and showed the stalls their plain backs. Both now face the
    # audience on the same footprint: each one's back face, its origin, moves to where its front was, 0.672 and 0.95 m
    # further up the stage. The dresser's slot keeps its place in the world, on the side toward the stalls.)
    dresser = R.E(-4.0, 8.4 + 0.672, 1.0)
    R.piece('SM_DrawerCabinet_1m', 'Stage Dresser', dresser, 0)
    slot(S, R, slots, 'Stage: Dresser', S.at(dresser, 0, (0, 0.92, -0.672)), 180, 'id:little-theatre.delft', radius=0.14)
    table = R.E(0.0, 7.4, 1.0)
    R.piece('SM_ReadingDesk', 'Stage Table', table, 180)
    for k, what in enumerate(('bread', 'whiskey', 'port'), 1):
        slot(S, R, slots, f'Stage: Table {k}', S.at(table, 180, (-0.35 + 0.35 * (k - 1), 0.764, 0)), 180, f'id:little-theatre.{what}',
             radius=0.12)
    rng_ = R.E(4.0, 8.6 + 0.95, 1.0)
    R.piece('SM_Fireplace', 'Stage Range', rng_, 0, colliders=False)
    # the clock on the range's front, on the chimney breast (0.5 m out from its back at that height), under the mantel shelf
    hand_wheel(S, R.root, (rng_[0], rng_[1] + 1.4, rng_[2] - 0.5 - 0.017), 'Stage Clock', 'little-theatre.clock', 12, 4, 9)
    # the prompt desk in the wings
    wi, wpos, wyaw = by_note(R, 'SM_Screen_Lattice_2m', 'the wings')
    # (beside the screen, on the boards: 1.2 m in front of its middle, it stood half over the stage's edge)
    desk = (wpos[0] - 0.5, wpos[1], wpos[2] - 0.4)
    # (fp-art-ui 2026-12-08, SM_PromptDesk: a prompter's flat-topped, hooded desk; the lectern's slant left the list hanging)
    R.piece('SM_PromptDesk' if 'SM_PromptDesk' in S.KIT else 'SM_Lectern', 'The Prompt Desk', desk, wyaw)
    slot(S, R, slots, 'little-theatre.prompt-desk', S.at(desk, wyaw, (0, 1.102, 0)), wyaw, 'id:the-property-list', radius=0.15)
    # the portrait corridor: eleven hooks along the wall art hung its four frames on; the Seventh's stays empty
    frames = [i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_PortraitFrame']
    for i in frames:
        R.used.add(i)
    p0 = R.L['pieces'][frames[0]]
    hz = p0['pos'][2]
    # (eight along the long wall, inside the corridor's ends and clear of its two lamp brackets, and the last three round the
    #  corner on the end wall: at 1.1 m apart along the one wall, three were past its end, outside the room)
    HOOKS = [(-20.0, y, p0['yaw'] + 180) for y in (-5.4, -4.52, -3.45, -2.47, -1.49, -0.51, 0.51, 1.39)] + [(x, 1.85, 0) for x in (-19.2, -18.2, -17.2)]
    for k in range(1, 12):
        hx, hy, hyaw = HOOKS[k - 1]
        # THE ELEVEN HOOKS, SEEN (fp-art-ui 2026-12-08, SM_PictureHook: a brass hook over the paler patch where a portrait
        # hung; the Seventh's too, its patch as bare as the rest): the slots hung in plain plaster
        if 'SM_PictureHook' in S.KIT:
            # (turned to the room, 6 mm proud of the plaster (art's front is -Y, engine local -Z: tools/kit_layout.to_engine); the slot's own yaw faces the wall)
            R.piece('SM_PictureHook', f'Portrait Hook {k} (hook)', S.at(R.E(hx, hy, hz), hyaw, (0, 0, -0.006)), hyaw, colliders=False)
        if k == 7:
            continue
        # FACING THE ROOM (fp-art-ui's shots, 2026-12-08): a slotted thing takes its slot's turn (mm_hands.cpp place_in_slot),
        # and art's front is local -Z; at the frames' own yaw (-90) a hung portrait faced the plaster, its 6.5 cm depth in
        # the wall. Turned half round, as art turned its hook props
        slot(S, R, slots, f'Portrait Hook {k}', R.E(hx, hy, hz), hyaw, f'id:little-theatre.portrait-{k}', radius=0.3)
    card(S, R, 'The Eleventh Canvas (pencil)', S.at(R.E(hx, hy, hz + 0.3), hyaw, (0, 0, -0.02)), hyaw, False, tint=(0.7, 0.7, 0.7))
    # the footlights (the floats), and the backcloth that flies in when every one burns
    bi, bpos, byaw = R.find('SM_Backdrop_8m')
    R.used.add(bi)
    R.piece('SM_Backdrop_8m', 'The Lighthouse Cloth', bpos, byaw, colliders=False, comps={'MMReveal': {'shown_at_start': 0}})
    mark_used(R, 'SM_Candle')
    floats = [f'Float {k}' for k in range(1, 10)]
    for name in floats:
        S.SPECIAL_LAMPS.setdefault(name, {'fuel': 'candle', 'flame': 'SM_Flame_Small'})
    R.lights({'footlight': floats})
    R.portals({'little-theatre.wings': 'Music Room Door (wings)'})
    R.avoid.append((R.ox - 10, 6.0, R.ox + 10, 11.0))
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 21. THE CATALOGUE HALL
def catalogue_hall(S, R, bays, slots, books, special):
    li, lpos, lyaw = R.find('SM_GreatLectern')
    R.used.add(li)
    R.piece('SM_GreatLectern', 'The Complete Catalogue Lectern', lpos, lyaw)
    cx, cy, cz = sock('SM_GreatLectern', 'SOCKET_CaseBed')
    for k in range(1, 5):
        slot(S, R, slots, f'Lectern: Volume {k}', S.at(lpos, lyaw, (cx - 0.3 + 0.2 * (k - 1), cy, cz)), lyaw,
             f'id:the-complete-catalogue-{k}', radius=0.1, counted=False, run='catalogue-hall.lectern', order=k - 1)
    card(S, R, 'Both Names (green)', S.at(lpos, lyaw, (0, 1.072, 0.25)), lyaw, False, tint=(0.4, 1.0, 0.5), flat=True)
    # the circle: four of the cases dragged in toward the lectern go back along their scrapes (bodies), the rest stay
    ring = [i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard' and p.get('note') == 'pulled toward the centre']
    R.cases = []
    for k, i in enumerate(ring[:4], 1):
        p = R.L['pieces'][i]
        R.used.add(i)
        bx, by, bz = p['pos']
        r = math.hypot(bx, by) or 1.0
        home = (bx / r * (r + 4.0), by / r * (r + 4.0), bz)               # four metres out along the scrape
        slot(S, R, slots, f'Case Socket {k}', R.E(*home), p['yaw'], f'id:catalogue-hall.case-{k}', radius=0.9, counted=False)
        R.cases.append((k, R.E(bx, by, bz), p['yaw']))
    mpos = R.E(*next(m for m in R.L['markers'] if m['id'] == 'catalogue-hall.circle-centre')['pos'])
    slot(S, R, slots, 'catalogue-hall.circle-centre', (mpos[0] + 0.9, S.FLOOR_LIFT, mpos[2]), 0, 'id:the-card-at-the-centre', radius=0.2)
    special['the-card-at-the-centre'] = ('catalogue-hall', 'at', (mpos[0] + 0.7, S.FLOOR_LIFT, mpos[2] + 0.6), 30,
                                         {'extra': {'MMReveal': {'shown_at_start': 0}}})
    S.obj("Flett's Pencil Stub", (mpos[0] + 0.5, S.FLOOR_LIFT, mpos[2] + 0.8),
          {'MeshRenderer': {'mesh': S.KIT['SM_Quill']['parts'][0], 'tint_r': 0.6, 'tint_g': 0.5, 'tint_b': 0.4},
           'MMReveal': {'shown_at_start': 0}}, parent=R.root)
    R.lights({})
    R.portals({'catalogue-hall.west-door': 'Vestibule Door (gallery)', 'catalogue-hall.small-door': "Keepers' Study Door (small)"})
    R.avoid.append((lpos[0] - 9, lpos[2] - 9, lpos[0] + 9, lpos[2] + 9))
    # art's cases carry no stratum: the ground floor's and the first gallery's (not the dragged ring) in four runs
    idx = [i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard' and p.get('stratum') is None and i not in R.used
           and p.get('note') != 'pulled toward the centre' and abs(p['pos'][2]) < 3.5]
    # (a quarter each while there were dozens; since #250's cuts there are a few, and even shares left strata II and III
    #  short of the cases their books need: I, II and III first, each as many as it needs, the rest stratum 0's, which
    #  spreads on over the ring's free cases)
    def needs(s):
        mine = sorted([b for b in books if S.call_parts(b['call'])[0].rstrip('h') == s and S.row_form(b) not in ('f', 't', 's')], key=S.call_key)
        return max(1, bays.cases_needed(R, idx[-1:], mine))
    runs = [s for s in ('III', 'II', 'I') for _ in range(needs(s))]
    if len(idx) <= len(runs):
        raise SystemExit(f'author_slice: catalogue-hall: {len(idx)} gallery cases, {len(runs) + 1} needed; nothing saved')
    strata = dict(zip(idx, (runs + ['0'] * (len(idx) - len(runs)))[::-1]))
    bays.room(R, books, strata=strata)
    R.build_rest()


# ============================================================================ 22. THE KEEPER'S QUARTERS
def keepers_quarters(S, R, bays, slots, books, special):
    ci, cpos, cyaw = R.find('SM_MapChest')
    R.used.add(ci)
    sea = 'SM_SeaChest' in S.KIT                       # art's sea-chest (its six dials on SOCKET_Dial_1..6), else the map chest
    cr = R.piece('SM_SeaChest' if sea else 'SM_MapChest', "Flett's Sea-Chest", cpos, cyaw)
    for k, ch in enumerate(SELVAR):
        at_ = sock('SM_SeaChest', f'SOCKET_Dial_{k + 1}') if sea else (-0.25 + 0.1 * k, 0.8, -0.52)   # on the chest's front
        hand_wheel(S, cr, at_, f'Chest Dial {k + 1}', 'keepers-quarters.chest', 26, ord(ch) - ord('A'), CHEST_START[k], mesh='SM_LetterDial')
    slot(S, R, slots, 'keepers-quarters.sea-chest', S.at(cpos, cyaw, (0, 0.492, 0)), cyaw, 'id:the-letter-drafts', radius=0.25)
    special['the-letter-drafts'] = ('keepers-quarters', 'at', S.at(cpos, cyaw, (0.15, 0.492, 0.05)), cyaw, {'extra': {'MMReveal': {'shown_at_start': 0}}})
    special['flett-reckonings'] = ('keepers-quarters', 'at', S.at(cpos, cyaw, (-0.15, 0.492, 0.05)), cyaw, {'extra': {'MMReveal': {'shown_at_start': 0}}})
    # the desk (locked: the lamp-room key opens it), the study wall's chart, the kitchen table's note
    di, dpos, dyaw = R.find('SM_ReadingDesk')
    R.used.add(di)
    R.piece('SM_ReadingDesk', "Flett's Desk", dpos, dyaw)
    slot(S, R, slots, "Flett's Desk Lock", S.at(dpos, dyaw, (0.4, 0.7, -0.3)), dyaw, 'id:keepers-quarters.lamp-room-key', radius=0.15, counted=False)
    slot(S, R, slots, 'keepers-quarters.desk', S.at(dpos, dyaw, (0, 0.764, 0)), dyaw, 'id:the-last-leaf', radius=0.2)
    # both kept well clear of the desk's own place (radius 0.2): laid flat, a book's body is centred on its spot, and the
    # house log at 0.25 came to rest inside it and took the place from the last leaf
    special['the-last-leaf'] = ('keepers-quarters', 'at', S.at(dpos, dyaw, (0.36, 0.764, 0.05)), dyaw, {'extra': {'MMReveal': {'shown_at_start': 0}}})
    special['the-house-log-last-leaves'] = ('keepers-quarters', 'at', S.at(dpos, dyaw, (-0.42, 0.764, 0.05)), dyaw,
                                            {'extra': {'MMReveal': {'shown_at_start': 0}}})
    slot(S, R, slots, 'keepers-quarters.study-wall', S.at(dpos, dyaw, (0, 1.6, 0.55)), dyaw, 'id:the-study-chart', radius=0.25)
    # the kitchen: the range (the kettle's place), the table by it for the note
    ri, rpos, ryaw = R.find('SM_Fireplace')
    slot(S, R, slots, 'On the Range', S.at(rpos, ryaw, (0.3, 0.9, -0.2)), ryaw, 'id:keepers-quarters.kettle', radius=0.2, counted=False)
    mark_used(R, 'SM_OilJar')
    _, tpos, tyaw = R.find('SM_SideTable')               # (art's dressing has side tables too: find passes those over)
    slot(S, R, slots, 'keepers-quarters.kitchen-table', S.at(tpos, tyaw, (0, 0.652, 0)), tyaw, 'id:for-the-relief', radius=0.25)
    # the oilskin's peg by the front door: its home (the lead's call, 2026-11-28: one thing, one home; the Vestibule's hook
    # takes the porter's coat)
    m = next(m for m in R.L['markers'] if m['id'] == 'keepers-quarters.oilskin-peg')
    # ON THE OPEN WALL BY THE DOOR (fp-art-ui's shot of 728c7f72, 2026-12-09): the block-out's marker (x 0.8) stands inside
    # its own kit case at x 0.7 (0.175-1.225 along the wall, never re-laid), so the peg and its empty hook were in the case.
    # Moved along the wall to x -0.3: between the front door's left leaf (its hinge at x -0.8) and the case, the same
    # height and facing
    mpos = [-0.3 if abs(m['pos'][0] - 0.8) < 0.05 else m['pos'][0], m['pos'][1], m['pos'][2]]
    slot(S, R, slots, 'Oilskin Peg (quarters)', R.E(*mpos), m.get('yaw', 0), 'id:vestibule.oilskin', radius=0.3)
    R.peg = R.E(*mpos)
    # the peg itself (fp-art-ui 2026-12-08: "an empty peg by the front door" was bare wall): the kit's peg rail, its middle
    # peg (SOCKET_Peg_2: 2.5 cm up, 13 cm out) at the slot, wherever the slot is (R.peg)
    if 'SM_PegRail' in S.KIT:
        R.piece('SM_PegRail', 'Oilskin Peg Rail', S.at(R.peg, m.get('yaw', 0), (0, -0.025, 0.13)), m.get('yaw', 0), colliders=False)
    # the chair to the window; the sill lamp
    hi, hpos, hyaw = R.find('SM_Chair')
    R.used.add(hi)
    R.chair = (hpos, hyaw)
    wi = next(i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Window_W2')
    wpos = R.E(*R.L['pieces'][wi]['pos'])
    into = (wpos[0] + (R.ox - wpos[0]) * 0.0, 0.0, wpos[2] + (-1.0 if wpos[2] > 0 else 1.0))
    slot(S, R, slots, 'Chair by the Window', into, 0, 'id:keepers-quarters.chair', radius=0.8, counted=False)
    R.lamp('Sill Lamp', (wpos[0], 1.0, wpos[2] + (-0.3 if wpos[2] > 0 else 0.3)), fuel='lamp_oil', lit=0, light={'intensity': 1.4, 'range': 6})
    card(S, R, 'Lamp lit (on the glass)', (wpos[0], 1.6, wpos[2] + (-0.15 if wpos[2] > 0 else 0.15)), 0, False, tint=(0.85, 0.9, 1.0))
    R.lights({'study lamp': 'Study Lamp', 'the range': 'Quarters Range'})
    R.portals({'keepers-quarters.front-door': 'Catalogue Hall Door (front)', 'keepers-quarters.study-door': "Flett's Shelves Door (study)"})
    ladder(S, R, 'keepers-quarters.loft-ladder')                   # (the upper floor's ladder is taken, as in the Bindery)
    cases = {i: '0' for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard'}   # Flett's papers: house works, bay 0
    bays.room(R, books, strata=cases)
    R.build_rest()


def build(S, rooms, bays, slots, books_by_room, shelf_books):
    special = {}
    S.SPECIAL_LAMPS.setdefault('Study Lamp', {'fuel': 'lamp_oil', 'lit': 1})
    S.SPECIAL_LAMPS.setdefault('Quarters Range', {'fuel': 'kindle', 'flame': 'SM_FireFlames', 'flame_at': (0, -0.5, 0)})
    for rid, fn in (('automaton-workshop', automaton_workshop), ('chapel-of-rites', chapel_of_rites), ('music-room', music_room),
                    ('little-theatre', little_theatre), ('catalogue-hall', catalogue_hall), ('keepers-quarters', keepers_quarters)):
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
    """The rooms' things that are not books: the shrine's offerings and Flett's bookmark, the records and the scores, the
    stage's properties and the portraits, the catalogue's rolling cases, the kettle and the chair, the hand pump."""
    AW, CR, MR, LT, CH, KQ = (rooms[r] for r in ROOMS)
    K = S.KIT
    def thing(R, name, item, mesh, tint, half, mass, p, yaw=None, radius=0.14, extra=None, **how):
        mr = {'mesh': K[mesh]['parts'][0] if mesh in K else mesh}
        if tint:
            mr.update(tint_r=tint[0], tint_g=tint[1], tint_b=tint[2])
        S.rigid_item(R, name, item, mesh, mr, p, rng.uniform(0, 360) if yaw is None else yaw, half, mass, radius=radius, extra=extra, **how)
    if 'SM_HandPump' in K:                            # art d2bd9c4: Mekhitar's pump
        S.rigid_item(AW, 'The Hand Pump', 'automaton-workshop.hand-pump', 'SM_HandPump', {'mesh': K['SM_HandPump']['parts'][0]},
                     S.scatter(rng, AW, floors[AW.id], 1)[0], 0, (0.12, 0.28, 0.34), 3.0, radius=0.25)
    else:
        S.rigid_item(AW, 'The Hand Pump', 'automaton-workshop.hand-pump', 'SM_OilJar',
                     {'mesh': K['SM_OilJar']['parts'][0], 'tint_r': 0.8, 'tint_g': 0.8, 'tint_b': 0.9}, S.scatter(rng, AW, floors[AW.id], 1)[0], 0,
                     (0.1, 0.25, 0.1), 3.0, radius=0.25)
    looks = {'water': ('SM_Cruet', None), 'salt': ('SM_SaltDish', None), 'blank-page': ('SM_BlankPage', None),
             'wick': ('SM_WickCoil', None), 'closed-book': ('SM_Book_Octavo', (0.6, 0.4, 0.3))}
    for (what, iid), p in zip(OFFERINGS, S.scatter(rng, CR, floors[CR.id], len(OFFERINGS) + 1)):
        mesh, t = looks[iid]
        thing(CR, f'An Offering: {what}', f'chapel-of-rites.{iid}', mesh, t, (0.04, 0.06, 0.04), 0.3, p)
    thing(CR, "Flett's Bookmark", 'chapel-of-rites.flett-bookmark', 'SM_Bookmark', (0.9, 0.8, 0.6), (0.012, 0.115, 0.0052), 0.02,
          S.scatter(rng, CR, floors[CR.id], 1)[0], flat=True, middle=0.085)
    recs = ('k3417', 'k2210', 'b114', 'h807')
    for rid, p in zip(recs, S.scatter(rng, MR, floors[MR.id], len(recs))):
        thing(MR, f'A Record ({rid.upper()})', f'music-room.record-{rid}', 'SM_Record78', None, (0.13, 0.01, 0.13), 0.2, p)
    for (key, kid), p in zip(KEYS, S.scatter(rng, MR, floors[MR.id], len(KEYS))):
        name = 'music-room.dais-drawer' if kid == 'fsharp' else f'A Score in {key}'   # the seventh: in the drawer the Little Book shows
        if kid == 'fsharp':
            p = (MR.music_rack[0], S.FLOOR_LIFT, MR.music_rack[2] + 0.2)   # under the rack, on the dais
        thing(MR, name, f'music-room.score-{kid}', 'SM_ScoreFolio', None, (0.12, 0.01, 0.16), 0.1, p,
              extra=None)                     # the dais drawer opens by hand (writing 9e08284: the reveals-slot boon is cut)
    props = (('A Delft Plate', 'delft', 'SM_DelftPlate', None), ('Cut Bread', 'bread', 'SM_Bread_Cut', None),
             ('A Bottle of Whiskey', 'whiskey', 'SM_Bottle_Whiskey', None), ('A Bottle of Port', 'port', 'SM_Bottle_Port', None))
    # IN FRONT OF THE STAGE (round 41: the stage's deck, 0.7-1.0 m up over z 6-10, has floor under it; two portraits
    # scattered there stood 92 and 42 mm into it): spots short of z 5.5
    def before_stage(n):
        got = [p for p in S.scatter(rng, LT, floors[LT.id], 3 * n) if p[2] < 5.5][:n]
        if len(got) < n:
            raise SystemExit(f'little-theatre: {len(got)} of {n} floor spots in front of the stage')
        return got
    for (name, pid, mesh, t), p in zip(props, before_stage(len(props))):
        thing(LT, name, f'little-theatre.{pid}', mesh, t, (0.06, 0.1, 0.06), 0.4, p)
    for k, p in zip([k for k in range(1, 12) if k != 7], before_stage(10)):
        thing(LT, f'A Portrait ({k})', f'little-theatre.portrait-{k}', 'SM_PortraitFrame', None, (0.4, 0.5, 0.04), 3.0, p, radius=0.4)
    for k, pos, yaw in CH.cases:
        S.rigid_item(CH, f'A Rolling Case ({k})', f'catalogue-hall.case-{k}', 'SM_RollingCase', {'mesh': K['SM_RollingCase']['parts'][0]},
                     pos, yaw, (0.5, 1.1, 0.2), 60.0, radius=0.8)
    thing(KQ, 'The Kettle', 'keepers-quarters.kettle', 'SM_Kettle', None, (0.1, 0.12, 0.1), 0.8, S.scatter(rng, KQ, floors[KQ.id], 1)[0])
    hpos, hyaw = KQ.chair
    # (round 41: at +1.5 it stood 0.33 m into the Study bay's bookcase; 0.4 m nearer the window, clear of its carcass)
    S.rigid_item(KQ, "Flett's Chair", 'keepers-quarters.chair', 'SM_Chair', {'mesh': K['SM_Chair']['parts'][0]}, (hpos[0] + 1.1, 0.0, hpos[2] - 1.5),
                 hyaw + 100, (0.25, 0.45, 0.25), 6.0, radius=0.6)
    S.rigid_item(KQ, 'The Lamp-Room Key', 'keepers-quarters.lamp-room-key', 'SM_Key_LampRoom', {'mesh': K['SM_Key_LampRoom']['parts'][0]},
                 (KQ.peg[0], S.FLOOR_LIFT, KQ.peg[2] + 0.25), 0, (0.05, 0.015, 0.02), 0.1, radius=0.1, extra={'MMReveal': {'shown_at_start': 0}})
