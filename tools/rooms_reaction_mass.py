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
import sys
import unicodedata

import kit_sockets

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
CASES = [f'SM_RM_Bookcase_{d}' for d in 'ABCDE']   # art's Tripo cases, fitted to the kit bay (its rows, sockets, colliders; plaque part -1)
CASE_SHIFT = 0.15
WEARS = ['', '_Worn', '_Clean']   # art's three wears (as made, heavily worn, near-pristine): materials on a piece's main part, its other parts keep their own
FRAME = 'SM_RM_PortraitFrame_T'
PEDESTAL = 'SM_RM_Pedestal_T'
L_WING, RUNNER_OFF = 7.0, 0.58   # a wing's length; a runner's middle from the aisle's (the walkway's edge: the banks lie outside it)
TABLE = {v['id']: v for v in json.load(open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'art', 'layouts',
                                                         'reaction-mass-volumes.json'), encoding='utf-8'))['volumes']}
WING_DIR = {k: (math.cos(math.radians(a)), math.sin(math.radians(a))) for k, a in ((1, 180), (2, 135), (3, 90), (4, 45), (5, 0))}   # a part's wing, out from the hub
CASE = 'SM_RM_Bookcase'           # art's chapter case: the kit bay's footprint and rows (lay_of reads SM_Bookcase_Standard's)
T_WALL = 0.3                       # the walls' thickness
CEILING = 6.0                     # the wings' and hub's ceiling (layout z)
# the wing's character (by the layout note's first word) -> its image (None: Fallen, no painting yet)
PORTRAITS = {'Baldr': 'Baldr', 'Skadi': 'Skadi', 'Loki': 'Loki', 'Mimir': 'Mimir', 'Fallen': None}
RESTYLE = {
    'SM_Wall_Plaster_4m_6': {'mr': {'material': 'RM_Concrete'}},
    'SM_Wall_Plaster_2m_Tall': {'mr': {'material': 'RM_Concrete'}},
    # THE DOOR'S WALL. Its leaves are no part of their own: they are flat panels in the wall's main part (x +-1.2, 0 to 3.4 m, 13 cm
    # out), so they take the wall's concrete whatever the other parts wear (fp-tests' picture of #288: a door that read as wall).
    # way_out() hangs two real leaves over them. Part 1 is the panelling beside it, 2 the surround and its lintel, 3 the house's
    # strap hinges and 4 its name plate (both left out: the hinges would come through the leaves, the sign takes the plate's place)
    'SM_Wall_Portal_P1_4m': {'mr': {'material': 'RM_Concrete'}, 'part_mr': {'SM_Wall_Portal_P1_4m-1': {'material': 'RM_Gunmetal'},
                                                                             'SM_Wall_Portal_P1_4m-2': {'material': 'RM_Gunmetal'},
                                                                             'SM_Wall_Portal_P1_4m-3': {'visible': 0},
                                                                             'SM_Wall_Portal_P1_4m-4': {'visible': 0}}},
    'SM_Floor_Stone_4m': {'mr': {'material': 'RM_DeckPlate'}},
    'SM_Ceiling_Limewash_4m': {'mr': {'material': 'RM_CeilingPanel'}},
}

def worn(mesh, wear):
    """A piece's wear as R.piece's comps: the material goes on its main part only (mr would reach every part)."""
    return {'MeshRenderer': dict({'mesh': mesh}, **({'material': mesh + wear} if wear else {}))}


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
    V.L['pieces'].append({'mesh': 'SM_RM_Door_D1_T', 'pos': [x, y - 0.6, 0], 'yaw': 90, 'note': 'the door to Reaction Mass'})


def chapter_of(book_id):
    """reaction-mass-<part>-<chapter>-... -> (part, chapter)"""
    m = re.match(r'reaction-mass-(\d)-(\d\d)-', book_id or '')
    return (int(m.group(1)), int(m.group(2))) if m else None


COVER_GAP = 0.0008                 # the cover's lift off the front board (a fight-free gap)


