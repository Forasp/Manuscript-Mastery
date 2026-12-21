"""THE KEEPER'S BEDROOM and NOVEL (docs/GDD.md §4.15) in the slice scene, built by tools/author_slice.py
from ART'S BLOCK-OUT (art/layouts/bedroom.json, the bedroom kit, art 74faa98; docs/art-pipeline.md §4h).

The keeper's own room (`keepers-bedroom`, room 32), open from the start through the door at the back of
the Vestibule's porter's alcove (the cot there is retired: the bed's eight hours are the time skip). Art's
room: the bed alcove two steps up on the north strip, the window seat, the washstand, the grate corner
(the reading chair on its back, the side table and its lamp); since art d2bd9c4 one floor, with the nightstand (the
candlestick, the bedside lamp), the bedside shelf, the keepsake shelf by the east window, the wardrobe and its peg rail,
and two windows with a rail each. Game core adds what the game plays:

  The Keeper's Bed (MMUse keepers-bedroom.bed: eight hours, and the night the Dream Gallery's case wants),
  Bed: Pillow 1-2, Wardrobe Peg 1-2 (by the door), Bedside: Slipper 1-2 (by the bed-steps), Washstand: Jug /
  Basin, Nightstand: Candlestick, Hearth: Brush (the grate) — the room's ten home places;
  Keepsake 1-4 (the keepsake shelf: any keepsake, not counted);
  The Bedspread / The Curtains / The Rug (CHOICES from art's bedroom_variants.json: "<name> Option: <what>");
  Novel (MMPet, TOP LEVEL: never in a room's subtree) where art's cat fell behind the bed, and its parts:
  Novel (stuffed) SM_Plush_Calico, Novel Collar Slot (its SOCKET_Collar), Novel Form 0 (the calico, art's skinned
  SK_Novel), Novel Form 1-3 (the hare, Boston terrier and red fox Changeling makes: art's SK_Novel_Hare / _Terrier / _Fox on the
  small-quadruped rig, the same clips), Novel Collar, Novel Mouthful.

  layout() -> art's block-out; vestibule_door(S, V); build(S, R, slots); place_extras(S, rooms, rng, floors)
"""
import json
import os

import kit_sockets
from rooms_act1 import sock, mark_used

ROOM = 'keepers-bedroom'
TITLE = "Keeper's Bedroom"
FOUR_POSTER = 'SM_KeepersBedroomFourPosterBed'
DOOR = 'vestibule-bedroom'
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
X = 250.0 * 31                     # room 32 (after writing's 31): room n at engine x = 250 (n - 1)
VARIANTS = os.path.join(ROOT, 'art', 'layouts', 'bedroom_variants.json')
# art's names for the variants, as the player sees them
NICE = {'SM_Bedspread_Patchwork': 'Patchwork', 'SM_Bedspread_Honeycomb': 'White Honeycomb', 'SM_Bedspread_Indigo': 'Indigo',
        'SM_Bedspread_Tartan': 'Tartan', 'SM_Bedspread_Linen': 'Plain Linen',
        'SM_WindowCurtains_Blue': 'Heavy Blue', 'SM_WindowCurtains_Chintz': 'Faded Chintz', 'SM_WindowCurtains_Linen': 'Plain Linen',
        'SM_WindowCurtains_Moss': 'Moss', 'SM_WindowCurtains_Rust': 'Rust', 'SM_WindowCurtains_Storm': 'Storm',
        'SM_Rug_Rag': 'Rag', 'SM_Rug_Turkey': 'Turkey Red', 'SM_Rug_Indigo': 'Indigo', 'SM_Rug_Rush': 'Plain Rush'}
# NOVEL'S POSES (art: SM_Novel_*; the engine has no skinning yet): src/mm_pet.cpp's PetPose order
POSES = ('Stand', 'Sit', 'Petted', 'Fetch', 'Loaf', 'Walk 0', 'Walk 1', 'Walk 2', 'Walk 3', 'Fetch 1', 'Fetch 2', 'Fetch 3')
SPECIES_TINT = ((0.85, 0.7, 0.5), (0.55, 0.5, 0.5), (1.4, 0.6, 0.3))     # hare, Boston terrier (design ruling 2026-11-28: the owl cut), red fox: stand-ins


