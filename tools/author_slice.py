#!/usr/bin/env python3
"""Author THE VERTICAL SLICE (PLAN §8 M4) through the dev server's op protocol (POST /api/author):
rooms 1-3 of writing/rooms.md built from ART'S BLOCK-OUTS (art/layouts/<room>.json: the big-room kit
at writing's scale, GDD §4.1 ruled 2026-11-26), each a separate, distant place in the one scene —
an engine REGION, dormant while no body is in it — joined by PORTAL doors from writing's door graph
(writing/rooms.md, imported as doors.json). Game core adds what the game plays: home slots on the
block-out's bookcases (their strata), the puzzle props' components (the register case, the lectern
and its wheels, the press and its niche ...), the named lamps (by the block-out lights' notes), the
books as rigid bodies (covers from project/assets/cover_variants.json), the room's music and tone and,
when the engine has it, its reverb. A repeatable recipe: it never writes a scene file itself.

  python tools/author_slice.py [--server URL] [--token-file F] [--dry-run]
  python tools/author_slice.py --offline [--ops-file F] [--dry-run]

--deal ROOM deals that room's floor afresh; else every loose thing stays where the last build had it (tools/floor_places.py).
--offline needs no dev server: it applies the same ops with the engine's headless session (bliss/tools/scene_api.js,
bliss/docs/agent-api.md) and the web build's engine, which must be built from these sources.
                               [--writing build/native/generated/writing_data]

PLACEMENT (art-scale-portals.md / game-core-scale-reply.md in the notes folder): room n of the index
at engine x = 250 (n - 1); a block-out point (x, y, z) in Blender metres is engine (ox - x, z, y), the
same yaw about +Y. Every piece of a room is a child of its root (the Region), which stays at the
world origin: children carry world coordinates.

Object names the data uses (project/data/rooms/slice.json) are made here: keep them in step.
"""
import argparse
import json
import math
import os
import random
import re
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import floor_places  # noqa: E402
from hud_ops import hud_ops  # noqa: E402
import kit_layout  # noqa: E402
import kit_sockets  # noqa: E402
import rooms_act1  # noqa: E402
import rooms_act2  # noqa: E402
import rooms_act3  # noqa: E402
import rooms_act3b  # noqa: E402
import rooms_act4  # noqa: E402
import rooms_act5  # noqa: E402
import relayout_apply  # noqa: E402  (the room re-layout: themed cases and dressing, tools/relayout_recipe.json)
import rooms_bedroom  # noqa: E402
import rooms_reaction_mass  # noqa: E402  (room 33: one novel, still being written)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROJECT = 'ManuscriptMastery'
SCENE = 'slice'
# rooms 1-16 of writing's index: room n at engine x = 250 (n - 1)
ROOM_ORDER = ('vestibule', 'reading-room', 'bindery', 'long-stair', 'map-gallery', 'chandlery', 'scriptorium', 'chronicle-stacks',
              'orrery', 'still-room', 'cipher-cabinet', 'dream-gallery', 'memory-theatre', 'counting-house', 'hearth-hall', 'lens-room',
              'automaton-workshop', 'chapel-of-rites', 'music-room', 'little-theatre', 'catalogue-hall', 'keepers-quarters',
              'cellar-archive', 'tablet-vault', 'ash-stack', 'lead-stack', 'loop-stack',
              'returns', 'lodestone-stack', 'flett-shelves', 'own-timeline-wing',
              'keepers-bedroom', 'reaction-mass')
SLICE_ROOMS = ROOM_ORDER
ROOM_X = {rid: 250.0 * i for i, rid in enumerate(ROOM_ORDER)}
ROOM_X['keepers-bedroom'] = rooms_bedroom.X           # the keeper's own room: after writing's 31 (GDD §4.15)
ROOM_X['reaction-mass'] = rooms_reaction_mass.X     # room 33, after the bedroom (appended last: older saves keep their order)
TITLES = {'vestibule': 'Vestibule', 'reading-room': 'Reading Room', 'bindery': 'Bindery', 'long-stair': 'Long Stair',
          'map-gallery': 'Map Gallery', 'chandlery': 'Chandlery', 'scriptorium': 'Scriptorium', 'chronicle-stacks': 'Chronicle Stacks',
          'orrery': 'Orrery', 'still-room': 'Still Room', 'cipher-cabinet': 'Cipher Cabinet', 'dream-gallery': 'Dream Gallery',
          'memory-theatre': 'Memory Theatre', 'counting-house': 'Counting House', 'hearth-hall': 'Hearth Hall', 'lens-room': 'Lens Room',
          'automaton-workshop': 'Automaton Workshop', 'chapel-of-rites': 'Chapel of Rites', 'music-room': 'Music Room',
          'little-theatre': 'Little Theatre', 'catalogue-hall': 'Catalogue Hall', 'keepers-quarters': "Keepers' Study",
          'cellar-archive': 'Cellar Archive', 'tablet-vault': 'Tablet Vault', 'ash-stack': 'Ash Stack', 'lead-stack': 'Lead Stack',
          'loop-stack': 'Loop Stack', 'returns': 'The Returns', 'lodestone-stack': 'Lodestone Stack', 'flett-shelves': "Flett's Shelves",
          'own-timeline-wing': "Your Timeline's Wing", 'keepers-bedroom': rooms_bedroom.TITLE,
          'reaction-mass': rooms_reaction_mass.TITLE}
LAYOUTS = {}
HAS_MOOD = False
CLEAR_SPOTS = []      # (x, clear radius, z): doors 1.5 m, uses and reveals 1.2 m, puzzle cases 1.5 m (art's review, 2026-12-02)
# LIGHTING'S REVIEW OF 074f9aef (2026-11-30, shared notes lighting-review/settings-074f9aef.json): a room's own lamps
ROOM_LAMP_INTENSITY = {'dream-gallery': 1.8, 'little-theatre': 3.5}
# every room's mood: the house default (an umber floor that never goes black), the four Closed Stacks their own
HOUSE_MOOD = {'on': 1, 'grade_r': 1, 'grade_g': 1, 'grade_b': 1, 'ambient': 1, 'floor_r': 0.15, 'floor_g': 0.11, 'floor_b': 0.075,
              'exposure': 1}
ROOM_MOODS = {
    # (lighting's review of 6e58f8f8: the Reading Room "very dim at 06:17" -- dawn p50 32 -> 44, noon 50, night 44-64)
    'reading-room': {'exposure': 1.35},
    # (design ruling, 2026-12-02, lighting's suggestion: kept nocturnal -- with the keys and moods they read near daylight at night)
    'dream-gallery': {'exposure': 0.8},
    'cellar-archive': {'exposure': 0.8},
    'ash-stack': {'grade_r': 1.5, 'grade_g': 0.65, 'grade_b': 0.38, 'ambient': 1, 'floor_r': 0.26, 'floor_g': 0.09, 'floor_b': 0.03,
                  'exposure': 1.1, 'fog_r': 0.3, 'fog_g': 0.09, 'fog_b': 0.03, 'fog_density': 0.015},
    'lead-stack': {'grade_r': 0.75, 'grade_g': 0.82, 'grade_b': 0.95, 'ambient': 1.6, 'floor_r': 0.12, 'floor_g': 0.128, 'floor_b': 0.145,
                   'exposure': 1.1, 'fog_r': 0.15, 'fog_g': 0.155, 'fog_b': 0.165, 'fog_density': 0.012},
    'loop-stack': {'grade_r': 1.35, 'grade_g': 1.08, 'grade_b': 0.6, 'ambient': 1, 'floor_r': 0.23, 'floor_g': 0.165, 'floor_b': 0.06,
                   'exposure': 1.15},
    'lodestone-stack': {'grade_r': 1, 'grade_g': 0.6, 'grade_b': 1.45, 'ambient': 1, 'floor_r': 0.13, 'floor_g': 0.055, 'floor_b': 0.19,
                        'exposure': 1.1, 'fog_r': 0.08, 'fog_g': 0.035, 'fog_b': 0.12, 'fog_density': 0.012},
    # (on 282's pictures, 2026-12-21: "the whole room reads warm tan", the concepts are cold grey and off-white with
    #  amber only in the lamps): Reaction Mass cooled, a touch darker, its floor's bounce grey-blue
    'reaction-mass': {'grade_r': 0.8, 'grade_g': 0.9, 'grade_b': 1.08, 'ambient': 1.15, 'floor_r': 0.085, 'floor_g': 0.095, 'floor_b': 0.115,
                      'exposure': 0.92, 'fog_r': 0.06, 'fog_g': 0.07, 'fog_b': 0.085, 'fog_density': 0.008}}
DOORS = {}
# art's document sheets' sizes (art/textures/props/documents.json: id -> size_m [w, h, t])
try:
    DOC_SIZES = {k: v['size_m'] for k, v in json.load(open(os.path.join(ROOT, 'art', 'textures', 'props', 'documents.json'),
                                                           encoding='utf-8'))['documents'].items()}
except (OSError, KeyError, ValueError):
    DOC_SIZES = {}
REVERB = {}
REVERB_ZONES = {}
CUES = {}
HAS_REGIONS = False
HAS_REVERB = False

ops = []
KIT = {}
COVERS = {}
# ONE PUZZLE'S BOOK ON ONE SHELF (the director, 2026-12-16; #188): the works a condition asks to have shelved (`"shelved": <work>` in the
# rooms' data). Where such a work's volumes would break over a row's end, that row's gaps close up (4 mm down to 2 mm) so they stand together
PUZZLE_SETS = set()
BINDINGS = {}         # volume id -> its binding (art/books/BINDINGS.md: project/assets/binding_variants.json)
DISPLAY = {}          # volume id -> the painted front board of a display work (binding_variants.json `display`, option B)
FORMATS = {}          # binding format -> {height_m, width_m}
LOOPS = {}
CARCASS = {}          # bookcase mesh -> (centre, half): the box round its kit collision proxies
KIT_BAYS = ('SM_Bookcase_Standard', 'SM_Bookcase_Oversize')   # the plain kit bays (run_ends())
HAS_FX = True
HAS_RICH = True
HAS_FONTS = False    # the engine's UiText has "font" (engine branch mm/project-fonts)


# ---------------------------------------------------------------- helpers
def op(o):
    ops.append(o)
    return o


def q_yaw(deg):
    a = math.radians(deg) / 2
    return [0, round(math.sin(a), 6), 0, round(math.cos(a), 6)]


def q_pitch(deg):
    a = math.radians(deg) / 2
    return [round(math.sin(a), 6), 0, 0, round(math.cos(a), 6)]


def q_roll(deg):
    a = math.radians(deg) / 2
    return [0, 0, round(math.sin(a), 6), round(math.cos(a), 6)]


MESS_ROT = {}         # item id -> its mess pose (a quaternion): a strewn book lying flat, piled or leaning (rigid_item)
MESS_FLOOR = {}       # item id -> the floor height its heap or fan was laid on (unoverlap's NOTHING HANGING)
SEAT_ROT = {}         # item id -> its slot's world rotation, for a book authored in a slot on a TURNED case (the toppled
BOOK_PARTS = {}       # item id -> [(local position, MeshRenderer)]: more meshes on a bound volume, set by its room
HIDDEN_PARTS = set()  # kit part names not drawn on items (Reaction Mass: art's separate spine plate, its labels on the spine)
SEAT_HALF = {}        # item id -> its body's half sizes, for a document a room seats by hand (Reaction Mass's note on its slope)
                      # case's: seated upright, it lay 78 deg across its row until its room woke and the slot set it straight)


def q_mul(a, b):
    """Hamilton product a * b of (x, y, z, w) quaternions: b's turn in a's frame."""
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return [round(aw * bx + ax * bw + ay * bz - az * by, 6), round(aw * by - ax * bz + ay * bw + az * bx, 6),
            round(aw * bz + ax * by - ay * bx + az * bw, 6), round(aw * bw - ax * bx - ay * by - az * bz, 6)]


def rot_y(deg, p):
    """A local point turned by a yaw (the engine's: x' = x cos + z sin, z' = -x sin + z cos)."""
    t = math.radians(deg)
    x, y, z = p
    return (x * math.cos(t) + z * math.sin(t), y, -x * math.sin(t) + z * math.cos(t))


def at(base, yaw, local):
    l = rot_y(yaw, local)
    return (base[0] + l[0], base[1] + l[1], base[2] + l[2])


def R(v):
    return [round(float(c), 4) for c in v]


_refs = [0]


def newref(name):
    _refs[0] += 1
    return '$' + ''.join(ch if ch.isalnum() else '_' for ch in name).lower()[:40] + f'_{_refs[0]}'


# PORTAL DOOR CLASSES (design ruling, 2026-11-26: oak, hidden bookcase, iron vault, CURTAIN, TRAPDOOR; art makes the
# meshes, audio the sounds): the game's proposal per door until art's layouts or writing's door graph say
# (a layout portal's "class" wins). Trapdoors for the storeys of a room and rooms within rooms (in-room
# portals: a loft ladder, a stair flight), curtains for the Dream Gallery and the Memory Theatre, iron for
# the vaults and the Closed Stacks, hidden for the doors that are a bookcase or a panel.
DOOR_CLASS = {'dream-memory': 'curtain', 'longstair-dream': ('oak', 'curtain'), 'scriptorium-cipher': 'hidden',
              'cellar-tablets': 'iron', 'cellar-ash': 'iron', 'cellar-lead': 'iron', 'cellar-loop': 'iron',
              'tablets-lodestone': 'iron', 'quarters-flett': 'hidden', 'vestibule-returns': 'hidden'}
# STRATUM COLOUR (ruled): only a door into a SINGLE-STRATUM wing is coloured (and stings) — the Closed Stacks, IV
SINGLE_STRATUM = {'ash-stack': 4, 'lead-stack': 4, 'loop-stack': 4, 'lodestone-stack': 4}


def door_style(door, end):
    """An MMDoor end's audio_class and stratum (the destination's, for a single-stratum wing only)."""
    if '.' in door:                                   # a portal within a room: a ladder, a flight, a hatch
        return {'audio_class': 'trapdoor'}
    c = DOOR_CLASS.get(door, 'oak')
    if isinstance(c, tuple):
        c = c[end]
    out = {'audio_class': c}
    g = DOORS.get(door)
    if g:
        dest = g['b' if end == 0 else 'a']['room']
        if dest in SINGLE_STRATUM:
            out['stratum'] = SINGLE_STRATUM[dest]
    return out


# EVERY PLACE ON A ROOM'S ROOT, BY PARENT (a slot's catch: an item authored inside its radius starts in it, src slot_start):
# the floor's mess keeps out of the low ones, or a strewn volume takes the place (the Catalogue Hall's case sockets, 0.9 m)
SLOT_ZONES = {}


def rest_of(ref, mesh, mr=None):
    """The other parts of a kit piece whose first part is drawn by the object `ref`: without them only that part is seen (a
    jar's lid, a drawer's knob)."""
    for i, part in enumerate(KIT[mesh]['parts'][1:], 1):
        obj(f'~{i}', (0, 0, 0), {'MeshRenderer': dict({'mesh': part}, **(mr or {}))}, parent=ref)


KIND_OF = {}                                         # a writing id's kind ('book', 'document'), filled once the books are read


def obj(name, pos, comps=None, parent=None, ref=None, rot=None, yaw=None, active=None):
    # (SHELF IDS: a run of named places holding BOOKS is a shelf row like any other -- Mark Shelf, its glow and outline, the
    #  bookcase-wide upgrade, reading along -- puzzle or not (the director, 2026-12-24: the Register Case, Wen's threads). Only a run
    #  whose places hold things that are not books (tablets, cords, offerings) is a puzzle fixture's row, row_puzzle 1, passed by)
    if comps and 'MMSlot' in comps:
        s = comps['MMSlot']
        rule = str(s.get('rule', ''))
        if rule.startswith('id:') and s.get('run'):
            s['row_puzzle'] = 0 if KIND_OF.get(rule[3:]) == 'book' else 1
    if comps and 'MMSlot' in comps and parent:
        SLOT_ZONES.setdefault(parent, []).append((tuple(pos), float(comps['MMSlot'].get('radius', 0.12))))
    if comps and 'MMDoor' in comps:                   # (its spot kept clear of the mess: scatter, 1.5 m)
        CLEAR_SPOTS.append((float(pos[0]), 1.5, float(pos[2])))
    elif comps and ('MMUse' in comps or 'MMReveal' in comps):   # a station, a dial, a lock, a chest: seen and reached (1.2 m)
        CLEAR_SPOTS.append((float(pos[0]), 1.2, float(pos[2])))
    if comps and 'MMDoor' in comps:                   # its class and stratum (what the door's own spec says wins)
        comps = dict(comps, MMDoor=dict(door_style(comps['MMDoor']['door'], 1 if comps['MMDoor'].get('end') else 0), **comps['MMDoor']))
    o = {'op': 'object.create', 'name': name, 'pos': R(pos)}
    if comps:
        o['components'] = comps
    if parent:
        o['parent'] = parent
    if ref:
        o['as'] = ref
    if yaw:
        o['rot'] = q_yaw(yaw)
    elif rot:
        o['rot'] = list(rot)
    if active is not None:
        o['active'] = active
    return op(o)



ATMO_KEYS = [
    ('Night', 0, -1, {'sun_r': 0.5, 'sun_g': 0.6, 'sun_b': 0.9, 'sun_intensity': 0.06, 'sun_elevation': 35, 'sun_azimuth': 10, 'sky_r': 0.02, 'sky_g': 0.025, 'sky_b': 0.05, 'ambient_r': 0.18, 'ambient_g': 0.2, 'ambient_b': 0.35, 'ambient': 0.22, 'fog_r': 0.03, 'fog_g': 0.03, 'fog_b': 0.05, 'exposure': 1.4, 'shafts': 0}),
    ('Dawn', 6, -1, {'sun_r': 1, 'sun_g': 0.72, 'sun_b': 0.52, 'sun_intensity': 0.6, 'sun_elevation': 9, 'sun_azimuth': -70, 'sky_r': 0.35, 'sky_g': 0.3, 'sky_b': 0.36, 'ambient_r': 0.45, 'ambient_g': 0.42, 'ambient_b': 0.5, 'ambient': 0.32, 'fog_r': 0.35, 'fog_g': 0.3, 'fog_b': 0.32, 'exposure': 1.2, 'shafts': 0.6}),
    ('Noon', 12, -1, {'sun_r': 1, 'sun_g': 0.96, 'sun_b': 0.9, 'sun_intensity': 1.3, 'sun_elevation': 50, 'sun_azimuth': 0, 'sky_r': 0.55, 'sky_g': 0.6, 'sky_b': 0.65, 'ambient_r': 0.55, 'ambient_g': 0.58, 'ambient_b': 0.62, 'ambient': 0.45, 'fog_r': 0.5, 'fog_g': 0.5, 'fog_b': 0.52, 'exposure': 1, 'shafts': 0.25}),
    ('Dusk', 18, -1, {'sun_r': 1, 'sun_g': 0.6, 'sun_b': 0.34, 'sun_intensity': 0.9, 'sun_elevation': 7, 'sun_azimuth': 75, 'sky_r': 0.45, 'sky_g': 0.3, 'sky_b': 0.24, 'ambient_r': 0.5, 'ambient_g': 0.38, 'ambient_b': 0.32, 'ambient': 0.3, 'fog_r': 0.4, 'fog_g': 0.28, 'fog_b': 0.22, 'exposure': 1.2, 'shafts': 1.4}),
    ('Winter Noon', 12, 0, {'sun_r': 0.92, 'sun_g': 0.96, 'sun_b': 1, 'sun_intensity': 1.6, 'sun_elevation': 28, 'sun_azimuth': 0, 'sky_r': 0.72, 'sky_g': 0.77, 'sky_b': 0.82, 'ambient_r': 0.6, 'ambient_g': 0.66, 'ambient_b': 0.78, 'ambient': 0.55, 'fog_r': 0.65, 'fog_g': 0.7, 'fog_b': 0.76, 'exposure': 1, 'shafts': 0.2}),
    ('Summer Noon', 12, 2, {'sun_r': 1, 'sun_g': 0.92, 'sun_b': 0.7, 'sun_intensity': 1.3, 'sun_elevation': 62, 'sun_azimuth': 0, 'sky_r': 0.76, 'sky_g': 0.68, 'sky_b': 0.5, 'ambient_r': 0.66, 'ambient_g': 0.6, 'ambient_b': 0.45, 'ambient': 0.5, 'fog_r': 0.6, 'fog_g': 0.55, 'fog_b': 0.42, 'exposure': 1, 'shafts': 0.3}),
    ('Autumn Noon', 12, 3, {'sun_r': 0.95, 'sun_g': 0.72, 'sun_b': 0.45, 'sun_intensity': 1.1, 'sun_elevation': 38, 'sun_azimuth': 0, 'sky_r': 0.55, 'sky_g': 0.4, 'sky_b': 0.28, 'ambient_r': 0.55, 'ambient_g': 0.42, 'ambient_b': 0.3, 'ambient': 0.42, 'fog_r': 0.45, 'fog_g': 0.34, 'fog_b': 0.24, 'exposure': 1.05, 'shafts': 0.35}),
    ('Autumn Dusk', 18, 3, {'sun_r': 0.85, 'sun_g': 0.5, 'sun_b': 0.25, 'sun_intensity': 0.8, 'sun_elevation': 6, 'sun_azimuth': 72, 'sky_r': 0.4, 'sky_g': 0.24, 'sky_b': 0.14, 'ambient_r': 0.45, 'ambient_g': 0.3, 'ambient_b': 0.2, 'ambient': 0.28, 'fog_r': 0.36, 'fog_g': 0.22, 'fog_b': 0.12, 'exposure': 1.2, 'shafts': 1.6}),
]


