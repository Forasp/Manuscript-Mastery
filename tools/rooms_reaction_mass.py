"""REACTION MASS (room 33, after the keeper's bedroom): one novel's room, built by tools/author_slice.py from
art/layouts/reaction-mass.json (generated from the approved plan, 2026-12-19).

A half-octagon hub and five wings, one per part of the novel (Baldr, Skadi, Loki, Mimir, Fallen), each a hallway with that
part's portrait at its end (Fallen: an empty frame). ONE CASE PER CHAPTER (22): each case holds that chapter's volumes,
on shelves like every other room's: each PART is a division (Baldr 8.41 ... Fallen 8.45) and one shelf, rule
shelf:reaction-mass/0/*/8.4P and run reaction-mass.P across its chapter cases in volume order (ONE RULE, ONE RUN), and each
chapter case has exactly as many places as its chapter has volumes, so in run order each chapter fills its own case and the
next begins on the next. Mark Shelf, the gold outline, reading along the row and the room's count work as everywhere. The chapters not yet written are `unwritten` volumes: no text, shown as shifting symbols. In the hub,
the pedestal with the room's one engraved note (the-unfinished-shelves).

The door: the back of the Vestibule's porter's alcove, where the bedroom's door stood before rooms_bedroom moves it to the
north wall (run vestibule_door AFTER rooms_bedroom.vestibule_door). Open from the start.

  layout() -> the block-out; vestibule_door(S, V); build(S, R, bays, slots, books, special); FLOORS(rooms)
"""
import json
import math
import os
import re
import unicodedata

import relayout_apply
from rooms_bedroom import slot

ROOM = 'reaction-mass'
TITLE = 'Reaction Mass'
DOOR = 'vestibule-reactionmass'
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
X = 250.0 * 32                     # room 33: after the keeper's bedroom (7750)
PART_N = {'Baldr': 1, 'Skadi': 2, 'Loki': 3, 'Mímir': 4, 'Fallen': 5}
ROMAN = ['', 'I', 'II', 'III', 'IV', 'V']
NOTE = 'the-unfinished-shelves'    # the pedestal's engraved note (writing/books/reaction-mass/the-unfinished-shelves.yaml)
ALCOVE = (-11.91, -2.0)            # the back of the Vestibule's porter's alcove (art's vestibule.json: the bedroom's old door)



# THE ROOM'S OWN LOOK (the author, 2026-12-20/21: "futuristic but worn"; art's round-3 pieces, approved): its kit meshes drawn
# with its own worn surfaces (project/assets/RM_*.bmat over art's KIT_MM_rm_* maps), and its own pieces placed in build()
GUNMETAL = {'material': 'RM_Gunmetal'}
CASE = 'SM_RM_Bookcase'           # art's chapter case: the kit bay's footprint and rows (lay_of reads SM_Bookcase_Standard's)
CEILING = 6.0                     # the wings' and hub's ceiling (layout z)
# the wing's character (by the layout note's first word) -> its image (None: Fallen, no painting yet)
PORTRAITS = {'Baldr': 'Baldr', 'Skadi': 'Skadi', 'Loki': 'Loki', 'Mimir': 'Mimir', 'Fallen': None}
RESTYLE = {
    'SM_Wall_Plaster_4m_6': {'mr': {'material': 'RM_Concrete'}},
    'SM_Wall_Plaster_2m_Tall': {'mr': {'material': 'RM_Concrete'}},
    'SM_Wall_Portal_P1_4m': {'mr': {'material': 'RM_Concrete'}},
    'SM_Floor_Stone_4m': {'mr': {'material': 'RM_DeckPlate'}},
    'SM_Ceiling_Limewash_4m': {'mr': {'material': 'RM_CeilingPanel'}},
}

def layout():
    return json.load(open(os.path.join(ROOT, 'art', 'layouts', 'reaction-mass.json'), encoding='utf-8'))


def vestibule_door(S, V):
    """The door at the back of the porter's alcove, into Reaction Mass (rooms.md: vestibule-reactionmass, no lock).
    After rooms_bedroom.vestibule_door, which takes the bedroom's door from here to the north wall."""
    if any(p['door'] == DOOR for p in V.L['portals']):
        return
    x, y = ALCOVE
    V.L['portals'].append({'id': 'vestibule.alcove-back', 'door': DOOR, 'to': 'reaction-mass.entrance', 'lock': 'none',
                           'pos': [x, y, 0], 'yaw': 90, 'spawn': [x + 1.36, y, 0], 'spawn_m': 1.3, 'door_class': 'oak',
                           'stratum_tint': 0})
    V.L['pieces'].append({'mesh': 'SM_RM_Door_D1', 'pos': [x, y - 0.6, 0], 'yaw': 90, 'note': 'the door to Reaction Mass'})