def layout():
    return json.load(open(os.path.join(ROOT, 'art', 'layouts', 'bedroom.json'), encoding='utf-8'))


def marker(R, mid):
    m = next(m for m in R.L['markers'] if m['id'] == mid)
    return R.E(*m['pos']), m.get('yaw', 0)


def vestibule_door(S, V):
    """Art's Vestibule has the bedroom's portal in the porter's alcove (vestibule.porters-alcove); Room.portals
    makes it. THE NORTH-WEST WALL (rooms.md 32, the lead 2026-11-28: "past the porter's alcove, in the north-west
    wall"): the portal, its door leaf and the KEEPER plate move to the north wall's west end (the panelled bay at
    Blender x -10..-6, clear of the card alcove), facing into the hall. Run before build_rest (it builds the pieces).
    THE DOOR IN ITS OPENING (#251: from the hall the leaf was not to be seen, 3 cm behind a plain bay's plaster): the bay
    is art's SM_Wall_Door_D1_Panelled_4m_9 (vestibule.json), its 1.2 x 2.4 m opening at the bay's middle, so the door's
    middle is the bay's (x -8) and the leaf stands in the opening."""
    if not any(p['door'] == DOOR for p in V.L['portals']):
        raise SystemExit("art's vestibule.json has no vestibule-bedroom portal")
    X0, WALL = -8.0, 8.0                               # the door's middle on the north wall (Blender metres): the door bay's
    for p in V.L['portals']:
        if p['door'] == DOOR:
            p['pos'], p['yaw'], p['spawn'] = [X0, WALL - 0.09, 0], 0, [X0, WALL - 1.45, 0]
    for p in V.L['pieces']:
        if p['mesh'] == 'SM_Door_D1' and abs(p['pos'][0] + 11.91) < 0.05:
            p['pos'], p['yaw'] = [X0 - 0.6, WALL - 0.09, 0], 0
        elif p['mesh'] == 'SM_DoorPlate_Keeper':
            p['pos'], p['yaw'] = [X0, WALL - 0.15, 1.62], 0


def slot(S, R, slots, name, pos, yaw, rule, radius=0.15, counted=True):
    c = {'rule': rule, 'radius': radius}
    if not counted:
        c['room'] = '-'
    S.obj(name, pos, {'MMSlot': c}, parent=R.root, yaw=yaw)
    slots[name] = (pos, yaw)


def choice(S, R, name, pos, yaw, options, start=0, radius=0.8, mesh_at=(0, 0, 0), also=()):
    """A CHOICE (MMUse kind 3): one "<name> Option: <what>" child shows, the next at each use. An option
    without a mesh (None) is "none" (bare boards). mesh_at: where the options are drawn, from the use point; also: more
    places (world offsets from the use point) the same option is drawn (the second window's curtains)."""
    ref = S.newref(name)
    S.obj(name, pos, {'MMUse': {'use': name, 'kind': 3, 'faces': len(options), 'start': start, 'radius': radius}},
          parent=R.root, ref=ref, yaw=yaw)
    for k, (what, mesh) in enumerate(options):
        o = S.newref(f'{name} Option: {what}')
        S.obj(f'{name} Option: {what}', mesh_at, {'MeshRenderer': {'mesh': S.KIT[mesh]['parts'][0]}} if mesh else None,
              parent=ref, ref=o, active=k == start)
        for i, part in enumerate((S.KIT[mesh]['parts'] if mesh else [])[1:], 1):
            S.obj(f'~{i}', (0, 0, 0), {'MeshRenderer': {'mesh': part}}, parent=o)
        for d in (also if mesh else ()):
            ld = S.at((0, 0, 0), -yaw, d)              # the world offset in the choice's own (yawed) frame
            for i, part in enumerate(S.KIT[mesh]['parts']):
                S.obj(f'~{i}', (ld[0] - mesh_at[0], ld[1] - mesh_at[1], ld[2] - mesh_at[2]), {'MeshRenderer': {'mesh': part}}, parent=o)
    return ref