# ---------------------------------------------------------------- rooms from art's block-outs
class Room:
    """A room built from art's block-out (art/layouts/<room>.json): Blender metres, origin at the main
    floor's centre, north +Y; in the engine (ox - x, z, y), the same yaw about +Y. Its root carries the
    engine REGION (dormant while no body is in it) and stays at the world origin: children carry world
    coordinates."""
    def __init__(self, room_id, title, layout):
        self.id = room_id
        self.title = title
        self.ox = ROOM_X[room_id]
        self.L = layout
        self.root = newref(title)
        self.avoid = []
        self.used = set()                   # layout piece indices the game has replaced
        self.free_cases = []                # (mesh, engine pos, yaw) of free-capacity cases: merged into runs
        xs = [self.ox - p['pos'][0] for p in layout['pieces']]
        zs = [p['pos'][1] for p in layout['pieces']]
        ys = [p['pos'][2] for p in layout['pieces']]
        self.box = ((min(xs) - 1.5, max(xs) + 1.5), (min(ys) - 0.5, max(max(ys), layout['size_m'][2]) + 1.0),
                    (min(zs) - 1.5, max(zs) + 1.5))
        (x0, x1), (y0, y1), (z0, z1) = self.box
        self.centre = ((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2)
        self.half = ((x1 - x0) / 2, (y1 - y0) / 2, (z1 - z0) / 2)
        # THE ROOM IS ONE OBJECT (the director, 2026-12-20: "We should make them one object, it's easier for a human to navigate the
        # scene in editor when there aren't arbitrary things floating around not in their respective heirarchies"): its MMRoom on
        # this group, its box's middle authored (the group stands at the world origin); no "Room: <title>" marker beside it
        comps = {'MMRoom': {'room_id': room_id, 'half_x': round(self.half[0], 3), 'half_y': round(self.half[1], 3),
                            'half_z': round(self.half[2], 3), 'mess': 1, 'centred': 1,
                            'centre_x': round(self.centre[0], 3), 'centre_y': round(self.centre[1], 3), 'centre_z': round(self.centre[2], 3)}}
        if HAS_REGIONS:
            comps['Region'] = {'control': 0}         # its occupancy box: region.fit once the room is built (build())
        if HAS_REVERB:
            rv = REVERB.get(room_id)
            if rv:
                comps['AudioReverb'] = rv
        obj(title, (0, 0, 0), comps, ref=self.root)

    def E(self, bx, by, bz=0.0):
        """Blender (x, y, z) in this room's frame -> engine world."""
        return (self.ox - bx, bz, by)

    def piece(self, mesh, name, pos, yaw=0, colliders=True, comps=None, mr=None, parent=None, ref=None, active=None, part_mr=None):
        """A kit piece at an ENGINE position: its main part named, its other parts as children, its
        collision proxies (collider.from_mesh) as children."""
        k = KIT.get(mesh)
        if not k:
            raise SystemExit(f'{mesh}: not imported (run tools/import_kit.py)')
        ref = ref or newref(name)
        c = {'MeshRenderer': dict({'mesh': k['parts'][0]}, **(mr or {}))}
        if comps:
            c.update(comps)
        obj(name, pos, c, parent=parent or self.root, ref=ref, yaw=yaw, active=active)
        # (a case shown only later, the Long Stair's upright case: none, its ends would stand from the start, inside the
        #  landing-2 bay it is set beside; GitHub's EVERY HOME SLOT REACHABLE, 23 of that bay's places boxed in)
        later = ((comps or {}).get('MMReveal') or {}).get('shown_at_start') == 0
        if mesh in KIT_BAYS and parent is None and not later:
            self.__dict__.setdefault('kit_bays', []).append((mesh, pos, yaw))   # (run_ends(): each run's two ends)
        for i, part in enumerate(k['parts'][1:], 1):
            obj(f'~{i}', (0, 0, 0), {'MeshRenderer': dict({'mesh': part}, **dict(mr or {}, **((part_mr or {}).get(part, {}))))},
                parent=ref)   # a part: one shared name
        if colliders == 'box' and mesh in CARCASS:
            # a bookcase nobody shelves into (free capacity): no proxy per board; its carcass joins the
            # room's runs of free cases, one box a run (merge_free_cases): the collider budget
            self.free_cases.append((mesh, pos, yaw))
            if parent is None and pos[1] < 0.5 and mesh not in relayout_apply.ROLES:
                # A THEMED FREE CASE (the re-layout: up to 2.1 m wide, 1 m deep): the mess keeps out of its carcass
                (cx, _, cz), (hx, _, hz) = CARCASS[mesh]
                cs = [at(pos, yaw, (cx + u * hx, 0, cz + w * hz)) for u in (-1, 1) for w in (-1, 1)]
                self.avoid.append((min(c[0] for c in cs) - 0.12, min(c[2] for c in cs) - 0.12,
                                   max(c[0] for c in cs) + 0.12, max(c[2] for c in cs) + 0.12))
        elif colliders and k['colliders'] and mesh in STAIR_TREADS:
            stair_colliders(mesh, ref)
            if parent is None and pos[1] < 0.5:
                self.avoid_proxies(mesh, pos, yaw)
        elif colliders and k['colliders'] and mesh in SPIRAL_STOREY:
            spiral_colliders(mesh, ref)
            if parent is None and pos[1] < 0.5:
                self.avoid_proxies(mesh, pos, yaw)
        elif colliders and k['colliders']:
            op({'op': 'collider.from_mesh', 'id': ref})
            if parent is None and pos[1] < 0.5:
                self.avoid_proxies(mesh, pos, yaw)
        return ref

    def avoid_proxies(self, mesh, pos, yaw):
        """THE MESS KEEPS OUT OF EVERY STATIC (physics, 2026-11-28: 57 strewn books lay inside a stair ramp, a post, a table
        leg, a wall, the scribes' desk): each collision proxy of a floor-level piece that comes within 35 cm of the floor
        adds its footprint (its box turned by the piece's yaw, 12 cm wider) to the room's avoid list"""
        for c in COLLIDER_PROXIES(mesh):
            if 'half' in c:
                hx, hy, hz = c['half']
            else:                                          # a capsule (along its local Y) or a sphere: its bounding box
                r = float(c.get('radius', 0))
                hx, hy, hz = r, float(c.get('half_segment', 0)) + r, r
            px, py, pz = c.get('pos', (0, 0, 0))
            qx, qy, qz, qw = c.get('rot', (0, 0, 0, 1))
            xs, ys, zs = [], [], []
            for sx in (-1, 1):
                for sy in (-1, 1):
                    for sz in (-1, 1):
                        vx, vy, vz = sx * hx, sy * hy, sz * hz
                        # the proxy's own rotation (a unit quaternion), then its place in the piece
                        tx, ty, tz = 2 * (qy * vz - qz * vy), 2 * (qz * vx - qx * vz), 2 * (qx * vy - qy * vx)
                        rx = vx + qw * tx + (qy * tz - qz * ty)
                        ry = vy + qw * ty + (qz * tx - qx * tz)
                        rz = vz + qw * tz + (qx * ty - qy * tx)
                        wx, wz = rot2(px + rx, pz + rz, yaw)
                        xs.append(pos[0] + wx); zs.append(pos[2] + wz); ys.append(pos[1] + py + ry)
            if min(ys) > pos[1] + 0.35:
                continue                                   # well above the floor (a table top, a cornice): books lie under it
            m = 0.12
            self.avoid.append((min(xs) - m, min(zs) - m, max(xs) + m, max(zs) + m))

    def find(self, mesh, n=0):
        """The n-th layout piece of this mesh: (index, engine pos, yaw)."""
        # never art's set dressing (note "dressing (auto)"): a puzzle's piece is the room's own, whatever the order
        hits = [(i, p) for i, p in enumerate(self.L['pieces']) if p['mesh'] == mesh and 'dressing' not in (p.get('note') or '')]
        if n >= len(hits):
            raise SystemExit(f'{self.id}: the block-out has no {mesh} #{n}')
        i, p = hits[n]
        return i, self.E(*p['pos']), p['yaw']

    def special(self, mesh, name, n=0, comps=None, colliders=True):
        """A layout piece the game names and gives components (the register case, the press ...)."""
        i, pos, yaw = self.find(mesh, n)
        self.used.add(i)
        return self.piece(mesh, name, pos, yaw, comps=comps, colliders=colliders), pos, yaw

    def run_ends(self):
        """THE KIT BOOKCASES' RUN ENDS (2026-12-23, the house remodel: the carved design's columns stand beyond its 1 m bay,
        on their own pieces): a plain bay with no bay beside it, 1 m along its own x, gets the end piece on that side (_EndL on
        its +x, _EndR on its -x, at the bay's own place), the run's first and last; a toppled, a parented or a later-shown case gets none."""
        bays = getattr(self, 'kit_bays', [])
        for mesh, pos, yaw in bays:
            for side, dx in (('L', 1.0), ('R', -1.0)):
                there = at(pos, yaw, (dx, 0, 0))
                if any(abs((y2 - yaw + 180) % 360 - 180) < 1 and abs(p2[1] - pos[1]) < 0.05 and
                       math.hypot(p2[0] - there[0], p2[2] - there[2]) < 0.1 for _, p2, y2 in bays):
                    continue
                self.piece(f'{mesh}_End{side}', f'{self.title} Bookcase End', pos, yaw)

    def merge_colliders(self, ground):
        """THE COLLIDER BUDGET (the engine's cap; the advanced model's solver heap): the ground floor's
        tiles stand on ONE box (the floor under them is flat and walked, holes are not on the ground), and
        each straight run of free-capacity cases (side by side, one carcass deep) is ONE box."""
        for n, (x0, x1, z0, z1) in enumerate(ground_boxes(ground, getattr(self, 'below_floor', ()))):
            obj(f'{self.title} Ground' + (f' {n + 1}' if n else ''), ((x0 + x1) / 2, -0.1, (z0 + z1) / 2),
                {'Collider': {'shape': 1, 'half_x': round((x1 - x0) / 2, 3), 'half_y': 0.1, 'half_z': round((z1 - z0) / 2, 3)}},
                parent=self.root)
        runs = {}
        for mesh, pos, yaw in self.free_cases:
            t = math.radians(yaw)
            ax, dp = (math.cos(t), -math.sin(t)), (math.sin(t), math.cos(t))      # the case's local X and Z in the world
            # (THEMED CASES, the re-layout: designs of one depth and height side by side, each its own width, are one run)
            (cx, cy, cz), (hx, hy, hz) = CARCASS[mesh]
            key = (round(cy, 2), round(hy, 2), round(cz, 2), round(hz, 2), round(yaw % 360, 1), round(pos[1], 2),
                   round(pos[0] * dp[0] + pos[2] * dp[1], 2))
            u = pos[0] * ax[0] + pos[2] * ax[1]
            runs.setdefault(key, []).append((u + cx - hx, u + cx + hx, pos, (cy, hy, cz, hz)))   # its span along its X
        for (_, _, _, _, yaw, _, _), cases in runs.items():
            cases.sort()
            run = [cases[0]]
            for c in cases[1:] + [None]:
                if c is not None and c[0] - run[-1][1] <= 0.06:
                    run.append(c)
                    continue
                a0, a1 = run[0][0], max(c_[1] for c_ in run)
                cy, hy, cz, hz = run[0][3]
                t = math.radians(yaw)
                ax = (math.cos(t), -math.sin(t))
                p0 = run[0][2]
                u0 = p0[0] * ax[0] + p0[2] * ax[1]
                mid = (p0[0] + ax[0] * ((a0 + a1) / 2 - u0), p0[1], p0[2] + ax[1] * ((a0 + a1) / 2 - u0))
                centre = at(mid, yaw, (0, cy, cz))
                obj(f'{self.title} Cases', centre, {'Collider': {'shape': 1, 'half_x': round((a1 - a0) / 2, 3), 'half_y': hy,
                                                                 'half_z': hz}}, parent=self.root, yaw=yaw)
                run = [c] if c is not None else []
        self.free_cases = []

    def build_rest(self):
        """Every layout piece the game has not taken over, as art placed it."""
        counts = {}
        ground = []
        stairs_below = [self.E(*q['pos']) for q in self.L['pieces'] if q['pos'][2] < -0.5 and q['mesh'].startswith('SM_Stair')]
        for i, p in enumerate(self.L['pieces']):
            if i in self.used or p.get('stratum') is not None and p['mesh'].startswith('SM_Bookcase'):
                continue
            counts[p['mesh']] = counts.get(p['mesh'], 0) + 1
            pos = self.E(*p['pos'])
            mesh = relayout_apply.mesh_of(p)              # (a re-laid case: its themed design)
            arch = mesh.startswith(('SM_Wall', 'SM_Floor', 'SM_Ceiling', 'SM_Gallery', 'SM_Mezzanine', 'SM_Railing', 'SM_Stair',
                                    'SM_Portal', 'SM_Alcove', 'SM_Post', 'SM_Column', 'SM_Arch'))
            # (a window's pane stops a body: without it a window beside a loft or a gallery was a hole to the outside. Its curtains stay
            #  open to the walk)
            colliders = not mesh.startswith(('SM_Ceiling', 'SM_WindowCurtains', 'SM_Portal_Veil', 'SM_HangingLamp', 'SM_LampBracket',
                                             'SM_OilLamp_Desk', 'SM_BookDrop_Plate'))
            if colliders and mesh.startswith('SM_Bookcase'):
                colliders = 'box'                  # free capacity: its carcass, not its boards
            if p['pos'][2] < -0.5:                       # built below the ground floor (a shaft, its stair): its plan point
                self.__dict__.setdefault('below_floor', []).append((pos[0], pos[2]))
            if mesh.startswith('SM_Floor') and abs(p['pos'][2]) < 0.01:
                h = 2.0 if '_4m' in mesh else 1.0                 # a ground tile: the room's one ground box
                ground.append((pos[0] - h, pos[0] + h, pos[2] - h, pos[2] + h))
                colliders = False
            # NAMES: the scene's string table holds 4096 strings (engine TABLE_ENTRIES), so the plain
            # architecture shares one name per room and mesh; a piece anything looks up is numbered
            named = mesh.startswith(('SM_Stair', 'SM_Ladder', 'SM_Fireplace', 'SM_Portal_Veil', 'SM_Alcove', 'SM_Carrel'))
            # THE THRESHOLD'S BRASS RING (the playtest 2026-11-27b #10: "the dashed yellow portal ring"): a marker, not
            # the room's: authored hidden (and no collider: the floor is under it), shown only with the debug line on
            # (src/mm_library.cpp, "Portal Threshold")
            if mesh == 'SM_Portal_Threshold':
                self.piece(mesh, 'Portal Threshold', pos, p['yaw'], colliders=False, active=False)
                continue
            # Flett's lamp lens (art d70a2685): its parts cast no shadow, so it never cuts its own beam's spot
            no_shadow = {'cast_shadows': 0} if mesh == 'SM_LampRoom_Lens' else None
            label = 'Bookcase' if p.get('design') else mesh[3:]   # (the string table: one name for every themed case)
            trims = wall_trims(mesh, pos, p['yaw'], stairs_below) if colliders is True and mesh.startswith('SM_Wall') \
                and abs(p['pos'][2]) < 0.01 and stairs_below else None
            if trims:
                colliders = False
                for centre, (hx, hy, hz) in trims:
                    obj(f'{self.title} Wall Collider', centre, {'Collider': {'shape': 1, 'half_x': hx, 'half_y': hy, 'half_z': hz}},
                        parent=self.root, yaw=p['yaw'])
            # A ROOM RESTYLED (Reaction Mass, 2026-12-20): a room may draw a kit mesh with another material, `restyle` = {mesh:
            # {'mr': MeshRenderer fields, 'part_mr': {part: fields}}}; no other room sets it, so every other room draws as before
            rs = getattr(self, 'restyle', {}).get(mesh) or {}
            if isinstance(rs.get('mr', {}).get('material'), list):     # variants: one per piece, picked by its place (stable)
                vs = rs['mr']['material']
                rs = dict(rs, mr=dict(rs['mr'], material=vs[(int(round(pos[0] / 2)) + 5 * int(round(pos[2] / 2)) + int(round(pos[1]))) % len(vs)]))   # 2 m on: the next one in the list
            ref = self.piece(mesh, f'{self.title} {label}' + (f' {counts[mesh]}' if named else ''), pos, p['yaw'], colliders=colliders,
                             mr=dict(no_shadow or {}, **rs.get('mr', {})) or None, part_mr=rs.get('part_mr'))
            zone = REVERB_ZONES.get(mesh)
            if zone and HAS_REVERB:                 # an alcove, a carrel: a small room inside the room (the smallest zone wins)
                obj('Reverb', zone['at'], {'AudioReverb': zone['reverb']}, parent=ref)
            if mesh.startswith('SM_Ladder') and pos[1] < 1.5:   # (a ladder's foot, a stage's too: art's re-audit, 42 and 16 books)
                self.avoid.append((pos[0] - 2.5, pos[2] - 2.5, pos[0] + 2.5, pos[2] + 2.5))
            if p.get('design'):
                pass                                   # (a themed case: piece() keeps the mess out of its carcass)
            elif not arch and not mesh.startswith(('SM_Window', 'SM_HangingLamp', 'SM_LampBracket', 'SM_OilLamp', 'SM_Rug', 'SM_Papers', 'SM_Trim_'))                     and pos[1] < 0.5:                         # (a rug or strewn papers under the mess is the mess)
                # (a 4 m table's legs reach 2 m from its middle: round 41, a Map Gallery book 37 mm into a leg)
                r = 2.2 if mesh.startswith('SM_LibraryTable') and '_4m' in mesh else \
                    1.4 if mesh.startswith(('SM_LibraryTable', 'SM_CirculationDesk', 'SM_Workbench', 'SM_Fireplace')) else \
                    1.5 if mesh.startswith('SM_Ladder') else 0.7          # (a ladder's foot: a walkway, art's review)
                self.avoid.append((pos[0] - r, pos[2] - r, pos[0] + r, pos[2] + r))
            if mesh.startswith('SM_Mezzanine') and pos[1] < 2.0:
                # a low deck (round 41: the Little Theatre's stage at 0.7-1.0 m, two portraits scattered under it and 92 mm
                # into it): nothing scattered under its footprint
                h = 2.0 if '_4m' in mesh else 1.0
                self.avoid.append((pos[0] - h, pos[2] - h, pos[0] + h, pos[2] + h))
            fm = re.match(r'SM_Floor(?:_.*?)?_(\d+)m$', mesh)
            if fm and abs(pos[1]) < 0.5:              # the ground floor's squares: the mess only where there is floor
                h = int(fm.group(1)) / 2
                self.__dict__.setdefault('floor_squares', []).append((pos[0] - h, pos[2] - h, pos[0] + h, pos[2] + h))
            if mesh.startswith(('SM_DisplayCase', 'SM_GreatLectern', 'SM_Lectern')) and pos[1] < 0.5:
                CLEAR_SPOTS.append((float(pos[0]), 1.5, float(pos[2])))
            if mesh.startswith('SM_Stair_Tier') and pos[1] < 0.5:
                # a short flight up to a stage: only its own footprint (1.2 m wide, 2.4 m along its +Z), and a step before it
                cs = [at(pos, p['yaw'], (sx * 0.8, 0, sz)) for sx in (-1, 1) for sz in (-0.4, 2.6)]
                self.avoid.append((min(c[0] for c in cs), min(c[2] for c in cs), max(c[0] for c in cs), max(c[2] for c in cs)))
            elif mesh.startswith(('SM_Stair', 'SM_Alcove')) and pos[1] < 0.5:
                # a stair's solid ramp runs well past 3 m from its origin (physics, 2026-11-28: a Vestibule book 12 cm
                # inside COL_Stair_Grand_Ramp at 3.3 m): the whole flight and its landing kept clear
                r = 4.6 if mesh.startswith('SM_Stair_Grand') else 4.2   # a spiral's flight reaches past 3 m (art's review: 29 at the Long Stair's)
                if mesh.startswith('SM_Stair_Spiral_Iron'):   # (the kit iron spiral: its treads and rail reach 0.95 m; the Catalogue
                    r = 1.2                                     #  Hall's spiral in the hall moved 213 loose things with 4.2)
                self.avoid.append((pos[0] - r, pos[2] - r, pos[0] + r, pos[2] + r))
        self.run_ends()
        self.merge_colliders(ground)

    def lamp(self, name, pos, fuel='lamp_oil', lit=0, light=None, flame_mesh='SM_Flame_Small', flame_at=(0, 0, 0), beam=None):
        """MMLamp + its PointLight at the flame; "<name> Flame" is shown while it burns. beam: a "<name> Beam"
        SpotLight child (its fields), on while the lamp burns and turned round by the sim (src/mm_library.cpp)."""
        # (shadows on every game lamp: lighting's review of 074f9aef, one light in the house had them; the engine's budget
        #  takes the nearest each frame)
        pl = dict({'on': 0, 'intensity': 2.2, 'col_r': 1.0, 'col_g': 0.72, 'col_b': 0.42, 'range': 6, 'flicker': 0.2,
                   'flicker_speed': 6, 'shadows': 1, 'bounce': 0.25}, **(light or {}))
        ref = newref(name)
        obj(name, pos, {'MMLamp': {'fuel': fuel, 'cost': 1 if fuel else 0, 'lit_at_start': lit,
                                   'intensity': pl['intensity'], 'dim': 0, 'radius': 0.45, 'room': self.id},
                        'PointLight': pl}, parent=self.root, ref=ref)
        if flame_mesh:
            obj(f'{name} Flame', flame_at, {'MeshRenderer': {'mesh': KIT[flame_mesh]['parts'][0]}}, parent=ref)
        if beam:
            sp = dict({'on': 0, 'intensity': 6, 'col_r': pl['col_r'], 'col_g': pl['col_g'], 'col_b': pl['col_b'], 'range': 18,
                       'flicker': 0, 'flicker_speed': 6, 'shadows': 1, 'bounce': 0.05, 'inner_angle': 4, 'outer_angle': 9,
                       'beam': 1.6}, **beam)
            obj(f'{name} Beam', flame_at, {'SpotLight': sp}, parent=ref)
        return ref

    def fill(self, name, pos, intensity, rng, col=(0.88, 0.88, 0.9)):
        obj(name, pos, {'PointLight': {'on': 1, 'intensity': intensity, 'col_r': col[0], 'col_g': col[1],
                                       'col_b': col[2], 'range': rng, 'flicker': 0, 'shadows': 0, 'bounce': 0.35}},
            parent=self.root)

    def lights(self, named):
        """The block-out's lights: skylights and windows are daylight fills (always on); a point light
        named in `named` (by its note) becomes that game lamp; the rest are lamps lit at the start."""
        kindles = 0
        n_lit = 0
        plain = 0                                      # the room's plain lamps so far (their names: Lamp 1..n)
        for l in self.L['lights']:
            pos = self.E(*l['pos'])
            col = l.get('colour', '#E9E4D6').lstrip('#')
            rgb = tuple(round(int(col[i:i + 2], 16) / 255, 3) for i in (0, 2, 4)) if len(col) == 6 else (0.9, 0.9, 0.86)
            day = 0.6 if self.id == 'own-timeline-wing' else 1.0   # (lighting: the wing over-lit and flat, 38 fills)
            if l['kind'] == 'skylight':
                self.fill('Skylight Fill', (pos[0], pos[1] - 1.2, pos[2]), 0.9 * day * l.get('strength', 1), 14, rgb)
                n_lit += 1
            elif l['kind'] == 'window':
                into = at(pos, l.get('yaw', 0), (0, 0, -1.6))
                if getattr(self, 'daylight', False):           # the keeper's bedroom: the window follows the clock (daylight_tick)
                    self.fill('Window Daylight', into, 2.2 * l.get('strength', 1), 12, rgb)
                else:
                    self.fill('Window Fill', into, 0.8 * day * l.get('strength', 1), 10, rgb)
                n_lit += 1
            else:
                note = l.get('note', '')
                lt = {'intensity': ROOM_LAMP_INTENSITY.get(self.id, l.get('intensity', 2.2)), 'range': l.get('range', 6),
                      'flicker': l.get('flicker', 0.2)}
                if getattr(self, 'own_light_colours', False):   # (a room whose lamps are its own colour, not the house's
                    lt.update(col_r=rgb[0], col_g=rgb[1], col_b=rgb[2])   #  oil-lamp amber: Reaction Mass's cold light)
                name = None
                for key, nm in named.items():
                    if key != '*' and key in note:
                        name = nm.pop(0) if isinstance(nm, list) else nm      # a list: one name per light with that note
                if not name and not note and isinstance(named.get('*'), list) and named['*']:
                    name = named['*'].pop(0)                                    # '*': the unnoted lights, in order
                if l.get('kindle') and not name:
                    kindles += 1
                    name = named.get(f'kindle {kindles}', f'{self.title} Lamp to Kindle {kindles}')
                if name:
                    spec = SPECIAL_LAMPS.get(name, {})
                    self.lamp(name, pos, fuel=spec.get('fuel', 'lamp_oil'), lit=spec.get('lit', 0), light=dict(lt, **spec.get('light', {})),
                              flame_mesh=spec.get('flame', 'SM_Flame_Small'), flame_at=spec.get('flame_at', (0, 0, 0)),
                              beam=spec.get('beam'))
                else:
                    # ONE NAME A LAMP (the save lint, 2026-12-11: 25 rooms' plain lamps all "Lamp", told apart in a
                    # save only by their order, so a re-layout could swap their states): Lamp 1..n in the block-out's
                    # light order (a re-layout's extras come after, so the numbers stand); the HUD's lamp_name drops
                    # the number ("You snuff the lamp.")
                    n_lit += 1
                    plain += 1
                    self.lamp(f'Lamp {plain}', pos, fuel='lamp_oil', lit=1, light=dict(lt, shadows=0 if getattr(self, 'fill_lamps_unshadowed', False) else 1),
                              flame_mesh=None)   # (a room's own fills, unshadowed: Reaction Mass's strips and ring)

    def portals(self, names):
        """The block-out's portal ends: an MMDoor at each threshold (its -Z into the room), the end (a / b)
        from writing's door graph; arrival `spawn` metres in front, facing into the room."""
        for p in self.L['portals']:
            door = p['door']
            g = DOORS.get(door)
            at_ = p['id'].split('.', 1)[1]
            end = 'a'
            if g:
                # by room when the ends are in different rooms (the "at" names may differ between art's layout and the
                # graph: vestibule.porters-alcove / bedroom-door); by both within one room (a loft ladder)
                if g['a']['room'] != g['b']['room']:
                    end = 'a' if g['a']['room'] == self.id else 'b'
                else:
                    end = 'a' if g['a']['at'] == at_ else 'b'
            pos = self.E(*p['pos'])
            sp = self.E(*p['spawn']) if p.get('spawn') else at(pos, p['yaw'], (0, 0, -1.6))
            dist = math.hypot(sp[0] - pos[0], sp[2] - pos[2])
            name = names.get(p['id'], f'{self.title} door: {door}')
            style = {}                                   # art's door class and stratum tint win over door_style's
            if p.get('door_class') or p.get('class'):
                style['audio_class'] = p.get('door_class') or p.get('class')
            if p.get('stratum_tint'):
                style['stratum'] = int(p['stratum_tint'])
            obj(name, pos, {'MMDoor': {**style, 'door': door, 'end': 1 if end == 'b' else 0, 'spawn': round(dist, 3), 'radius': 1.4,
                                       'face': (p['yaw'] + 180) % 360}}, parent=self.root, yaw=p['yaw'])


def one_rule_one_run():
    """ONE RULE, ONE RUN (batch gate 728c7f72): the game homes a shelf rule's books along the run of the rule's first slot,
    so a rule whose slots lie in two runs leaves the second run's books homeless; two slots of one run at one order take
    no book. Stops the re-author before it saves either."""
    runs, at = {}, {}
    for o in ops:
        s = (o.get('components') or {}).get('MMSlot')
        if not s or not s.get('run'):
            continue
        runs.setdefault(s.get('rule', ''), set()).add(s['run'])
        k = (s['run'], s.get('order'))
        at[k] = at.get(k, 0) + 1
    bad = sorted((r, sorted(v)) for r, v in runs.items() if len(v) > 1 and r.startswith('shelf:'))
    ties = sorted(k for k, n in at.items() if n > 1)
    for r, v in bad[:20]:
        print(f'  one rule, one run: {r} has slots in runs {", ".join(v)}')
    for k in ties[:20]:
        print(f'  one rule, one run: run {k[0]} has two slots at order {k[1]}')
    if bad or ties:
        raise SystemExit(f'author_slice: {len(bad)} rules span runs, {len(ties)} run orders tie; nothing saved')


def slot_form(b, row):
    """THE FORM A SLOT'S RULE NAMES (2026-12-08; round 43's gate: the Vestibule's oversize case holds 16 folio rows'
    worth of Stray Leaves' 32 folios, the other 16 fell back onto its octavo rows and were written "shelf:vestibule/oversize/o":
    no folio is an octavo (src/logic/slot_rules.cpp compares the book's own form, a codex case as a quarto), so 16 books had
    no home and 16 slots took nothing). On its own row's form, the row's; fallen back onto another form's row, the book's own."""
    if row_form(b) == row:
        return row
    if row_form(b) == 'o':
        return 'o'                    # (#250: an octavo on a quarto row is still an octavo of its run)
    f = call_parts(b['call'])[3]
    return 'q' if f == 'c' else (f or row)


# A BOOK'S SIZE ON A SHELF (FP-11, the playtest 2026-12-13: an oversize book was offered a row too short for it): its
# height and its depth front to back, standing spine out (a scroll lies front to back), by its mesh's form -- the same
# table as the game's (src/mm_hands.cpp book_fit_size). A slot is written with its row's clear height and depth
# (MMSlot clear_h / clear_d; a cubby its width too, clear_w), and the game offers and shelves only what fits
FORM_SIZE = {'Duodecimo': (0.17, 0.11), 'Octavo': (0.23, 0.15), 'Quarto': (0.30, 0.235), 'Folio': (0.42, 0.29),
             'Tablet': (0.20, 0.14), 'Scroll': (0.067, 0.365), 'CaseBox': (0.32, 0.24), 'CaseRound': (0.348, 0.148)}


def book_mesh(b):
    if b['id'] in DISPLAY and DISPLAY[b['id']].get('mesh'):
        return DISPLAY[b['id']]['mesh']
    if b['id'] in BINDINGS and BINDINGS[b['id']].get('mesh'):
        return BINDINGS[b['id']]['mesh']
    cv = COVERS.get(b['id'])
    if cv and cv.get('mesh'):
        return cv['mesh']
    return BLANK.get(call_parts(b['call'])[3] if b.get('call') else '', 'SM_Book_Octavo')


def book_size(b):
    """(height, depth) in metres, standing on a shelf."""
    m = book_mesh(b)
    if m.startswith('SM_Vol_X_'):                       # Reaction Mass's volumes (art's SM_Vol_X_<Style>_<cm>_<mm>): the game's book_fit_size
        p = m.split('_')
        return (int(p[-2]) / 100.0 if len(p) >= 6 and p[-2].isdigit() else 0.30, 0.22)
    for k, v in FORM_SIZE.items():
        if k in m:
            return v
    return FORM_SIZE['Octavo']


def fits_row(b, r, lay):
    """Does the book stand in this row: its height under the row's clear, its depth within the row's?"""
    h, d = book_size(b)
    return h <= r['clear'] + 1e-6 and d <= r.get('depth', lay.get('depth', 1.0)) + 1e-6


def slot_clear(r, lay, packed, pitch):
    c = {'clear_h': round(r['clear'], 4), 'clear_d': round(r.get('depth', lay.get('depth', 0.0)), 4)}
    if not packed:
        c['clear_w'] = round(pitch, 4)                    # a cubby's width (a packed row's width is the row's, shared)
    return c


def row_form(b):
    """The bookcase row a book stands in: q (quarto and case), f / t / s (oversize), else o (octavo)."""
    f = call_parts(b['call'])[3]
    return 'q' if f in ('q', 'c') else (f if f in ('f', 't', 's') else 'o')


class Bays:
    """HOME SLOTS on the block-out's bookcases: a stratum's cases in layout order; slots only in its
    FIRST case, one per book that lives there, in call order (the other cases are free capacity).
    Folios, tablets and scrolls go to the room's first oversize case, when it has one."""
    def __init__(self, spec):
        self.lay = kit_layout.bay_layout(spec, 'standard')
        self.over = kit_layout.bay_layout(spec, 'oversize')
        self.lead_at = {}                                   # a lead place's name: (its case's pos, yaw, the place's local)
        self.world = {}
        for mesh, lay in (('SM_Bookcase_Standard', self.lay), ('SM_Bookcase_Oversize', self.over)):
            lo = [min(c['centre'][a] - c['half'][a] for c in lay['colliders']) for a in range(3)]
            hi = [max(c['centre'][a] + c['half'][a] for c in lay['colliders']) for a in range(3)]
            CARCASS[mesh] = (tuple(round((lo[a] + hi[a]) / 2, 4) for a in range(3)), tuple(round((hi[a] - lo[a]) / 2, 4) for a in range(3)))

    @staticmethod
    def blocks_a_face(room, i, shelved):
        """Does layout case i's footprint reach within 0.8 m of a shelved case's front (its -Z), across its width + 0.3 m?"""
        p = room.L['pieces'][i]
        if relayout_apply.mesh_of(p) not in CARCASS:
            return False
        fpos = room.E(*p['pos'])
        (cx, _, cz), (hx, _, hz) = CARCASS[relayout_apply.mesh_of(p)]
        pts = [at(fpos, p['yaw'], (cx + u * hx, 0, cz + w * hz)) for u in (-1, -0.5, 0, 0.5, 1) for w in (-1, 0, 1)]
        for j in shelved:
            q = room.L['pieces'][j]
            if relayout_apply.mesh_of(q) not in CARCASS:
                continue
            qpos = room.E(*q['pos'])
            (qcx, _, qcz), (qhx, _, qhz) = CARCASS[relayout_apply.mesh_of(q)]
            t = math.radians(q['yaw'])
            ax, dp = (math.cos(t), -math.sin(t)), (math.sin(t), math.cos(t))
            for x, _, z in pts:
                dx, dz = x - qpos[0], z - qpos[2]
                lat = dx * ax[0] + dz * ax[1] - qcx
                dep = -(dx * dp[0] + dz * dp[1]) + (qcz - qhz)      # metres out from its front face
                if 0.05 < dep < 0.8 and abs(lat) < qhx + 0.3:     # (0 out: a neighbour side by side)
                    return True
        return False

    def fill(self, name, ref, pos, yaw, books, lay, rule, run, lead=None, order=None, frac=1.0):
        """Slots in one case for `books` (in call order), row by row of each form; rule(form) and
        run(form) say the slot rule and the run id. lead: (name, rule) of a place before the octavos
        (outside the run, not the room's: the Counting House's earliest survey, which never comes).
        order: {form: the run's next order}, carried from case to case of one bay. Returns the books
        that did not fit (VOLUMES: a bay's run goes on into its next case).
        frac (#250, the bare cases): how much of each packed row's length the books may take, so a stratum's books
        spread over all its cases rather than filling the first few and leaving the rest bare.
        OCTAVOS ON QUARTO ROWS (#250: a case of octavo-only runs left its quarto rows bare): after a quarto row's
        quartos, the run's next octavos stand on it, in their own run and order."""
        order = order if order is not None else {}
        left = []
        q_rows = [r for r in lay['rows'] if r['form'] == 'q']
        fits_q = lambda b: bool(q_rows) and all(fits_row(b, r, lay) for r in q_rows)
        taken, handled = set(), set()                         # octavos the quarto rows took / looked at
        # A RUN ACROSS FORMS (the Long Stair's landings, an oversize bay on a standard case: the run id has no form in it):
        # its slots are numbered by each book's place in call order among ALL the run's books here, not per form from 0
        # (per form, a quarto row and the octavo rows both counted 0, 1, 2 ... in one run: engine-audit's completability
        # bot, 2026-11-28: landing-1.0's orders ran 0-8 twice, and shelf_home_slot could not place nine books)
        shared = run('q') == run('o')
        call_rank = {id(b): i for i, b in enumerate(sorted(books, key=call_key))} if shared else {}
        base = order.get('_shared', 0)
        for form_key in sorted({r['form'] for r in lay['rows']}, key=lambda f: 'qofts'.index(f)):
            # A FORM THIS CASE HAS NO ROW FOR falls back onto its octavo rows only where it FITS them (FP-11: Stray Leaves'
            # folios stood on the Vestibule's octavo rows, 0.42 m in 0.285); one that does not goes on, never squeezed
            o_rows = [r for r in lay['rows'] if r['form'] == 'o']
            these = [b for b in books if row_form(b) == form_key or (form_key == 'o' and row_form(b) not in
                                                                    {r['form'] for r in lay['rows']} and
                                                                    o_rows and all(fits_row(b, r, lay) for r in o_rows))]
            if form_key == 'q' and not shared:
                these += [b for b in books if row_form(b) == 'o' and fits_q(b)]
                handled |= {id(b) for b in these}
            elif form_key == 'o':
                these = [b for b in these if id(b) not in taken]
            k = 0
            # ONE RULE, ONE RUN (batch gate 728c7f72: the Vestibule's scroll case took 16 of Stray Leaves' 32 folios on its
            # octavo rows as rule .../f but run vestibule.oversize.o, orders 0-15; the kit oversize case took the other 16 as
            # run vestibule.oversize.f, orders 0-15 again. The game homes a rule's books along ONE run, that of its first
            # slot, so v17-v32 had no home and the .f slots took nothing). A book fallen back onto another form's row joins
            # its own form's run, numbered on from that run's next order (cnt: books placed this pass, per run form)
            cnt = {}

            def next_slot(b):
                if shared:
                    return run(form_key), base + call_rank[id(b)]
                bf = slot_form(b, form_key)
                n = cnt.get(bf, 0)
                cnt[bf] = n + 1
                return run(bf), order.get(bf, 0) + n
            first = lead if form_key == 'o' else None
            for r in [r for r in lay['rows'] if r['form'] == form_key]:
                # SPINE OUT (design ruling, 2026-11-27b: "books stand upright with the spine out, never face-out on the wide side"):
                # a slot at the case's own yaw (its front, -Z, is the spine's side), and a row PACKED BY THICKNESS: each
                # volume as thick as it is, side by side in volume order from the row's left end as seen from the front
                # (scrolls keep their cubbies)
                xs = [sp[0] for sp in r['slot_positions']]
                pitch = r['slot_pitch']
                if not xs:
                    continue
                z_mid = r['slot_positions'][0][2]
                packed = form_key != 's'
                cursor, end = xs[0] + pitch / 2, xs[-1] - pitch / 2
                if packed and frac < 1.0:
                    end = cursor - (cursor - end) * frac
                gap = row_gap(these, k, cursor - end - (pitch if first else 0.0)) if packed else 0.004
                for j, sp in enumerate(r['slot_positions']):
                    if not packed:
                        local = (sp[0], r['top'], sp[2])
                    elif first:
                        local = (cursor - pitch / 2, r['top'], z_mid)
                    else:
                        if k >= len(these):
                            break
                        t = pack_thickness(these[k])
                        if cursor - t < end - 1e-6:
                            break                             # the row is full: on to the next
                        local = (round(cursor - t / 2, 4), r['top'], z_mid)
                    if first:
                        obj(first[0], local, {'MMSlot': {'rule': first[1], 'room': '-', 'radius': round(pitch * 0.6, 3)}},
                            parent=ref, yaw=0)
                        self.lead_at[first[0]] = (pos, yaw, local)     # where it stands (the Counting House's glow)
                        first = None
                        cursor -= pitch
                        continue
                    if k >= len(these):
                        break
                    nm = 'Shelf Slot'                 # shared: the slot's rule and run say what it is (string budget)
                    runv, ordv = next_slot(these[k])
                    obj(nm, local, {'MMSlot': {'rule': rule(slot_form(these[k], form_key)), 'run': runv, 'order': ordv,
                                               'radius': round(pitch * 0.6, 3), **slot_clear(r, lay, packed, pitch)}},
                        parent=ref, yaw=0)
                    if packed:
                        cursor -= pack_thickness(these[k]) + gap
                    k += 1
                if packed:                                    # more volumes than the row's own slot count could still fit
                    while k < len(these) and cursor - pack_thickness(these[k]) >= end - 1e-6:
                        t = pack_thickness(these[k])
                        runv, ordv = next_slot(these[k])
                        obj('Shelf Slot', (round(cursor - t / 2, 4), r['top'], z_mid),
                            {'MMSlot': {'rule': rule(slot_form(these[k], form_key)), 'run': runv, 'order': ordv,
                                        'radius': round(pitch * 0.6, 3), **slot_clear(r, lay, packed, pitch)}}, parent=ref, yaw=0)
                        cursor -= t + gap
                        k += 1
            for bf, c in cnt.items():
                order[bf] = order.get(bf, 0) + c
            if form_key == 'q' and not shared:
                taken |= {id(b) for b in these[:k] if row_form(b) == 'o'}
                left += [b for b in these[k:] if row_form(b) != 'o' or 'o' not in {r['form'] for r in lay['rows']}]
            else:
                left += these[k:]
        if shared:
            order['_shared'] = base + len(books)               # (a later case of the same run goes on after these)
        # A FORM THIS CASE HAS NO ROW FOR, AND NO OCTAVO ROWS TO TAKE IT (the re-layout: scrolls reaching a themed
        # oversize design of folio and tablet rows): on to the next case, never dropped
        forms = {r['form'] for r in lay['rows']}
        if 'o' not in forms:
            left += [b for b in books if row_form(b) not in forms and id(b) not in handled]
        else:                                                 # (and one its octavo rows are too small for: FP-11)
            o_rows = [r for r in lay['rows'] if r['form'] == 'o']
            left += [b for b in books if row_form(b) not in forms and not all(fits_row(b, r, lay) for r in o_rows)]
        return left

    def lay_of(self, p):
        """A layout piece's rows: its themed design's (the re-layout), else the kit bay's."""
        return relayout_apply.lay_for(p, self.lay, self.over)

    @staticmethod
    def takes(lay, books, frac=1.0, o_on_q=True):
        """The books (in order) one case of this layout leaves over, packed as Bays.fill packs them (frac: of each
        packed row's length; o_on_q: octavos after a quarto row's quartos, as fill does outside a shared run)."""
        forms = {r['form'] for r in lay['rows']}
        o_rows = [r for r in lay['rows'] if r['form'] == 'o']
        q_rows = [r for r in lay['rows'] if r['form'] == 'q']
        fits_o = lambda b: bool(o_rows) and all(fits_row(b, r, lay) for r in o_rows)     # (FP-11: as fill falls back)
        fits_q = lambda b: bool(q_rows) and all(fits_row(b, r, lay) for r in q_rows)
        left = [b for b in books if row_form(b) not in forms and 'o' in forms and not fits_o(b)]
        taken, handled = set(), set()
        for f in sorted(forms, key=lambda x: 'qofts'.index(x) if x in 'qofts' else 9):
            mine = [b for b in books if (row_form(b) if row_form(b) in forms else ('o' if fits_o(b) else None)) == f]
            if f == 'q' and o_on_q:
                mine += [b for b in books if row_form(b) == 'o' and fits_q(b)]
                handled |= {id(b) for b in mine}
            elif f == 'o':
                mine = [b for b in mine if id(b) not in taken]
            k = 0
            for r in [r for r in lay['rows'] if r['form'] == f]:
                if f == 's':
                    k = min(len(mine), k + len(r['slot_positions']))
                    continue
                w, used = len(r['slot_positions']) * r['slot_pitch'] * frac, 0.0
                while k < len(mine) and used + book_thickness(mine[k]) <= w + 1e-6:
                    used += book_thickness(mine[k]) + 0.004
                    k += 1
            if f == 'q' and o_on_q:
                taken |= {id(b) for b in mine[:k] if row_form(b) == 'o'}
                left += [b for b in mine[k:] if row_form(b) != 'o' or 'o' not in forms]
            else:
                left += mine[k:]
        if 'o' not in forms:
            left += [b for b in books if row_form(b) not in forms and id(b) not in handled]
        rank = {id(b): n for n, b in enumerate(books)}
        return sorted(left, key=lambda b: rank[id(b)])

    def oversize_rows(self, p):
        """A layout piece (a themed case) with rows for folios, tablets or scrolls."""
        if not p.get('design') or not p['mesh'].startswith('SM_Bookcase'):
            return False
        return any(r['form'] in 'fts' for r in self.lay_of(p)['rows'])

    def cases_needed(self, room, idxs, books):
        """How many of these layout cases (in order) the books need, each with its own rows (a re-laid room's designs);
        past the last, as many more of the last one's kind."""
        left, n = books, 0
        for i in idxs:
            if not left:
                break
            left, n = self.takes(self.lay_of(room.L['pieces'][i]), left), n + 1
        if left:
            n += self.capacity(self.lay_of(room.L['pieces'][idxs[-1]]) if idxs else self.lay, left)
        return n

    def capacity(self, lay, books):
        """How many cases of this layout these books need (its rows by form, the rest on the octavo rows), packed as
        Bays.fill packs them: spine out, each as thick as it is, row by row (scrolls one to a cubby)."""
        forms = {r['form'] for r in lay['rows']}
        need = 0
        for f in forms:
            mine = [b for b in books if (row_form(b) if row_form(b) in forms else 'o') == f]
            if not mine:
                continue
            rows = [r for r in lay['rows'] if r['form'] == f]
            if f == 's':
                per = sum(len(r['slot_positions']) for r in rows)
                need = max(need, -(-len(mine) // max(1, per)))
                continue
            widths = [len(r['slot_positions']) * r['slot_pitch'] for r in rows]
            cases, k = 0, 0
            while k < len(mine):
                cases += 1
                before = k
                for w in widths:
                    used = 0.0
                    while k < len(mine) and used + book_thickness(mine[k]) <= w + 1e-6:
                        used += book_thickness(mine[k]) + 0.004
                        k += 1
                if k == before:                           # a book wider than any row: one a row, as fill sets it
                    k += 1
            need = max(need, cases)
        return need

    def room(self, room, books, strata=None, lead=None):
        """strata: {layout piece index: stratum} for a block-out whose cases carry none (else the layout's);
        lead: {stratum: (name, rule)}, a place before that bay's books (Bays.fill)."""
        if strata is None:
            strata = {i: p['stratum'] for i, p in enumerate(room.L['pieces'])
                      if p['mesh'].startswith('SM_Bookcase') and p.get('stratum') is not None}
        over_i = next((i for i, p in enumerate(room.L['pieces']) if p['mesh'] == 'SM_Bookcase_Oversize'), None)
        oversize = [b for b in books if row_form(b) in ('f', 't', 's')]
        # a stratum's books, in call order, run through its standard cases in layout order: as many as they need
        # (VOLUMES: a room of hundreds fills several); those cases get their full colliders, the rest a box
        mine_of, cases_of = {}, {}
        def along(i):                                     # how far along the case frame's -X (the viewer's right) it stands
            p = room.L['pieces'][i]
            a = math.radians(p.get('yaw', 0) or 0)
            return (-round(-math.cos(a) * p['pos'][0] + math.sin(a) * p['pos'][2], 3), i)   # (reversed: art's re-audit of 38e16a1c)
        for i in sorted(strata, key=along):
            if room.L['pieces'][i]['mesh'] == 'SM_Bookcase_Standard':
                cases_of.setdefault(strata[i], []).append(i)
        for s in cases_of:
            mine_of[s] = sorted([b for b in books if call_parts(b['call'])[0].rstrip('h') == s and b not in oversize], key=call_key)
        # A STRATUM WITH BOOKS AND NO CASE OF ITS OWN (#250's cuts: a room whose stratum cases were all cut lost those books' slots,
        # 1,615 of them, and nothing said so): stop, never author a house with books that have no home
        homeless = sorted({call_parts(b['call'])[0].rstrip('h') for b in books if b not in oversize} - set(cases_of))
        if homeless:
            n = sum(1 for b in books if b not in oversize and call_parts(b['call'])[0].rstrip('h') in homeless)
            raise SystemExit(f'author_slice: {room.id}: stratum {", ".join(homeless)} has {n} books and no bookcase of its own; nothing saved')
        slotted = set()
        themed = any(p.get('design') for p in room.L['pieces'])
        if themed:                                        # (the re-layout: each case its own design's rows)
            needs = {s: max(1, self.cases_needed(room, cases_of[s], mine_of[s])) if mine_of[s] else 0 for s in cases_of}
        else:
            needs = {s: max(1, self.capacity(self.lay, mine_of[s])) if mine_of[s] else 0 for s in cases_of}
        spare = [i for s, cases in cases_of.items() for i in cases[needs[s] if needs[s] else 0:]]   # cases no stratum fills
        # ART'S NEW CASES (art 00b35b1d, for the re-cut's 1,000+ a room) carry no stratum: they are the first a short
        # stratum takes (spare.pop() takes from the end), before any case of another stratum
        if strata is not None:
            spare += [i for i, p in enumerate(room.L['pieces'])
                      if p['mesh'] == 'SM_Bookcase_Standard' and p.get('stratum') is None and i not in strata
                      and i not in room.used]             # (nor one the room's own code has taken: three cases stood on the
                                                          #  Catalogue Hall's Rolling Cases, borrowed here)
        for s, cases in cases_of.items():
            need = needs[s] or 1
            while need > len(cases) and spare:
                # A STRATUM SHORT OF CASES (the Memory Theatre's, once in volumes) borrows a free standard case of the room
                i = spare.pop()
                strata[i] = s
                cases.append(i)
                print(f'  {room.id}: stratum {s} borrows a case of another stratum (layout piece {i})')
            if need > len(cases):
                print(f'  {room.id}: stratum {s} needs {need} cases for {len(mine_of[s])} books, has {len(cases)}')
            slotted |= set(cases[:need])
        # NO OVERSIZE CASE in the block-out (the Vestibule, the Reading Room: writing's new folios and scrolls): their
        # oversize places go in the room's first free standard case, all forms one run, until art adds one
        over_free = None
        if oversize and over_i is None:
            free = [i for i in sorted(strata) if room.L['pieces'][i]['mesh'] == 'SM_Bookcase_Standard' and i not in slotted]
            if free:
                over_free = free[0]
            else:
                print(f'  {room.id}: {len(oversize)} oversize books and no case for them')
        # AN OVERSIZE CASE TOO SMALL (VOLUMES: the Map Gallery's charts and atlases, the Bindery's petitions): the books
        # past its rows go on, in the same runs and order, into the room's other oversize cases, then (form by form)
        # into its free standard cases
        over_more, spill = [], {}
        extra_over = [i for i, p in enumerate(room.L['pieces']) if p['mesh'] == 'SM_Bookcase_Oversize' and i != over_i]
        # FREE OVERSIZE CASES OF THE RE-LAYOUT (FP-11: the Vestibule's island of four Family_A oversize designs stood empty,
        # dressing, while six of Stray Leaves' folios had only octavo rows): a themed case with no stratum and rows for
        # folios, tablets or scrolls is oversize capacity too, after the kit's
        extra_over += [i for i, p in enumerate(room.L['pieces']) if i != over_i and i not in extra_over and p.get('design') and
                       p.get('stratum') is None and i not in strata and self.oversize_rows(p)]
        if oversize and over_i is not None and themed:
            # (the re-layout: the oversize designs in turn, each its own rows; then on into free standard cases)
            rest = self.takes(self.lay_of(room.L['pieces'][over_i]), sorted(oversize, key=call_key))
            for i in extra_over:
                if not rest:
                    break
                over_more.append(i)
                rest = self.takes(self.lay_of(room.L['pieces'][i]), rest)
            free = [i for i in sorted(strata) if room.L['pieces'][i]['mesh'] == 'SM_Bookcase_Standard' and i not in slotted]
            for f in sorted({row_form(b) for b in rest}, key=lambda x: 'qofts'.index(x)):
                mine = [b for b in rest if row_form(b) == f]
                while mine and free:
                    i = free.pop(0)
                    over_more.append(i)
                    mine = self.takes(self.lay_of(room.L['pieces'][i]), mine)
                if mine:
                    print(f'  {room.id}: {len(mine)} oversize books ({f}) past its oversize cases and free cases')
            slotted |= set(over_more)
        elif oversize and over_i is not None:
            per = {}
            for r in self.over['rows']:
                per[r['form']] = per.get(r['form'], 0) + len(r['slot_positions'])
            by_form = {}
            for b in oversize:
                f = row_form(b) if row_form(b) in per else min(per, key=lambda x: 'qofts'.index(x))
                by_form[f] = by_form.get(f, 0) + 1
            spill = {f: n - per.get(f, 0) * (1 + len(extra_over)) for f, n in by_form.items()}
            spill = {f: n for f, n in spill.items() if n > 0}
            used_over = max([-(-n // max(1, per.get(f, 1))) - 1 for f, n in by_form.items()] or [0])
            over_more = extra_over[:max(0, used_over)]
            if spill:
                std_o = sum(len(r['slot_positions']) for r in self.lay['rows'])
                need = sum(-(-n // max(1, std_o)) for n in spill.values())
                free = [i for i in sorted(strata) if room.L['pieces'][i]['mesh'] == 'SM_Bookcase_Standard' and i not in slotted]
                if len(free) < need:
                    print(f'  {room.id}: {sum(spill.values())} oversize books past its oversize cases, {len(free)} free cases for {need}')
                over_more += free[:need]
            slotted |= set(over_more)
        frac_of, last_of = self.spread(room, strata, mine_of, slotted, over_more, over_free, along)
        counts, left, order = {}, dict(mine_of), {}
        for i in sorted(strata, key=along):
            p, s = room.L['pieces'][i], strata[i]
            room.used.add(i)
            counts[s] = counts.get(s, 0) + 1
            pos, yaw = room.E(*p['pos']), p['yaw']
            if i in over_more:                                # an oversize case's overflow (above)
                ref = room.piece(relayout_apply.mesh_of(p), f'{room.title} Oversize Bay case', pos, yaw)
                room.__dict__.setdefault('spill_refs', []).append((ref, pos, yaw, p['mesh'], self.lay_of(p)))
                continue
            if i == over_free:
                ref = room.piece(relayout_apply.mesh_of(p), f'{room.title} Oversize Bay', pos, yaw)
                rest = self.fill(f'{room.title} Oversize Bay', ref, pos, yaw, sorted(oversize, key=call_key), self.lay_of(p),
                                 lambda f: f'shelf:{room.id}/oversize/*', lambda f: f'{room.id}.oversize')
                if rest:
                    print(f'  {room.id}: {len(rest)} oversize books past the case')
                continue
            # NO FREE CASE IN FRONT OF A SHELVED ONE (art, round 40's gate: the Keepers' Study's free case stood 0.17 m off
            # case 86's face, its south places unreachable): a free case whose footprint reaches within 0.8 m of a shelved
            # case's front is left out, mesh and all
            if i not in slotted and self.blocks_a_face(room, i, [j for j in slotted if j != i]):
                print(f'  {room.id}: free case {i} left out (in front of a shelved case)')
                continue
            name = f'{room.title} Bay {s}' + (' case' if counts[s] > 1 else '')     # the free cases share a name
            ref = room.piece(relayout_apply.mesh_of(p), name, pos, yaw, colliders=True if i in slotted else 'box')
            if i not in slotted or not left.get(s) and i != cases_of[s][0]:
                continue
            bay = 'forbidden' if s == 'IV' else s            # Stratum IV: the Closed Stacks' Forbidden bay (rule 1)
            left[s] = self.fill(name, ref, pos, yaw, left.get(s, []), self.lay_of(p), lambda f, b=bay: f'shelf:{room.id}/{b}/{f}',
                                lambda f, s=s: f'{room.id}.{s}.{f}', lead=(lead or {}).get(s) if i == cases_of[s][0] else None,
                                order=order.setdefault(s, {}), frac=1.0 if i == last_of.get(s) else frac_of.get(s, 1.0))
        if oversize and over_i is not None:
            p = room.L['pieces'][over_i]
            room.used.add(over_i)
            pos, yaw = room.E(*p['pos']), p['yaw']
            name = f'{room.title} Oversize Bay'
            ref = room.piece(relayout_apply.mesh_of(p), name, pos, yaw)
            ov_order = {}
            rest = self.fill(name, ref, pos, yaw, sorted(oversize, key=call_key), self.lay_of(p),
                             lambda f: f'shelf:{room.id}/oversize/{f}', lambda f: f'{room.id}.oversize.{f}', order=ov_order)
            refs = list(room.__dict__.get('spill_refs', []))
            for i in over_more:                               # an extra oversize case the stratum pass never saw
                if i not in strata and (room.L['pieces'][i]['mesh'] == 'SM_Bookcase_Oversize' or
                                        self.oversize_rows(room.L['pieces'][i])):
                    q = room.L['pieces'][i]
                    room.used.add(i)
                    qp = room.E(*q['pos'])
                    refs.append((room.piece(relayout_apply.mesh_of(q), f'{room.title} Oversize Bay case', qp, q['yaw']), qp, q['yaw'],
                                 q['mesh'], self.lay_of(q)))
            is_over = lambda t: t[3] == 'SM_Bookcase_Oversize' or any(r['form'] in 'fts' for r in t[4]['rows'])
            refs.sort(key=lambda t: not is_over(t))                     # the oversize cases first
            # the overflow: on through the other oversize cases (every form, its own rows), then form by form into the
            # free standard cases, each form from a fresh case (Bays.fill puts a form with no row on the octavo rows)
            while rest and refs and is_over(refs[0]):
                ref2, pos2, yaw2, _m, lay2 = refs.pop(0)
                rest = self.fill(name + ' case', ref2, pos2, yaw2, rest, lay2,
                                 lambda f: f'shelf:{room.id}/oversize/{f}', lambda f: f'{room.id}.oversize.{f}', order=ov_order)
            for f in sorted({row_form(b) for b in rest}, key=lambda x: 'qofts'.index(x) if x in 'qofts' else 9):
                mine = [b for b in rest if row_form(b) == f]
                while mine and refs:
                    ref2, pos2, yaw2, _m, lay2 = refs.pop(0)
                    # one run for the form whatever row it lands on (run(q) == run(o): fill numbers it as a shared run),
                    # numbered on from where the oversize cases left it, not from 0 again (two slots of one order: none)
                    o = {'_shared': ov_order.get(f, 0)}
                    mine = self.fill(name + ' case', ref2, pos2, yaw2, mine, lay2,
                                     lambda _f, f=f: f'shelf:{room.id}/oversize/{f}', lambda _f, f=f: f'{room.id}.oversize.{f}',
                                     order=o)
                    ov_order[f] = o['_shared'] - len(mine)
                if mine:
                    print(f'  {room.id}: {len(mine)} oversize books ({f}) past every case')
            room.__dict__['spill_refs'] = []


    def spread(self, room, strata, mine_of, slotted, over_more, over_free, along):
        """#250, THE BARE CASES (a shelf-fill count on main 23cf8a5e: 428 of 914 cases bare, every room ~1,000 books
        on 72-554 m of shelf; runs filled cases in order, so a few cases were full and the rest bare, and a run's tail left a
        case with a handful). Every free standard case of the room (art's "<Room> Bookcase"s) is given to a stratum (share),
        and each stratum's books spread over all its cases, a stratum's own past its need too.
        Returns ({stratum: frac}, {stratum: its last case}); adds the cases to strata and slotted."""
        P = room.L['pieces']
        busy = set(over_more) | ({over_free} if over_free is not None else set())
        own = {}
        for i in sorted(strata, key=along):
            if P[i]['mesh'] == 'SM_Bookcase_Standard' and i not in busy:
                own.setdefault(strata[i], []).append(i)
        own = {s: v for s, v in own.items() if mine_of.get(s)}
        if not own:
            return {}, {}
        # (never a case the room's own code has taken: the Catalogue Hall's Rolling Cases stand where its ring's first four were)
        pool = [i for i, p in enumerate(P) if p['mesh'] == 'SM_Bookcase_Standard' and i not in strata and i not in busy
                and p.get('stratum') is None and i not in room.used]
        # (Stratum IV: the Closed Stacks' Forbidden bay spreads over its own cases, and takes no other)
        frac_of, cases_of = self.share(room, own, mine_of, pool, list(busy), keep={'IV'}, order=along)
        last_of = {}
        for s, cases in cases_of.items():
            for i in cases:
                strata[i] = s
            slotted |= set(cases)
            last_of[s] = max(cases, key=along)
        return frac_of, last_of

    def share(self, room, own, books_of, pool, shelved=(), keep=(), order=None):
        """#250: give the free cases of `pool` to the groups of `own` ({key: [case index]}): each to the group with most
        books for its shelf (books_of[key]), the free case nearest the group's cases, never one in front of a shelved
        case nor one a shelved case stands in front of (its books out of reach); `keep`: groups that take none. Then
        each group's fill: the least share of each packed row's length (Bays.takes, as fill packs) that holds its books
        over all its cases, and a little more (the last case takes what is left). Run names and orders do not change:
        a run's books are numbered in call order whichever case they stand in, so a saved slot:<run>#<order> is the
        same book. order: the key the caller fills a group's cases by (else as given: own first, then given, nearest first).
        Returns ({key: frac}, {key: its cases, in that order})."""
        P = room.L['pieces']
        rows_ok = lambda i: any(r['form'] in ('o', 'q') for r in self.lay_of(P[i])['rows'])
        pool = [i for i in pool if rows_ok(i)]
        width = lambda bs: sum(book_thickness(b) + 0.004 for b in bs)
        cap = lambda i: sum(len(r['slot_positions']) * r['slot_pitch'] for r in self.lay_of(P[i])['rows'] if r['form'] in ('o', 'q'))
        cases = {k: list(v) for k, v in own.items() if books_of.get(k)}
        live = [k for k in cases if k not in keep and cases[k]]
        need = {k: width(books_of[k]) for k in live}
        have = {k: sum(cap(i) for i in cases[k]) for k in live}
        where = lambda i: (P[i]['pos'][0], P[i]['pos'][1], P[i]['pos'][2] * 10.0)    # (a case on its own floor first)
        shelved = list(shelved) + [i for v in cases.values() for i in v]
        given, faced = 0, 0
        while pool and live:
            k = max(live, key=lambda t: need[t] / max(have[t], 1e-6))
            mid = [sum(where(i)[a] for i in cases[k]) / len(cases[k]) for a in range(3)]
            pool.sort(key=lambda i: sum((where(i)[a] - mid[a]) ** 2 for a in range(3)))
            i = pool.pop(0)
            if self.blocks_a_face(room, i, shelved) or any(self.blocks_a_face(room, j, [i]) for j in shelved):
                faced += 1
                continue
            cases[k].append(i)
            shelved.append(i)
            have[k] += cap(i)
            given += 1
        frac_of = {}
        for k in cases:
            if order is not None:
                cases[k].sort(key=order)
            cs = cases[k]

            def holds(fr):
                left = books_of[k]
                for i in cs:
                    left = self.takes(self.lay_of(P[i]), left, fr)
                    if not left:
                        return True
                return False
            lo, hi = 0.0, 1.0
            if cs and holds(1.0):
                for _ in range(16):
                    m = (lo + hi) / 2
                    lo, hi = (lo, m) if holds(m) else (m, hi)
                frac_of[k] = min(1.0, hi * 1.02 + 0.005)
            else:
                frac_of[k] = 1.0
            print(f'  {room.id}: {k}: {len(books_of[k])} books over {len(cs)} cases, rows {frac_of[k]:.0%} full')
        if given or faced:
            print(f'  {room.id}: {given} free cases shared out, {faced} left free (in front of a shelved case, or one in front of them)')
        return frac_of, cases

    def shelf_row(self, ref, lay, books, run, start=0):
        """SHELF IDS (the director, 2026-12-21: "a shelf row should be able to hold any book regardless of call number, year, title ... we should
        be able to manually specify which book goes into which spot"): one case's slots for `books`, in the order given, each its
        own place -- rule id:<book>, run `run`, order start + k (its Shelf ID, "<run>#<order>", never shown) -- packed spine out by
        thickness along the case's rows top to bottom, a book on the first row from where it stands that it fits (its height and
        depth). No call number, year or title is read. Returns the books that did not fit."""
        rows = sorted((r for r in lay['rows'] if r['form'] != 's' and r['slot_positions']), key=lambda r: -r['top'])
        k, left = 0, []
        at = 0
        cursor = None
        while k < len(books):
            b = books[k]
            placed = False
            while at < len(rows):
                r = rows[at]
                xs = [sp[0] for sp in r['slot_positions']]
                pitch = r['slot_pitch']
                if cursor is None:
                    cursor = xs[0] + pitch / 2
                end = xs[-1] - pitch / 2
                t = book_thickness(b)
                if fits_row(b, r, lay) and cursor - t >= end - 1e-6:
                    obj('Shelf Slot', (round(cursor - t / 2, 4), r['top'], r['slot_positions'][0][2]),
                        {'MMSlot': {'rule': f"id:{b['id']}", 'run': run, 'order': start + k, 'radius': round(pitch * 0.6, 3),
                                    'row_puzzle': 0, **slot_clear(r, lay, True, pitch)}}, parent=ref, yaw=0)
                    cursor -= t + 0.004
                    placed = True
                    break
                if not fits_row(b, r, lay):                 # (too tall or deep for this row: the next row down that it fits, the
                    nxt = [j for j in range(at + 1, len(rows)) if fits_row(b, rows[j], lay)]   #  rows between left as they are)
                    if not nxt:
                        break
                    at, cursor = nxt[0], None
                    continue
                at, cursor = at + 1, None                   # this row is full
            if not placed:
                left = books[k:]
                break
            k += 1
        return left

    def landings(self, room, books, divisions):
        """THE LONG STAIR (writing: each landing case holds one division, going up, with its stratum bays):
        a landing's cases by stratum; the first case of each takes that landing's division in that stratum."""
        # A LANDING'S STRATUM FILLS ITS CASES IN TURN (the re-cut, 2026-12-02: only its first case took books, and the rest
        # of a division past one case had no home -- the slice's every-book-a-home check found the Paradoxes' volumes): the
        # cases of a (landing, stratum), each taking what the one before left
        groups = {}
        for i, p in enumerate(room.L['pieces']):
            s = p.get('stratum')
            if not (p['mesh'] == 'SM_Bookcase_Standard' and s is not None):
                continue
            groups.setdefault((int(round(p['pos'][2] / 3.0)), s), []).append(i)
        # A DIVISION'S STRATUM WITH NO CASE IS SAID (a dry run of the re-layout, 2026-12-06: with the Long Stair re-laid,
        # 8 of its 16 landing groups had no case, 560 books had no home, and nothing here said so)
        for L, d in sorted(divisions.items()):
            for s in sorted({call_parts(b['call'])[0].rstrip('h') for b in books if call_parts(b['call'])[1] == d
                             and row_form(b) not in ('f', 't', 's')}):
                if (L, s) not in groups:
                    n = sum(1 for b in books if call_parts(b['call'])[0].rstrip('h') == s and call_parts(b['call'])[1] == d
                            and row_form(b) not in ('f', 't', 's'))
                    print(f'  {room.id}: landing {L} stratum {s}: {n} books and no case of that stratum on the landing')
        for (L, s), idxs in sorted(groups.items(), key=lambda kv: (kv[0][0], str(kv[0][1]))):
            left, order = None, {}
            if L in divisions:
                d = divisions[L]
                left = sorted([b for b in books if call_parts(b['call'])[0].rstrip('h') == s and call_parts(b['call'])[1] == d
                               and row_form(b) not in ('f', 't', 's')], key=call_key)
            for k, i in enumerate(idxs):
                p = room.L['pieces'][i]
                room.used.add(i)
                pos, yaw = room.E(*p['pos']), p['yaw']
                name = f'{room.title} Landing {L} Bay {s}' + (' case' if k else '')
                fills = left is not None and (k == 0 or left)
                ref = room.piece(relayout_apply.mesh_of(p), name, pos, yaw, colliders=True if fills else 'box')
                if not fills:
                    continue
                # its room's books only (a bare call: rule would take your timeline's wing's 1.00 too)
                left = self.fill(name, ref, pos, yaw, left, self.lay_of(p), lambda f, s=s, d=d: f'shelf:{room.id}/{s}/*/{d}',
                                 lambda f, L=L, s=s: f'{room.id}.landing-{L}.{s}', order=order)
            if left:
                print(f'  {room.id}: landing {L} stratum {s}: {len(left)} books past its {len(idxs)} cases')
        # its folios, tablets and scrolls: the oversize case at the stair's foot (art 0433974), the Keeper's Order's rule 4
        oversize = sorted([b for b in books if row_form(b) in ('f', 't', 's')], key=call_key)
        oi = next((i for i, p in enumerate(room.L['pieces']) if p['mesh'] == 'SM_Bookcase_Oversize'), None)
        if oversize and oi is not None:
            p = room.L['pieces'][oi]
            room.used.add(oi)
            pos, yaw = room.E(*p['pos']), p['yaw']
            ref = room.piece(relayout_apply.mesh_of(p), f'{room.title} Oversize Bay', pos, yaw)
            self.fill(f'{room.title} Oversize Bay', ref, pos, yaw, oversize, self.lay_of(p),
                      lambda f: f'shelf:{room.id}/oversize/{f}', lambda f: f'{room.id}.oversize.{f}')
        elif oversize:
            print(f'  {room.id}: {len(oversize)} oversize books and no oversize case')


SPECIAL_LAMPS = {
    'Desk Lamp': {'light': {'shadows': 1}},
    'Hearth': {'fuel': '', 'flame': 'SM_FireFlames', 'flame_at': (0, -0.7, 0),
               'light': {'col_r': 1, 'col_g': 0.6, 'col_b': 0.24, 'flicker': 0.3, 'flicker_speed': 5}},
    'Paste Kitchen Lamp': {'fuel': 'candle', 'lit': 1, 'light': {'shadows': 1}},
}


def call_parts(call):
    p = [s.strip() for s in call.split('·')]
    return p[0], p[1], p[2], (p[3] if len(p) > 3 else '')


STRATA = {'0': 0, 'I': 1, 'II': 2, 'III': 3, 'IV': 4}


def shelf_key(b):
    """A book's place in the Keeper's Order exactly as the game ranks a run's books (src/logic/keepers_order.cpp
    shelf_order_cmp; call_parse): stratum, class, division -- one digit is tens, "6.7" is 70 and comes after "6.69" --
    then in Strata II and III the divergence year (a book with none first), the three-letter mark, the volume.
    THE GAME HOMES A RUN'S BOOKS BY THIS RANK (#279): a run laid out in any other order sent books home to places packed
    for others' thicknesses, and on a full row they stood into each other (1,861 neighbours in the house on main)."""
    s, cd, mark, form = call_parts(b['call'])
    s = s.rstrip('h')
    c, _, d = cd.partition('.')
    div = (int(d[0]) * 10 + (int(d[1]) if len(d) > 1 else 0)) if d else 0
    has_div = 'divergence' in b and s in ('II', 'III')
    return (STRATA.get(s, 9), int(c), div, 1 if has_div else 0, int(b['divergence']) if has_div else 0, mark.upper(),
            int((b.get('set') or {}).get('index', 0)))


def call_key(b):
    """The order a run's books are laid in: the game's (shelf_key); books the game cannot tell apart (the same key) by id,
    each laid as wide as the widest of them (pack_thickness), so whichever the game sends to which place, it fits."""
    return shelf_key(b) + (b['id'],)


TIE_W = {}            # book id -> the widest thickness among the books of its room with the same shelf_key (pack_thickness)


def ties_measure(books_by_room):
    """TIE_W for every room's books (#279)."""
    groups = {}
    for books in books_by_room.values():
        for b in books:
            if b.get('call'):                         # (a document or a thing: no call number, no place in a run)
                groups.setdefault((b.get('room'), shelf_key(b)), []).append(b)
    for g in groups.values():
        if len(g) > 1:
            w = max(book_thickness(x) for x in g)
            for x in g:
                TIE_W[x['id']] = w


def pack_thickness(b):
    """How much row a book's place is given: its own thickness, or the widest of the books it ties with (#279)."""
    return max(book_thickness(b), TIE_W.get(b['id'], 0.0))


ORD = ['first', 'second', 'third', 'fourth', 'fifth', 'sixth', 'seventh', 'eighth', 'ninth', 'tenth', 'eleventh']
BLANK = {'': 'SM_Book_Octavo', 'q': 'SM_Book_Quarto', 'c': 'SM_Book_CaseBox', 'f': 'SM_Book_Folio',
         's': 'SM_Book_Scroll', 't': 'SM_Book_Tablet'}
BLANK_HALF = {'SM_Book_Octavo': (0.02, 0.115, 0.077), 'SM_Book_Quarto': (0.025, 0.15, 0.12),
              'SM_Book_CaseBox': (0.05, 0.16, 0.12), 'SM_Book_CaseRound': (0.074, 0.174, 0.074),
              'SM_Book_Folio': (0.0325, 0.21, 0.148), 'SM_Book_Scroll': (0.0335, 0.0335, 0.1825),
              'SM_Book_Tablet': (0.015, 0.1, 0.07)}
def book_axes(mesh):
    """A book mesh's half sizes in THE BOOK CONVENTION (art/books/BINDINGS.md, art 6d8b678b: thickness x, height y,
    depth z; the spine on -z, the front cover on -x, the base at y 0) and the turn its mesh would need to meet it
    (SM_Book_CaseBox was modelled face-out, wide on x: it shelved "sideways", design ruling 2026-11-27c; art re-made it to the
    convention, so every book mesh now needs none; tools/check_book_dims.py holds it there). (half, mesh_yaw)"""
    hx, hy, hz = BLANK_HALF.get(mesh, (0.02, 0.115, 0.077))
    return ((hz, hy, hx), 90) if hz < hx else ((hx, hy, hz), 0)


STRATUM_TINT = {'0': (0.7, 0.55, 0.4), 'I': (0.95, 0.8, 0.35), 'II': (0.35, 0.7, 0.7), 'III': (0.65, 0.55, 0.95),
                'IV': (0.45, 0.1, 0.1)}
CURSE_WISPS = {'on': 0, 'rate': 6, 'lifetime': 2.5, 'speed': 0.12, 'spread': 60, 'turbulence': 0.25,
               'size': 0.05, 'size_end': 0.015, 'col_r': 0.55, 'col_g': 0.35, 'col_b': 0.9,
               'col_end_r': 0.2, 'col_end_g': 0.1, 'col_end_b': 0.5, 'alpha': 0.8, 'alpha_end': 0,
               'shape': 1, 'extent': 0.12, 'blend': 1, 'max': 64, 'emissive': 0.4}
SPELL_SPARKS = {'on': 0, 'rate': 0, 'lifetime': 0.8, 'speed': 0.6, 'spread': 180, 'turbulence': 0.1,
                'size': 0.03, 'size_end': 0.005, 'col_r': 0.95, 'col_g': 0.85, 'col_b': 0.5,
                'col_end_r': 0.4, 'col_end_g': 0.8, 'col_end_b': 0.6, 'alpha': 1, 'alpha_end': 0,
                'shape': 1, 'extent': 0.1, 'blend': 1, 'max': 128, 'emissive': 0.8}
DUST_MOTES = {'on': 1, 'rate': 30, 'lifetime': 9, 'speed': 0.02, 'spread': 180, 'gravity': 0, 'drag': 0.3,
              'turbulence': 0.08, 'size': 0.012, 'size_end': 0.012, 'col_r': 1, 'col_g': 0.95, 'col_b': 0.85,
              'col_end_r': 1, 'col_end_g': 0.95, 'col_end_b': 0.85, 'alpha': 0.7, 'alpha_end': 0, 'shape': 2,
              'extent': 6, 'blend': 1, 'lit': 1, 'max': 400}
EMBERS = {'on': 1, 'rate': 12, 'lifetime': 1.6, 'speed': 0.8, 'spread': 30, 'gravity': -1.5, 'drag': 0.5,
          'turbulence': 0.3, 'size': 0.02, 'size_end': 0.006, 'col_r': 1, 'col_g': 0.6, 'col_b': 0.2,
          'col_end_r': 1, 'col_end_g': 0.25, 'col_end_b': 0.05, 'alpha': 1, 'alpha_end': 0, 'blend': 1, 'lit': 0,
          'emissive': 3, 'max': 96}


# A LOOSE THING LIES ON WHAT HOLDS IT: its base this far over the floor, desk or shelf it is laid on (2 cm, it was seen to
# hover: a body is authored asleep, so it does not drop until it is touched)
FLOOR_LIFT = 0.002
DESK_TOP = 1.02        # the circulation desk's top: a horseshoe 0.74 to 1.34 m from its middle, open at the back
BASE_BELOW = {'SM_CandleBundle': 0.03}     # meshes whose lowest point lies under their origin

LOOSE_BODIES = []     # (its object.create op, collider half, mass, item id): every strewn book, set-down book and loose thing
DEALT = set()         # item ids whose place came from scatter: kept from one build to the next (tools/floor_places.py)
SCATTERED = set()     # (the points it gave, x and z)
LOOSE_TRACK = [False]  # (on from the things that are not books: place_extras and the slice's own)
LOOSE_IDS = set()      # the strewn mess and the set-down specials, documents too (they carry no MESS_ROT)


def _q_rot(q, v):
    x, y, z, w = q
    tx, ty, tz = 2 * (y * v[2] - z * v[1]), 2 * (z * v[0] - x * v[2]), 2 * (x * v[1] - y * v[0])
    return (v[0] + w * tx + (y * tz - z * ty), v[1] + w * ty + (z * tx - x * tz), v[2] + w * tz + (x * ty - y * tx))


def _obb(o, half):
    """A body's collider box in the world: (centre, axes, half). Its origin is its base; the box is half its height up."""
    q = o.get('rot') or [0, 0, 0, 1]
    n = math.sqrt(sum(c * c for c in q)) or 1.0
    q = [c / n for c in q]
    up = _q_rot(q, (0.0, half[1], 0.0))
    p = o['pos']
    return ((p[0] + up[0], p[1] + up[1], p[2] + up[2]), tuple(_q_rot(q, a) for a in ((1, 0, 0), (0, 1, 0), (0, 0, 1))), half)


def _sat_depth(A, B):
    """Two boxes' least overlap over the 15 separating axes (> 0: they interpenetrate by that much)."""
    d = tuple(B[0][k] - A[0][k] for k in range(3))
    def cross(a, b):
        return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
    best = 1e9
    for L in list(A[1]) + list(B[1]) + [cross(a, b) for a in A[1] for b in B[1]]:
        n = math.sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2])
        if n < 1e-6:
            continue
        L = (L[0] / n, L[1] / n, L[2] / n)
        ra = sum(A[2][i] * abs(A[1][i][0] * L[0] + A[1][i][1] * L[1] + A[1][i][2] * L[2]) for i in range(3))
        rb = sum(B[2][i] * abs(B[1][i][0] * L[0] + B[1][i][1] * L[1] + B[1][i][2] * L[2]) for i in range(3))
        best = min(best, ra + rb - abs(d[0] * L[0] + d[1] * L[1] + d[2] * L[2]))
        if best <= 0:
            return best
    return best


def unoverlap():
    """NOTHING LOOSE LAID INSIDE ANOTHER (physics, round 40's gate: 438 pairs of loose bodies interpenetrated as authored --
    lone books laid at a spot that was not clear, the toppled fan, scrolls' footprints, props laid after the mess -- and the
    solver parted each along the vertical, one book half into the floor, asleep): after everything is placed, the heaviest
    first, a body that meets one already settled here by more than a millimetre is lifted to lie on it."""
    order = sorted(range(len(LOOSE_BODIES)), key=lambda i: (-LOOSE_BODIES[i][2], i))
    grid, boxes, lifted, worst = {}, {}, 0, 0.0
    moved_ids = []
    def ext(B):
        return sum(B[2][i] * abs(B[1][i][1]) for i in range(3))
    def hits_at(o, half):
        A = _obb(o, half)
        r = math.sqrt(sum(h * h for h in half))
        out = []
        for gx in range(math.floor(A[0][0] - r - 1.0), math.floor(A[0][0] + r + 1.0) + 1):
            for gz in range(math.floor(A[0][2] - r - 1.0), math.floor(A[0][2] + r + 1.0) + 1):
                for j in grid.get((gx, gz), ()):
                    B, rb = boxes[j]
                    if sum((A[0][k] - B[0][k]) ** 2 for k in range(3)) <= (r + rb) ** 2 and _sat_depth(A, B) > 0.001:
                        out.append(j)
        return A, out
    def round_(B):
        """a scroll or a roll: two of its half extents alike and the third over twice them (it rolls from under a book)"""
        h = sorted(B[2])
        return h[1] <= h[0] * 1.2 and h[2] > 2 * h[1]
    def centred(A, B):
        """A's centre over the middle half of B's top (B's level axes): it lies on B and stays (heap()'s STABLE rule).
        Never on a round thing (round 41's settle: a Tablet Vault letter laid on a shelf roll, on its edge when woken)."""
        if round_(B):
            return False
        d = tuple(A[0][k] - B[0][k] for k in range(3))
        return all(abs(d[0] * B[1][a][0] + d[1] * B[1][a][1] + d[2] * B[1][a][2]) <= 0.5 * B[2][a]
                   for a in range(3) if abs(B[1][a][1]) < 0.5)
    avoid_of = {}
    def kept_out(room, A):
        """Its footprint (centre and corners) in the room's furniture and fixtures (the mess's own avoid rects: the
        statics this pass cannot see -- b86061de's triage: a book slid under the Memory Theatre's reading chair)."""
        if room is None:
            return False
        x, z = A[0][0], A[0][2]                          # (and off its floor: into a wall, or out past a round one)
        sq = getattr(room, 'floor_squares', None)
        if sq and not any(q[0] <= x <= q[2] and q[1] <= z <= q[3] for q in sq) or math.hypot(x - room.ox, z) > getattr(room, 'round', 1e9):
            return True
        if not getattr(room, 'avoid', None):
            return False
        g = avoid_of.get(id(room))
        if g is None or g[0] != len(room.avoid):
            g = avoid_of[id(room)] = (len(room.avoid), _RectGrid(room.avoid))
        r = math.hypot(*sorted(A[2])[1:])
        pts = [(A[0][0], A[0][2])] + [(A[0][0] + r * math.cos(t), A[0][2] + r * math.sin(t)) for t in (0.0, 1.571, 3.142, 4.712)]
        return any(a[0] <= x <= a[2] and a[1] <= z <= a[3] for x, z in pts for a in g[1].at(x, z))
    def slide(o, half, room=None, rings=20):
        """Along the floor, rings 0.1 m apart to 2 m (rings): the nearest clear spot (False, it stays, when there is none)."""
        x0, z0 = o['pos'][0], o['pos'][2]
        for ring in range(1, rings + 1):
            for k_ in range(16):
                a_ = 2 * math.pi * (k_ + 0.5 * (ring % 2)) / 16
                o['pos'][0], o['pos'][2] = round(x0 + 0.1 * ring * math.cos(a_), 4), round(z0 + 0.1 * ring * math.sin(a_), 4)
                A_, h_ = hits_at(o, half)
                if not h_ and not kept_out(room, A_):
                    return True
        o['pos'][0], o['pos'][2] = x0, z0
        return False
    slid = centred_n = 0
    y_laid = {}
    for i in order:
        o, half, _m, _id, room_ = LOOSE_BODIES[i]
        y_laid[i] = o['pos'][1]
        moved = False
        tried_slide = tried_centre = False
        for _round in range(24):
            A, hits = hits_at(o, half)
            if not hits:
                break
            top = max(hits, key=lambda j: boxes[j][0][0][1] + ext(boxes[j][0]))
            B = boxes[top][0]
            lift = B[0][1] + ext(B) - (A[0][1] - ext(A)) + 0.0005
            # STABLE OR NOT AT ALL (physics, 541ddb57's triage: 6 lifted books tipped on end when woken -- one across a
            # satchel's edge, some across two books): lifted only onto the middle half of what it then lies on, and never
            # past 0.3 m; else slid along the floor to a clear spot, else moved onto that thing's middle
            if lift <= 0.3 and centred(A, B):
                if lift > 0.2:
                    print(f'  (unoverlap: {_id} lifted {lift:.2f} m, onto {LOOSE_BODIES[top][3]})')
                o['pos'][1] = round(o['pos'][1] + lift, 4)
                worst = max(worst, lift)
                moved = True
                continue
            if not tried_slide:
                tried_slide = True
                if slide(o, half, room_):
                    slid += 1
                    moved = True
                    break
            if not tried_centre and lift <= 0.3 and not round_(B):
                tried_centre = True
                o['pos'][0] = round(o['pos'][0] + B[0][0] - A[0][0], 4)
                o['pos'][2] = round(o['pos'][2] + B[0][2] - A[0][2], 4)
                centred_n += 1
                moved = True
                continue
            print(f'  (unoverlap: {_id} lifted {lift:.2f} m, off the middle of {LOOSE_BODIES[top][3]}: nowhere better)')
            o['pos'][1] = round(o['pos'][1] + lift, 4)
            worst = max(worst, lift)
            moved = True
        lifted += moved
        if moved:
            moved_ids.append(i)
        A = _obb(o, half)
        r = math.sqrt(sum(h * h for h in half))
        boxes[i] = (A, r)
        grid.setdefault((math.floor(A[0][0]), math.floor(A[0][2])), []).append(i)
    # (round 41's settle: a moved body that ends lying off the middle of what holds it up tips on its end when woken --
    #  a Little Theatre volume 0.19 m off the one book under it, a Tablet Vault letter on a shelf roll): moved onto the
    #  middle of the one it lies on if that is clear, else back down and slid along the floor to a clear spot
    def cells(A, r):
        for gx in range(math.floor(A[0][0] - r - 1.0), math.floor(A[0][0] + r + 1.0) + 1):
            for gz in range(math.floor(A[0][2] - r - 1.0), math.floor(A[0][2] + r + 1.0) + 1):
                yield (gx, gz)
    def supports(i):
        A, r = boxes[i]
        low = (tuple(A[0][k] - (0.003 if k == 1 else 0) for k in range(3)), A[1], A[2])
        out = []
        for c_ in cells(A, r):
            for j in grid.get(c_, ()):
                if j != i and j not in out and _sat_depth(low, boxes[j][0]) > 0 and                         abs(boxes[j][0][0][1] + ext(boxes[j][0]) - (A[0][1] - ext(A))) < 0.004:
                    out.append(j)
        return out
    def unplace(i):
        A, _r = boxes.pop(i)
        grid[(math.floor(A[0][0]), math.floor(A[0][2]))].remove(i)
    def replace_(i):
        o_, half_ = LOOSE_BODIES[i][0], LOOSE_BODIES[i][1]
        A = _obb(o_, half_)
        boxes[i] = (A, math.sqrt(sum(h * h for h in half_)))
        grid.setdefault((math.floor(A[0][0]), math.floor(A[0][2])), []).append(i)
    def held_down(i):
        """something lies on it (moved, that thing would hang in the air: round 41's gate on a30f07ee, a Little Theatre volume
        0.17 m up over nothing, its book slid away from under it, on end when woken)"""
        Ai = boxes[i][0]
        lid = ((Ai[0][0], Ai[0][1] + 0.003, Ai[0][2]), Ai[1], Ai[2])
        return any(j != i and _sat_depth(lid, boxes[j][0]) > 0.0015 for c_ in cells(Ai, boxes[i][1]) for j in grid.get(c_, ()))
    recentred = reslid = 0
    _pass_of = {}
    for i in [i for _pass in range(3) for i in sorted(moved_ids, key=lambda i: boxes[i][0][0][1])]:
        _pass_of[i] = _pass_of.get(i, -1) + 1             # (a second look slides it further: 4 m)
        under = supports(i)
        if not under or any(centred(boxes[i][0], boxes[j][0]) for j in under) or held_down(i):
            continue
        o, half, _m, _id, room_ = LOOSE_BODIES[i]
        keep = list(o['pos'])
        unplace(i)
        done_ = False
        if len(under) == 1 and not round_(boxes[under[0]][0]):
            A = _obb(o, half)
            B = boxes[under[0]][0]
            o['pos'][0] = round(o['pos'][0] + B[0][0] - A[0][0], 4)
            o['pos'][2] = round(o['pos'][2] + B[0][2] - A[0][2], 4)
            A_, h_ = hits_at(o, half)
            if not h_ and not kept_out(room_, A_):
                done_ = True
                recentred += 1
        if not done_:
            o['pos'][:] = keep
            o['pos'][1] = y_laid[i]
            A_, h_ = hits_at(o, half)
            if (not h_ and not kept_out(room_, A_)) or slide(o, half, room_, 40 if _pass_of[i] else 20):
                done_ = True
                reslid += 1
        if not done_:
            o['pos'][:] = keep
        replace_(i)
    # LAST, A PERCH (round 41's gate on a30f07ee: the Little Theatre volume and the Tablet Vault letter were still on end when
    # woken -- their floors full, no slide found a spot): set on the middle of the nearest flat thing in its room with a clear
    # top, at most 0.5 m up; every settled body is looked at, not only the moved (the heap laid some)
    def flat(B):
        return not round_(B) and any(abs(B[1][a][1]) > 0.9 and B[2][a] <= min(B[2]) + 1e-6 for a in range(3))
    perched = left = 0
    for i in sorted(boxes, key=lambda i: boxes[i][0][0][1]):
        under = supports(i)
        if not under or any(centred(boxes[i][0], boxes[j][0]) for j in under):
            continue
        o, half, _m, _id, room_ = LOOSE_BODIES[i]
        if held_down(i):
            left += 1                                    # something lies on it: moved, that would fall
            print(f'  (unoverlap: {_id} rests off the middle of ' + ', '.join(LOOSE_BODIES[j][3] for j in under) + ', held down)')
            continue
        keep = list(o['pos'])
        floor_y = min(y_laid.get(i, keep[1]), keep[1])
        unplace(i)
        A0 = _obb(o, half)
        near_ = sorted((j for j in boxes if LOOSE_BODIES[j][4] is room_ and flat(boxes[j][0])
                        and boxes[j][0][0][1] + ext(boxes[j][0]) <= floor_y + 0.5
                        and math.hypot(boxes[j][0][0][0] - A0[0][0], boxes[j][0][0][2] - A0[0][2]) < 4.0),
                       key=lambda j: math.hypot(boxes[j][0][0][0] - A0[0][0], boxes[j][0][0][2] - A0[0][2]))
        done_ = False
        for j in near_[:60]:
            B = boxes[j][0]
            o['pos'][:] = keep
            A = _obb(o, half)
            o['pos'][0] = round(o['pos'][0] + B[0][0] - A[0][0], 4)
            o['pos'][2] = round(o['pos'][2] + B[0][2] - A[0][2], 4)
            o['pos'][1] = round(o['pos'][1] + B[0][1] + ext(B) - (A[0][1] - ext(A)) + 0.0005, 4)
            A_, h_ = hits_at(o, half)
            if not h_ and not kept_out(room_, A_) and centred(A_, B):
                done_ = True
                perched += 1
                break
        if not done_:
            o['pos'][:] = keep
        replace_(i)
        if not done_:
            left += 1
            print(f'  (unoverlap: {_id} rests off the middle of ' + ', '.join(LOOSE_BODIES[j][3] for j in under) + ')')
    print(f'unoverlap: off the middle of what holds them up: {recentred} moved onto its middle, {reslid} slid along the floor, '
          f'{perched} perched on a flat thing near, {left} left')
    # NOTHING HANGING: a body lifted onto another that then moved -- back down to where it was laid if that is clear, else
    # slid along the floor from there; the lowest first, so one dropped can hold the next
    # (a heap's book was laid on the one under it, which the pass above may have slid away: its floor is its heap's)
    dropped = hanging = 0
    for i in [i for _pass in range(3) for i in sorted(boxes, key=lambda i: boxes[i][0][0][1])]:   # (one set down: the next)
        o, half, _m, _id, room_ = LOOSE_BODIES[i]
        A = boxes[i][0]
        if _id in MESS_FLOOR:
            down = (A[0][1] - ext(A)) - MESS_FLOOR[_id] - 0.0005
        else:
            down = o['pos'][1] - y_laid[i]
        if down <= 0.002 or supports(i):
            continue
        keep = list(o['pos'])
        unplace(i)
        o['pos'][1] = round(o['pos'][1] - down, 4)
        A_, h_ = hits_at(o, half)
        if (not h_ and not kept_out(room_, A_)) or slide(o, half, room_, 40):
            dropped += 1
        else:
            o['pos'][:] = keep
            hanging += 1
            print(f'  (unoverlap: {_id} hangs {down:.2f} m over nothing: nowhere to set it down)')
        replace_(i)
    print(f'unoverlap: {dropped} hanging over nothing set back down, {hanging} still hanging')
    print(f'unoverlap: {len(LOOSE_BODIES)} loose bodies, {lifted} moved off what they were laid in ({slid} slid along the floor, {centred_n} moved onto '
          f'the middle of what they met, the rest lifted onto it; the most {worst:.3f} m)')


def on_its_back(yaw):
    """The turn of a card, a board or a sheet, made standing with its face to -Z, laid on its back: its face up."""
    return q_mul(q_yaw(yaw), q_pitch(90))


CARD = (0.0625, 0.0375, 0.004)        # the catalogue card's half sizes, standing (4 mm: thinner, a body falls through a floor)


def rigid_item(room, name, item_id, mesh_name, mr, pos, yaw, half, mass, curse=False, radius=0.12, extra=None, parts=None,
               mesh_yaw=0, cover=None, flat=False, middle=None):
    """An item as a RIGID BODY (advanced model): MMItem + RigidBody on the object (its origin at its
    base), its box collider on a child at half its height; a child per extra mesh part. `extra`: more
    components (an MMReveal for a thing that appears when a puzzle gives it). `flat`: a thin thing made standing, laid on
    its back at `pos` (`half` is as it stands; `middle`: the height of its middle over its origin, when not half[1])."""
    k = KIT.get(mesh_name)
    ref = newref(name)
    if (round(pos[0], 4), round(pos[2], 4)) in SCATTERED:
        DEALT.add(item_id)
    pos = (pos[0], pos[1] + BASE_BELOW.get(mesh_name, 0.0), pos[2])
    if flat:                                          # (its middle over the spot: its origin is its foot, half its height off)
        pos = at((pos[0], pos[1] + half[2], pos[2]), yaw, (0, 0, -(half[1] if middle is None else middle)))
    comps = {'MeshRenderer': dict(mr, mesh=k['parts'][0] if k else mesh_name),
             'MMItem': dict({'item_id': item_id, 'radius': radius, 'half_h': 0},
                           **({'cover': cover + 1} if cover is not None else {})),
             'RigidBody': {'mass': round(max(0.05, mass), 3), 'friction': 0.7, 'restitution': 0.05,
                           'lin_damping': 0.2, 'ang_damping': 0.4, 'layer': 1, 'start_asleep': 1}}
    comps.update(extra or {})
    child_mr = comps.pop('MeshRenderer') if mesh_yaw else None   # a mesh off the book convention: on a child, turned
    if flat:
        o_ = obj(name, pos, comps, parent=room.root, ref=ref, rot=on_its_back(yaw))
    elif item_id in MESS_ROT:
        o_ = obj(name, pos, comps, parent=room.root, ref=ref, rot=MESS_ROT[item_id])
    elif (SEAT_ROT.get(item_id) or SEAT_ROT.get(item_id.rsplit('.v', 1)[0])):    # (keyed by the work; the item is its volume)
        o_ = obj(name, pos, comps, parent=room.root, ref=ref, rot=SEAT_ROT.get(item_id) or SEAT_ROT[item_id.rsplit('.v', 1)[0]])
    else:
        o_ = obj(name, pos, comps, parent=room.root, ref=ref, yaw=yaw)
    if LOOSE_TRACK[0] or item_id in MESS_ROT or item_id in LOOSE_IDS:          # a loose thing on the floor or set down: the overlap pass's (unoverlap)
        LOOSE_BODIES.append((o_, tuple(half), float(mass), item_id, room))
    if child_mr:
        obj('~0', (0, 0, 0), {'MeshRenderer': child_mr}, parent=ref, yaw=mesh_yaw)
    obj('body', (0, half[1] if middle is None else middle, 0), {'Collider': {'shape': 1, 'half_x': half[0], 'half_y': half[1], 'half_z': half[2]}},
        parent=ref)
    for i, part in enumerate((k['parts'] if k else [])[1:], 1):
        if part in HIDDEN_PARTS:
            continue
        obj(f'~{i}', (0, 0, 0), {'MeshRenderer': dict(mr, mesh=part)}, parent=ref, yaw=mesh_yaw)
    nk = len(k['parts']) if k else 1
    for i, (local, pmr) in enumerate(parts or [], 1):      # more meshes on the body (a volume's numeral plate, its band)
        # (one at the body's origin is a "~N" part, as the kit's own: the hands carry it with the thing, src/mm_player.cpp
        #  each_drawn_part; one set off it stays "+N", drawn only where the thing lies)
        obj(f'~{nk - 1 + i}' if tuple(local) == (0.0, 0.0, 0.0) else f'+{i}', local, {'MeshRenderer': pmr}, parent=ref)
    if HAS_FX and curse:
        obj(f'{name} FX', (0, 0.12, 0), {'ParticleEmitter': dict(CURSE_WISPS)}, parent=ref)
    return ref


def row_gap(books, k, width):
    """The gap between a row's books, from books[k] on, in `width` metres: 4 mm, unless a puzzle's work (PUZZLE_SETS) would break over
    the row's end with some of its volumes on it; then the widest of 3 and 2 mm at which all of them stand on this row."""
    def fits(g):
        used, n = 0.0, k
        while n < len(books) and used + pack_thickness(books[n]) <= width + 1e-6:
            used += pack_thickness(books[n]) + g
            n += 1
        return n
    n = fits(0.004)
    if not (k < n < len(books)) or books[n].get('book') not in PUZZLE_SETS or books[n - 1].get('book') != books[n].get('book'):
        return 0.004
    work, last = books[n].get('book'), n
    while last + 1 < len(books) and books[last + 1].get('book') == work:
        last += 1
    for g in (0.003, 0.002):
        if fits(g) > last:
            return g
    return 0.004


def book_thickness(b):
    """How much shelf a book takes standing spine out (metres): its binding's thickness class, its painted cover's
    blank, or its form's blank."""
    # (the mesh place_book gives it, chosen the same way: #279, a volume in its binding laid as thick as a display board
    #  it never wears stood 4 mm into its neighbours)
    if b['id'] in BINDINGS and BINDINGS[b['id']]['mesh'] in KIT and not (b['id'] in DISPLAY and DISPLAY[b['id']]['mesh'] in KIT):
        return int(BINDINGS[b['id']]['mesh'].rsplit('_', 1)[1]) / 1000.0
    if b['id'] in DISPLAY and DISPLAY[b['id']].get('mesh') in BLANK_HALF:
        return book_axes(DISPLAY[b['id']]['mesh'])[0][0] * 2
    cv = COVERS.get(b['id'])
    if cv and cv.get('mesh') in BLANK_HALF:
        return book_axes(cv['mesh'])[0][0] * 2
    form = call_parts(b['call'])[3] if b.get('call') else ''
    return book_axes(BLANK.get(form, 'SM_Book_Octavo'))[0][0] * 2


def x_form(mesh):
    """Reaction Mass's volumes (SM_Vol_X_<Style>_<cm>_<mm>): their height from the name, 0.22 m deep; None for any other."""
    if not mesh.startswith('SM_Vol_X_'):
        return None
    return {'height_m': int(mesh.split('_')[-2]) / 100.0, 'width_m': 0.22}


def book_half(b):
    """A book's half sizes as place_book builds its body: (thickness, height, width) / 2, its origin at its base."""
    if b['id'] in BINDINGS and BINDINGS[b['id']]['mesh'] in KIT and not (b['id'] in DISPLAY and DISPLAY[b['id']]['mesh'] in KIT):
        bd = BINDINGS[b['id']]
        fm = x_form(bd['mesh']) or FORMATS.get(bd['format'], {'height_m': 0.23, 'width_m': 0.15})
        return (book_thickness(b) / 2, fm['height_m'] / 2, fm['width_m'] / 2)
    cv = DISPLAY.get(b['id']) or COVERS.get(b['id'])
    form = call_parts(b['call'])[3] if b.get('call') else ''
    return book_axes(cv['mesh'] if cv else BLANK.get(form, 'SM_Book_Octavo'))[0]


_PROXIES = {}


def COLLIDER_PROXIES(mesh):
    """A kit piece's collision proxies (project/assets/<mesh>.colliders.json, tools/import_kit.py): name, half, pos, rot"""
    if mesh not in _PROXIES:
        try:
            _PROXIES[mesh] = json.load(open(os.path.join(ROOT, 'project', 'assets', mesh + '.colliders.json'), encoding='utf-8')).get('list', [])
        except (OSError, ValueError):
            _PROXIES[mesh] = []
    return _PROXIES[mesh]


# A WALL OVER A SHAFT (the Vestibule: its west and south panelled walls stand on the Undercroft shaft's edges, and their
# collision, 0.15 m each side of the wall line, reached into the shaft over the hatch spiral: a keeper on the spiral's outer
# band hit it): over a 2 m cell that holds a stair built below the floor, a thin wall's box keeps only its far side of the
# wall line; the rest of the wall is as before. (centre, half) per box, in the room's frame
SHAFT_CELL = 1.0


def wall_trims(mesh, pos, yaw, stairs_below):
    pr = COLLIDER_PROXIES(mesh)
    if len(pr) != 1 or pr[0].get('shape') != 'box' or pr[0]['half'][2] > 0.2 or abs(pr[0]['pos'][0]) > 1e-6 \
            or abs(pr[0]['pos'][2]) > 1e-6:
        return None
    hx, hy, hz = pr[0]['half']
    py = pr[0]['pos'][1]
    spans = []
    for s in stairs_below:
        lx, _, lz = rot_y(-yaw, (s[0] - pos[0], 0.0, s[2] - pos[2]))
        a, b = max(-hx, lx - SHAFT_CELL), min(hx, lx + SHAFT_CELL)
        if abs(lz) <= SHAFT_CELL + 0.3 and b > a + 1e-6:
            spans.append((a, b, -1 if lz > 0 else 1))         # keep the side away from the shaft
    if not spans:
        return None
    cuts = sorted({-hx, hx, *[v for a, b, _ in spans for v in (a, b)]})
    out = []
    for a, b in zip(cuts, cuts[1:]):
        m = (a + b) / 2
        side = next((sg for a0, b0, sg in spans if a0 <= m <= b0), 0)
        lz, h = (side * hz / 2, hz / 2) if side else (0.0, hz)
        out.append((at(pos, yaw, (m, py, lz)), (round((b - a) / 2, 4), hy, round(h, 4))))
    return out


def ground_boxes(tiles, below=()):
    """The ground's boxes from its floor tiles (x0, x1, z0, z1): ONE box over all of them (the collider budget), unless
    a gap the tiles leave opens onto something built BELOW the floor (`below`: the plan points of the room's pieces under
    it, a shaft and its stair; the Vestibule's Undercroft: the stair probe met the one box 1.94 m over the
    hatch spiral with the trapdoor open). Then the box is cut into a few rectangles round those holes. Every other gap
    (a room that is no rectangle, a pit nothing stands in) stays covered, as before."""
    if not tiles:
        return []
    xs = sorted({v for t in tiles for v in (round(t[0], 4), round(t[1], 4))})
    zs = sorted({v for t in tiles for v in (round(t[2], 4), round(t[3], 4))})
    nx, nz = len(xs) - 1, len(zs) - 1
    cov = [[any(t[0] - 1e-4 <= (xs[i] + xs[i + 1]) / 2 <= t[1] + 1e-4 and t[2] - 1e-4 <= (zs[j] + zs[j + 1]) / 2 <= t[3] + 1e-4
                for t in tiles) for j in range(nz)] for i in range(nx)]
    hole = {(i, j) for i in range(nx) for j in range(nz) if not cov[i][j]
            and any(xs[i] < bx < xs[i + 1] and zs[j] < bz < zs[j + 1] for bx, bz in below)}
    solid = [[(i, j) not in hole for j in range(nz)] for i in range(nx)]
    if all(all(col) for col in solid):
        return [(xs[0], xs[-1], zs[0], zs[-1])]
    boxes, used = [], [[False] * nz for _ in range(nx)]
    for i in range(nx):                                   # greedy: a run along z, then as far along x as it holds
        for j in range(nz):
            if not solid[i][j] or used[i][j]:
                continue
            j1 = j
            while j1 + 1 < nz and solid[i][j1 + 1] and not used[i][j1 + 1]:
                j1 += 1
            i1 = i
            while i1 + 1 < nx and all(solid[i1 + 1][k] and not used[i1 + 1][k] for k in range(j, j1 + 1)):
                i1 += 1
            for a in range(i, i1 + 1):
                for b in range(j, j1 + 1):
                    used[a][b] = True
            boxes.append((xs[i], xs[i1 + 1], zs[j], zs[j1 + 1]))
    return boxes


# THE KEEPER WALKS THE RAMP, A THING RESTS ON THE TREADS (FP-4, the playtest 2026-12-12: a candlestick dropped on the
# stair stood sunk in a step, its feet out of the riser; the flight's one collider is a wedge under the step noses, half a
# riser below the front of every tread). The ramp stays for the keeper (his sweep and his ground ray, MASK_STATIC: layer
# 0) on an immovable body whose mask leaves out the items' layer (31: every item's RigidBody); the steps are a second
# immovable body on layer 30, one box a step, that the items meet and the keeper's queries do not. The kit's stair (art/
# kit_spec.json): climbs +Z from its origin, `steps` treads of `going`, `rise` high, `width` wide.
STAIR_TREADS = {'SM_Stair_Grand_3m': (2.4, 3.0, 18, 0.3), 'SM_Stair_Straight': (1.2, 3.0, 17, 0.28)}
ITEM_LAYER, TREAD_LAYER = 31, 30


def bitmask(bits):
    """A RigidBody mask (a bit set, signed 32-bit) as an op value: the op multiplies every number by 1000."""
    v = bits & 0xFFFFFFFF
    return (v - (1 << 32) if v >= 1 << 31 else v) / 1000


def ramp_toe(c):
    """The kit's ramp wedge with a TOE (FP-4, the stair probe 2026-12-14: the wedge runs under the step noses, so its
    foot is a riser-high lip at the first nose and the keeper popped up 16.7 cm onto it in one frame). The slope through
    the noses is carried on down to the floor, a toe of lip / slope in front of the flight (0.32 m on the grand stair,
    0.30 m on the straight one), so the keeper walks on. The hull (micrometres, its own frame: the foot at +z, the floor
    at -y) becomes a three-sided prism; its box half grows to hold the toe. Returns (hull string, half)."""
    pts = [int(v) for v in c['hull'].split('|')[0].split()]
    P = [pts[i:i + 3] for i in range(0, len(pts), 3)]
    xs = sorted({p[0] for p in P}); x0, x1 = xs[0], xs[-1]
    zf, zb = max(p[2] for p in P), min(p[2] for p in P)          # the foot's z, the top's z
    yb = min(p[1] for p in P)                                     # the floor
    yt = max(p[1] for p in P if p[2] == zb)                       # the top of the flight
    lip = max(p[1] for p in P if p[2] == zf)                      # the foot's lip (the first nose)
    if lip <= yb:
        return c['hull'], c['half']
    toe = round((lip - yb) * (zf - zb) / (yt - lip))              # carried down the same slope to the floor
    zt = zf + toe
    V = [(x0, yb, zt), (x0, yt, zb), (x0, yb, zb), (x1, yb, zt), (x1, yt, zb), (x1, yb, zb)]
    F = [(0, 1, 2), (3, 5, 4), (0, 3, 4, 1), (1, 4, 5, 2), (0, 2, 5, 3)]   # sides, slope, back, floor: wound outward
    hull = ' '.join(f'{v[0]} {v[1]} {v[2]}' for v in V) + ' | ' + ', '.join(' '.join(map(str, f)) for f in F)
    half = [c['half'][0], c['half'][1], round(max(abs(zt), abs(zb)) / 1e6, 4)]
    return hull, half


def stair_colliders(mesh, ref):
    W, R, n, go = STAIR_TREADS[mesh]
    r = R / n
    proxies = COLLIDER_PROXIES(mesh)
    ramp = [c for c in proxies if c['name'].endswith('_Ramp')]
    op({'op': 'collider.from_mesh', 'id': ref, 'colliders': [c for c in proxies if not c['name'].endswith('_Ramp')]})
    for c in ramp:
        hull, half = ramp_toe(c)
        obj(c['name'], c['pos'], {'Collider': {'shape': 3, 'half_x': half[0], 'half_y': half[1], 'half_z': half[2]},
                                  'ConvexHull': {'points': hull},
                                  'RigidBody': {'mass': 0, 'layer': 0, 'mask': bitmask(~(1 << ITEM_LAYER)), 'start_asleep': 1}},
            parent=ref, rot=c.get('rot'))
    treads = newref('Stair Treads')
    obj('Stair Treads', (0, 0, 0), {'RigidBody': {'mass': 0, 'friction': 0.6, 'layer': TREAD_LAYER / 1000, 'start_asleep': 1}},
        parent=ref, ref=treads)
    for i in range(n):                                   # a riser-high slab a step: the tread's top (i + 1) r
        obj(f'Tread {i + 1}', (0, (i + 0.5) * r, (i + 0.5) * go),
            {'Collider': {'shape': 1, 'half_x': round(W / 2, 4), 'half_y': round(r / 2, 4), 'half_z': round(go / 2, 4)}}, parent=treads)


# THE SPIRAL STAIRS' RAMP (FP-4 follow-up): a spiral's colliders were its treads, one hull a step
# (18.75 cm on the oak spiral, 21.4 cm on the iron ones), and the keeper's ground ray popped him up a riser at every
# step. Now it is split as the straight flights are: the step hulls go on an immovable body on the treads' layer (30:
# items rest on them, the keeper's queries never see them), and under the keeper is a helical ramp, a run of thin
# slanted slabs, SPIRAL_SUB to a step, on an immovable layer-0 body whose mask leaves out the items' layer. The ramp
# runs along the treads' BACK edges, h = r p at p steps round from the first step's leading edge: from the floor at the
# first step to the storey (SPIRAL_STOREY) at the last step's back edge, never above a tread's top, so a thing resting
# on a tread is never inside it (the slice's inside-statics check, an earlier gate: the Long Stair's spectacles inside the
# nose-line ramp's slab). Where the treads stop short of the storey (the hatch spiral: the floor's edge is its last
# step) the ramp runs on round to it. Each slab is planar (its outer edge exact, the axis at the mean: a seam of
# r / SPIRAL_SUB at the column, nothing at the rim), and every slab of the same slope is one hull string, turned into
# place, so a spiral adds one or two hulls to the cache.
SPIRAL_STOREY = {'SM_Stair_Spiral': 3.0, 'SM_Stair_Spiral_Iron': 3.0, 'SM_Stair_Spiral_Iron_Hatch': 3.0}
SPIRAL_SUB, SPIRAL_SLAB = 4, 0.12


def q_rotate(q, p):
    """A point turned by an (x, y, z, w) quaternion."""
    x, y, z, w = q
    px, py, pz = p
    tx, ty, tz = 2 * (y * pz - z * py), 2 * (z * px - x * pz), 2 * (x * py - y * px)
    return (px + w * tx + y * tz - z * ty, py + w * ty + z * tx - x * tz, pz + w * tz + x * ty - y * tx)


def hull_string(V, F):
    """A ConvexHull string (micrometres) from points and face loops, each loop wound outward (Newell's normal)."""
    cen = [sum(v[k] for v in V) / len(V) for k in range(3)]
    loops = []
    for f in F:
        n = [0.0, 0.0, 0.0]
        for i in range(len(f)):
            a, b = V[f[i]], V[f[(i + 1) % len(f)]]
            n[0] += (a[1] - b[1]) * (a[2] + b[2]); n[1] += (a[2] - b[2]) * (a[0] + b[0]); n[2] += (a[0] - b[0]) * (a[1] + b[1])
        fc = [sum(V[j][k] for j in f) / len(f) for k in range(3)]
        loops.append(list(f) if sum(n[k] * (fc[k] - cen[k]) for k in range(3)) > 0 else list(reversed(f)))
    return (' '.join(f'{round(v[0] * 1e6)} {round(v[1] * 1e6)} {round(v[2] * 1e6)}' for v in V) + ' | '
            + ', '.join(' '.join(map(str, f)) for f in loops))


def spiral_steps(mesh):
    """A spiral's treads from its proxies, in the piece's frame: (r, outer radius, the first step's leading angle, the
    signed turn a step, the number of steps)."""
    steps = []
    for c in COLLIDER_PROXIES(mesh):
        m = re.match(r'COL_(?!.*_Rail_).*_(\d+)$', c['name'])   # (a tread; never the iron spirals' rail slabs, COL_..._Rail_k)
        if not m or not c.get('hull'):
            continue
        n = [int(v) for v in c['hull'].split('|')[0].split()]
        q = c.get('rot') or (0, 0, 0, 1)
        P = [tuple(c['pos'][k] + q_rotate(q, (n[i] / 1e6, n[i + 1] / 1e6, n[i + 2] / 1e6))[k] for k in range(3))
             for i in range(0, len(n), 3)]
        steps.append((int(m.group(1)), P))
    steps.sort()
    Ps = [P for _, P in steps]
    R = max(math.hypot(p[0], p[2]) for P in Ps for p in P)
    r = max(p[1] for p in Ps[0]) - min(p[1] for p in Ps[0])

    def angles(P):
        return sorted({round(math.atan2(p[2], p[0]), 6) for p in P if math.hypot(p[0], p[2]) > 0.5 * R})

    def mid(P):
        a = [math.atan2(p[2], p[0]) for p in P if math.hypot(p[0], p[2]) > 0.5 * R]
        return math.atan2(sum(math.sin(t) for t in a), sum(math.cos(t) for t in a))

    turn = math.atan2(math.sin(mid(Ps[1]) - mid(Ps[0])), math.cos(mid(Ps[1]) - mid(Ps[0])))   # the signed turn a step
    a0 = mid(Ps[0]) - turn / 2                                                                  # the first leading edge
    return r, R, a0, turn, len(Ps)


def spiral_colliders(mesh, ref):
    proxies = COLLIDER_PROXIES(mesh)
    steps = [c for c in proxies if re.match(r'COL_(?!.*_Rail_).*_\d+$', c['name'])]   # (the rail slabs stay the world's, with the column)
    rest = [c for c in proxies if c not in steps]
    if rest:                                              # the iron spirals' column: the world's, for everyone
        op({'op': 'collider.from_mesh', 'id': ref, 'colliders': rest})
    treads = newref('Stair Treads')
    obj('Stair Treads', (0, 0, 0), {'RigidBody': {'mass': 0, 'friction': 0.6, 'layer': TREAD_LAYER / 1000, 'start_asleep': 1}},
        parent=ref, ref=treads)
    for c in steps:
        obj(c['name'], c['pos'], {'Collider': {'shape': 3, 'half_x': c['half'][0], 'half_y': c['half'][1], 'half_z': c['half'][2]},
                                  'ConvexHull': {'points': c['hull']}}, parent=treads, rot=c.get('rot'))
    spiral_ramp(mesh, ref)


def spiral_ramp(mesh, ref):
    r, R, a0, turn, n = spiral_steps(mesh)
    H = SPIRAL_STOREY[mesh]
    body = newref('Spiral Ramp')
    obj('Spiral Ramp', (0, 0, 0), {'RigidBody': {'mass': 0, 'layer': 0, 'mask': bitmask(~(1 << ITEM_LAYER)), 'start_asleep': 1}},
        parent=ref, ref=body)
    h = lambda p: min(r * p, H)
    d = turn / SPIRAL_SUB
    for j in range(round(H / r) * SPIRAL_SUB):            # from the floor at the first step's leading edge to the storey
        p0, p1 = j / SPIRAL_SUB, (j + 1) / SPIRAL_SUB
        hA, hB = h(p0), h(p1)
        top = [(0.0, (hA + hB) / 2 - hA, 0.0), (R, 0.0, 0.0), (R * math.cos(d), hB - hA, R * math.sin(d))]
        V = top + [(x, y - SPIRAL_SLAB, z) for x, y, z in top]
        lo = [min(v[k] for v in V) for k in range(3)]
        hi = [max(v[k] for v in V) for k in range(3)]
        c = [(lo[k] + hi[k]) / 2 for k in range(3)]
        V = [tuple(v[k] - c[k] for k in range(3)) for v in V]
        hull = hull_string(V, [(0, 1, 2), (3, 4, 5), (0, 1, 4, 3), (1, 2, 5, 4), (2, 0, 3, 5)])
        yaw = -math.degrees(a0 + p0 * turn)              # its A edge onto the angle p0 reaches (rot2: atan2 turns by -yaw)
        cx, cz = rot2(c[0], c[2], yaw)
        obj(f'Ramp {j + 1}', (round(cx, 5), round(hA + c[1], 5), round(cz, 5)),
            {'Collider': {'shape': 3, 'half_x': round((hi[0] - lo[0]) / 2, 4), 'half_y': round((hi[1] - lo[1]) / 2, 4),
                          'half_z': round((hi[2] - lo[2]) / 2, 4)},
             'ConvexHull': {'points': hull}}, parent=body, yaw=yaw)


def rot2(x, z, deg):
    """(x, z) turned as q_yaw(deg) turns it."""
    a = math.radians(deg)
    return (x * math.cos(a) + z * math.sin(a), -x * math.sin(a) + z * math.cos(a))


def flat_pose(b, centre, yaw, side, tilt=0.0):
    """A book lying on a cover (side +1 or -1: which cover is up), its BODY centred at `centre` (x, y of its underside,
    z), turned `yaw` and tipped `tilt` degrees about its long axis: (the object's origin, its rotation). The origin is
    the book's base (rigid_item: the body half its height up its own axis), so it sits half a height from the centre."""
    tx, ty, hz = book_half(b)
    ox, oz = rot2(side * ty, 0.0, yaw)                     # q_roll(side*90) turns its own up (the height) to -side x
    lift = tx + abs(math.sin(math.radians(tilt))) * hz + 0.0005   # resting, not hovering (a book asleep keeps its gap)
    rot = q_mul(q_mul(q_yaw(yaw), q_roll(side * 90)), q_yaw(tilt))
    return (centre[0] + ox, centre[1] + lift, centre[2] + oz), rot


# SPATIAL INDEXES for the floor's mess (2026-11-28: at 18k volumes the scatter and the lone books' clearance tested
# every new spot against every spot before it, 0.6 billion steps and ~100 s of a 200 s author). Each answers exactly the
# test it replaces: it hands back a superset of what could fail it, and the caller still makes the test.
class _RectGrid:
    """Axis-aligned rects (x0, z0, x1, z1), each grown by `grow`, bucketed in a `cell` grid: at(x, z) is every rect whose
    grown extent may hold the point."""
    def __init__(self, rects, grow=0.0, cell=1.0):
        self.cell, self.g, self.n = cell, {}, len(rects)
        for r in rects:
            for i in range(math.floor((r[0] - grow) / cell), math.floor((r[2] + grow) / cell) + 1):
                for j in range(math.floor((r[1] - grow) / cell), math.floor((r[3] + grow) / cell) + 1):
                    self.g.setdefault((i, j), []).append(r)

    def at(self, x, z):
        return self.g.get((math.floor(x / self.cell), math.floor(z / self.cell)), ())


class _PointGrid:
    """Floor points (x, y, z) in a 0.5 m grid: near(x, z) is every point within half a metre (and some further)."""
    CELL = 0.5

    def __init__(self, pts=()):
        self.g, self.n = {}, 0
        for q in pts:
            self.add(q)

    def add(self, q):
        self.g.setdefault((math.floor(q[0] / self.CELL), math.floor(q[2] / self.CELL)), []).append(q)
        self.n += 1

    def near(self, x, z):
        i, j = math.floor(x / self.CELL), math.floor(z / self.CELL)
        for di in (-1, 0, 1):
            for dj in (-1, 0, 1):
                yield from self.g.get((i + di, j + dj), ())


class _ClearGrid(_PointGrid):
    """Clear zones (x, radius, z) in a 2 m grid: near(x, z) reaches every zone of radius 1.5 m or less."""
    CELL = 2.0


class _FootList(list):
    """Footprints laid in a room (a list, as before), with their centres in a 1 m grid: any_meets(fp) tests only those
    near enough to touch it (two rectangles farther apart than their circumradii do not meet)."""
    def __init__(self):
        super().__init__()
        self.g, self.rmax = {}, 0.0

    def append(self, fp):
        super().append(fp)
        self.rmax = max(self.rmax, math.hypot(fp[4], fp[5]))
        self.g.setdefault((math.floor(fp[0]), math.floor(fp[1])), []).append(fp)

    def extend(self, fps):
        for fp in fps:
            self.append(fp)

    def any_meets(self, fp):
        reach = math.hypot(fp[4], fp[5]) + self.rmax + 1e-6
        for i in range(math.floor(fp[0] - reach), math.floor(fp[0] + reach) + 1):
            for j in range(math.floor(fp[1] - reach), math.floor(fp[1] + reach) + 1):
                for o in self.g.get((i, j), ()):
                    if footprints_meet(o, fp):
                        return True
        return False


def footprint(b, centre, yaw):
    """A flat book's footprint: its centre, its two axes (unit) and half lengths along them."""
    _tx, ty, hz = book_half(b)
    return (centre[0], centre[2], rot2(1.0, 0.0, yaw), rot2(0.0, 1.0, yaw), ty, hz)


def footprints_meet(a, b):
    """Two footprints (oriented rectangles) overlap: separating axes."""
    dx, dz = b[0] - a[0], b[1] - a[1]
    for ax in (a[2], a[3], b[2], b[3]):
        ra = a[4] * abs(a[2][0] * ax[0] + a[2][1] * ax[1]) + a[5] * abs(a[3][0] * ax[0] + a[3][1] * ax[1])
        rb = b[4] * abs(b[2][0] * ax[0] + b[2][1] * ax[1]) + b[5] * abs(b[3][0] * ax[0] + b[3][1] * ax[1])
        if abs(dx * ax[0] + dz * ax[1]) > ra + rb:
            return False
    return True


PILE_MAX_H = 0.42        # a pile's top above its floor (design ruling, 2026-11-27c: "at most about 40-50 cm", wider than tall)


def over(fp, x, z, inset=1.0):
    """(x, z) lies within a footprint (with `inset` < 1: within its middle part)."""
    dx, dz = x - fp[0], z - fp[1]
    return abs(dx * fp[2][0] + dz * fp[2][1]) <= fp[4] * inset and abs(dx * fp[3][0] + dz * fp[3][1]) <= fp[5] * inset


def heap(prng, bks, base, clear=lambda fp: True, others=None, cone=False, packed=False):
    """A PILE AS THE PLAYTEST MEANT IT (2026-11-27c: "not jenga stacks of vertical books"; "big books don't have to sit at the
    bottom"): a low, messy heap, every book flat on a cover (either cover up), turned anyhow, overlapping, the sizes mixed
    as they came, a few slid off its sides onto the floor; never above PILE_MAX_H, and wider than it is tall. STABLE:
    a book lies on others only with its centre over the one right under it (nothing tips, nothing hangs in the air).
    {book id: (origin, rotation)}.
    cone: ONE BIG HEAP (art's re-audit of 113b51cd: a heap as rings of three-deep piles was a 13 cm patch 2-3 m wide): its
    books over a disc of radius R = 0.07 sqrt(n), as deep as they will lie under a cone (top <= PILE_MAX_H (1 - r/(R+0.25))),
    so 100 books make a mound about 1.4 m across and 0.35-0.42 m high; still each on the middle half of the one under it."""
    order = list(bks)
    # packed (art's re-audit of a06a3a77: random tries left a cone half empty and its spill rings ran into the next heap's,
    # a band of books round the walls): R = 0.09 sqrt(n), the top to 0.45 m, of 60 tries the one nearest the middle (then
    # the highest), the spill only to R + 0.6; a book that will not fit is left out (the caller starts another heap)
    cone = cone or packed
    R = (0.09 if packed else 0.07) * math.sqrt(max(1, len(order))) if cone else 0.17
    tries = 60 if packed else 40 if cone else 14
    top_h = 0.45 if packed else PILE_MAX_H
    prng.shuffle(order)
    laid, out = [], {}                                    # laid: (footprint, top)
    slide = set(b['id'] for b in order[len(order) - len(order) // 4:]) if len(order) >= 6 else set()   # some slid off (a big heap's)
    for b in order:
        t = book_half(b)[0] * 2
        best, best_key = None, None
        for _try in range(tries):
            if cone:
                r = R * math.sqrt(prng.random()) if b['id'] not in slide else prng.uniform(R, R + 0.2)
            else:
                r = prng.uniform(0.0, 0.17) if b['id'] not in slide else prng.uniform(0.24, 0.36)
            a = prng.uniform(0, 2 * math.pi)
            c = (base[0] + r * math.cos(a), base[2] + r * math.sin(a))
            yaw = prng.uniform(0, 360)
            fp = footprint(b, (c[0], 0, c[1]), yaw)
            if not clear(fp):                             # a corner in a wall, a case, a desk: it would be shoved out
                continue
            if others and (others.any_meets(fp) if hasattr(others, 'any_meets') else any(footprints_meet(o, fp) for o in others)):
                continue                                  # another pile's or a lone book's: they would shove each other
            # (only those near enough to meet it: no two flat books meet with their centres 0.6 m apart)
            under = [(f, top, lvl) for f, top, lvl in laid
                     if (f[0] - c[0]) ** 2 + (f[1] - c[1]) ** 2 < 0.36 and footprints_meet(f, fp)]
            rest = max([top for f, top, lvl in under], default=base[1])
            if rest - base[1] + t > (top_h * (1 - r / (R + 0.25)) if cone else PILE_MAX_H):
                continue
            # STABLE (the settled mess, 2026-11-27c): on another only with its centre over the middle half of the one
            # right under it, and three books high at most (a stack's weight leans on its lowest book's middle)
            sup = [lvl for f, top, lvl in under if abs(top - rest) < 0.002 and over(f, c[0], c[1], 0.5)]
            # (a cone heap too, six at most: b86061de's triage -- eleven Tablet Vault tablets in one column, the top two on end)
            if rest > base[1] and (not sup or max(sup) >= (5 if cone else 2)):
                continue
            # a heap, not a scatter: mostly the highest place that fits, now and then any (slumped, uneven)
            if packed:
                if best_key is None or (r, -rest) < best_key:
                    best_key = (r, -rest)
                    best = (rest, c, yaw, fp, (max(sup) + 1) if rest > base[1] else 0)
            elif best is None or (rest > best[0] and prng.random() < 0.7):
                best = (rest, c, yaw, fp, (max(sup) + 1) if rest > base[1] else 0)
        if best is None:                                  # no room on the heap: off its side, on the floor
            # (a cone heap's spill (art's re-audit of 79c62f1f: ~340 of a room's heap books found no place by the heap and
            #  went back to their scatter spots, the carpet again): 40 tries round its foot, then rings 0.2 m apart out to
            #  R + 1.2 m, before a heap book is ever left at its own spot)
            if packed:
                rs = [prng.uniform(R + 0.05, R + 0.6) for _ in range(40)] + [R + 0.2] * 24 + [R + 0.4] * 24 + [R + 0.6] * 24
            elif cone:
                rs = [prng.uniform(R + 0.05, R + 0.45) for _ in range(40)]
                rr = R + 0.45
                while rr <= R + 1.2 + 1e-6:
                    rs += [rr] * 24
                    rr += 0.2
            else:
                rs = [prng.uniform(0.18, 0.3) for _ in range(30)]   # (close enough to read as the heap's)
            for r in rs:
                a = prng.uniform(0, 2 * math.pi)
                c = (base[0] + r * math.cos(a), base[2] + r * math.sin(a))
                yaw = prng.uniform(0, 360)
                fp = footprint(b, (c[0], 0, c[1]), yaw)
                if clear(fp) and not any((f[0] - c[0]) ** 2 + (f[1] - c[1]) ** 2 < 0.36 and footprints_meet(f, fp)
                                         for f, _top, _l in laid) and \
                        not (others and (others.any_meets(fp) if hasattr(others, 'any_meets') else any(footprints_meet(o, fp) for o in others))):
                    best = (base[1], c, yaw, fp, 0)
                    break
            if best is None:                              # nowhere clear by the heap: it lies alone at its own spot
                continue
        rest, c, yaw, fp, level = best
        tilt = 0.0     # true flat: a tilted corner sinks into the book under it, and a woken heap shoved it out (physics 2d8b09e)
        side = 1 if prng.random() < 0.5 else -1
        out[b['id']] = flat_pose(b, (c[0], rest, c[1]), yaw, side, tilt)
        laid.append((fp, rest + t + abs(math.sin(math.radians(tilt))) * book_half(b)[2] * 2, level))
    if others is not None:
        others.extend(f for f, _top, _l in laid)
    return out


def place_book(room, b, pos, yaw, mesh=None, extra=None):
    form = call_parts(b['call'])[3] if b.get('call') else ''
    mesh_yaw = 0
    cover_layer = None                                    # a cover book's identified layer (it is authored rubbed)
    if mesh:                                              # a special look (Flett's letter in its wrapper)
        mr = {'mesh': mesh}
        half = (0.1, 0.03, 0.07)
    elif b.get('kind') == 'document':
        # art's own sheet for it (SM_Doc_<Name>: its text set in the writer's hand, lying flat; art/tools/document_props.py),
        # sized from art's documents.json; else a generic card or letter bundle
        art = 'SM_Doc_' + ''.join(w[:1].upper() + w[1:] for w in b['id'].split('-'))
        if b['id'] in SEAT_HALF:                          # A CARD A ROOM SEATS BY HAND (Reaction Mass's pedestal note): standing,
            mesh = art if art in KIT else 'SM_CatalogueCard'   # as the catalogue card is, its own box; its own card where there is one
            half = SEAT_HALF[b['id']]                     # (SM_Doc_TheUnfinishedShelves: the card with its words on its face)
        elif art in KIT:
            mesh = art
            size = DOC_SIZES.get(b['id'], [0.15, 0.1, 0.0005])
            half = (round(size[0] / 2, 4), 0.004, round(size[1] / 2, 4))
        else:
            mesh = 'SM_LetterBundle' if 'letter' in b['id'] else 'SM_CatalogueCard'
            half = SEAT_HALF.get(b['id'], (0.1, 0.02, 0.06))   # (a card seated by its room: its own box, CARD)
        mr = {'mesh': mesh}
    elif b['id'] in BINDINGS and BINDINGS[b['id']]['mesh'] in KIT and not (b['id'] in DISPLAY and DISPLAY[b['id']]['mesh'] in KIT):
        # A VOLUME in its work's binding (art/books/BINDINGS.md §3): the body in the room's atlas, the plate and the band
        # up the spine from SOCKET_Spine (numeral_at / band_at of the format's height)
        bd = BINDINGS[b['id']]
        mesh = bd['mesh']
        # ONE RENDERER A VOLUME (art 9fdc96db): the band strip and the numeral plate are merged into SM_Vol_<F>_<T> as material
        # regions of bind_<room> (UV0's integer part: body 0-1, band 1-2, plate 2-3); variant2 the band's state in bind_bands
        # (rubbed 0, still 1, 0 I II III IV as 2-6: the band as before, rubbed; -1 none), variant3 the plate's cell in
        # bind_numerals (-1: no numeral, the body there). The SM_VolBand_* and numeral-plate children are gone.
        mr = {'mesh': KIT[mesh]['parts'][0], 'material': bd['material'], 'variant': bd['variant'], 'cast_shadows': 0,
              'variant2': 0 if bd.get('band_mesh') else -1,
              'variant3': bd['numeral_variant'] if bd.get('numeral_variant') is not None else -1}
        if mesh.startswith('SM_Vol_X_'):                # (Reaction Mass's volumes: art's own textured style, a spine plate of its own)
            mr = {'mesh': KIT[mesh]['parts'][0], 'cast_shadows': 0}
        fm = x_form(mesh) or FORMATS.get(bd['format'], {'height_m': 0.23, 'width_m': 0.15})
        t = int(mesh.rsplit('_', 1)[1]) / 1000.0
        half = (round(t / 2, 4), round(fm['height_m'] / 2, 4), round(fm['width_m'] / 2, 4))
        parts = list(BOOK_PARTS.get(b['id'], ()))           # (more meshes a room puts on its volumes: Reaction Mass's covers)
        name = (b.get('title') or b['id']) if extra else 'Book'
        return rigid_item(room, name, b['id'], mesh, mr, pos, yaw, half, float(b.get('weight') or 0.4), curse=bool(b.get('curse')),
                          radius=0.15 if form in ('q', 'c', 'f') else 0.12, extra=extra, parts=parts)
    else:
        cv = DISPLAY.get(b['id']) or COVERS.get(b['id'])
        if cv:
            mesh = cv['mesh']
            # RUBBED UNTIL IDENTIFIED (art-bible §2, art 2026-11-30): the cover's unidentified layer (band bare, no numeral, no
            # glow), its own once the book is identified (src/mm_library.cpp: MMItem.cover, the same tick as a volume's band)
            unid = cv.get('unid_variant')
            mr = {'mesh': mesh, 'material': cv['material'], 'variant': unid if unid is not None else cv['variant']}
            if unid is not None:
                cover_layer = cv['variant']
        else:
            mesh = BLANK.get(form, 'SM_Book_Octavo')
            t = STRATUM_TINT.get(call_parts(b['call'])[0] if b.get('call') else '0', (0.7, 0.6, 0.5))
            mr = {'mesh': mesh, 'tint_r': t[0], 'tint_g': t[1], 'tint_b': t[2]}
        half, mesh_yaw = book_axes(mesh)
    # a book object's NAME is shared ('Book': the scene's string table is finite; the game knows a book by
    # its MMItem id); only a book a puzzle shows by name (an MMReveal on it) keeps its title
    name = (b.get('title') or b.get('name') or b['id']) if extra else 'Book'
    return rigid_item(room, name, b['id'], mr['mesh'], mr, pos, yaw, half, float(b.get('weight') or 0.4), curse=bool(b.get('curse')),
                      radius=0.15 if form in ('q', 'c', 'f') else 0.12, extra=extra, mesh_yaw=mesh_yaw, cover=cover_layer)


def scatter(rng, room, rect, n, y=FLOOR_LIFT):
    """n floor points in a local rect (x0, z0, x1, z1), clear of the room's furniture footprints."""
    # ONE DRAW FROM THE CALLER'S RNG A CALL (round 43: the shared rng(1925) gave each try two draws, so a
    # dressing change in any room -- more or less free floor, more or fewer tries -- moved every item scattered after
    # it in the house: the Reading Desk went into a wall, a Tablet Vault cord against a leg). The tries draw from a
    # generator of the call's own: a room's furniture moves only what is scattered in that room.
    rng = random.Random(f'scatter:{getattr(room, "id", "")}:{rng.getrandbits(64)}')
    out = []
    taken = room.__dict__.setdefault('scattered', [])   # half a metre from everything scattered in the room before
    grid = room.__dict__.get('scatter_grid')            # taken (and this call's out, as they come) by place
    if grid is None or grid.n != len(taken):
        grid = room.__dict__['scatter_grid'] = _PointGrid(taken)
    avoid = _RectGrid(room.avoid, grow=0.3)
    doors = _ClearGrid(CLEAR_SPOTS)
    clear_of_doors = lambda x, z: all((x - q[0]) ** 2 + (z - q[2]) ** 2 > q[1] * q[1] for q in doors.near(x, z))
    # ON FLOOR (the re-cut slice, 2026-11-30: Vestibule books scattered past the tiles' north edge, over the Undercroft
    # Stair's opening, fell 8 m when touched): a point 15 cm inside one of the room's ground-floor squares, where it has them
    squares = room.__dict__.get('floor_squares') or []
    sq = _RectGrid(squares) if squares else None
    round_ = room.__dict__.get('round')                  # (a round room: its floor's corners lie outside its wall)
    in_wall = (lambda x, z: math.hypot(x - room.ox, z) <= round_) if round_ else (lambda x, z: True)
    on_floor = (lambda x, z: in_wall(x, z) and any(a[0] + 0.15 <= x <= a[2] - 0.15 and a[1] + 0.15 <= z <= a[3] - 0.15 for a in sq.at(x, z))) if sq else in_wall
    for _ in range(n):
        # half a metre apart; where the floor runs out (the Long Stair's landings hold fewer than its volumes),
        # closer: 0.3 m, then 0.22 m (a book's footprint is under 0.2 m), and only then anywhere, reported
        for gap2, tries in ((0.25, 300), (0.09, 300), (0.0484, 400), (0.0, 400), (None, 200)):   # (0: on the floor, any gap; None: out of the furniture itself)
            for _try in range(tries):
                x = rng.uniform(rect[0], rect[2])
                z = rng.uniform(rect[1], rect[3])
                if not on_floor(x, z) or (gap2 is not None and not clear_of_doors(x, z)):
                    continue
                if gap2 is None and any(a[0] <= x <= a[2] and a[1] <= z <= a[3] for a in avoid.at(x, z)):
                    continue                         # never in or behind a case or a desk, where no keeper can reach it
                if gap2 is None or (all(not (a[0] - 0.3 <= x <= a[2] + 0.3 and a[1] - 0.3 <= z <= a[3] + 0.3) for a in avoid.at(x, z)) and
                                    all((x - p[0]) ** 2 + (z - p[2]) ** 2 > gap2 for p in grid.near(x, z))):
                    break
            else:
                continue
            break
        if not gap2:
            room.__dict__['crowded'] = room.__dict__.get('crowded', 0) + 1   # no clear spot: reported after placing
        elif gap2 < 0.25:
            room.__dict__['piled'] = room.__dict__.get('piled', 0) + 1
        out.append((x, y, z))
        grid.add(out[-1])
    taken += out
    SCATTERED.update((round(q[0], 4), round(q[2], 4)) for q in out)
    return out


def audio_group(room):
    """docs/audio-events.md §4 / audio_cues.json rooms.<id>: its music layers by restoration (Stem 0-3),
    its beds (ruined and restored) of each season, its floor; src/mm_audio.cpp mixes them."""
    a = CUES.get('rooms', {}).get(room.id, {})
    u = room.id.replace('-', '_')
    name = f'Audio: {room.id}'
    ref = newref(name)
    obj(name, (room.ox, 1.5, 0), parent=room.root, ref=ref)
    for layer in sorted(a.get('layers', []), key=lambda l: l.get('layer', 0)):
        clip = layer['clip']
        lp = LOOPS.get(clip, {})
        start = lp.get('loop_start_ms', layer.get('loop_start_ms', 0))
        obj(f'{name} Stem {layer.get("layer", 0)}', (0, 0, 0), {'AudioSource': {
            'clip': clip, 'volume': 1, 'loop': 1, 'bus': 1, 'play_on_start': 0, 'spatial': 0,
            'loop_start': start / 1000.0, 'loop_end': lp.get('loop_end_ms', 0) / 1000.0}}, parent=ref)
    beds = a.get('beds', {})
    for kind in (('ruined', 'restored') if a else ()):     # a room audio has no cues for yet (the bedroom): silent, no 404s
        for season in ('spring', 'summer', 'autumn', 'winter'):
            clip = beds.get(season, {}).get(kind, f'amb_{u}_{kind}_{season}')
            obj(f'{name} Tone {kind} {season}', (0, 0, 0), {'AudioSource': {
                'clip': clip, 'volume': 0, 'loop': 1, 'bus': 4, 'play_on_start': 0, 'spatial': 0}}, parent=ref)
    obj(f'{name} Steps: {a.get("floor", "stone")}', (0, 0, 0), parent=ref)
    # A ROOM'S OWN LOOPS (audio e5f77de2): a "Loop: <event id>" source the runtime loops exactly (else it replays the clip
    # at its length): the Music Room's hum, the stage clock, the sump's drain, the Ash and Lodestone Stacks' held loops
    for ev_id in LOOP_SOURCES.get(room.id, ()):
        ev = CUES.get('events', {}).get(ev_id)
        if not ev or not ev.get('clip'):
            continue
        # the clip a file exists for: its variants (sfx_ash_heat_loop_01), its own name, or its _01 (the base name 404'd)
        adir = os.path.join(ROOT, 'project', 'assets', 'audio')
        cands = list(ev.get('variants') or []) + [ev['clip'], ev['clip'] + '_01']
        clip = next((c for c in cands if os.path.exists(os.path.join(adir, c + '.ogg'))), None)
        if not clip:
            continue
        lp = LOOPS.get(clip, LOOPS.get(ev['clip'], {}))
        obj(f'Loop: {ev_id}', (0, 0, 0), {'AudioSource': {
            'clip': clip, 'volume': 1, 'loop': 1, 'bus': CUES.get('buses', {}).get(ev.get('bus', 'sfx'), {}).get('source_bus', 0) / 1000.0,
            'play_on_start': 0, 'spatial': 0, 'loop_start': lp.get('loop_start_ms', 0) / 1000.0,
            'loop_end': lp.get('loop_end_ms', 0) / 1000.0}}, parent=ref)


LOOP_SOURCES = {'music-room': ('music-room.hum',), 'little-theatre': ('little-theatre.stage_clock',),
                'cellar-archive': ('cellar-archive.drain',), 'ash-stack': ('closed.ash.held',),
                'lodestone-stack': ('closed.lodestone.hum',)}


def decal(name, pos, rot, material, variant, size, mode=0, opacity=0.85, parent=None, reveal=None):
    comps = {'Decal': {'on': 1, 'material': material, 'variant': variant, 'mode': mode, 'size_x': size[0],
                       'size_y': size[1], 'size_z': size[2], 'opacity': opacity, 'col_r': 1, 'col_g': 1, 'col_b': 1}}
    if reveal is not None:
        comps['MMReveal'] = {'shown_at_start': reveal}
    obj(name, pos, comps, parent=parent, rot=rot)


def build(books_by_room, spec):
    ties_measure(books_by_room)
    bays = Bays(spec)
    rng = random.Random(1925)
    slots = bays.world

    obj('Environment', (0, 0, 0), {'Environment': {'sky_r': 0.05, 'sky_g': 0.05, 'sky_b': 0.07, 'ambient': 0.4,
                                                   'ambient_r': 0.55, 'ambient_g': 0.5, 'ambient_b': 0.48,
                                                   'ground_r': 0.25, 'ground_g': 0.2, 'ground_b': 0.16, 'exposure': 1.15}})
    obj('Library', (0, 0, 0), {'MMLibrary': {}})
    # THE TOP LEVEL READS AS THE ROOMS AND A FEW NAMED GLOBALS (the director, 2026-12-20: "easier for a human to navigate the scene in
    # editor when there aren't arbitrary things floating around not in their respective heirarchies"): the shown-on-demand meshes and
    # markers under "Templates", the first-person hands under "Player Hands". Both stand at the origin unturned, and the
    # game finds each by its name (find_object), so nothing moves; a copy is instantiated at the root (world_instantiate(tmpl, 0))
    obj('Templates', (0, 0, 0), ref='$templates')
    # SHELVING, SHOWN (the playtest): a pale book the hands stand in the gap they are aimed at (src/mm_player.cpp
    # show_marker); at the scene root, so no room's sleep hides it
    # THE ROW OUTLINE (design ruling, playtest 2026-11-27b: the "Shelf Row Light" glow looked bad): one of art's emissive frames
    # per row form, out of sight until a book is held; src/mm_player.cpp sets the one for the held book's row on it
    for form, mesh in (('o', 'SM_ShelfRowFrame_o'), ('q', 'SM_ShelfRowFrame_q'), ('f', 'SM_ShelfRowFrame_Over_f'),
                       ('t', 'SM_ShelfRowFrame_Over_t'), ('s', 'SM_ShelfRowFrame_Over_s'),
                       ('R', 'SM_ShelfRowFrame_Register'), ('L', 'SM_ShelfRowFrame_LedgerBay'),    # art 5a3ba098
                       ('F', 'SM_ShelfRowFrame_FiveSlot'), ('r', 'SM_ShelfRowFrame_RegisterLow')):  # art 3979ab5a, fd0fd78e
        if mesh in KIT:
            obj(f'Shelf Row Frame {form}', (0, -100, 0), {'MeshRenderer': {'mesh': KIT[mesh]['parts'][0], 'cast_shadows': 0}}, parent='$templates')
    # the pale book that shows where the held one will stand: a volume, spine out like the shelved ones (design ruling 27b)
    # ...one a form (design ruling 27d #3: a held scroll showed an octavo): src/mm_player.cpp shows the one for the held item's mesh
    # art's pale markers a form (b3f1ab3e: SM_BookMarker_*, in the book convention at each blank's size)
    for form, mesh in (('Octavo', 'SM_BookMarker_Codex'), ('Quarto', 'SM_BookMarker_Codex'), ('Folio', 'SM_BookMarker_Folio'),
                       ('Scroll', 'SM_BookMarker_Scroll'), ('Tablet', 'SM_BookMarker_Tablet'), ('CaseBox', 'SM_BookMarker_CaseBox'),
                       ('CaseRound', 'SM_BookMarker_CaseRound')):
        if mesh in KIT:
            obj(f'Shelf Marker {form}', (0, -100, 0), {'MeshRenderer': {'mesh': KIT[mesh]['parts'][0], 'cast_shadows': 0}}, parent='$templates')
    atmosphere()

    def shelf_books(room_id):
        # a room's shelf slots are for the books whose HOME it is (found here or anywhere else: the letter that came
        # back lies in the Ash Stack and is shelved in the Chronicle Stacks); a Forbidden book is shelved only in its
        # Closed Stack
        home = [b for bs in books_by_room.values() for b in bs if b.get('room') == room_id]
        return [b for b in home if b.get('call') and (not b.get('forbidden') or room_id in rooms_act4.CLOSED)
                and not b['id'].startswith('register-of-keepers-') and not b['id'].startswith('wens-five-threads-')]

    rooms = {}
    for rid in ROOM_ORDER:
        relayout_apply.apply(rid, LAYOUTS[rid], CARCASS)     # (a room the recipe switches on: its themed cases)
        R_ = Room(rid, TITLES[rid], LAYOUTS[rid])
        rooms[rid] = R_
    V, RR, B = rooms['vestibule'], rooms['reading-room'], rooms['bindery']

    # =========================================================== THE VESTIBULE
    rcr, rc, rcy = V.special('SM_RegisterCase', 'Register Case')
    regs = sorted([b for b in books_by_room.get('vestibule', []) if b['id'].startswith('register-of-keepers-')],
                  key=lambda b: int((b.get('set') or {}).get('index', 0)))
    # EACH REGISTER IN ITS OWN NUMBERED COMPARTMENT (art's SOCKET_Register_1..11, I to XI; design ruling 2026-11-27d #4: books cut
    # into the dividers when the case's width was shared out evenly): a register's volumes side by side about its
    # compartment's middle, each at its real thickness, 5 mm apart (a compartment narrower than its register's volumes
    # is art's to widen: told 2026-11-27)
    names = []
    for b in regs:
        bk = re.sub(r'\.v\d+$', '', b['id'])
        if bk not in names:
            names.append(bk)
    socks = kit_sockets.sockets('SM_RegisterCase')
    place = {}
    for k, bk in enumerate(names, 1):
        mine = [b for b in regs if re.sub(r'\.v\d+$', '', b['id']) == bk]
        sp_ = (socks.get(f'SOCKET_Register_{k}') or {'pos': (0.709 - 0.1418 * (k - 1), 0.645, -0.18)})['pos']
        cx = sp_[0]
        reg_yz = (sp_[1], sp_[2])                      # its shelf and depth (art b3f1ab3e: the case 0.56 deep)
        width = sum(book_thickness(b) for b in mine) + 0.005 * (len(mine) - 1)
        x = cx + width / 2                            # left (+x) to right, about the compartment's middle
        for b in mine:
            t = book_thickness(b)
            place[b['id']] = (round(x - t / 2, 4), reg_yz[0], reg_yz[1])
            x -= t + 0.005
    pitch = 1.418 / max(1, len(regs))
    for n, b in enumerate(regs):
        x, y, _ = place.get(b['id'], (round(0.709 - pitch * n, 4), 0.645, 0))
        # WHOLLY ON ITS SHELF, SPINES IN ONE LINE: a book is centred on its slot, so the slot lies half the book's width
        # behind a line 15 mm inside the shelf's front edge (z -0.21); at one depth for all, the widest hung 9 cm over it
        local = (x, y, round(-0.195 + book_half(b)[2], 4))
        nm = 'Register Slot'                          # shared: its rule says which (the string budget)
        obj(nm, local, {'MMSlot': {'rule': f"id:{b['id']}", 'run': 'vestibule.registers',
                                   'order': n, 'radius': round(max(0.03, pitch * 0.5), 3)}}, parent=rcr, yaw=0)   # spine out
        slots[f"Register {b['id']}"] = (at(rc, rcy, local), rcy)
    dkr, desk, dy = V.special('SM_CirculationDesk', 'Circulation Desk')
    # REFINING IS AT THE DESK (design ruling, 2026-11-28; writing c0ef92e4 crafting_panel.desk_hover): its use, "[LMB] refine"
    obj('Circulation Desk', (0, 0.95, 0), {'MMUse': {'use': 'vestibule.refine', 'kind': 0, 'radius': 0.7}}, parent=dkr)
    rooms_act1.card(sys.modules[__name__], V, 'Spine First (green note)', at(desk, dy, (-0.35, DESK_TOP, -0.98)), dy, False, tint=(0.45, 1.1, 0.5), flat=True)
    rkr, rack, ry = V.special('SM_LetterRack', 'Letter Rack', colliders=False)
    obj('Letter Rack slot', (0, 0.02, -0.08), {'MMSlot': {'rule': 'id:letter-of-appointment', 'radius': 0.15}}, parent=rkr)
    slots['Letter Rack slot'] = (at(rack, ry, (0, 0.02, -0.08)), ry)
    csr, cs, csy = V.special('SM_CoatStand', 'Coat Stand')
    # (ONE THING, ONE HOME: call, 2026-11-28, the completability bot: the hook and the Study's peg both wanted the
    #  one oilskin. The oilskin's home is the Study's peg; the hook takes the porter's coat, fallen beside the stand)
    obj('Coat Hook', (-0.092, 1.5, 0.092), {'MMSlot': {'rule': 'id:vestibule.porters-coat', 'radius': 0.25}}, parent=csr)
    slots['Coat Hook'] = (at(cs, csy, (-0.092, 1.5, 0.092)), 0)
    if any(p['mesh'] == 'SM_Cot' for p in V.L['pieces']):   # retired (art 74faa98): the keeper's bed is the sleep
        cot, cotp, coty = V.special('SM_Cot', 'The Cot')
        obj("The Cot (sleep)", (0, 0.5, 0), {'MMUse': {'use': 'vestibule.cot', 'kind': 0, 'radius': 0.8}}, parent=cot)
    hopr, hop, hopy = V.special('SM_BookDrop_Hopper', 'Hopper')
    V.piece('SM_BookDrop_HopperLid', 'Hopper Lid', at(hop, hopy, (0, 0.85, 0.275)), hopy)
    hopper_in = at(hop, hopy, (0, 0.2, 0))
    V.special('SM_Wall_Door_D2_4m', 'Outer Doorway')
    _, od, ody = V.find('SM_Wall_Door_D2_4m')
    obj('Outer Doors', at(od, ody, (0, 0, -0.35)), {'MMDoor': {'door': 'vestibule-outer', 'end': 0, 'spawn': 1.6, 'radius': 1.4,
                                                               'face': (ody + 180) % 360}}, parent=V.root, yaw=ody)
    rooms_bedroom.vestibule_door(sys.modules[__name__], V)   # the keeper's own door (GDD §4.15)
    rooms_reaction_mass.vestibule_door(sys.modules[__name__], V)   # Reaction Mass: the porter's alcove, which the bedroom's door left
    V.lights({'vestibule.desk-lamp': 'Desk Lamp', 'kindle 1': 'East Lobby Lamp'})
    V.portals({'vestibule.north-wall': 'Reading Room Doors', 'vestibule.east-lobby': 'Long Stair Door',
               'vestibule.gallery-north-door': 'Gallery North Door', 'vestibule.undercroft-stair': 'Undercroft Stair',
               'vestibule.drop-wall-door': 'Drop-Wall Door', 'vestibule.porters-alcove': 'Bedroom Door',
               'vestibule.alcove-back': 'Reaction Mass Door'})
    # THE UNDERCROFT TRAPDOOR (the design ruling, playtest 2026-11-27b #9; art fa859122): a closed oak trapdoor over the
    # shaft, walkable, until the Undercroft opens (its portal's lock, flag:bag: rooms/trapdoor.json); then it stands
    # open, upright against the south wall (turned -90 degrees about its hinge, its local X: the leaf runs +Z from it,
    # so the free edge rises), and its collider is gone with it
    ti = next((i for i, p in enumerate(V.L['pieces']) if p['mesh'] == 'SM_Trapdoor_Shaft'), None)
    if ti is not None and 'SM_Trapdoor_Shaft' in KIT:
        V.used.add(ti)
        tp = V.L['pieces'][ti]
        tpos, tyaw = V.E(*tp['pos']), tp['yaw']
        V.piece('SM_Trapdoor_Shaft', 'Undercroft Trapdoor', tpos, tyaw, comps={'MMReveal': {'shown_at_start': 1}})
        tref = newref('Undercroft Trapdoor (open)')
        obj('Undercroft Trapdoor (open)', tpos, {'MeshRenderer': {'mesh': KIT['SM_Trapdoor_Shaft']['parts'][0]},
                                                 'MMReveal': {'shown_at_start': 0}},
            parent=V.root, ref=tref, rot=q_mul(q_yaw(tyaw), q_pitch(-90)))
        for i, part in enumerate(KIT['SM_Trapdoor_Shaft']['parts'][1:], 1):
            obj(f'~{i}', (0, 0, 0), {'MeshRenderer': {'mesh': part}}, parent=tref)
    bays.room(V, shelf_books('vestibule'))
    V.build_rest()
    V.avoid += [(desk[0] - 1.8, desk[2] - 1.6, desk[0] + 1.8, desk[2] + 1.2)]

    # =========================================================== THE READING ROOM
    lec_r, lec, lecy = RR.special('SM_GreatLectern', 'Great Lectern')
    # (the pane hidden: the engine draws glass opaque, a pale slab over the case's inside; lighting's round 27 recheck)
    RR.piece('SM_GreatLectern_Lid', 'Lectern Case Lid', at(lec, lecy, (0, 1.157, 0.223)), lecy, comps={'MMReveal': {'shown_at_start': 1}},
             part_mr={'SM_GreatLectern_Lid-2': {'visible': 0}})
    for n, (x, start) in enumerate(((0.15, 3), (0.0, 5), (-0.15, 6)), 1):
        RR.piece(f'SM_WordWheel_{n}', f'Word Wheel {n}', at(lec, lecy, (x, 0.94, -0.217)), lecy, colliders=False,
                 comps={'MMUse': {'use': 'reading-room.lectern', 'kind': 2, 'faces': 8, 'answer': 0, 'start': start,
                                  'face0': 157.5, 'radius': 0.07}})
    case_bed = at(lec, lecy, (0, 0.976, 0.039))
    RR.special('SM_PortraitFrame', 'Portrait of Yusuf al-Warraq')
    RR.special('SM_Fireplace', 'Fireplace')
    # the window bay: the reading desk's place by the lancets (the desk itself lies askew, a body)
    di, dpos, dyaw = RR.find('SM_ReadingDesk')
    RR.used.add(di)
    obj('Desk by the Window', dpos, {'MMSlot': {'rule': 'id:reading-room.desk', 'radius': 1.3}}, parent=RR.root, yaw=dyaw)
    _, lan, lany = RR.find('SM_Wall_Lancet_W4_4m_9', 1)
    into = at(lan, lany, (0, 0, -1))
    win = (lan[0] + (into[0] - lan[0]) * 0.25, 2.0, dpos[2])                       # in line with the desk's place
    obj('Reading Room Window', win, parent=RR.root, yaw=(lany + 180) % 360)       # its +Z into the room: the dusk beam
    soot_q = [0.5, -0.5, -0.5, 0.5] if lany in (90, -270) else [0.5, 0.5, 0.5, 0.5]
    wall_x = lan[0] + (into[0] - lan[0]) * 0.17
    decal('Soot Writing', (wall_x, 7.9, dpos[2]), soot_q, 'MM_Decals_Multiply', 5, (1.8, 0.5, 0.8), parent=RR.root, reveal=0)
    decal('Soot Writing (one line)', (wall_x, 7.7, dpos[2]), soot_q, 'MM_Decals_Multiply', 5, (1.8, 0.5, 0.18),
          parent=RR.root, reveal=0)
    cup = at(dpos, dyaw, (1.6, 0, 0))
    RR.piece('SM_MapChest', 'Oil Cupboard', (lan[0] + (into[0] - lan[0]) * 0.65, 0, cup[2]), lany + 180,
             comps={'MMUse': {'use': 'reading-room.oil', 'kind': 0, 'radius': 0.8}})
    RR.avoid += [(dpos[0] - 2, dpos[2] - 2.5, dpos[0] + 2, dpos[2] + 2.5)]
    RR.lights({'carrel 1 bracket': 'Reading Lamp 1', 'carrel 2 bracket': 'Reading Lamp 2', 'carrel 3 bracket': 'Reading Lamp 3',
               'carrel 4 bracket': 'Reading Lamp 4', 'carrel 5 bracket': 'Reading Lamp 5', 'carrel 6 bracket': 'Reading Lamp 6',
               'the hearth': 'Hearth', 'kindle 1': 'Passage Lamp 1', 'kindle 2': 'Passage Lamp 2'})
    RR.portals({'reading-room.south-arch': 'Vestibule Doors', 'reading-room.passage-end': 'Bindery Door',
                'reading-room.gallery-back-stair': 'Scriptorium Door'})
    bays.room(RR, shelf_books('reading-room'))
    # the gallery bay (the first case up on the gallery): the two thrown books on its top shelf
    gi = next(i for i, p in enumerate(RR.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard' and p['pos'][2] > 2)
    RR.used.add(gi)
    gal, galy = RR.E(*RR.L['pieces'][gi]['pos']), RR.L['pieces'][gi]['yaw']
    # (no piece of its own: bays.room has laid this case as Reading Room Bay 0, with its shelves; a second copy stood in it -- the
    #  overlap check, 2026-12-18)
    # (the re-layout: a themed case's top octavo row holds another count than the kit's 14; the same two spots by share)
    top = [r for r in bays.lay_of(RR.L['pieces'][gi])['rows'] if r['form'] == 'o'][-1]
    nt = len(top['slot_positions'])
    gallery_spots = [at(gal, galy, (top['slot_positions'][k * nt // 14][0], top['top'] + 0.01, top['slot_positions'][k * nt // 14][2]))
                     for k in (6, 13)]
    RR.build_rest()

    # =========================================================== THE BINDERY
    pr, press, pry = B.special('SM_StandingPress', 'Standing Press', comps={'MMReveal': {'shown_at_start': 1}})
    platen = newref('Press Platen')
    obj('Press Platen', (0, 0.9, 0), {'MeshRenderer': {'mesh': KIT['SM_PressPlaten']['parts'][0]}}, parent=pr, ref=platen)
    rest_of(platen, 'SM_PressPlaten')
    obj('Press Bed', (0, 0.65, 0), {'MMUse': {'use': 'bindery-press', 'kind': 1, 'radius': 0.55}}, parent=pr)
    obj('Press Bed FX', (0, 0.75, 0), {'ParticleEmitter': dict(SPELL_SPARKS)}, parent=pr)
    obj('Press Handle', (0, 1.3, 0.35), {'MMUse': {'use': 'bindery.press-push', 'kind': 0, 'radius': 0.4}}, parent=pr)
    moved = at(press, pry, (1.3, 0, 0))
    pm = B.piece('SM_StandingPress', 'Standing Press (moved)', moved, pry, comps={'MMReveal': {'shown_at_start': 0}})
    platen = newref('Press Platen (moved)')
    obj('Press Platen (moved)', (0, 0.9, 0), {'MeshRenderer': {'mesh': KIT['SM_PressPlaten']['parts'][0]}}, parent=pm, ref=platen)
    rest_of(platen, 'SM_PressPlaten')
    obj('Press Bed (moved)', (0, 0.65, 0), {'MMUse': {'use': 'bindery-press', 'kind': 1, 'radius': 0.55}}, parent=pm)
    niche = at(press, pry, (0, FLOOR_LIFT, 0.45))                 # the press's service hatch: the niche behind it
    obj('Hidden Niche', niche, {'MMSlot': {'rule': 'id:bindery-offcut-list', 'radius': 0.25}}, parent=B.root)
    slots['Hidden Niche'] = (niche, 0)
    B.avoid += [(press[0] - 1.2, press[2] - 1.2, press[0] + 2.5, press[2] + 1.2)]
    cb, _, _ = B.special('SM_ThreadCabinet', 'Thread Cabinet')
    obj('Thread Drawers', (0, 1.0, -0.3), {'MMUse': {'use': 'bindery.thread', 'kind': 0, 'radius': 0.5}}, parent=cb)
    B.special('SM_GluePot', 'Glue Pot', comps={'MMUse': {'use': 'bindery.paste', 'kind': 0, 'radius': 0.3}}, colliders=False)
    _, cut, _ = B.find('SM_CuttingBoard')
    B.piece('SM_LeatherOffcut', 'Leather Offcut', (cut[0] - 0.7, cut[1] + 0.005, cut[2] + 0.15), 30, colliders=False,
            comps={'MMUse': {'use': 'bindery.leather', 'kind': 0, 'radius': 0.3}, 'MMReveal': {'shown_at_start': 1}})
    wsr, ws, wsy = B.special('SM_FiveSlotShelf', 'Five-Slot Shelf')
    wens = {b['id']: b for bs in books_by_room.values() for b in bs if b['id'].startswith('wens-five-threads-')}
    for n, x in enumerate((0.16, 0.08, 0.0, -0.08, -0.16), 1):
        # spine out between its uprights, as the registers stand (turned a quarter, the books crossed them): its spine 1 cm
        # inside the shelf's front edge (z -0.24)
        z = round(-0.23 + (book_half(wens[f'wens-five-threads-{n}'])[2] if f'wens-five-threads-{n}' in wens else 0.077), 4)
        nm = f'Wen {n}'
        obj(nm, (x, 0.02, z), {'MMSlot': {'rule': f'id:wens-five-threads-{n}', 'run': 'bindery.wen', 'order': n - 1,
                                              'radius': 0.05}}, parent=wsr, yaw=0)   # (their order is the puzzle; books: a row for Mark Shelf)
        slots[nm] = (at(ws, wsy, (x, 0.02, z)), wsy)
    # the loft ladder: a portal within the room (writing: a ladder; the keeper does not climb)
    _, lad, lady = B.find('SM_Ladder_Fixed_3m')
    foot = at(lad, lady, (0, 0, -0.9))
    topp = at(lad, lady, (0, 3.0, 1.2))
    obj('Loft Ladder (foot)', foot, {'MMDoor': {'door': 'bindery.loft-ladder', 'end': 0, 'spawn': 0.3, 'radius': 1.2,
                                                'face': (lady + 180) % 360}}, parent=B.root, yaw=(lady + 180) % 360)
    obj('Loft Ladder (top)', topp, {'MMDoor': {'door': 'bindery.loft-ladder', 'end': 1, 'spawn': 0.6, 'radius': 1.2,
                                               'face': lady % 360}}, parent=B.root, yaw=lady)
    _, door_w, _ = B.find('SM_Wall_Portal_P1_4m')
    satchel_at = at(door_w, 90, (1.6, 0, -1.4))
    satchel_at = (satchel_at[0], FLOOR_LIFT, satchel_at[2])
    _, sky, _ = B.find('SM_Ceiling_Skylight_4m')
    B.lamp('Skylight', (sky[0], sky[1] - 0.6, sky[2]), fuel='', flame_mesh=None,
           light={'intensity': 2.4, 'range': 10, 'col_r': 0.92, 'col_g': 0.92, 'col_b': 0.86, 'flicker': 0, 'shadows': 1})
    B.lights({'brazier': 'Paste Kitchen Lamp'})
    B.portals({'bindery.west-door': 'Passage Door', 'bindery.back-door': 'Chandlery Door'})
    # the drying lines by the back door: beeswax for sealing the Chandlery's draught (rooms.md room 6)
    bd = next(p for p in B.L['portals'] if p['id'] == 'bindery.back-door')
    obj('Drying Lines', at(B.E(*bd['pos']), bd['yaw'], (1.4, 1.6, -1.8)), {'MMUse': {'use': 'bindery.drying-lines', 'kind': 0, 'radius': 0.8}},
        parent=B.root)
    bays.room(B, shelf_books('bindery'))
    B.build_rest()

    # =========================================================== ROOMS 4-8 (tools/rooms_act1.py)
    act1_special = rooms_act1.build(sys.modules[__name__], rooms, bays, slots, books_by_room, shelf_books)
    # =========================================================== ROOMS 9-13 (tools/rooms_act2.py)
    act1_special.update(rooms_act2.build(sys.modules[__name__], rooms, bays, slots, books_by_room, shelf_books))
    # =========================================================== ROOMS 14-16 (tools/rooms_act3.py)
    act1_special.update(rooms_act3.build(sys.modules[__name__], rooms, bays, slots, books_by_room, shelf_books))
    # =========================================================== ROOMS 17-22 (tools/rooms_act3b.py)
    act1_special.update(rooms_act3b.build(sys.modules[__name__], rooms, bays, slots, books_by_room, shelf_books))
    # =========================================================== ROOMS 23-27 (tools/rooms_act4.py)
    act1_special.update(rooms_act4.build(sys.modules[__name__], rooms, bays, slots, books_by_room, shelf_books))
    # =========================================================== ROOMS 28-31 (tools/rooms_act5.py)
    act1_special.update(rooms_act5.build(sys.modules[__name__], rooms, bays, slots, books_by_room, shelf_books))
    # =========================================================== THE KEEPER'S BEDROOM AND NOVEL (tools/rooms_bedroom.py)
    rooms_bedroom.build(sys.modules[__name__], rooms[rooms_bedroom.ROOM], slots)
    # =========================================================== REACTION MASS (tools/rooms_reaction_mass.py)
    rooms_reaction_mass.build(sys.modules[__name__], rooms[rooms_reaction_mass.ROOM], bays, slots,
                              shelf_books(rooms_reaction_mass.ROOM), act1_special)

    # ---- LIGHT FOR THE PUZZLE FACES (lighting's close-up check, 2026-11-28, shared notes puzzles/FACES.md): plain fills,
    #      always on (not lamps the keeper lights), so a plate, a dial or a coffer reads at every hour. World metres ----
    for rid, name, pos, inten, reach, col in (
            ('chronicle-stacks', 'Lock Plate Fill', (1753.68, 1.7, 11.1), 1.0, 3.0, (1.0, 0.85, 0.65)),   # (lighting: 0.6, 2.5 too dim)
            ('vestibule', 'Register Case Fill', (4.0, 1.8, 7.55), 0.6, 2.5, (1.0, 0.86, 0.66)),
            ('cipher-cabinet', 'Cipher Desk Fill', (2509.6, 1.6, -1.0), 0.5, 2.0, (1.0, 0.86, 0.66)),
            ('counting-house', 'Coffer Fill', (3234.2, 1.1, -0.8), 0.4, 2.0, (1.0, 0.85, 0.65)),
            # (lighting's round 27 recheck, puzzles/FACES.md: the lectern's word wheels and the globe's date wheels near black)
            ('reading-room', 'Word Wheel Fill', (250.0, 1.3, -0.75), 0.5, 1.6, (1.0, 0.86, 0.66)),
            ('map-gallery', 'Globe Fill', (1019.1, 1.2, -1.15), 0.55, 2.2, (1.0, 0.86, 0.66)),
            ('tablet-vault', 'Vault Fill 1', (5746.0, 3.5, -4.0), 0.8, 10.0, (0.9, 0.82, 0.7)),
            ('tablet-vault', 'Vault Fill 2', (5754.0, 3.5, -4.0), 0.8, 10.0, (0.9, 0.82, 0.7))):
        if rid in rooms:
            rooms[rid].fill(name, pos, inten, reach, col)
    # (lighting's review: rooms dark at every hour; proposals, not yet runtime-tested by lighting)
    if 'cipher-cabinet' in rooms:                         # two lights in 21 x 17 m: two room fills at the east and west thirds
        R_c = rooms['cipher-cabinet']                      # (its floor: the room's own size, as the mess's floors reckon it)
        fr = (R_c.ox - R_c.L['size_m'][0] / 2, -R_c.L['size_m'][1] / 2, R_c.ox + R_c.L['size_m'][0] / 2, R_c.L['size_m'][1] / 2)
        for k, t in ((1, 1 / 3), (2, 2 / 3)):
            rooms['cipher-cabinet'].fill(f'Cabinet Fill {k}', (fr[0] + (fr[2] - fr[0]) * t, 2.8, (fr[1] + fr[3]) / 2), 0.9, 9.0, (1.0, 0.86, 0.66))
    for rid, name, art_pos in (('memory-theatre', 'Stage Lamp 1', (-3.5, -5.5, 2.5)), ('memory-theatre', 'Stage Lamp 2', (3.5, -5.5, 2.5)),
                               ('little-theatre', 'Stalls Lamp 1', (-4.0, -2.0, 3.0)), ('little-theatre', 'Stalls Lamp 2', (4.0, -2.0, 3.0))):
        if rid in rooms:                                  # (always lit, as a lamp the house keeps burning: shadows on)
            obj(name, rooms[rid].E(*art_pos), {'PointLight': {'on': 1, 'intensity': 2.4, 'col_r': 1.0, 'col_g': 0.72, 'col_b': 0.42,
                                                              'range': 10, 'flicker': 0.15, 'flicker_speed': 6, 'shadows': 1, 'bounce': 0.25}},
                parent=rooms[rid].root)
    if HAS_MOOD:
        for rid, R_ in rooms.items():
            obj('Room Mood', (0, 0, 0), {'RegionGrade': dict(HOUSE_MOOD, **ROOM_MOODS.get(rid, {}))}, parent=R_.root)
    if 'dream-gallery' in rooms:                         # the glass case: its nearest lamp is 15 m off; a spot from above
        obj('Glass Case Light', (2750.0, 2.2, 0.0),
            {'SpotLight': {'on': 1, 'intensity': 2.5, 'col_r': 1.0, 'col_g': 0.9, 'col_b': 0.75, 'range': 4, 'flicker': 0,
                           'flicker_speed': 6, 'shadows': 1, 'bounce': 0.2, 'inner_angle': 20, 'outer_angle': 40}},
            parent=rooms['dream-gallery'].root, rot=(-0.7071, 0.0, 0.0, 0.7071))

    # ---- the books: the mess on the floors, and the few that are somewhere particular ----
    special = {
        # (on the hopper's floor; the Seventh's register at the far side, in view over the near one)
        'register-of-keepers-seventh': ('vestibule', 'at', (hopper_in[0], 0.15, hopper_in[2] - 0.12), 90),
        'goodnight-seawall': ('vestibule', 'at', (hopper_in[0], 0.15, hopper_in[2] + 0.12), 90),
        'loop-diary-of-a-june-snow': ('vestibule', 'at', at(hop, hopy, (0, 0.95, -0.15)), 90),
        # THE LETTER ON THE DESK (2026-11-28, writing's onboarding gap 5): in view at New Game, read with F,
        # and its rack by the desk is the first "own place" lesson (its home stays the rack)
        'letter-of-appointment': ('vestibule', 'at', at(desk, dy, (-0.05, DESK_TOP + FLOOR_LIFT, -1.04)), dy),
        'the-falconers-word': ('reading-room', 'at', case_bed, 90),
        'the-night-sonnets': ('reading-room', 'at', gallery_spots[0], galy - 90),
        'the-lay-of-the-drowned-bell': ('reading-room', 'at', gallery_spots[1], galy - 90),
        'bindery-offcut-list': ('bindery', 'slot', 'Hidden Niche'),
    }
    special.update(act1_special)
    floors = {rid: (R_.ox - R_.L['size_m'][0] / 2 + 1.2, -R_.L['size_m'][1] / 2 + 1.2, R_.ox + R_.L['size_m'][0] / 2 - 1.2,
                    R_.L['size_m'][1] / 2 - 1.2) for rid, R_ in rooms.items()}
    # (art's re-audit of 38e16a1c: the Reading Room's west third bare -- its floor runs past its layout's size; the room's
    #  ground-floor tiles bound its mess where it has them, 1.2 m in from their edge)
    for rid, R_ in rooms.items():
        sq = R_.__dict__.get('floor_squares')
        if sq:
            floors[rid] = (min(a[0] for a in sq) + 1.2, min(a[1] for a in sq) + 1.2, max(a[2] for a in sq) - 1.2, max(a[3] for a in sq) - 1.2)
    floors.update(rooms_act1.FLOORS(rooms))
    floors.update(rooms_act2.FLOORS(rooms))
    floors.update(rooms_act3.FLOORS(rooms))
    floors.update(rooms_act3b.FLOORS(rooms))
    floors.update(rooms_act4.FLOORS(rooms))
    floors.update(rooms_act5.FLOORS(rooms))
    floors.update(rooms_bedroom.FLOORS(rooms))
    floors.update(rooms_reaction_mass.FLOORS(rooms))
    placed = 0
    every = {b['id']: b for r in books_by_room.values() for b in r}
    # a book cut into VOLUMES: a place named for the book takes its primary volume (the rest drift with the mess)
    every.update({b['book']: b for r in books_by_room.values() for b in r if b.get('book') and b.get('primary')})
    special_ids = {every[k]['id'] for k in special if k in every}
    for rid in SLICE_ROOMS:
        drift = [b for b in books_by_room.get(rid, []) if b['id'] not in special_ids]
        # each room's mess from its own stream: one room's count (VOLUMES) never moves another's
        # A MESS THAT READS AS ONE (design ruling, 2026-11-27b: "the books scattered around the floor are all standing vertically
        # and really should be laying horizontal ... a handful of piles ... and some of them scattered around the room
        # in random spots"): every strewn volume lies flat on a cover, a few degrees off true; a handful of piles a room
        # (4 to 12 a pile, each book a little askew of the one under it; one pile a room toppled, its books slid out in a
        # fan); the rest alone at their scatter spots. All from the room's own streams (the positions keep theirs), asleep
        # until touched; a pile's books are taken from the top. A PILE IS A HEAP (design ruling, 2026-11-27c: "I don't mean jenga
        # stacks of vertical books"): low and wider than tall, turned anyhow, the big books under (heap())
        prng = random.Random(f'pose:{rid}')
        # CLEAR OF THE CASES (the settled mess, 2026-11-27c: books scattered inside a case's box were flung through the floor
        # when touched): every case, bay and cabinet on the floor, the shelving pass's too (build_rest never saw those)
        for q in rooms[rid].L['pieces']:
            if q['mesh'].startswith(('SM_Bookcase', 'SM_LedgerBay', 'SM_RegisterCase', 'SM_DrawerCabinet', 'SM_Carrel',
                                     'SM_PlanChest', 'SM_Lectern')) and abs(q['pos'][2]) < 0.5:
                qp = rooms[rid].E(*q['pos'])
                rooms[rid].avoid.append((qp[0] - 0.65, qp[2] - 0.65, qp[0] + 0.65, qp[2] + 0.65))
        # and out of every low place on the room's root (a puzzle's socket, a desk's catch): its radius and a book's reach
        for (zp, zr) in SLOT_ZONES.get(rooms[rid].root, []):
            if zp[1] < 0.6:
                m = zr + 0.15
                rooms[rid].avoid.append((zp[0] - m, zp[2] - m, zp[0] + m, zp[2] + m))
        if os.environ.get('MM_MESS_DEBUG') == rid:
            print('  DEBUG', rid, 'rect', floors[rid], 'avoid', len(rooms[rid].avoid), [tuple(round(v, 1) for v in a) for a in rooms[rid].avoid][:60],
                  'squares', len(rooms[rid].__dict__.get('floor_squares') or []), 'scattered before', len(rooms[rid].__dict__.get('scattered', [])))
        table = rooms[rid].__dict__.get('floor_table')
        if table:                                         # A FLOOR LAID BY ITS OWN PLAN (Reaction Mass, tools/rm_floor.py): each book where it says
            at_ = {r['id']: r for r in table}
            lost = [b['id'] for b in drift if b['id'] not in at_]
            if lost or len(at_) != len(drift):
                raise SystemExit(f'{rid}: its floor table has {len(at_)} books, the room {len(drift)}; not in it: {lost[:5]} (python tools/rm_floor.py)')
            for b in drift:
                r = at_[b['id']]
                x, _, z = rooms[rid].E(r['x'], r['y'])
                a = math.radians(r['yaw'])                # its height's direction, in the layout: x runs the other way in the engine
                yaw = next(y for y in (math.degrees(math.atan2(s_ * math.sin(a), -math.cos(a))) for s_ in (1, -1))
                           if math.hypot(rot2(1.0, 0.0, y)[0] + math.cos(a), rot2(1.0, 0.0, y)[1] - math.sin(a)) < 1e-6)
                prng.random()                         # (drawn as before: the rest of the house's deal stays where it was)
                face = r.get('face', -1)              # its front board up (12-22: the covers seen at game scale); the table may say
                p, MESS_ROT[b['id']] = flat_pose(b, (x, r['z'], z), yaw, face)
                MESS_FLOOR[b['id']] = r['z']               # (where it rests: on the floor, or on the books under it)
                LOOSE_IDS.add(b['id'])
                DEALT.add(b['id'])
                place_book(rooms[rid], b, p, yaw)
                placed += 1
            print(f'  floor {rid}: {len(drift)} books as its table lays them')
            continue
        spots = scatter(random.Random(f'mess:{rid}'), rooms[rid], floors[rid], len(drift))
        floor_at = lambda q: (q[0], q[1] - FLOOR_LIFT, q[2])     # a book's underside exactly on the floor (scatter lifts its points 2 mm)
        rect = floors[rid]

        avoid_grid = [_RectGrid(rooms[rid].avoid)]

        def clear(fp, R_=rooms[rid], rect=rect):
            # every corner of a flat book's footprint on the room's floor and out of every case, desk and table's
            for sa in (-1, 1):
                for sb in (-1, 1):
                    x = fp[0] + sa * fp[4] * fp[2][0] + sb * fp[5] * fp[3][0]
                    z = fp[1] + sa * fp[4] * fp[2][1] + sb * fp[5] * fp[3][1]
                    if not (rect[0] + 0.05 <= x <= rect[2] - 0.05 and rect[1] + 0.05 <= z <= rect[3] - 0.05):
                        return False
                    if avoid_grid[0].n != len(R_.avoid):
                        avoid_grid[0] = _RectGrid(R_.avoid)
                    if any(a[0] <= x <= a[2] and a[1] <= z <= a[3] for a in avoid_grid[0].at(x, z)):
                        return False
            return True
        books = [b for b in drift if b.get('kind') != 'document']
        # three standing piles at least in a room of a dozen strewn books or more (more in a big room), and from thirty
        # books one more pile toppled; piled books no more than six in ten of the room's (the rest alone)
        # (THE RE-CUT, 1,000+ a room: eight piles of a dozen left a thousand books alone, more than a floor holds, the Long
        #  Stair's 703 of 1,142 with no clear spot: a big room's mess is mostly heaps, more of them and a little taller)
        big = len(books) >= 300
        standing = 0 if len(books) < 12 else max(3, min(60 if big else 8, len(books) // (18 if big else 30)))
        n_piles = standing + (1 if len(books) >= 30 else 0)
        lo = 5 if len(books) >= 20 else 4                 # five at least (one slid off still leaves four); a small room's four
        sizes = [prng.randint(lo, 16 if big else 12) for _ in range(n_piles)]
        cap = max(lo * n_piles, int(len(books) * (0.85 if big else 0.6)))
        while sum(sizes) > cap and max(sizes, default=0) > lo:
            sizes[sizes.index(max(sizes))] -= 1
        toppled = n_piles - 1 if len(books) >= 30 else -1
        # HEAPS, NOT A CARPET (the director's rule, art's dressing review of f7a4f475: every room an even carpet of ~1,100 books in
        # 55-87 small clumps): a big room's mess is a handful of HEAPS -- 5 to 8, mixed sizes, about six in ten of its books,
        # low (each a cluster of low piles, rings half a metre apart) and against its walls and cases -- and the rest
        # scattered thin
        heap_of = None
        if big:
            # MOUNDS, NOT PATCHES (art's re-audit of 113b51cd, art/reviews/recut-dressing-113b51cd.md: 7 heaps 2-3 m wide and
            # 9-15 cm tall, ~550 books alone half a metre apart -- the carpet): each heap ONE cone heap (heap(cone=True)),
            # 85 % of a big room's books heaped (90 % under 300 m2), the rest alone at least a metre apart; the heaps'
            # centres round the room's real walls (its floor squares and its cases, not their bounding rect), S, N, E, W in turn
            n_heaps = max(5, min(8, len(books) // 170))
            rect_a = floors[rid]
            area = max(1.0, (rect_a[2] - rect_a[0]) * (rect_a[3] - rect_a[1]))
            share = 0.9 if area < 300 else 0.85
            sq_ = rooms[rid].__dict__.get('floor_squares')
            def free_at(x, z, R_=rooms[rid], rect=rect_a, sq_=sq_):
                if avoid_grid[0].n != len(R_.avoid):
                    avoid_grid[0] = _RectGrid(R_.avoid)
                if sq_:
                    if not any(a[0] <= x <= a[2] and a[1] <= z <= a[3] for a in sq_):
                        return False
                elif not (rect[0] - 1.2 <= x <= rect[2] + 1.2 and rect[1] - 1.2 <= z <= rect[3] + 1.2):
                    return False
                return not any(a[0] <= x <= a[2] and a[1] <= z <= a[3] for a in avoid_grid[0].at(x, z))
            def reach(sp, dx, dz):
                d = 0.25
                while d < 8.0 and free_at(sp[0] + dx * d, sp[2] + dz * d):
                    d += 0.25
                return d
            sides = {'S': [], 'N': [], 'E': [], 'W': []}
            for sp in spots:
                rs = {'S': reach(sp, 0, -1), 'N': reach(sp, 0, 1), 'E': reach(sp, 1, 0), 'W': reach(sp, -1, 0)}
                e_ = min(rs.values())
                if 1.0 <= e_ <= 2.5 and min(rs['S'] + rs['N'], rs['E'] + rs['W']) >= 6.0:   # (no strip under 6 m wide)
                    sides[min(rs, key=rs.get)].append((e_, sp))
            for s_ in sides.values():
                s_.sort(key=lambda q: q[0])
            centres = []
            if rid == 'reading-room':                     # (art: the hall's thin west end, by the Grand Stair: one heap there)
                west = min(spots, key=lambda sp: (sp[0] - 233.5) ** 2 + (sp[2] - 3.0) ** 2)
                if (west[0] - 233.5) ** 2 + (west[2] - 3.0) ** 2 <= 2.25:
                    centres.append(west)
                    n_heaps += 1                          # (a small heap of its own, not one of the walls')
                else:                                     # (no scatter spot there: the stair, table and tea chests; art
                    found_w = None                        #  79c62f1f: the point itself, then 0.25 m steps out to 2.5 m)
                    for d_ in [0.0] + [0.25 * k_ for k_ in range(1, 11)]:
                        for j_ in range(1 if d_ == 0 else 16):
                            px = 233.5 + d_ * math.cos(2 * math.pi * j_ / 16)
                            pz = 3.0 + d_ * math.sin(2 * math.pi * j_ / 16)
                            if px >= 232.0 and clear((px, pz, (1.0, 0.0), (0.0, 1.0), 0.25, 0.25)):   # (in the hall's x 232-240)
                                found_w = (px, west[1], pz)
                                break
                        if found_w:
                            break
                    if not found_w:                       # (anywhere clear in the hall's west end, nearest the point)
                        cand = [(233.5 + 0.25 * i_, 3.0 + 0.25 * j_) for i_ in range(-6, 27) for j_ in range(-12, 13)]
                        cand = [q for q in cand if q[0] >= 232.0 and clear((q[0], q[1], (1.0, 0.0), (0.0, 1.0), 0.2, 0.2))]
                        if cand:
                            q = min(cand, key=lambda q: (q[0] - 233.5) ** 2 + (q[1] - 3.0) ** 2)
                            found_w = (q[0], west[1], q[1])
                    if found_w:
                        centres.append(found_w)
                        n_heaps += 1
                    print(f'  heaps reading-room: west heap at {found_w} (floor rect {tuple(round(v, 1) for v in rect_a)})')
            for gap in (3.5, 2.5, 1.5):
                pos_ = {k_: 0 for k_ in sides}
                while len(centres) < n_heaps and any(pos_[k_] < len(sides[k_]) for k_ in sides):
                    for k_ in ('S', 'N', 'E', 'W'):
                        while pos_[k_] < len(sides[k_]):
                            sp = sides[k_][pos_[k_]][1]
                            pos_[k_] += 1
                            if all((sp[0] - q[0]) ** 2 + (sp[2] - q[2]) ** 2 >= gap * gap for q in centres):
                                centres.append(sp)
                                break
                        if len(centres) >= n_heaps:
                            break
                if len(centres) >= n_heaps:
                    break
            for sp in spots:                              # (a room with too few wall spots: any spot, 3.5 m apart)
                if len(centres) >= n_heaps:
                    break
                if all((sp[0] - q[0]) ** 2 + (sp[2] - q[2]) ** 2 >= 3.5 * 3.5 for q in centres):
                    centres.append(sp)
            n_heaps = max(1, len(centres))
            r_est = 0.07 * math.sqrt(len(books) * share / n_heaps) + 0.5
            # the ones left alone: in scatter order (the first, best-spaced spots), a metre apart and clear of the heaps
            spot_of = {b['id']: sp for b, sp in zip(drift, spots)}
            loose_n = len(books) - int(len(books) * share)
            loose, heaped, kept = [], [], []
            for b in books:
                sp = spot_of[b['id']]
                if (len(loose) < loose_n and all((sp[0] - q[0]) ** 2 + (sp[2] - q[2]) ** 2 >= 1.0 for q in kept)
                        and all((sp[0] - q[0]) ** 2 + (sp[2] - q[2]) ** 2 >= r_est * r_est for q in centres)):
                    loose.append(b)
                    kept.append(sp)
                else:
                    heaped.append(b)
            w_ = [prng.uniform(0.6, 1.5) for _ in range(n_heaps)]
            if rid == 'reading-room' and n_heaps > 1:
                w_[0] = 0.5                               # (the west end's heap: small, by the stair)
            sizes = [int(len(heaped) * x_ / sum(w_)) for x_ in w_]
            sizes[0] += len(heaped) - sum(sizes)
            heap_of = list(range(n_heaps))
            toppled = -1
            books = heaped + loose
            print(f'  heaps {rid}: {n_heaps} heaps of {sorted(sizes)}, {len(loose)} alone')
        plan = {}                                         # book id -> (origin, rotation)
        taken = _FootList()                               # every flat book's footprint laid in the room so far
        # ...and what lies on this floor before any pile (the settled mess, 2026-11-27d: a heap laid over a document or a
        # puzzle's set-down book pushed both apart when touched): a document at its scatter spot, a special at its spot
        for b, sp in zip(drift, spots):
            if b.get('kind') == 'document':
                taken.append((sp[0], sp[2], (1.0, 0.0), (0.0, 1.0), 0.16, 0.16))
        for _bid, w in special.items():
            if w[0] == rid and w[1] != 'slot' and isinstance(w[2], (tuple, list)) and len(w[2]) == 3:
                taken.append((w[2][0], w[2][2], (1.0, 0.0), (0.0, 1.0), 0.2, 0.2))
        # the piles' bases: their scatter spots, kept 1.4 m apart (a heap spreads to half a metre: two must not read as one)
        bases = []
        if heap_of is not None:
            bases = list(centres)                         # (each heap one cone heap at its centre)
        else:
            for sp in spots:
                if len(bases) < len(sizes) and all((sp[0] - q[0]) ** 2 + (sp[2] - q[2]) ** 2 >= 1.96 for q in bases):
                    bases.append(sp)
        bases += spots[:len(sizes) - len(bases)]
        k = 0
        for pi, n in enumerate(sizes):
            base = floor_at(bases[pi])
            if pi == toppled:                             # slid out in a fan along the floor, each on the one before
                d = prng.uniform(0, 360)
                yaw0 = prng.uniform(0, 360)
                laid = []
                for j in range(n):
                    bk = books[k + j]
                    off = 0.17 * j
                    c = (base[0] + math.sin(math.radians(d)) * off, base[2] + math.cos(math.radians(d)) * off)
                    yaw = yaw0 + prng.uniform(-40, 40)
                    fp = footprint(bk, (c[0], 0, c[1]), yaw)
                    # a fan is one or two books deep, and STABLE (the settled mess): a book slid over another lies on it
                    # only with its centre over that one's middle half and that one on the floor; else it slides on until
                    # it lies clear on the floor
                    for _step in range(12):
                        meet = [(f, top, lvl) for f, top, lvl in laid if footprints_meet(f, fp)]
                        if not meet:
                            rest = base[1]
                            break
                        top_ = max(top for f, top, lvl in meet)
                        if all(not lvl for f, top, lvl in meet) and any(abs(top - top_) < 0.002 and over(f, c[0], c[1], 0.5) for f, top, lvl in meet):
                            rest = top_
                            break
                        c = (c[0] + math.sin(math.radians(d)) * 0.06, c[1] + math.cos(math.radians(d)) * 0.06)
                        fp = footprint(bk, (c[0], 0, c[1]), yaw)
                    else:
                        rest = base[1]
                    taken.append(fp)
                    MESS_FLOOR[bk['id']] = base[1]
                    plan[bk['id']] = flat_pose(bk, (c[0], rest, c[1]), yaw, 1 if prng.random() < 0.5 else -1,
                                               0.0)
                    laid.append((fp, rest + book_half(bk)[0] * 2 + 0.0005, rest > base[1]))
            else:
                packed_ = heap_of is not None and rid != 'reading-room'   # (art: the Reading Room passes as it is)
                got = heap(prng, books[k:k + n], base, clear, taken, cone=heap_of is not None, packed=packed_)
                plan.update(got)
                MESS_FLOOR.update((bid_, base[1]) for bid_ in got)
                # A HEAP THAT WILL NOT TAKE THEM ALL (art's re-audit of a06a3a77): the rest start another heap at the nearest
                # scatter spot 2.5 m from every heap (mid-room too once the walls are taken; the spots keep clear of doors)
                left = [bk for bk in books[k:k + n] if bk['id'] not in got]
                prev = base
                for _more in range(12):
                    if not packed_ or not left:
                        break
                    far = [sp for sp in spots if all((sp[0] - q[0]) ** 2 + (sp[2] - q[2]) ** 2 >= 2.5 * 2.5 for q in centres)]
                    if not far:
                        break
                    sp = min(far, key=lambda s: (s[0] - prev[0]) ** 2 + (s[2] - prev[2]) ** 2)
                    centres.append(sp)
                    prev = floor_at(sp)
                    got = heap(prng, left, prev, clear, taken, cone=True, packed=True)
                    plan.update(got)
                    MESS_FLOOR.update((bid_, prev[1]) for bid_ in got)
                    left = [bk for bk in left if bk['id'] not in got]
                    extra_heaps = rooms[rid].__dict__.get('extra_heaps', 0) + 1
                    rooms[rid].__dict__['extra_heaps'] = extra_heaps
            k += n
        rooms[rid].__dict__['piles'] = len(sizes)
        if heap_of is not None:
            print(f'  heaps laid {rid}: {len(plan)} of {len(books)} in heaps ({rooms[rid].__dict__.get("extra_heaps", 0)} more '
                  f'heaps started), {len(books) - len(plan)} alone')
        # a room appended after the keeper's bedroom (Reaction Mass) turns its books from its own stream: the shared one
        # stays as it was, so nothing placed after the books (the place_extras, the Memory Theatre's images) moves
        yaw_rng = rng if ROOM_ORDER.index(rid) <= ROOM_ORDER.index('keepers-bedroom') else random.Random(f'yaw:{rid}')
        for b, p in zip(drift, spots):
            yaw = yaw_rng.uniform(0, 360)
            if b.get('kind') != 'document':
                if b['id'] in plan:
                    p, MESS_ROT[b['id']] = plan[b['id']]
                else:                                     # alone: flat on either cover, turned and nudged till it lies clear
                    best_p, best_yaw, found = p, yaw, False
                    for dx_, dz_ in ((0, 0), (0.12, 0), (-0.12, 0), (0, 0.12), (0, -0.12), (0.2, 0.2), (-0.2, -0.2)):
                        for _turn in range(8):
                            fp_ = footprint(b, (p[0] + dx_, 0, p[2] + dz_), yaw + 45 * _turn)
                            if clear(fp_) and not taken.any_meets(fp_):
                                best_p, best_yaw, found = (p[0] + dx_, p[1], p[2] + dz_), yaw + 45 * _turn, True
                                break
                        if found:
                            break
                    p, yaw = best_p, best_yaw
                    taken.append(footprint(b, (p[0], 0, p[2]), yaw))
                    p, MESS_ROT[b['id']] = flat_pose(b, floor_at(p), yaw, 1 if prng.random() < 0.5 else -1, 0.0)
            LOOSE_IDS.add(b['id'])
            DEALT.add(b['id'])
            place_book(rooms[rid], b, p, yaw)
            placed += 1
        if rooms[rid].__dict__.get('piled'):
            print(f'  close {rid}: {rooms[rid].piled} of {len(drift)} books set closer than half a metre (the floor is full)')
        if rooms[rid].__dict__.get('crowded'):
            print(f'  CROWDED {rid}: {rooms[rid].crowded} of {len(drift)} books found no clear floor spot')
    for bid, w in special.items():
        b = every.get(bid)
        if not b:
            print('  (no book', bid, 'in the writing data)')
            continue
        room = rooms[w[0]]
        opts = w[4] if len(w) > 4 else {}
        if w[1] == 'slot':
            p, yaw = slots[w[2]]
            place_book(room, b, p, yaw, **opts)
        else:
            # set down at a spot, it lies flat like the rest of the mess (design ruling, 2026-11-27b), a document as it is
            at_p, at_yaw = w[2], w[3]
            LOOSE_IDS.add(bid)
            if b.get('kind') != 'document' and not opts.get('mesh'):
                # its BODY centred on the spot (the settled mess, 2026-11-27d: turned about its base, a book set on the
                # gallery bay's top shelf hung half off it and fell to the gallery when touched)
                at_p, MESS_ROT[b['id']] = flat_pose(b, at_p, at_yaw, 1, 0.0)
            place_book(room, b, at_p, at_yaw, **opts)
        placed += 1
    print(f'{placed} books placed')
    LOOSE_TRACK[0] = True
    rooms_act1.place_extras(sys.modules[__name__], rooms, rng, floors)
    rooms_act2.place_extras(sys.modules[__name__], rooms, rng, floors)
    rooms_act3.place_extras(sys.modules[__name__], rooms, rng, floors)
    rooms_act3b.place_extras(sys.modules[__name__], rooms, rng, floors)
    rooms_act4.place_extras(sys.modules[__name__], rooms, rng, floors)
    rooms_act5.place_extras(sys.modules[__name__], rooms, rng, floors)
    rooms_bedroom.place_extras(sys.modules[__name__], rooms, rng, floors)

    # ---- the slice's things that are not books ----
    # (art's own key since PR 222: a worn iron key on a loop of string, laid out as the Lamp-Room key; the item, its box and its place as before)
    rigid_item(V, 'The Bindery Key', 'vestibule.bindery-key', 'SM_Key_Bindery', {'mesh': KIT['SM_Key_Bindery']['parts'][0]},
               at(desk, dy, (0.42, DESK_TOP + 0.016, -0.95)), 0, (0.05, 0.015, 0.02), 0.2, radius=0.1)
    rigid_item(V, "A Porter's Coat", 'vestibule.porters-coat', 'SM_LeatherOffcut',
               # (round 41: dropped at the stand's foot its 0.66 m length reached 60 mm into the Vestibule's arch wall, 0.45 m off)
               {'mesh': 'SM_LeatherOffcut', 'tint_r': 0.45, 'tint_g': 0.32, 'tint_b': 0.22, 'vis_scale': 3.5},
               (lambda p: (p[0] - 0.45, p[1], p[2]))(at(cs, csy, (0.35, FLOOR_LIFT, 0.35))), 20,
               (0.33, 0.02, 0.19), 1.4, radius=0.3)
    oil = scatter(rng, V, floors['vestibule'], 1)[0]
    rigid_item(V, 'A Yellow Oilskin', 'vestibule.oilskin', 'SM_LeatherOffcut',
               {'mesh': 'SM_LeatherOffcut', 'tint_r': 1.6, 'tint_g': 1.3, 'tint_b': 0.2, 'vis_scale': 3.5}, oil, 40,
               (0.33, 0.02, 0.19), 1.2, radius=0.3)
    sat_mesh = 'SM_Satchel_Wen' if 'SM_Satchel_Wen' in KIT else 'SM_DocumentBox'   # art's satchel (art round 22: a pale box)
    rigid_item(B, "Wen's Satchel", 'bindery.satchel', sat_mesh,
               {'mesh': sat_mesh} if sat_mesh != 'SM_DocumentBox' else {'mesh': 'SM_DocumentBox', 'tint_r': 0.55, 'tint_g': 0.42, 'tint_b': 0.28},
               satchel_at, 0, (0.18, 0.145, 0.07), 0.6, radius=0.25)
    # (round 43: the floor rect is 1.2 m inside the room's box, but the Reading Room's north wall stands at 8.0, inside
    #  it; a point is only kept 0.15 m inside the floor squares, a book's margin, and the desk (half 0.61 x 0.36,
    #  turned) went 0.22 m into that wall: it is kept 0.75 m further in)
    fr = floors['reading-room']
    askew = scatter(rng, RR, (fr[0] + 0.75, fr[1] + 0.75, fr[2] - 0.75, fr[3] - 0.75), 1)[0]
    rigid_item(RR, 'The Reading Desk', 'reading-room.desk', 'SM_ReadingDesk', {'mesh': 'SM_ReadingDesk'}, askew, 24,
               (0.61, 0.38, 0.36), 40, radius=0.8)

    # ---- dust, embers, stains ----
    if HAS_FX:
        for R_ in rooms.values():
            obj(f'{R_.title} Dust', (R_.ox, 2.5, 0), {'ParticleEmitter': dict(DUST_MOTES, extent=8)}, parent=R_.root)
        hearth = find_light(RR, 'the hearth')
        if hearth:
            obj('Hearth Embers', (hearth[0], 0.3, hearth[2]), {'ParticleEmitter': dict(EMBERS, on=0)}, parent=RR.root)
        for i, (R_, p, s) in enumerate(((V, (-3, 2), 2.0), (V, (4, -3), 1.6), (RR, (-10, 3), 2.0), (RR, (9, -3), 1.8), (B, (-5, 0), 1.8))):
            decal(f'Dust Patch {i + 1}', (R_.ox - p[0], 0.02, p[1]), None, 'MM_Decals_Paint', 0, (s, 0.4, s), mode=1, opacity=0.6, parent=R_.root)

    # ---- each room's music and tone ----
    for R_ in rooms.values():
        audio_group(R_)

    # ---- bodies: the keeper starts in the Vestibule by the outer doors, facing the desk ----
    occ = {'RegionOccupant': {'enabled': 1}} if HAS_REGIONS else {}
    obj('Librarian', at(od, ody, (0, 0, -3.0)), dict({'MMPlayer': {}, 'AudioListener': {}}, **occ), ref='$librarian')
    if HAS_FX:
        obj('Librarian FX', (0.25, 1.3, 0.4), {'ParticleEmitter': dict(SPELL_SPARKS)}, parent='$librarian')
    obj('Simulacrum Template', at(od, ody, (1.0, 0, -3.0)), dict({'MMPlayer': {'is_host': 0, 'peer': 0}}, **occ), ref='$sim', active=False)   # (at the root: a saved copy is made again from this object's id)
    # THE KEEPER'S BODY (the director approved art's Tripo keeper, 2026-11-30; "simulacra are literal clones of the keeper"): every
    # player's body is SK_Keeper (its LOD1 at a distance, the engine's), seen by the others and hidden from its own player
    # (src/mm_player.cpp bodies_frame); before the mesh is imported, the old stand-in
    for parent_ref in ('$librarian', '$sim'):
        if 'SK_Keeper' in KIT:
            obj('Body', (0, 0, 0), {'MeshRenderer': {'mesh': KIT['SK_Keeper']['parts'][0]},
                                    'Animator': {'clip': 'idle', 'loop': 1, 'crossfade': 180}}, parent=parent_ref)
        elif parent_ref == '$sim':
            obj('Body', (0, 0.85, 0), {'MeshRenderer': {'mesh': 'gb_body', 'tint_r': 0.6, 'tint_g': 0.75, 'tint_b': 1.0}}, parent=parent_ref)
    # THE FIRST-PERSON HANDS (docs/hands-spec.md): one at the root, placed at the eye each frame by the local player's frame
    # (src/mm_player.cpp hands_frame), the held book on SOCKET_Stack; three plain volumes stand in for the books beneath it
    # (stacked books are out of the world: the sim's)
    if 'SK_KeeperHands' in KIT:
        obj('Player Hands', (0, 0, 0), ref='$player_hands')
        obj('Keeper Hands', (0, -100, 0), {'MeshRenderer': {'mesh': KIT['SK_KeeperHands']['parts'][0], 'cast_shadows': 0},
                                           'Animator': {'clip': 'idle_empty', 'loop': 1, 'crossfade': 150}}, parent='$player_hands')
        # ART'S HELD-ITEM CONTRACT (2026-11-30): hands whose mesh has SOCKET_Letter attach with zero rotation, each socket a
        # book lying in place (src/mm_player.cpp hands_frame); the older hands keep the turned attach
        try:
            with open(os.path.join(ROOT, 'project', 'assets', 'SK_KeeperHands.bmesh'), 'rb') as hf:
                sockets = hf.read()
                if b'SOCKET_Letter' in sockets:
                    obj('Keeper Hands Contract', (0, -100, 0), parent='$player_hands')
                for hold in ('Thin', 'Small', 'Fist', 'Wide'):     # (the holds for things that are no books: src/logic/hold.h)
                    if b'SOCKET_' + hold.encode() in sockets:
                        obj(f'Keeper Hands {hold}', (0, -100, 0), parent='$player_hands')
        except OSError:
            pass
        for k in range(1, 4):
            obj(f'Hand Stack Book {k}', (0, -100, 0), {'MeshRenderer': {'mesh': KIT['SM_Vol_Octavo_28']['parts'][0] if 'SM_Vol_Octavo_28' in KIT
                                                                        else KIT['SM_Book_Octavo']['parts'][0],
                                                                        'cast_shadows': 0, 'visible': 0}}, parent='$player_hands')

    # EVERY ROOM'S OCCUPANCY BOX fitted to its colliders (engine region.fit, mm/region-authoring): the galleries and upper
    # storeys inside it, so a body standing there wakes the room; pad 0.25 m
    if HAS_REGIONS:
        for R_ in rooms.values():
            op({'op': 'region.fit', 'id': R_.root, 'pad': 0.25})

    hud_ops(op, obj, HAS_RICH, HAS_FONTS)
    op({'op': 'scene.finish'})


def find_light(room, note):
    for l in room.L['lights']:
        if note in l.get('note', ''):
            return room.E(*l['pos'])
    return None


def atmosphere():
    atmo = newref('Day and Seasons')
    obj('Day and Seasons', (0, 0, 0), {'Atmosphere': {'on': 1, 'time': 6, 'season': 3.4, 'drive_sun_dir': 1}}, ref=atmo)
    wl = '$window_light'
    obj('Window Light', (250, 16, 0), {'Light': {'on': 1, 'intensity': 1, 'shadows': 1, 'shadow_distance': 45}},
        parent=atmo, ref=wl, rot=q_pitch(-50))
    for name, time, season, f in ATMO_KEYS:
        obj(name, (0, 0, 0), {'AtmosphereKey': dict({'time': time, 'season': season}, **f)}, parent=atmo)
    op({'op': 'component.set', 'id': atmo, 'type': 'Atmosphere', 'fields': {'sun': wl}})


# the tail's lowpass per preset (kHz in the op protocol): a book-lined gallery soaks up the highs, stone
# keeps them (audio_cues.json gives RT60 low / mid / high; the engine's parametric tail takes one cutoff)
DAMPING_KHZ = {'gallery': 4.5, 'small_study': 5.0, 'tall_hall': 7.0, 'stone_vault': 9.0}


def reverb_of(cues, preset):
    """audio_cues.json reverb.presets.<preset> -> the engine's AudioReverb fields (op protocol units:
    seconds, kHz, fractions; the scene stores milli). The impulse is audio's recorded IR clip; a clip the
    shell cannot load falls back to the parametric tail from decay and damping."""
    pre = cues.get('reverb', {}).get('presets', {}).get(preset)
    if not pre:
        return None
    return {'impulse': pre.get('ir', ''), 'wet': pre.get('wet', 0.2), 'decay': (pre.get('rt60_s') or {}).get('mid', 1.0),
            'pre_delay': pre.get('predelay_ms', 10) / 1000.0, 'damping': DAMPING_KHZ.get(preset, 6.0), 'fade': 0.6,
            'ambience_send': cues['reverb'].get('sends', {}).get('ambience', 0.35)}


def load_books(writing_dir):
    by_room = {}
    for f in sorted(os.listdir(os.path.join(writing_dir, 'books'))):
        d = json.load(open(os.path.join(writing_dir, 'books', f), encoding='utf-8'))
        for b in d.get('books', []) + d.get('items', []):
            room = b.get('found_in') if b.get('found_in') in SLICE_ROOMS else b.get('room')
            if b['id'] == 'goodnight-seawall':
                room = 'reading-room'      # it arrives in the Vestibule's hopper; its home is the Reading Room's
            if room in SLICE_ROOMS:
                by_room.setdefault(room, []).append(b)
    return by_room


def load_book_tables():
    """The kit, the painted covers, the volumes' bindings and the display works (author_slice and check_book_dims)."""
    KIT.update({k: v for k, v in json.load(open(os.path.join(ROOT, 'tools', 'kit_parts.json'), encoding='utf-8')).items()
                if not k.startswith('_')})
    KIT['gb_key'] = {'parts': ['gb_key'], 'colliders': False}
    COVERS.update(json.load(open(os.path.join(ROOT, 'project', 'assets', 'cover_variants.json'), encoding='utf-8'))['books'])
    # VOLUMES IN THEIR BINDINGS (art): a work's volumes in its room's atlas material, its tile, a numeral plate and a band
    try:
        bv = json.load(open(os.path.join(ROOT, 'project', 'assets', 'binding_variants.json'), encoding='utf-8'))
        FORMATS.update(bv.get('formats') or {})
        for w in (bv.get('works') or {}).values():
            for v in w.get('volumes') or []:
                BINDINGS[v['id']] = dict(v, material=w['material'], variant=w['variant'], format=w['format'],
                                         numeral_at=w['numeral_at'], band_at=w['band_at'],
                                         numeral_material=w.get('numeral_material', 'bind_numerals'))
        # COVER OPTION B (art 3074b83): a hero or display work, shown face-out (a lectern, a desk, the hand), keeps a
        # painted front board: every volume of a `painted` one wears its book's cover (cover_variants.json) instead of
        # the plain binding; a `pending` one keeps the binding until the director approves its painting
        for wid, dv in (bv.get('display') or {}).items():
            if dv.get('status') != 'painted' or wid not in (bv.get('works') or {}):
                continue
            for v in bv['works'][wid].get('volumes') or []:
                book = re.sub(r'\.v\d+$', '', v['id'])
                cv = COVERS.get(book) or {k: dv[k] for k in ('mesh', 'material', 'variant') if k in dv}
                if cv.get('mesh'):
                    DISPLAY[v['id']] = cv
    except (OSError, ValueError, KeyError):
        pass


def headless(engine, *args):
    """One run of the engine's headless session on this project's scene; its JSON reply."""
    env = dict(os.environ, BLISS_PROJECTS_DIR=os.path.join(ROOT, 'project'))
    r = subprocess.run(['node', os.path.join(ROOT, 'bliss', 'tools', 'scene_api.js'), '--engine', os.path.abspath(engine),
                        '--project', PROJECT, *args], env=env, capture_output=True, text=True, encoding='utf-8')
    if r.returncode:
        raise SystemExit('scene_api failed: ' + (r.stderr or r.stdout)[-2000:])
    return json.loads(r.stdout[r.stdout.index('{'):])


def keep_places(asked, deal=()):
    """Every loose thing back where the last build had it, unless its spot is no longer free (tools/floor_places.py); what the two
    files hold for this build."""
    cm = lambda *v: tuple(int(round(c * 100)) for c in v)
    _old, was = floor_places.load()
    rooms, now, new = {}, {}, {}
    for (o, half, _m, item, room), (pos, rot) in zip(LOOSE_BODIES, asked):
        rooms[room.id] = room
        dealt = item in DEALT
        new[item] = floor_places.Place(room.id, dealt, floor_places.mm(o['pos']), floor_places.mm(o.get('rot') or (0, 0, 0, 1)),
                                       floor_places.mm(half), None if dealt else (floor_places.mm(pos), floor_places.mm(rot)))
    for rid in deal:
        if rid not in rooms:
            raise SystemExit(f'--deal {rid}: no such room')
    for rid, room in rooms.items():
        round_ = room.__dict__.get('round')
        now[rid] = {'deal': was.get(rid, {}).get('deal', 1) + (1 if rid in deal else 0), 'round': list(cm(room.ox, round_)) if round_ else None,
                    'avoid': sorted({cm(*r) for r in room.avoid}), 'squares': sorted({cm(*r) for r in room.__dict__.get('floor_squares') or []}),
                    'doors': sorted({cm(*d) for d in CLEAR_SPOTS if abs(d[0] - room.ox) < 125})}
    moved, final = floor_places.keep(new, now)
    for o, _h, _m, item, _r in LOOSE_BODIES:
        if item in moved:
            o['pos'] = [c / 1000.0 for c in moved[item][0]]
            o['rot'] = [c / 1000.0 for c in moved[item][1]]
    return final, now


def offline_call(a):
    """The server's four answers this tool asks for, from the headless session."""
    def call(method, path, body=None):
        if path.startswith('/api/schema'):
            return {'components': headless(a.engine, '--schema'), 'ui': {'types': ['rich']}}
        if path.startswith('/api/scenes'):
            return [f[:-7] for f in os.listdir(os.path.join(ROOT, 'project', 'scenes')) if f.endswith('.bscene')]
        if path.startswith('/api/tree'):
            return {'tree': headless(a.engine, '--scene', SCENE, '--tree')}
        if path == '/api/author':
            f = a.ops_file or os.path.join(tempfile.mkdtemp(prefix='mm-author-'), 'ops.json')
            with open(f, 'w', encoding='utf-8') as out:
                json.dump(body['ops'], out, separators=(',', ':'))
            print('ops:', f)
            return headless(a.engine, '--scene', SCENE, '--ops', f) if body['save'] else {'ok': True}
        raise SystemExit(f'--offline has no {method} {path}')
    return call


def main():
    global HAS_FX, HAS_RICH, HAS_REGIONS, HAS_REVERB, HAS_FONTS
    ap = argparse.ArgumentParser()
    ap.add_argument('--server', default='http://127.0.0.1:8315')
    ap.add_argument('--token-file', default=os.environ.get('BLISS_TOKEN_FILE', ''))
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--offline', action='store_true')
    ap.add_argument('--engine', default=os.path.join(ROOT, 'build', 'web', 'bliss', 'bliss.js'))
    ap.add_argument('--ops-file', default='')
    ap.add_argument('--deal', action='append', default=[], metavar='ROOM', help='deal this room\'s floor afresh (tools/floor_places.py)')
    ap.add_argument('--writing', default=os.path.join(ROOT, 'build', 'native', 'generated', 'writing_data'))
    a = ap.parse_args()
    load_book_tables()
    LOOPS.update(json.load(open(os.path.join(ROOT, 'audio', 'tools', 'loop_points.json'), encoding='utf-8')))
    rooms_dir = os.path.join(ROOT, 'project', 'data', 'rooms')
    for fn in sorted(os.listdir(rooms_dir)):
        if fn.endswith('.json'):
            with open(os.path.join(rooms_dir, fn), encoding='utf-8') as f:
                PUZZLE_SETS.update(re.findall(r'"shelved":\s*"([^"]+)"', f.read()))
    for rid in SLICE_ROOMS:
        LAYOUTS[rid] = rooms_bedroom.layout() if rid == rooms_bedroom.ROOM else             json.load(open(os.path.join(ROOT, 'art', 'layouts', rid + '.json'), encoding='utf-8'))
    doors_file = os.path.join(a.writing, 'doors.json')
    if os.path.exists(doors_file):
        DOORS.update({d['id']: d for d in json.load(open(doors_file, encoding='utf-8'))['doors']})
    cues = json.load(open(os.path.join(ROOT, 'project', 'data', 'audio_cues.json'), encoding='utf-8'))
    CUES.update(cues)
    for rid in SLICE_ROOMS:                                 # audio's reverb preset for the room (an AudioReverb on its Region)
        rv = reverb_of(cues, cues.get('rooms', {}).get(rid, {}).get('reverb', ''))
        if rv:
            REVERB[rid] = rv
    # zones inside a room (audio_cues.json reverb.zone_kinds): an alcove, a carrel, in its own small_study
    kinds = cues.get('reverb', {}).get('zone_kinds', {})
    for mesh, kind, box_at, half in (('SM_Alcove_4m', 'alcove', (0, 1.5, 1.05), (1.9, 1.5, 1.0)),
                                     ('SM_Carrel', 'carrel', (0, 1.2, -0.45), (0.8, 1.2, 0.75))):
        rv = reverb_of(cues, kinds.get(kind, ''))
        if rv:
            REVERB_ZONES[mesh] = {'at': box_at, 'reverb': dict(rv, half_x=half[0], half_y=half[1], half_z=half[2], fade=0.3)}
    books = load_books(a.writing)
    KIND_OF.update({b['id']: b.get('kind', 'book') for bs in books.values() for b in bs})
    print('slice books:', {r: len(v) for r, v in books.items()}, 'total', sum(len(v) for v in books.values()))
    token = os.environ.get('BLISS_API_TOKEN') or (open(a.token_file).read().strip() if a.token_file else '')
    H = {'Content-Type': 'application/json', 'Authorization': 'Bearer ' + token}

    def call(method, path, body=None):
        # (compact: the re-cut's 136k ops were 35.9 MB as sent, 32.6 compact, against the server's 32 MB for /api/author)
        r = urllib.request.Request(a.server + path, data=json.dumps(body, separators=(',', ':')).encode() if body is not None else None,
                                   method=method, headers=H)
        try:
            return json.loads(urllib.request.urlopen(r, timeout=900).read())
        except urllib.error.HTTPError as e:
            return json.loads(e.read() or b'{}')

    if a.offline:
        call = offline_call(a)
    schema = call('GET', '/api/schema')
    comps_known = schema.get('components') or {}
    HAS_FX = 'ParticleEmitter' in comps_known and 'Decal' in comps_known
    global HAS_MOOD
    HAS_MOOD = 'RegionGrade' in comps_known
    HAS_RICH = 'rich' in ((schema.get('ui') or {}).get('types') or [])
    ui_text = ((schema.get('components') or {}).get('UiText') or {}).get('fields') or []
    HAS_FONTS = 'font' in [f.get('name') if isinstance(f, dict) else f for f in ui_text]   # UiText "font": mm/project-fonts
    print('HUD fonts:', 'yes' if HAS_FONTS else 'no (the UI font)')
    HAS_REGIONS = 'Region' in comps_known and 'RegionOccupant' in comps_known
    HAS_REVERB = 'AudioReverb' in comps_known
    print('regions:', 'yes' if HAS_REGIONS else 'no (the active flag)', '| reverb:', 'yes' if HAS_REVERB else 'no')
    print('particles and decals:', 'yes' if HAS_FX else 'no', '| rich text:', 'yes' if HAS_RICH else 'no')
    build(books, kit_layout.load_spec())
    asked = [(list(o['pos']), list(o.get('rot') or (0, 0, 0, 1))) for o, *_ in LOOSE_BODIES]
    unoverlap()
    kept = keep_places(asked, a.deal)
    one_rule_one_run()
    scenes = call('GET', f'/api/scenes?project={PROJECT}')
    names = [s if isinstance(s, str) else s.get('name', '') for s in (scenes.get('scenes', []) if isinstance(scenes, dict) else scenes)]
    if not any(n.startswith(SCENE) for n in names):
        print('scene_new:', call('POST', '/api/scene_new', {'project': PROJECT, 'name': SCENE, 'title': 'The Vertical Slice'}))
    tree = call('GET', f'/api/tree?project={PROJECT}&scene={SCENE}')
    t = tree.get('tree', {}) if isinstance(tree, dict) else {}
    roots = t.get('roots', []) if isinstance(t, dict) else []
    destroy = [{'op': 'object.destroy', 'id': r['id']} for r in (roots if isinstance(roots, list) else []) if isinstance(r, dict) and 'id' in r]
    batch = destroy + [{'op': 'scene.set', 'name': 'The Vertical Slice'}] + ops
    print(f'{len(destroy)} old roots, {len(ops)} ops')
    res = call('POST', '/api/author', {'project': PROJECT, 'scene': SCENE, 'save': not a.dry_run, 'ops': batch})
    if not res.get('ok'):
        print('author failed:', json.dumps(res)[:2000])
        sys.exit(1)
    print('saved:', res.get('saved'))
    if not a.dry_run:
        floor_places.save(*kept)


if __name__ == '__main__':
    main()
