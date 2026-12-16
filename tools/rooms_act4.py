"""ROOMS 23-27 of the slice scene (writing/rooms.md, Act IV): the Cellar Archive, the Tablet Vault and the three Closed
Stacks (the Ash, Lead and Loop Stacks), built by tools/author_slice.py from art's block-outs. As tools/rooms_act3b.py: the
layout's pieces as art placed them, game core naming the ones the puzzles use and adding their places and props. Object
names here are project/data/rooms/act4.json's.

THE CLOSED STACKS (design ruling, 2026-11-27): no anterooms; each iron door opens straight into its Stack; a Severed book is
handled once its Stack is found and the keeper has its spell (writing's `ends: counter:<spell>`: Douse, Levitate,
Fasten, Quell). The tong rack and the ribbon hook inside the doors are dressing.

  build(S, rooms, bays, slots, books_by_room, shelf_books) -> {book id: placement}
  FLOORS(rooms) / place_extras(S, rooms, rng, floors)
"""
import math

from rooms_act1 import sock, mark_used, card
from rooms_act3b import slot, by_note

ROOMS = ('cellar-archive', 'tablet-vault', 'ash-stack', 'lead-stack', 'loop-stack')
CLOSED = ('ash-stack', 'lead-stack', 'loop-stack', 'lodestone-stack')    # a Forbidden book is shelved only in its Stack
CORDS = (('Straw', 'straw', (1.3, 1.15, 0.7)), ('Ochre', 'ochre', (1.2, 0.8, 0.3)), ('Rust', 'rust', (0.8, 0.35, 0.2)),
         ('Green', 'green', (0.35, 1.0, 0.45)))
SIGNATURES = (('Clerk', 'clerk'), ('Witness', 'witness'), ('Keeper of the Records', 'keeper'))
WATER = (0.06, 0.09, 0.13)


def marker(R, mid):
    m = next(m for m in R.L['markers'] if m['id'] == mid)
    return R.E(*m['pos']), m.get('yaw', 0)


def group(S, R, name, shown):
    """A restoration state (an MMReveal): its children show together; a puzzle's activate / deactivate swaps them."""
    ref = S.newref(name)
    S.obj(name, (0, 0, 0), {'MMReveal': {'shown_at_start': 1 if shown else 0}}, parent=R.root, ref=ref)
    return ref


def grouped(S, R, mesh, ref, name):
    """Art's pieces of a mesh, under a restoration group (world positions: the group sits at the origin)."""
    for i, p in enumerate(R.L['pieces']):
        if p['mesh'] == mesh and i not in R.used:
            R.used.add(i)
            R.piece(mesh, name, R.E(*p['pos']), p['yaw'], parent=ref)