def cover_board(mesh):
    """Where a volume's front board is, from its mesh (as the game has it: the board its -X face, the spine at -Z): the cover
    quad's local position and its (height, width), kept 6 mm in from the board's edges and clear of the spine's curve."""
    if mesh not in _BOARDS:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import case_backs
        _ver, v, _idx, _tex, _tail = case_backs.read(open(os.path.join(ROOT, 'project', 'assets', mesh + '.bmesh'), 'rb').read())
        x0 = min(p[0] for p in v)
        face = [p for p in v if abs(p[0] - x0) < 1e-4]
        y0, y1 = min(p[1] for p in face) + 0.006, max(p[1] for p in face) - 0.006
        z0, z1 = min(p[2] for p in face) + 0.014, max(p[2] for p in face) - 0.006
        _BOARDS[mesh] = ((x0 - COVER_GAP, y0, (z0 + z1) / 2), (y1 - y0, z1 - z0))
    return _BOARDS[mesh]


_BOARDS = {}


def spine_label(mesh):
    """A volume's spine plate (art's part -1, a 34 x 75 mm plate just proud of the spine, at -Z in the game): its middle across,
    its bottom and top, its face 0.8 mm out; and the side of the squares that go on it (the title over the number)."""
    key = mesh + '-1'
    if key not in _BOARDS:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import case_backs
        _ver, v, _idx, _tex, _tail = case_backs.read(open(os.path.join(ROOT, 'project', 'assets', key + '.bmesh'), 'rb').read())
        x0, x1 = min(p[0] for p in v), max(p[0] for p in v)
        y0, y1 = min(p[1] for p in v), max(p[1] for p in v)
        _BOARDS[key] = (((x0 + x1) / 2, y0, y1, min(p[2] for p in v) - COVER_GAP), min(x1 - x0, y1 - y0))
    return _BOARDS[key]


def covers(S, books):
    """THE COVERS (the author, 2026-12-21: "Fit them"): each chapter's painted cover (tools/rm_covers.py; the author's, all rights
    reserved) on the front board of each of its volumes, a quad on the book (author_slice BOOK_PARTS): it goes into the hand."""
    n = 0
    for b in books:
        ch = chapter_of(b.get('book') or b['id'])
        bd = S.BINDINGS.get(b['id'])
        if not ch or not bd:
            continue
        at_, (h, w) = cover_board(bd['mesh'])
        part = next(k for k, v in PART_N.items() if v == ch[0])
        mat = f"RM_Cover_{unicodedata.normalize('NFKD', part).encode('ascii', 'ignore').decode()}_{ch[1]}"
        parts = [(at_, {'mesh': 'SM_RM_CoverBoard', 'material': mat, 'scale_y': h, 'scale_z': w, 'cast_shadows': 0})]
        if bd.get('numeral_variant') is not None:    # THE PLATE (art's look 3): "REACTION MASS" over its number ("I.1", its cell)
            (cx, y0, y1, cz), lw = spine_label(bd['mesh'])
            parts.append(((cx, y1 - lw / 2 - 0.002, cz), {'mesh': 'SM_RM_SpineLabel', 'material': 'RM_SpineTitle', 'scale_x': lw,
                                                           'scale_y': lw, 'cast_shadows': 0}))
            parts.append(((cx, y0 + lw / 2 + 0.002, cz), {'mesh': 'SM_RM_SpineLabel', 'material': bd['material'],
                                                           'variant': bd['variant'], 'variant2': -1, 'variant3': bd['numeral_variant'],
                                                           'scale_x': lw, 'scale_y': lw, 'cast_shadows': 0}))
        S.BOOK_PARTS[b['id']] = parts
        n += 1
    print(f'  {ROOM}: {n} volumes with their chapter\'s cover and their number')