def build(S, R, slots):
    S.DOORS.setdefault(DOOR, {'id': DOOR, 'a': {'room': 'vestibule', 'at': 'porters-alcove'}, 'b': {'room': ROOM, 'at': 'door'}})
    V = json.load(open(VARIANTS, encoding='utf-8'))['slots']
    # the bed: sleep (eight hours), the pillows' places, the bedspread (a choice of art's variants)
    # THE FOUR-POSTER (art abf2a59d, for round 43): it stands on the bed's own place once it carries the bed's sockets (the
    # pillows' and the bedspread's, which art's bedspreads drape from); until then the old bed
    bed = 'SM_Bed_Keeper'
    if FOUR_POSTER in S.KIT:
        try:
            if {'SOCKET_Pillow', 'SOCKET_Bedspread'} <= {k.split('.')[0] for k in kit_sockets.sockets(FOUR_POSTER)}:
                bed = FOUR_POSTER
        except (OSError, SystemExit):
            pass
    bi, bpos, byaw = R.find('SM_Bed_Keeper')
    R.used.add(bi)
    br = R.piece(bed, "The Keeper's Bed", bpos, byaw, comps={'MMUse': {'use': 'keepers-bedroom.bed', 'kind': 0, 'radius': 1.4}})
    px, py, pz = sock(bed, 'SOCKET_Pillow')
    for k, dx in enumerate((-0.3, 0.3), 1):
        slot(S, R, slots, f'Bed: Pillow {k}', S.at(bpos, byaw, (px + dx, py, pz)), byaw, 'kind:pillow', radius=0.22)
    # A WOKEN ONE SLEEPS AT THE FOOT OF THE BED (writing's of-the-wakeful-collar; art's SOCKET_CatFoot, use novel_sleeps):
    # where Novel, awake, curls up when the keeper sleeps (mm_pet.cpp pet_on_sleep), facing the bed's head (its -Z)
    if 'SOCKET_CatFoot' in {k.split('.')[0] for k in kit_sockets.sockets(bed)}:
        S.obj('Novel Sleeps: Foot of the Bed', S.at(bpos, byaw, sock(bed, 'SOCKET_CatFoot')), None, parent=R.root, yaw=(byaw + 180) % 360)
    # art's bedspreads are modelled in the bed's own space (they drape from 0.42 m up to 0.87 m): the choice is used on top
    # of the bed (SOCKET_Bedspread) and its quilts drawn from the bed's origin. Drawn at the socket they floated 0.78 m
    # above the bed, like a panel standing behind it
    sp = sock(bed, 'SOCKET_Bedspread')
    choice(S, R, 'The Bedspread', S.at(bpos, byaw, sp), byaw, [(NICE.get(m, m), m) for m in V['bedspread']['variants']], radius=1.0,
           mesh_at=(-sp[0], -sp[1], -sp[2]))
    # the slippers by the bed-steps; the pegs by the door; the washstand; the side table; the grate
    stp, sty = marker(R, 'bedroom.bed-steps')
    for k, dz in enumerate((-0.25, 0.25), 1):
        slot(S, R, slots, f'Bedside: Slipper {k}', S.at(stp, sty, (0.5, S.FLOOR_LIFT, dz)), sty, 'kind:slipper', radius=0.2)
    if any(p['mesh'] == 'SM_PegRail' for p in R.L['pieces']):      # art's peg rail (2dc9ca4): its first two pegs
        _, gpos_, gyaw_ = R.find('SM_PegRail')
        for k in (1, 2):
            slot(S, R, slots, f'Wardrobe Peg {k}', S.at(gpos_, gyaw_, sock('SM_PegRail', f'SOCKET_Peg_{k}')), gyaw_, 'kind:clothes', radius=0.25)
    else:
        for k, bx in enumerate((3.7, 4.2), 1):
            slot(S, R, slots, f'Wardrobe Peg {k}', R.E(bx, -5.7, 1.6), 180, 'kind:clothes', radius=0.25)
    _, wpos, wyaw = R.find('SM_Washstand')
    mark_used(R, 'SM_JugBasin_White')                  # the room's jug and basin are the keeper's to put back (items)
    slot(S, R, slots, 'Washstand: Jug', S.at(wpos, wyaw, sock('SM_Washstand', 'SOCKET_Jug')), wyaw, 'id:keepers-bedroom.jug', radius=0.18)
    slot(S, R, slots, 'Washstand: Basin', S.at(wpos, wyaw, sock('SM_Washstand', 'SOCKET_Basin')), wyaw, 'id:keepers-bedroom.basin', radius=0.2)
    nightstand = any(p['mesh'] == 'SM_Nightstand' for p in R.L['pieces'])          # art d2bd9c4
    if nightstand:
        _, tpos, tyaw = R.find('SM_Nightstand')
        slot(S, R, slots, 'Nightstand: Candlestick', S.at(tpos, tyaw, sock('SM_Nightstand', 'SOCKET_Candle')), tyaw,
             'id:keepers-bedroom.candlestick', radius=0.12)
    else:
        _, tpos, tyaw = R.find('SM_SideTable')
        slot(S, R, slots, 'Nightstand: Candlestick', S.at(tpos, tyaw, sock('SM_SideTable', 'SOCKET_Book')), tyaw,
             'id:keepers-bedroom.candlestick', radius=0.15)
    _, gpos, gyaw = R.find('SM_Grate_Small')
    slot(S, R, slots, 'Hearth: Brush', S.at(gpos, gyaw, (0.55, S.FLOOR_LIFT, -0.35)), gyaw, 'id:keepers-bedroom.hearth-brush', radius=0.2)
    # the keepsake shelf (art d2bd9c4; before it, the keeper's own shelf's first places): keepsakes, not counted
    if any(p['mesh'] == 'SM_KeepsakeShelf' for p in R.L['pieces']):
        _, kpos, kyaw = R.find('SM_KeepsakeShelf')
        for k in range(1, 5):
            slot(S, R, slots, f'Keepsake {k}', S.at(kpos, kyaw, sock('SM_KeepsakeShelf', f'SOCKET_Slot_{k}')), kyaw, 'kind:keepsake',
                 radius=0.12, counted=False)
    else:
        shelves = sorted((p for p in R.L['pieces'] if p['mesh'] == 'SM_KeeperShelf_4m'), key=lambda p: p['pos'][1])
        kpos, kyaw = R.E(*shelves[0]['pos']), shelves[0]['yaw']
        for k in range(1, 7):
            slot(S, R, slots, f'Keepsake {k}', S.at(kpos, kyaw, sock('SM_KeeperShelf_4m', f'SOCKET_Slot_{k}')), kyaw, 'kind:keepsake',
                 radius=0.12, counted=False)
    # writing's three documents' places (rooms.md § 32): the house card framed inside the door, Flett's card
    # against the jug, the furnishings list on the keeper's own shelf (after the keepsakes)
    dpos, dyaw = marker(R, 'bedroom.door-frame')
    slot(S, R, slots, 'keepers-bedroom.door-frame', dpos, dyaw, 'id:the-keepers-room-card', radius=0.2)
    slot(S, R, slots, 'keepers-bedroom.washstand', S.at(wpos, wyaw, sock('SM_Washstand', 'SOCKET_Card')), wyaw,
         'id:aired-on-the-second', radius=0.15)
    if any(p['mesh'] == 'SM_BedsideShelf' for p in R.L['pieces']):                # the bedside shelf over the nightstand
        _, spos_, syaw_ = R.find('SM_BedsideShelf')
        slot(S, R, slots, 'keepers-bedroom.bedside-shelf', S.at(spos_, syaw_, sock('SM_BedsideShelf', 'SOCKET_Slot_1')), syaw_,
             'id:the-furnishings-list', radius=0.12)
    else:
        slot(S, R, slots, 'keepers-bedroom.bedside-shelf', S.at(kpos, kyaw, sock('SM_KeeperShelf_4m', 'SOCKET_Slot_8')), kyaw,
             'id:the-furnishings-list', radius=0.12)
    # the curtains (art's rail marker) and the rug (art's rug marker, bare boards to start)
    cpos, cyaw = marker(R, 'bedroom.curtain-rail')
    also = []                                         # the second window's rail: the same curtains (art d2bd9c4)
    if any(m['id'] == 'bedroom.curtain-rail-2' for m in R.L['markers']):
        c2, _ = marker(R, 'bedroom.curtain-rail-2')
        also = [(c2[0] - cpos[0], c2[1] - cpos[1], c2[2] - cpos[2])]
    choice(S, R, 'The Curtains', cpos, cyaw, [(NICE.get(m, m), m) for m in V['curtains']['variants']], radius=1.4, also=also)
    # the walls' two pictures and the footstool (art's variants): bare to start, the keeper's to choose
    pics = [(NICE.get(m, m.replace('SM_Picture_', '')), m) for m in V.get('picture_1', {}).get('variants', [])]
    for k in (1, 2):
        if pics and any(m['id'] == f'bedroom.decor-wall-{k}' for m in R.L['markers']):
            dpos_, dyaw_ = marker(R, f'bedroom.decor-wall-{k}')
            choice(S, R, f'Picture {k}', dpos_, dyaw_, [('Bare Wall', None)] + pics, radius=0.9)
    if V.get('footstool', {}).get('variants') and any(m['id'] == 'bedroom.footstool' for m in R.L['markers']):
        fpos_, fyaw_ = marker(R, 'bedroom.footstool')
        choice(S, R, 'The Footstool', fpos_, fyaw_, [('None', None)] + [('Footstool', m) for m in V['footstool']['variants']], radius=0.8)
    rpos, ryaw = marker(R, 'bedroom.rug')
    choice(S, R, 'The Rug', rpos, ryaw, [('Bare Boards', None)] + [(NICE.get(m, m), m) for m in V['rug']['variants']], radius=1.3)
    S.SPECIAL_LAMPS.setdefault('Bedroom Hearth', {'fuel': 'candle', 'flame': 'SM_FireFlames', 'flame_at': (0, -0.2, 0),
                                                  'light': {'col_r': 1, 'col_g': 0.55, 'col_b': 0.23, 'flicker': 0.3, 'flicker_speed': 5}})
    # LIGHT (a lived-in room the keeper wakes in): a lit oil lamp on a bedside table at the bed's head, the reading
    # lamp and the room's light warm, and the window's light through the day (src/mm_library.cpp daylight_tick)
    S.SPECIAL_LAMPS.setdefault('Reading Lamp', {'fuel': 'lamp_oil', 'lit': 1, 'flame': None,
                                                'light': {'intensity': 2.0, 'range': 6, 'col_r': 1.0, 'col_g': 0.76, 'col_b': 0.45}})
    S.SPECIAL_LAMPS.setdefault('Bedroom Room Light', {'fuel': '', 'lit': 1, 'flame': None,
                                                       'light': {'intensity': 1.8, 'range': 12, 'col_r': 1.0, 'col_g': 0.82, 'col_b': 0.6}})
    if nightstand:                                    # the lamp on the nightstand (its SOCKET_Lamp)
        lp = S.at(tpos, tyaw, sock('SM_Nightstand', 'SOCKET_Lamp'))
    else:
        bt = R.E(-0.7, 5.5, 0.36)
        R.piece('SM_SideTable', 'Bedside Table', bt, 0)
        lp = (bt[0], bt[1] + sock('SM_SideTable', 'SOCKET_Lamp')[1], bt[2])
    R.piece('SM_OilLamp_Desk', 'Bedside Lamp Body', lp, 200, colliders=False)
    R.lamp('Bedside Lamp', (lp[0], lp[1] + sock('SM_OilLamp_Desk', 'SOCKET_Flame')[1], lp[2]), fuel='lamp_oil', lit=1,
           light={'intensity': 2.6, 'range': 7, 'col_r': 1.0, 'col_g': 0.72, 'col_b': 0.4, 'flicker': 0.12, 'shadows': 1})
    R.daylight = True
    R.lights({'the grate': 'Bedroom Hearth', 'the reading lamp': 'Reading Lamp', 'a little room light': 'Bedroom Room Light'})
    R.portals({'bedroom.door': 'Bedroom Door (inside)'})
    R.avoid += [(bpos[0] - 1.6, bpos[2] - 1.8, bpos[0] + 1.6, bpos[2] + 1.4)]

    # NOVEL: the stuffed calico where it fell behind the bed. TOP LEVEL (no room parent): the cat follows the
    # keeper everywhere, so it must never be frozen with a dormant room's subtree (src/mm_pet.cpp)
    ci = next(i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Plush_Calico')
    R.used.add(ci)
    cat, cyaw = marker(R, 'bedroom.cat')
    if bed == FOUR_POSTER:                         # (the block-out's mark is the old bed's foot: on the four-poster, its rail)
        cat = S.at(bpos, byaw, sock(bed, 'SOCKET_CatFoot'))
    nov = S.newref('Novel')
    S.obj('Novel', cat, {'MMPet': {'collar': 'novel-collar', 'speed': 2.4, 'keep': 1.3, 'radius': 0.45}}, ref=nov, yaw=cyaw)
    stuffed = S.newref('Novel (stuffed)')
    S.obj('Novel (stuffed)', (0, 0, 0), {'MeshRenderer': {'mesh': S.KIT['SM_Plush_Calico']['parts'][0]}}, parent=nov, ref=stuffed)
    for i, part in enumerate(S.KIT['SM_Plush_Calico']['parts'][1:], 1):
        S.obj(f'~{i}', (0, 0, 0), {'MeshRenderer': {'mesh': part}}, parent=stuffed)
    S.obj('Novel Collar Slot', sock('SM_Plush_Calico', 'SOCKET_Collar'), {'MMSlot': {'rule': 'id:novel-collar', 'room': '-', 'radius': 0.25}},
          parent=nov)
    # the living calico: art's skinned SK_Novel and its clips (engine mm/skinning; src/mm_pet.cpp picks the clip from the
    # cat's hashed state). Without the skinned mesh, art's static poses as "Novel Pose: <pose>" children (the old look)
    f0 = S.newref('Novel Form 0')
    if 'SK_Novel' in S.KIT:
        S.obj('Novel Form 0', (0, 0, 0), {'MeshRenderer': {'mesh': S.KIT['SK_Novel']['parts'][0]},
                                          'Animator': {'clip': 'idle', 'loop': 1, 'crossfade': 200}}, parent=nov, ref=f0, active=False)
    else:
        S.obj('Novel Form 0', (0, 0, 0), None, parent=nov, ref=f0, active=False)
        for k, pose in enumerate(POSES):
            mesh = 'SM_Novel_' + pose.replace(' ', '_')
            pr = S.newref(f'Novel Pose: {pose}')
            S.obj(f'Novel Pose: {pose}', (0, 0, 0), {'MeshRenderer': {'mesh': S.KIT[mesh]['parts'][0]}}, parent=f0, ref=pr, active=k == 0)
            for i, part in enumerate(S.KIT[mesh]['parts'][1:], 1):
                S.obj(f'~{i}', (0, 0, 0), {'MeshRenderer': {'mesh': part}}, parent=pr)
    for k, (t, kind) in enumerate(zip(SPECIES_TINT, ('SK_Novel_Hare', 'SK_Novel_Terrier', 'SK_Novel_Fox')), 1):
        if kind in S.KIT:                             # art 4259011: skinned on the small-quadruped rig, the cat's clips
            S.obj(f'Novel Form {k}', (0, 0, 0), {'MeshRenderer': {'mesh': S.KIT[kind]['parts'][0]},
                                                 'Animator': {'clip': 'idle', 'loop': 1, 'crossfade': 200}}, parent=nov, active=False)
        else:
            S.obj(f'Novel Form {k}', (0, 0.14, 0), {'MeshRenderer': {'mesh': 'gb_cat', 'tint_r': t[0], 'tint_g': t[1], 'tint_b': t[2]}},
                  parent=nov, active=False)
    S.obj('Novel Collar', (0, 0, 0), None, parent=nov, active=False)          # the poses wear it (art's SK_Novel)
    S.obj('Novel Mouthful', sock('SM_Novel_Fetch', 'SOCKET_Mouth'), {'MeshRenderer': {'mesh': S.KIT['SM_Book_Octavo']['parts'][0], 'tint_r': 0.8, 'tint_g': 0.6,
                                                               'tint_b': 0.4, 'vis_scale': 0.7}}, parent=nov, yaw=90, active=False)
    R.build_rest()


def place_extras(S, rooms, rng, floors):
    """The bedroom's mess (a small one), and the collar on the Long Stair's first landing."""
    R = rooms[ROOM]
    K = S.KIT
    things = (('A Pillow', 'keepers-bedroom.pillow-1', 'SM_Pillow', None, (0.35, 0.075, 0.22), 0.4),     # art aa361c8: 0.7 x 0.44 x 0.15
              ('A Pillow', 'keepers-bedroom.pillow-2', 'SM_Pillow', None, (0.35, 0.075, 0.22), 0.4),
              ('A Nightshirt', 'keepers-bedroom.nightshirt', 'SM_LeatherOffcut', (0.75, 0.75, 0.8), (0.2, 0.02, 0.15), 0.3),
              ('A Cardigan', 'keepers-bedroom.cardigan', 'SM_LeatherOffcut', (0.7, 0.55, 0.45), (0.2, 0.02, 0.15), 0.4),
              ('A Slipper', 'keepers-bedroom.slipper-l', 'SM_LeatherOffcut', (0.6, 0.35, 0.3), (0.06, 0.03, 0.13), 0.2),
              ('A Slipper', 'keepers-bedroom.slipper-r', 'SM_LeatherOffcut', (0.6, 0.35, 0.3), (0.06, 0.03, 0.13), 0.2),
              ('The Water Jug', 'keepers-bedroom.jug', 'SM_Jug_White' if 'SM_Jug_White' in K else 'SM_OilJar',
               None if 'SM_Jug_White' in K else (1.4, 1.4, 1.5), (0.08, 0.12, 0.08), 0.9),
              ('The Basin', 'keepers-bedroom.basin', 'SM_Basin_White' if 'SM_Basin_White' in K else 'SM_GluePot',
               None if 'SM_Basin_White' in K else (1.4, 1.4, 1.5), (0.16, 0.05, 0.16), 1.1),
              ('The Bedside Candlestick', 'keepers-bedroom.candlestick', 'SM_Candle', (1.1, 0.95, 0.6), (0.04, 0.1, 0.04), 0.5),
              ('The Hearth Brush', 'keepers-bedroom.hearth-brush', 'SM_Quill', (0.6, 0.45, 0.3), (0.03, 0.02, 0.18), 0.4),
              ('A Piece of Sea-Glass', 'keepers-bedroom.sea-glass', 'SM_Spectacles', (0.5, 1.3, 0.8), (0.03, 0.01, 0.03), 0.05))
    # art's pieces when it has made them (asked 2026-11-27), else the stand-ins above
    # (art 289d5ce: mesh, half extents in engine metres from art's sizes)
    ART = {'keepers-bedroom.slipper-l': ('SM_Slipper', (0.045, 0.0325, 0.13)), 'keepers-bedroom.slipper-r': ('SM_Slipper_R', (0.045, 0.0325, 0.13)),
           'keepers-bedroom.nightshirt': ('SM_Nightshirt_Folded', (0.17, 0.033, 0.135)),
           'keepers-bedroom.cardigan': ('SM_Cardigan_Folded', (0.17, 0.0425, 0.14)),
           'keepers-bedroom.candlestick': ('SM_Candlestick', (0.09, 0.105, 0.07)),
           'keepers-bedroom.hearth-brush': ('SM_HearthBrush', (0.06, 0.02, 0.18)),
           'keepers-bedroom.sea-glass': ('SM_SeaGlass', (0.028, 0.009, 0.021))}
    for (name, item, mesh, t, half, mass), p in zip(things, S.scatter(rng, R, floors[ROOM], len(things))):
        if item in ART and ART[item][0] in K:
            (mesh, half), t = ART[item], None
        mr = {'mesh': K[mesh]['parts'][0] if mesh in K else mesh}
        if t:
            mr.update(tint_r=t[0], tint_g=t[1], tint_b=t[2])
        S.rigid_item(R, name, item, mesh, mr, p, rng.uniform(0, 360), half, mass, radius=0.18)
    LS = rooms['long-stair']                          # (on the half of the first landing the stair reaches)
    S.rigid_item(LS, 'The Enchanted Collar', 'novel-collar', 'SM_WakefulCollar', {'mesh': K['SM_WakefulCollar']['parts'][0]},
                 LS.E(-0.5, 3.0, 3.0 + S.FLOOR_LIFT), 30, (0.07, 0.02, 0.07), 0.05, radius=0.15)


def FLOORS(rooms):
    R = rooms[ROOM]
    return {ROOM: (R.ox - 6.0, -4.8, R.ox + 6.0, 2.2)}       # the main floor (the alcove is two steps up)