def filings_wall(S, R):
    """THE FILINGS WALL READS AS A WALL (fp-art-ui's readability pass, the lead 2026-12-08): its prompt is "iron filings on
    the Tablet Vault's bare wall, drawn into the outline of a door", but art's threshold stood there with its door frame
    and two leaves. Until the door opens (lodestone-stack.filings-door: "Filings Door" activated, "Filings Wall Face"
    deactivated) the threshold shows the room's plain panelled wall; frame and leaves are the open state. The portal
    wall's own collider (one box across the whole opening) stays, its meshes unseen, so the wall blocks either way and
    the crossing is the door's (MMDoor's lock, flag:filings-door). fp-art-ui's filings-outline prop goes on the face."""
    fd = next(q for q in R.L['portals'] if q['id'] == 'tablet-vault.filings-door')
    shut = group(S, R, 'Filings Wall Face', True)
    opened = group(S, R, 'Filings Door', False)
    found = 0
    for i, q in enumerate(R.L['pieces']):
        if i in R.used or abs(q['pos'][0] - fd['pos'][0]) > 1.6 or abs(q['pos'][1] - fd['pos'][1]) > 0.4:
            continue
        pos = R.E(*q['pos'])
        if q['mesh'] == 'SM_Wall_Portal_P1_4m':
            R.used.add(i)
            R.piece(q['mesh'], 'Tablet Vault Wall_Portal_P1_4m', pos, q['yaw'], mr={'visible': 0})   # the collider, unseen
            R.piece(q['mesh'], 'Filings Door Frame', pos, q['yaw'], colliders=False, parent=opened)
            R.piece('SM_Wall_Panelled_4m_6', 'Filings Wall Panel', pos, q['yaw'], colliders=False, parent=shut)
            # the filings drawn into a door's outline (fp-art-ui 2026-12-08, SM_FilingsOutline), 1 cm proud of the panelled
            # wall's room face (local z -0.17 about the opening: -Z, toward the vault), facing the vault (art's front is -Y, engine local -Z: tools/kit_layout.to_engine);
            # it goes with the face when the door opens
            if 'SM_FilingsOutline' in S.KIT:
                R.piece('SM_FilingsOutline', 'Filings Outline', S.at(pos, q['yaw'], (0, 0, -0.18)), q['yaw'], colliders=False,
                        parent=shut)
            found += 1
        elif q['mesh'].startswith('SM_PortalDoor_Leaf'):
            R.used.add(i)
            R.piece(q['mesh'], 'Filings Door Leaf', pos, q['yaw'], colliders=False, parent=opened)
            found += 1
    if found != 3:
        raise SystemExit(f'the Filings Wall: {found} of its 3 threshold pieces (portal wall, two leaves) found')