def build(S, R, bays, slots, books, special):
    covers(S, books)
    # the chapters' volumes, each chapter in order (its book files by set index, then each file's volumes)
    by_ch = {}
    for b in books:
        ch = chapter_of(b.get('book') or b['id'])
        if ch:
            by_ch.setdefault(ch, []).append(b)
    for ch in by_ch:
        by_ch[ch].sort(key=lambda b: (int((b.get('set') or {}).get('index', 0)), int((re.search(r'\.v(\d+)$', b['id']) or [0, 1])[1])))   # (v2 before v10)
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
        # (art's Tripo frames reach 0.64 m each side, the kit case 0.5: every case 0.15 m further down its wing, so the first
        #  clears the wall at the wing's mouth)
        ux, uy = WING_DIR[PART_N[part]]
        lp_ = (p['pos'][0] + ux * CASE_SHIFT, p['pos'][1] + uy * CASE_SHIFT, p['pos'][2])
        pos, yaw = R.E(*lp_), p['yaw']
        plaque = f"RM_Plaque_{unicodedata.normalize('NFKD', part).encode('ascii', 'ignore').decode()}_{n}"   # (its chapter's title, lit)
        k_ = len(cases)
        case, wear = CASES[k_ % len(CASES)], WEARS[(k_ * 2) % len(WEARS)]   # (five designs, three wears, in turn: no neighbours alike)
        ref = R.piece(case, f'{part} {ROMAN[n]}: {title}', pos, yaw, comps=worn(case, wear), part_mr={f'{case}-1': {'material': plaque}})
        cases.append((lp_, yaw))
        vols = by_ch.get((PART_N[part], n), [])
        # THE CHAPTER'S OWN SHELVES (form x, art's plan: art/layouts/reaction-mass-volumes.json): its books sized so the chapter
        # fills its case, top row first, left to right; the shelf insert with that many rows stands in the hollow case, and each
        # volume's place is on its row's board at its x, spine to the aisle
        rows_of = {TABLE[b['id']]['shelves'] for b in vols if b['id'] in TABLE}
        if len(rows_of) != 1 or any(b['id'] not in TABLE for b in vols):
            raise SystemExit(f'{ROOM}: {part} {n}: art\'s volume table has {len([b for b in vols if b["id"] in TABLE])} of {len(vols)} volumes, inserts {sorted(rows_of)}')
        insert = rows_of.pop()
        R.piece(insert, f'{part} {ROMAN[n]} Shelves', pos, yaw)
        socks = kit_sockets.sockets(insert)
        for k, b in enumerate(vols):
            r = TABLE[b['id']]
            sk = socks[r['socket']]
            depth = -0.36 + 0.011 + (0.733 * r['height_m']) / 2          # (art: its middle so deep in the case, spine to the aisle)
            S.obj(f'{part} {ROMAN[n]} {k + 1}', (round(-r['x'], 4), sk['pos'][1], round(depth, 4)),
                  {'MMSlot': {'rule': f"shelf:{ROOM}/0/*/8.{40 + PART_N[part]}", 'run': f'{ROOM}.{PART_N[part]}',
                              'order': before[(PART_N[part], n)] + k,
                              'radius': round(sk['extras'].get('slot_pitch', 0.1) * 0.6, 3)}}, parent=ref, yaw=0)
            filled += 1
        # the cyan glow at its foot (the concepts: a dim cyan strip at each case's plinth)
        S.obj(f'{part} {ROMAN[n]} Foot Glow', S.at(pos, yaw, (0, 0.08, -0.45)),
              {'PointLight': {'on': 1, 'intensity': 0.35, 'col_r': 0.37, 'col_g': 0.83, 'col_b': 0.9, 'range': 1.2, 'flicker': 0,
                              'shadows': 0, 'bounce': 0.1}}, parent=R.root)
    print(f'  {ROOM}: {filled} volumes homed in their chapters\' cases')
    # the pedestal and its engraved note (it starts in place: an engraving is not part of the mess)
    li = next((j for j, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Lectern' and 'pedestal' in (p.get('note') or '')), None)
    if li is not None:
        p = R.L['pieces'][li]
        R.used.add(li)
        # (the author on v0.1.23: "Pedestal is backwards, should face the door": its reading side toward the alcove, and the
        #  note on the slope's middle, 1.03 m, not floating over its high edge at 1.12 -- "a random card floating above it")
        # (2026-12-22, fp-tests' pictures: the +180 is right. The reading slope and its olive panel are +Z in the glb, 1.05 m to
        #  0.94 m at 28.6 degrees, but the mesh import turns a model half round (its X and Z both flip): in the game the slope is
        #  the piece's -Z, toward the door at the +180. The note's place below is measured in the glb, so it is set with the glb's
        #  own turn, gyaw = the piece's + 180)
        lpos, lyaw = R.E(*p['pos']), (p['yaw'] + 180) % 360
        gyaw = (lyaw + 180) % 360
        # ITS OWN COLLIDERS, UNDER ITS SLOPE (art's COL_RM_Pedestal_Top is a box to the slope's high edge, 1.12 m, so the note
        # seated on the slope's middle stood inside it -- out of sight from everywhere): the plinth, the column, and the top's
        # slab to just under the slope's middle; the mess keeps off it as off any piece
        ped = R.piece(PEDESTAL, 'The Pedestal', lpos, lyaw, colliders=False)
        for nm_, y0, y1, hx, z0, z1 in (('Plinth', 0.0, 0.22, 0.68, -0.68, 0.68), ('Column', 0.22, 0.96, 0.40, -0.40, 0.40),
                                        ('Top', 0.96, 1.05, 0.48, -0.08, 0.38)):   # (the game's -Z is the slope)
            S.obj(f'Pedestal {nm_}', (0, (y0 + y1) / 2, (z0 + z1) / 2),
                  {'Collider': {'shape': 1, 'half_x': hx, 'half_y': (y1 - y0) / 2, 'half_z': (z1 - z0) / 2}}, parent=ped, yaw=0)
        # THE SLOPE, A SLAB UNDER ITS FACE (the note lies on it), and THE NOTE LAID FLAT ON ITS MIDDLE, face up the slope, its text
        # upright to one standing before it (the lead, 2026-12-21: "seat it flat on the slope ... in view from the door side and
        # hidden from behind"); the card is made standing, face to -Z, its origin its foot (rigid_item)
        tilt, mid, face = 28.6, (0.0, 0.993, 0.20), 0.005             # (its face's middle, measured on the mesh)
        n = (0.0, math.cos(math.radians(tilt)), math.sin(math.radians(tilt)))
        sl = tuple(m - k * 0.022 for m, k in zip(mid, n))
        S.obj('Pedestal Slope', (-sl[0], sl[1], -sl[2]),             # (in the piece's game frame: the glb's X and Z flipped)
              {'Collider': {'shape': 1, 'half_x': 0.40, 'half_y': 0.02, 'half_z': 0.14}}, parent=ped, rot=S.q_pitch(-tilt))
        R.avoid_proxies(PEDESTAL, lpos, lyaw)
        lay = S.q_mul(S.q_pitch(90 + tilt), S.q_roll(180))
        foot = S.q_rotate(lay, (0, S.CARD[1], 0))
        at_ = S.at(lpos, gyaw, tuple(m + k * face - f for m, k, f in zip(mid, n, foot)))
        rot = S.q_mul(S.q_yaw(gyaw), lay)
        S.obj(f'{ROOM}.pedestal', at_, {'MMSlot': {'rule': f'id:{NOTE}', 'radius': 0.2}}, parent=R.root, rot=rot)
        slots[f'{ROOM}.pedestal'] = (at_, lyaw)
        S.SEAT_ROT[NOTE], S.SEAT_HALF[NOTE] = rot, S.CARD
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
        fpos = R.E(*p['pos'])
        R.piece(FRAME, f'Portrait of {"Mímir" if who == "Mimir" else who}' if PORTRAITS[who] else 'Empty Frame (Fallen)',
                fpos, p['yaw'], comps=worn(FRAME, '_Worn'), part_mr={f'{FRAME}-1': canvas})
        # (the portrait is the aisle's focal point: a spot from art's SOCKET_Light, above and before the frame, aimed down at the
        #  canvas's middle. 12-22, the lead on #291's pictures: the amber point light washed the end walls pink; the author approved the
        #  cold look with warm accents only -- so warm white, its cone kept to the frame, the walls left cold)
        sock = kit_sockets.sockets(FRAME)['SOCKET_Light']['pos']
        aim = (0.0, 1.5, -0.05)                                   # the canvas's middle, in the frame's own frame
        dy, dz = aim[1] - sock[1], aim[2] - sock[2]
        tilt = math.degrees(math.atan2(dy, -dz))                  # its turn about X: q_pitch turns -Z to (0, sin, -cos)
        S.obj(f'{who} Portrait Light', S.at(fpos, p['yaw'], sock),
              {'SpotLight': {'on': 1, 'intensity': 2.6, 'col_r': 1.0, 'col_g': 0.93, 'col_b': 0.82, 'range': 4.2, 'flicker': 0,
                             'flicker_speed': 6, 'shadows': 0, 'bounce': 0.1, 'inner_angle': 26, 'outer_angle': 40}},
              parent=R.root, rot=S.q_mul(S.q_yaw(p['yaw']), S.q_pitch(tilt)))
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
            rib = 'SM_RM_WallRib_T'
            rpos = R.E(mx, my, 0.0)
            R.piece(rib, 'Buttress', rpos, yaw, comps=worn(rib, WEARS[ribs % 2]))
            for lamp in ('SOCKET_Lamp1', 'SOCKET_Lamp2'):   # (its warm sconces, art's #FFA64D: the two at 2.8 and 4.3 m)
                S.obj('Buttress Lamp', S.at(rpos, yaw, kit_sockets.sockets(rib)[lamp]['pos']),
                      {'PointLight': {'on': 1, 'intensity': 0.7, 'col_r': 1.0, 'col_g': 0.65, 'col_b': 0.3, 'range': 2.4, 'flicker': 0.03,
                                      'shadows': 0, 'bounce': 0.15}}, parent=R.root)
            ribs += 1
    for (x, y, _), yaw in wings:                     # down the wing's middle, from its portrait back toward the hub
        fx, fy = math.sin(math.radians(yaw)), -math.cos(math.radians(yaw))           # the way the portrait faces
        for d in (2.2, 5.2):
            R.piece('SM_RM_LightBar_4m' if d < 5 else 'SM_RM_LightBar', 'Light Bar', R.E(x + fx * d, y + fy * d, CEILING - 0.02), yaw + 90,
                    colliders=False, mr={'cast_shadows': 0})
    # THE RED RUNNERS (the concepts: worn red inlays down each side of the aisle): a 12 cm strip each side of each wing's walkway,
    # 1 cm proud of the deck, no collider (nothing trips on it). (12-22: at 1.05 m they lay under the wings' banks, and their
    # red-inlay map, sampled on a 12 cm strip, was mostly dark steel: none showed. Now at the walkway's edge, plain worn red.)
    for (x, y, _), yaw in wings:
        fx, fy = math.sin(math.radians(yaw)), -math.cos(math.radians(yaw))
        sx, sy = fy, -fx
        for side in (-1, 1):
            c = (x + fx * (L_WING / 2 + 0.05) + sx * side * RUNNER_OFF, y + fy * (L_WING / 2 + 0.05) + sy * side * RUNNER_OFF, 0.01)
            S.obj('Floor Runner', R.E(*c), {'MeshRenderer': {'mesh': 'SM_Floor_Stone_2m', 'material': 'RM_Runner', 'scale_x': 0.06,
                                                              'scale_y': 0.1, 'scale_z': L_WING / 2, 'cast_shadows': 0}},
                  parent=R.root, yaw=yaw)
    if li is not None:
        px, py, _ = R.L['pieces'][li]['pos']
        R.piece('SM_RM_RingLight', 'Ring of Light', R.E(px, py, CEILING - 0.02), 0, colliders=False, mr={'cast_shadows': 0})   # (2 cm under: not in the ceiling's plane)
    print(f'  {ROOM}: {len(cases)} cases, {ribs} buttresses, {len(wings)} portraits, {2 * len(wings)} light bars')
    way_out(S, R)
    # THE FLOOR AS DRAWN (tools/rm_floor.py): every volume where its table lays it, heaps, banks and strewn; no scatter, no heap()
    R.floor_table = json.load(open(os.path.join(ROOT, 'art', 'layouts', 'reaction-mass-floor.json'), encoding='utf-8'))['volumes']
    R.fill_lamps_unshadowed = True                     # (its strips and ring light the walls evenly: their shadows broke them into blocks)
    R.own_light_colours = True                         # (its lamps in the layout's cold colours, not the house's amber)
    R.lights({})
    R.restyle = RESTYLE
    R.portals({f'{ROOM}.entrance': 'The Door to the Vestibule (Reaction Mass)'})
    R.build_rest()


def way_out(S, R):
    """The door back to the Vestibule, and the lit sign over it, both read from across the hub (the author on v0.1.23: "the door
    back to the other room is missing visually")."""
    for q in R.L['pieces']:
        if q['mesh'] != 'SM_Wall_Portal_P1_4m':
            continue
        x, y, _ = q['pos']                                       # the wall's middle, in its thickness
        a = math.radians(q['yaw'])
        fx, fy, rx, ry = math.sin(a), -math.cos(a), math.cos(a), math.sin(a)      # into the room; along the wall
        # two of art's worn doors, 1.19 x 2.39 m from their hinge edge, drawn up to the opening's 1.2 x 3.4: 17 cm out, over the
        # wall's own flat panels (13 cm) and back from the surround's face (27 cm). The second is turned about, so they meet
        for hinge, turn in ((-1.2, 0), (1.2, 180)):
            S.obj('Way Out Leaf', R.E(x + rx * hinge + fx * 0.18, y + ry * hinge + fy * 0.18, 0.0),
                  {'MeshRenderer': {'mesh': 'SM_RM_Door_D1_T', 'scale_x': 1.005, 'scale_y': 3.4 / 2.39, 'cast_shadows': 0}},
                  parent=R.root, yaw=q['yaw'] + turn)
            # (and a dark slab behind each, its face 15 cm out: the leaves' worn outline let the wall's pale panel show round them)
            S.obj('Way Out Backing', R.E(x + rx * hinge + fx * 0.11, y + ry * hinge + fy * 0.11, 0.0),
                  {'MeshRenderer': {'mesh': 'SM_PortalDoor_Leaf_L-1', 'material': 'RM_Gunmetal', 'scale_x': 1.008, 'cast_shadows': 0}},
                  parent=R.root, yaw=q['yaw'] + turn)
        # the sign: the case's plaque part (its middle 2.31 m up and 0.406 m out from its origin) at 2.5 times its size, on the
        # lintel's face. The lintel stands 31 cm out and its keystone 39: the sign sat 16 cm out, inside it, and never showed
        s, up, out = 2.5, 3.7, 0.45
        S.obj('Sign: The Way Out', R.E(x + fx * (out - s * 0.406), y + fy * (out - s * 0.406), up - s * 2.31),
              {'MeshRenderer': {'mesh': 'SM_RM_Bookcase-3', 'material': 'RM_Sign_Vestibule', 'scale_x': s, 'scale_y': s, 'scale_z': s,
                                'cast_shadows': 0}}, parent=R.root, yaw=q['yaw'])
    # A SOFT LAMP UNDER THE SIGN, washing down the leaves (the lead on #290's pictures: from the hub the leaves read nearly black;
    # their red band and worn steel should show): warm, wide, no shadows, 0.9 m out from the leaves and 3.2 m up
    S.obj('Way Out Lamp', R.E(x + fx * 0.9, y + fy * 0.9, 3.2),
          {'PointLight': {'on': 1, 'intensity': 0.9, 'col_r': 1.0, 'col_g': 0.82, 'col_b': 0.62, 'range': 4.2, 'flicker': 0.0,
                          'shadows': 0, 'bounce': 0.15}}, parent=R.root)


def FLOORS(rooms):
    """The mess's floor: the hub's middle, clear of the wings' cases (the wings are hallways)."""
    R = rooms[ROOM]
    return {ROOM: (R.ox - 5.0, -6.5, R.ox + 5.0, -1.0)}