def chapter_of(book_id):
    """reaction-mass-<part>-<chapter>-... -> (part, chapter)"""
    m = re.match(r'reaction-mass-(\d)-(\d\d)-', book_id or '')
    return (int(m.group(1)), int(m.group(2))) if m else None


def build(S, R, bays, slots, books, special):
    # the chapters' volumes, each chapter in order (its book files by set index, then each file's volumes)
    by_ch = {}
    for b in books:
        ch = chapter_of(b.get('book') or b['id'])
        if ch:
            by_ch.setdefault(ch, []).append(b)
    for ch in by_ch:
        by_ch[ch].sort(key=lambda b: (int((b.get('set') or {}).get('index', 0)), b['id']))
    # the run's order before each chapter (a part's chapters, one after another)
    before, at = {}, {}
    for (pn, cn) in sorted(by_ch):
        before[(pn, cn)] = at.get(pn, 0)
        at[pn] = at.get(pn, 0) + len(by_ch[(pn, cn)])
    # each chapter case: "chapter case: <part> <n>: <title> (...)" (the generated layout's note)
    filled = 0
    cases = []
    for i, p in enumerate(R.L['pieces']):
        m = re.match(r'chapter case: (\S+) (\d+): (.*) \(', p.get('note') or '')
        if p['mesh'] != 'SM_Bookcase_Standard' or not m:
            continue
        part, n, title = m.group(1), int(m.group(2)), m.group(3)
        R.used.add(i)
        pos, yaw = R.E(*p['pos']), p['yaw']
        plaque = f"RM_Plaque_{unicodedata.normalize('NFKD', part).encode('ascii', 'ignore').decode()}_{n}"   # (its chapter's title, lit)
        ref = R.piece(CASE, f'{part} {ROMAN[n]}: {title}', pos, yaw, part_mr={'SM_RM_Bookcase-3': {'material': plaque}})   # (its rows are the kit bay's: lay_of reads the layout's)
        cases.append((p['pos'], yaw))
        vols = by_ch.get((PART_N[part], n), [])
        rows = bays.lay_of(p)['rows']
        rows = [r for r in rows if r['form'] == 'o'] + [r for r in rows if r['form'] == 'q']   # octavo rows first, top down as laid
        places = [(r, sp) for r in rows for sp in r['slot_positions']]
        if len(vols) > len(places):                  # (game core's review: never lose a home quietly to a later re-split)
            raise SystemExit(f'{ROOM}: {part} {n} has {len(vols)} volumes and {len(places)} places: {len(vols) - len(places)} without a home')
        # NEVER INTO A NEIGHBOUR (#279: at the rows' own pitch a 55 mm volume stood 4 mm into the next): each volume at its row's
        # next pitch place unless the one before it reaches there, then just clear of it (1 mm, as the pitch stands them); one
        # that would run off its row's end goes on to the next row's first place. No room left stops the author
        seated, ri, j, prev = [], 0, 0, None
        for b in vols:
            t = S.book_thickness(b)
            while True:
                if ri >= len(rows):
                    raise SystemExit(f'{ROOM}: {part} {n}: no room left on its rows for {b["id"]} ({t * 1000:.0f} mm)')
                row = rows[ri]
                end = row['slot_positions'][-1][0] - row['slot_pitch'] / 2
                if j < len(row['slot_positions']):
                    x = row['slot_positions'][j][0]
                    if prev is not None:
                        x = min(x, round(prev[0] - prev[1] / 2 - 0.001 - t / 2, 4))
                    if x - t / 2 >= end - 0.002:
                        break
                ri, j, prev = ri + 1, 0, None
            seated.append((row, (x, 0.0, row['slot_positions'][0][2])))
            prev, j = (x, t), j + 1
        places = seated
        for k, (b, (row, sp)) in enumerate(zip(vols, places)):
            S.obj(f'{part} {ROMAN[n]} {k + 1}', (sp[0], row['top'], sp[2]),
                  {'MMSlot': {'rule': f"shelf:{ROOM}/0/*/8.{40 + PART_N[part]}", 'run': f'{ROOM}.{PART_N[part]}',
                              'order': before[(PART_N[part], n)] + k,
                              'radius': round(row['slot_pitch'] * 0.6, 3)}}, parent=ref, yaw=0)
            filled += 1
    print(f'  {ROOM}: {filled} volumes homed in their chapters\' cases')
    # the pedestal and its engraved note (it starts in place: an engraving is not part of the mess)
    li = next((j for j, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Lectern' and 'pedestal' in (p.get('note') or '')), None)
    if li is not None:
        p = R.L['pieces'][li]
        R.used.add(li)
        lpos, lyaw = R.E(*p['pos']), p['yaw']
        R.piece('SM_RM_Pedestal', 'The Pedestal', lpos, lyaw)
        slot(S, R, slots, f'{ROOM}.pedestal', S.at(lpos, lyaw, (0, 1.12, 0)), lyaw, f'id:{NOTE}', radius=0.2)
        special[NOTE] = (ROOM, 'slot', f'{ROOM}.pedestal')
    # THE WINGS' PORTRAITS (the author, 2026-12-20: "they're supposed to be the characters from the books"): each wing's frame
    # holds that part's character, from the author's own images (project/assets/RM_Portrait_*.jpg, all rights reserved), in
    # a plain metal frame; Fallen's frame stays empty. Each is named, and its look (writing/look-texts.yaml `objects`) says who
    wings = []
    for i, p in enumerate(R.L['pieces']):
        if p['mesh'] != 'SM_PortraitFrame':
            continue
        first = unicodedata.normalize('NFKD', (p.get('note') or '').split("'")[0]).encode('ascii', 'ignore').decode()
        who = first if first in PORTRAITS else None
        if who is None:
            continue
        R.used.add(i)
        canvas = {'material': f'RM_Portrait_{PORTRAITS[who]}'} if PORTRAITS[who] else {'visible': 0}
        R.piece('SM_RM_PortraitFrame', f'Portrait of {"Mímir" if who == "Mimir" else who}' if PORTRAITS[who] else 'Empty Frame (Fallen)',
                R.E(*p['pos']), p['yaw'], part_mr={'SM_RM_PortraitFrame-1': canvas})
        wings.append((p['pos'], p['yaw']))
    # THE STRUCTURE (art's round-3 pieces, approved 2026-12-21): a lit buttress between each two cases along a wall, a light bar
    # down each wing's ceiling, the ring of light over the hub's pedestal
    by_wall = {}
    for (x, y, z), yaw in cases:
        bx, by = -math.sin(math.radians(yaw)), math.cos(math.radians(yaw))           # its back, toward the wall
        by_wall.setdefault((round(yaw) % 360, round(x * bx + y * by, 1)), []).append((x, y))
    ribs = 0
    for (yaw, _), row in by_wall.items():
        tx, ty = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))            # along the wall
        bx, by = -ty, tx
        row.sort(key=lambda q: q[0] * tx + q[1] * ty)
        for (x0, y0), (x1, y1) in zip(row, row[1:]):
            if math.hypot(x1 - x0, y1 - y0) > 1.8:
                continue
            mx, my = (x0 + x1) / 2 + bx * 0.06, (y0 + y1) / 2 + by * 0.06           # on the wall's face
            R.piece('SM_RM_WallRib', 'Buttress', R.E(mx, my, 0.0), yaw)
            ribs += 1
    for (x, y, _), yaw in wings:                     # down the wing's middle, from its portrait back toward the hub
        fx, fy = math.sin(math.radians(yaw)), -math.cos(math.radians(yaw))           # the way the portrait faces
        for d in (2.2, 5.2):
            R.piece('SM_RM_LightBar_4m' if d < 5 else 'SM_RM_LightBar', 'Light Bar', R.E(x + fx * d, y + fy * d, CEILING), yaw + 90,
                    colliders=False)
    if li is not None:
        px, py, _ = R.L['pieces'][li]['pos']
        R.piece('SM_RM_RingLight', 'Ring of Light', R.E(px, py, CEILING), 0, colliders=False)
    print(f'  {ROOM}: {len(cases)} cases, {ribs} buttresses, {len(wings)} portraits, {2 * len(wings)} light bars')
    R.own_light_colours = True                         # (its lamps in the layout's cold colours, not the house's amber)
    R.lights({})
    R.restyle = RESTYLE
    R.portals({f'{ROOM}.entrance': 'The Door to the Vestibule (Reaction Mass)'})
    R.build_rest()


def FLOORS(rooms):
    """The mess's floor: the hub's middle, clear of the wings' cases (the wings are hallways)."""
    R = rooms[ROOM]
    return {ROOM: (R.ox - 5.0, -6.5, R.ox + 5.0, -1.0)}