# ============================================================================ 23. THE CELLAR ARCHIVE
def cellar_archive(S, R, bays, slots, books, special):
    # the flooded aisle: black water over the dip (gone when the pump has worked), the sump's pump-housing at its lowest point
    apos, _ = marker(R, 'cellar-archive.flooded-aisle')
    art = 'SM_FloodWater_4m' in S.KIT                 # art d2bd9c4's pieces for game core's stand-ins
    for k, dx in enumerate((-2.0, 2.0)):
        if art:
            R.piece('SM_FloodWater_4m', 'Flood Water' if k == 0 else 'Flood Water (2)', (apos[0] + dx, 0.08, apos[2]), 0, colliders=False,
                    comps={'MMReveal': {'shown_at_start': 1}})
        else:
            R.piece('SM_Floor_Stone_4m', 'Flood Water' if k == 0 else 'Flood Water (2)', (apos[0] + dx, 0.08, apos[2]), 0, colliders=False,
                    mr={'tint_r': WATER[0], 'tint_g': WATER[1], 'tint_b': WATER[2]}, comps={'MMReveal': {'shown_at_start': 1}})
    housing = (apos[0], 0.0, apos[2] - 2.6)
    if art:                                           # the iron housing: the pump in its socket, the can on its ledge, the card
        R.piece('SM_PumpHousing', 'The Pump Housing', housing, 0)
        pump = S.at(housing, 0, sock('SM_PumpHousing', 'SOCKET_Pump'))
        cup = S.at(housing, 0, sock('SM_PumpHousing', 'SOCKET_Ledge'))
        handle = S.at(pump, 0, sock('SM_HandPump', 'SOCKET_Handle'))
        card_at = S.at(housing, 0, sock('SM_PumpHousing', 'SOCKET_Card'))
    else:
        R.piece('SM_OilJar', 'The Pump Housing', housing, 0, mr={'tint_r': 0.35, 'tint_g': 0.35, 'tint_b': 0.38, 'vis_scale': 2.2})
        pump, cup = (housing[0], 0.55, housing[2]), (housing[0] + 0.45, 0.6, housing[2])
        handle, card_at = (housing[0] - 0.4, 0.9, housing[2]), (housing[0], 1.3, housing[2] + 0.2)
    slot(S, R, slots, 'Pump Housing', pump, 0, 'id:automaton-workshop.hand-pump', radius=0.35, counted=False)
    slot(S, R, slots, 'Prime Cup', cup, 0, 'id:cellar-archive.water-can', radius=0.18, counted=False)
    S.obj('Pump Handle', handle, {'MMUse': {'use': 'cellar-archive.pump-handle', 'kind': 0, 'radius': 0.45}}, parent=R.root)
    slot(S, R, slots, "The Flood's Edge", (apos[0], 0.05, apos[2] - 1.6), 0, 'id:cellar-archive.water-can', radius=0.3, counted=False)
    slot(S, R, slots, 'cellar-archive.pump-housing', card_at, 0, 'id:the-sump-notice', radius=0.15)
    R.flood = apos
    # Tull's tea chests: chest 117 nailed shut in the far drift; the other five move (the stair to the high window)
    ci, cpos, cyaw = by_note(R, 'SM_DocumentBox', 'the next one but one')
    R.used.add(ci)
    if art:                                           # nailed shut; prised, art's open chest shows instead (act4.json)
        R.piece('SM_TeaChest_117', 'Chest 117', cpos, cyaw, comps={'MMReveal': {'shown_at_start': 1}})
        R.piece('SM_TeaChest_117_Open', 'Chest 117 (open)', cpos, cyaw, comps={'MMReveal': {'shown_at_start': 0}})
    else:
        R.piece('SM_DocumentBox', 'Chest 117', cpos, cyaw, mr={'tint_r': 0.75, 'tint_g': 0.6, 'tint_b': 0.4})
    R.chest117 = cpos
    lid = S.at(cpos, cyaw, (0, 0.16, -0.3))           # the lid's front edge (the loose chests stack on its top)
    S.obj('Chest 117 Lid', lid, {'MMSlot': {'rule': 'id:cellar-archive.crowbar', 'room': '-', 'radius': 0.12}}, parent=R.root, yaw=cyaw)
    slots['Chest 117 Lid'] = (lid, cyaw)
    slot(S, R, slots, 'cellar-archive.chest-117', (cpos[0] + 0.6, S.FLOOR_LIFT, cpos[2]), cyaw, 'id:a-childs-notebook-in-green', radius=0.18)
    slot(S, R, slots, 'cellar-archive.chest-117 (note)', (cpos[0] + 0.6, S.FLOOR_LIFT, cpos[2] + 0.35), cyaw, 'id:tulls-note-in-chest-117',
         radius=0.15)
    special['a-childs-notebook-in-green'] = ('cellar-archive', 'at', (cpos[0], 0.018, cpos[2] - 0.1), cyaw,
                                             {'extra': {'MMReveal': {'shown_at_start': 0}}})
    special['tulls-note-in-chest-117'] = ('cellar-archive', 'at', (cpos[0], 0.018, cpos[2] + 0.1), cyaw,
                                          {'extra': {'MMReveal': {'shown_at_start': 0}}})
    R.chests = []
    for i, p in enumerate(R.L['pieces']):
        # Tull's five loose chests only: art's set dressing (note "dressing (auto)") brought document boxes of its own,
        # and each one had become a chest the catalogue does not know (cellar-archive.tea-chest-6..)
        if p['mesh'] == 'SM_DocumentBox' and i not in R.used and 'dressing' not in (p.get('note') or '') and len(R.chests) < 5:
            R.used.add(i)
            R.chests.append((R.E(*p['pos']), p['yaw']))
    # the chest stair: four steps up the end wall under the high window
    spos, _ = marker(R, 'cellar-archive.chest-stair')
    wi, wpos, wyaw = R.find('SM_Window_W3')
    for k in range(4):
        t = (k + 1) / 5
        step = (spos[0] + (wpos[0] - spos[0]) * t, 0.36 * k, spos[2] + (wpos[2] - spos[2]) * t * 0.3)
        slot(S, R, slots, f'Chest Stair {k + 1}', step, wyaw, 'kind:tea-chest', radius=0.35, counted=False)
    card(S, R, 'Daylight (the high window)', (wpos[0] + (spos[0] - wpos[0]) * 0.05, wpos[1] - 0.3, wpos[2]), wyaw, False,
         tint=(1.0, 1.0, 0.95))
    # the lamps on chains light it, warmly: two broad fills under the vault so the brick reads (it rendered near black)
    for bx, by in ((-8.0, -4.0), (6.0, 6.0)):
        S.obj('Cellar Lamp Glow', R.E(bx, by, 6.0), {'PointLight': {'on': 1, 'intensity': 2.2, 'range': 18, 'col_r': 1.0, 'col_g': 0.78,
                                                                    'col_b': 0.52, 'flicker': 0.08, 'shadows': 0, 'bounce': 0.45}}, parent=R.root)
    R.lights({})
    # THE IRON-DOOR PLATE (design ruling, 2026-11-27: no anterooms; writing 1ed15d4): the brass plate at the head of the
    # iron-door corridor carries what the four anteroom cards did; its place is art's marker
    ppos, pyaw = marker(R, 'cellar-archive.iron-door-plate')
    slot(S, R, slots, 'cellar-archive.iron-door-plate', ppos, pyaw, 'id:the-iron-door-plates', radius=0.15)
    R.portals({'cellar-archive.stair-foot': 'Undercroft Stair (foot)', 'cellar-archive.vault-arch': 'Vault Arch',
               'cellar-archive.iron-door-1': 'Iron Door: Ash', 'cellar-archive.iron-door-2': 'Iron Door: Lead',
               'cellar-archive.iron-door-3': 'Iron Door: Loop'})
    R.avoid.append((apos[0] - 4.5, apos[2] - 3.5, apos[0] + 4.5, apos[2] + 2.5))
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 24. THE TABLET VAULT
def tablet_vault(S, R, bays, slots, books, special):
    # the arch board (Iuty's rule), the end tray and its cords, the vault lamp's niche
    arch = next(p for p in R.L['portals'] if p['id'] == 'tablet-vault.arch')
    apos = R.E(*arch['pos'])
    slot(S, R, slots, 'tablet-vault.arch-board', (apos[0] + 1.6, 1.4, apos[2] + 0.3), 0, 'id:the-tray-keepers-rule', radius=0.25)
    tpos, _ = marker(R, 'tablet-vault.first-keeper-tablet')
    # (2.3 m out from the first keeper's tablet, not 1.6: art, round 40's gate -- at 1.6 its east end stood 0.3 m from the
    #  standing spot of the oversize cases' south places, 6 unreachable; at 2.3 a 1.2 m lane runs in front of them)
    tz = tpos[2] + 2.3
    R.piece('SM_ReadingDesk', 'The End Tray', (tpos[0], 0.0, tz), 0)
    for k, (what, cid, _) in enumerate(CORDS):
        slot(S, R, slots, f'End Tray: Cord {k + 1}', (tpos[0] - 0.36 + 0.24 * k, 0.764, tz), 0, f'id:tablet-vault.cord-{cid}',
             radius=0.1, counted=False, run='tablet-vault.cords', order=k)
    slot(S, R, slots, 'tablet-vault.end-tray', (tpos[0] + 0.55, 0.764, tz + 0.15), 0, 'id:the-first-keepers-count', radius=0.15)
    lpos, _ = marker(R, 'tablet-vault.lamp')
    slot(S, R, slots, 'tablet-vault.lamp-niche', (lpos[0], S.FLOOR_LIFT, lpos[2] - 0.4), 0, 'id:the-longest-note', radius=0.18, counted=False)
    special['the-longest-note'] = ('tablet-vault', 'at', (lpos[0], S.FLOOR_LIFT, lpos[2] - 0.4), 0, {'extra': {'MMReveal': {'shown_at_start': 0}}})
    R.cords_at = (tpos[0], tz - 0.7)
    # the bare wall where the filings have drawn a door (The Filings Wall): it opens for a keeper who brings the first
    # Lodestone book to it in hand (act5.json open:tablets-lodestone)
    S.SPECIAL_LAMPS.setdefault('Vault Lamp', {'fuel': 'kindle', 'light': {'col_r': 0.82, 'col_g': 0.95, 'col_b': 0.72}})
    R.lights({'the vault lamp': 'Vault Lamp'})
    R.portals({'tablet-vault.arch': 'Vault Arch (cellar)', 'tablet-vault.filings-door': 'The Filings Wall'})
    filings_wall(S, R)
    # QUELL OPENS THE LODESTONE STACK (design ruling, 2026-11-27, option b): the Commissioner's Minority Report, which teaches it,
    # lies out here beside the filings wall (its home is still the Stack's desk)
    special['the-commissioners-minority-report'] = ('tablet-vault', 'at', R.E(1.2, 7.3, 0.0), 180)
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 25. THE ASH STACK
def ash_stack(S, R, bays, slots, books, special):
    # (design ruling, 2026-11-27: no anterooms) the empty tong rack inside the door is dressing (build_rest); Douse handles the books
    # the salt: a scoop in the overturned bin; a line along each row of trench lips
    bi, bpos, byaw = R.find('SM_SaltBin')
    R.salt_at = (bpos[0], bpos[2] - 0.8)
    rows = sorted({round(p['pos'][1], 1) for p in R.L['pieces'] if p['mesh'] == 'SM_AshTrench_4m'})
    for k, (row, what) in enumerate(zip(rows, ('South', 'North'))):
        S.obj(f'Salt Line: {what} Trenches', R.E(-7.6, row, 0.0), {'MMSlot': {'rule': 'id:ash-stack.salt-scoop', 'room': '-', 'radius': 0.5}},
              parent=R.root)
        slots[f'Salt Line: {what} Trenches'] = (R.E(-7.6, row, 0.0), 0)
        # the line's place, seen (fp-art-ui 2026-12-08, SM_SaltGroove: an empty kerb channel, old salt crusted at its ends):
        # the slot lay on bare floor by the trench lips
        if 'SM_SaltGroove' in S.KIT:
            R.piece('SM_SaltGroove', f'Salt Groove: {what} Trenches', R.E(-7.6, row, 0.0), 0, colliders=False)
    # the clean patch inside the door, the shape of a folded sheet: where the cool letter lies
    door = next(p for p in R.L['portals'] if p['id'] == 'ash-stack.iron-door')
    patch = R.E(door['pos'][0] + 1.2, door['pos'][1] + 2.0, 0.0)
    card(S, R, 'A Clean Patch (folded sheet)', (patch[0], 0.01, patch[2]), 0, True, tint=(1.3, 1.25, 1.15), flat=True)
    # (on the folded sheet, not in it: round 41, the card's collider is 4 cm high)
    special['the-letter-that-came-back'] = ('ash-stack', 'at', (patch[0], 0.045, patch[2] + 0.1), 20)
    R.lights({})
    # Novel's place (writing/novel.md): just inside the iron door, facing into the room
    door = next(p for p in R.L['portals'] if p['id'] == 'ash-stack.iron-door')
    S.obj("Novel's Place", R.E(door['pos'][0] - 0.8, door['pos'][1] + 1.4, 0.0), None, parent=R.root, yaw=180)
    # restored (ash-cooled): the trenches' red glow goes out and a plain white light comes up
    rows = sorted({round(p['pos'][1], 1) for p in R.L['pieces'] if p['mesh'] == 'SM_AshTrench_4m'})
    glow, cool = group(S, R, 'Ash Glow', True), group(S, R, 'Ash Cool Light', False)
    for row in rows:
        S.obj('Ash Trench Glow', R.E(0.0, row, 0.4), {'PointLight': {'on': 1, 'intensity': 2.2, 'range': 9, 'col_r': 1.0, 'col_g': 0.32,
                                                                   'col_b': 0.12, 'flicker': 0.25, 'flicker_speed': 3}}, parent=glow)
    S.obj('Ash Cool Lamp', R.E(0.0, 0.0, 4.5), {'PointLight': {'on': 1, 'intensity': 2.4, 'range': 16, 'col_r': 0.92, 'col_g': 0.94,
                                                              'col_b': 1.0}}, parent=cool)
    R.portals({'ash-stack.iron-door': 'Iron Door (ash stack)'})
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 26. THE LEAD STACK
def lead_stack(S, R, bays, slots, books, special):
    di, dpos, dyaw = by_note(R, 'SM_ScribeDesk', "the clerk's desk")
    R.used.add(di)
    R.piece('SM_ScribeDesk', "The Clerk's Desk", dpos, dyaw)
    for k, (line, sid) in enumerate(SIGNATURES):
        S.obj(f'Signature Line: {line}', S.at(dpos, dyaw, (-0.3 + 0.3 * k, 0.85, 0.1)),
              {'MMUse': {'use': f'lead-stack.sign-{sid}', 'kind': 0, 'radius': 0.14}}, parent=R.root)
    slot(S, R, slots, 'lead-stack.clerks-desk', S.at(dpos, dyaw, (0, 0.93, 0.3)), dyaw, 'id:the-clerks-release', radius=0.15)
    # the last volume of the Survey: a scene ledger on the last bay's bottom shelf; folio 1 lifts out of it
    vi, vpos, vyaw = by_note(R, 'SM_LedgerStack', 'the Survey entry for the Margin')
    R.used.add(vi)
    R.piece('SM_LedgerStack', 'The Last Volume', vpos, vyaw, comps={'MMUse': {'use': 'lead-stack.last-volume', 'kind': 0, 'radius': 0.5}})
    special['the-entry-for-the-margin'] = ('lead-stack', 'at', (vpos[0] + 0.4, 0.4, vpos[2]), vyaw,
                                           {'extra': {'MMReveal': {'shown_at_start': 0}}})
    # the ledger bays: the Survey and every Lead work shelved flat, five a shelf on each bowed bay's five shelves
    # (SOCKET_Shelf_n), the run going on from bay to bay in the layout's order (the director's "every room 200+": the room's 221
    # volumes outgrew the first bay's 25); a bay that holds a run's places has its own proxies, the rest one box
    bays = [i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_LedgerBay_Bowed' and 'dressing' not in (p.get('note') or '')]
    shelves = sorted(int(k.rsplit('_', 1)[1]) for k in S.kit_sockets.sockets('SM_LedgerBay_Bowed') if k.startswith('SOCKET_Shelf_'))
    per_bay = 5 * len(shelves)
    mine = sorted([b for b in books if b.get('call')], key=S.call_key)
    need = (len(mine) + per_bay - 1) // per_bay if mine else 1
    if need > len(bays):
        print(f'CROWDED lead-stack: {len(mine)} volumes want {need} bowed bays, the layout has {len(bays)}')
    for n_bay, bi in enumerate(bays):
        R.used.add(bi)
        q = R.L['pieces'][bi]
        bpos, byaw = R.E(*q['pos']), q['yaw']
        if n_bay >= need:
            R.piece('SM_LedgerBay_Bowed', 'Lead Stack Bay IV case', bpos, byaw, colliders='box')
            continue
        ref = R.piece('SM_LedgerBay_Bowed', 'Lead Stack Bay IV', bpos, byaw)
        for k in range(n_bay * per_bay, min(len(mine), (n_bay + 1) * per_bay)):
            local = k - n_bay * per_bay
            shelf, j = shelves[local // 5], local % 5
            sx, sy, sz = sock('SM_LedgerBay_Bowed', f'SOCKET_Shelf_{shelf}')
            S.obj('Shelf Slot', (0.76 - 0.38 * j, sy + 0.01, sz), {'MMSlot': {'rule': 'shelf:lead-stack/forbidden/o', 'run': 'lead-stack.IV.o',
                                                                              'order': k, 'radius': 0.2}}, parent=ref, yaw=0)   # spine out (design ruling 27c)
    R.lights({})
    # restored (floor-level): art's bowed floor swapped for level stone (the layout's note)
    bowed, level = group(S, R, 'Lead Floor (bowed)', True), group(S, R, 'Lead Floor (level)', False)
    for i, p in enumerate(R.L['pieces']):
        if p['mesh'] == 'SM_Floor_Bowed_4m':
            R.piece('SM_Floor_Stone_4m', 'Lead Floor Stone', R.E(*p['pos']), p['yaw'], parent=level)
    grouped(S, R, 'SM_Floor_Bowed_4m', bowed, 'Lead Floor Bowed')
    R.portals({'lead-stack.iron-door': 'Iron Door (lead stack)'})
    R.build_rest()


def ward_niche_lead(S, R):
    ni, npos, nyaw = R.find('SM_WardNiche')
    R.used.add(ni)
    R.piece('SM_WardNiche', 'Lead Stack Ward Niche', npos, nyaw)


# ============================================================================ 27. THE LOOP STACK
def loop_stack(S, R, bays, slots, books, special):
    # the bare ribbon hook inside the door is dressing (build_rest); Fasten handles the books
    di, dpos, dyaw = by_note(R, 'SM_ReadingDesk', 'the diary desk')
    R.used.add(di)
    R.piece('SM_ReadingDesk', 'The Diary Desk', dpos, dyaw)
    slot(S, R, slots, 'Diary Desk', S.at(dpos, dyaw, (0, 0.764, 0)), dyaw, 'id:diary-of-adele-rochat-2', radius=0.18, counted=False)
    S.obj("The New Year's Page", S.at(dpos, dyaw, (0.35, 0.85, 0.05)), {'MMUse': {'use': 'loop-stack.new-year-page', 'kind': 0, 'radius': 0.2}},
          parent=R.root)
    spos, _ = marker(R, 'loop-stack.bare-sill')
    S.obj('The Bare Sill', (spos[0], spos[1] - 0.05, spos[2]), None, parent=R.root)
    slot(S, R, slots, 'loop-stack.snowless-sill', (spos[0], spos[1] + S.FLOOR_LIFT, spos[2] + 0.3), 180, 'id:the-rite-card', radius=0.15)
    special['the-rite-card'] = ('loop-stack', 'slot', 'loop-stack.snowless-sill')
    R.lights({})
    # Novel's place: lying across the iron door's threshold
    door = next(p for p in R.L['portals'] if p['id'] == 'loop-stack.iron-door')
    S.obj("Novel's Place (lie)", R.E(door['pos'][0], door['pos'][1] + 1.0, 0.0), None, parent=R.root, yaw=90)
    # restored (year-turned): the snow melts off the sills and stays melted
    grouped(S, R, 'SM_SnowSill_W2', group(S, R, 'Loop Snow', True), 'Loop Snow Sill')
    R.portals({'loop-stack.iron-door': 'Iron Door (loop stack)'})
    cases = {i: 'IV' for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard'}   # art's cases carry no stratum
    bays.room(R, books, strata=cases)
    R.build_rest()


def build(S, rooms, bays, slots, books_by_room, shelf_books):
    special = {}
    for rid, fn in (('cellar-archive', cellar_archive), ('tablet-vault', tablet_vault), ('ash-stack', ash_stack),
                    ('lead-stack', lead_stack), ('loop-stack', loop_stack)):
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
    """The rooms' things that are not books: the crowbar, the water can and Tull's five loose chests; the First Keeper's
    cords; the salt scoop."""
    CA, TV, AS, LS, OS = (rooms[r] for r in ROOMS)
    K = S.KIT
    stair = next(p for p in CA.L['portals'] if p['id'] == 'cellar-archive.stair-foot')
    sp = CA.E(stair['pos'][0] - 1.5, stair['pos'][1] + 1.2, 0.0)
    def look(mesh, fallback, tint=None):              # art's piece (d2bd9c4) when imported, else the stand-in, tinted
        if mesh in K:
            return mesh, {'mesh': K[mesh]['parts'][0]}
        mr = {'mesh': K[fallback]['parts'][0]}
        if tint:
            mr.update(tint_r=tint[0], tint_g=tint[1], tint_b=tint[2])
        return fallback, mr
    m, mr = look('SM_Crowbar', 'SM_AshTongs', (0.5, 0.45, 0.42))
    S.rigid_item(CA, 'The Crowbar', 'cellar-archive.crowbar', m, mr, (sp[0], S.FLOOR_LIFT, sp[2]), 90, (0.1, 0.02, 0.36), 2.0, radius=0.2)
    m, mr = look('SM_WaterCan', 'SM_OilJar', (0.55, 0.6, 0.65))
    S.rigid_item(CA, 'The Water Can', 'cellar-archive.water-can', m, mr, (CA.flood[0] + 0.6, S.FLOOR_LIFT, CA.flood[2] - 3.4), 0,
                 (0.09, 0.16, 0.12), 0.8, radius=0.16)
    chests = ('SM_TeaChest_112', 'SM_TeaChest_140', 'SM_TeaChest_203')
    for k, (pos, yaw) in enumerate(CA.chests, 1):
        m, mr = look(chests[k % 3], 'SM_DocumentBox', (0.75, 0.6, 0.4))
        # ON CHEST 117'S LID, NOT IN IT (round 41: the layout stacked it for a document box's height, 50 mm down into the
        # 0.37 m tea chest art put there): a loose chest over 117 rests on its top
        y = pos[1] + S.FLOOR_LIFT
        c117 = getattr(CA, 'chest117', None)
        if c117 and pos[1] > 0.1 and math.hypot(pos[0] - c117[0], pos[2] - c117[2]) < 0.4:
            y = max(y, c117[1] + 0.375)
        S.rigid_item(CA, f'A Tea Chest ({k})', f'cellar-archive.tea-chest-{k}', m, mr, (pos[0], y, pos[2]), yaw,
                     (0.25, 0.185, 0.23) if m != 'SM_DocumentBox' else (0.18, 0.12, 0.12), 4.0, radius=0.3)
    cx, cz = TV.cords_at
    for k, (what, cid, t) in enumerate(CORDS):
        m, mr = look(f'SM_Cord_{what}', 'SM_Bookmark', t)
        if m == 'SM_Bookmark':
            mr['vis_scale'] = 2.0
        # (round 43: a cord drawn under the End Tray (0.7 m behind it, half 0.61 x 0.36) lay against its leg: drawn again)
        while True:
            x, z = cx + rng.uniform(-1.2, 1.2), cz + rng.uniform(-0.6, 0.6)
            if abs(x - cx) > 0.61 + 0.15 or abs(z - (cz + 0.7)) > 0.36 + 0.15:
                break
        S.rigid_item(TV, f'A Cord ({what})', f'tablet-vault.cord-{cid}', m, mr, (x, S.FLOOR_LIFT, z),
                     rng.uniform(0, 360), (0.02, 0.005, 0.12), 0.2, radius=0.12)   # 0.2 kg: lighter spins out (engine: no spin cap)
    sx, sz = AS.salt_at
    m, mr = look('SM_SaltScoop', 'SM_GluePot', (1.4, 1.4, 1.35))
    # (round 41: 50 mm into the panelled wall behind the salt bin; 0.12 m off it)
    S.rigid_item(AS, 'A Salt Scoop', 'ash-stack.salt-scoop', m, mr, (sx, S.FLOOR_LIFT, sz + 0.12), 0, (0.05, 0.05, 0.1), 0.4, radius=0.14)
