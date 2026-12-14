#!/usr/bin/env python3
"""Author the GRAYBOX reading room through the dev server's op protocol (POST /api/author) —
the same ops the editor applies, so the result is an ordinary scene a designer opens, edits
and saves in the editor. This script is a repeatable recipe, not a second path: it never
writes a scene file itself.

Re-running rebuilds the scene: it destroys every root object (object.destroy ops), then
creates the room again. World scale: src/mm_units.h (1 unit per metre; docs/game-core.md).

  python tools/author_graybox.py [--server URL] [--token-file F] [--dry-run]

Contents: the Reading Room (two bookcases, an oversize table, a reading desk, a key plinth)
and a locked Annex; 19 test books with call numbers (project/data/books/graybox.json), three
items; 21 HomeSlots in ordered runs; two lamps; one puzzle of each tier (+ a second silent
one); curses (flees, heavy, darken, repel) and boons (lights the room, lightens); two
Forbidden books; a simulacrum template; the HUD.
"""
import argparse
import json
import math
import os
import sys
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from hud_ops import hud_ops  # noqa: E402

PROJECT = 'ManuscriptMastery'
SCENE = 'graybox'

ops = []


def units_per_metre():
    """The world scale, read from its one switch (src/mm_units.h); --units / MM_UNITS overrides it."""
    import re as _re
    if os.environ.get('MM_UNITS'):
        return int(os.environ['MM_UNITS'])
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    text = open(os.path.join(here, 'src', 'mm_units.h'), encoding='utf-8').read()
    return int(_re.search(r'#define MM_UNITS_PER_METRE (\d+)', text).group(1))


# The graybox's numbers are DECIMETRES (it was laid out at 10 units per metre). obj() scales every
# position and every distance field by the world scale, so one switch (mm_units.h) re-authors it.
SCALE = 1.0
DIST_FIELDS = {'ParticleEmitter': ('speed', 'size', 'size_end', 'extent', 'turbulence'), 'Decal': ('size_x', 'size_y', 'size_z'),
               'Collider': ('radius', 'half_x', 'half_y', 'half_z'), 'MMItem': ('radius', 'half_h'),
               'MMSlot': ('radius',), 'MMRoom': ('half_x', 'half_y', 'half_z'), 'MMLamp': ('radius',)}


def scaled(comps):
    out = {}
    for name, fields in (comps or {}).items():
        f = dict(fields)
        for k in DIST_FIELDS.get(name, ()):
            if k in f:
                f[k] = round(f[k] * SCALE, 5)
        out[name] = f
    return out


def op(o):
    ops.append(o)
    return o


def obj(name, pos, comps=None, parent=None, ref=None, rot=None, active=None):
    o = {'op': 'object.create', 'name': name, 'pos': [round(v * SCALE, 5) for v in pos]}
    if comps: o['components'] = scaled(comps)
    if parent: o['parent'] = parent
    if ref: o['as'] = ref
    if rot: o['rot'] = list(rot)
    if active is not None: o['active'] = active
    return op(o)


def yaw(deg):
    a = math.radians(deg) / 2
    return [0, round(math.sin(a), 4), 0, round(math.cos(a), 4)]


def mesh(name, tint=(0.8, 0.8, 0.8)):
    return {'mesh': name, 'tint_r': tint[0], 'tint_g': tint[1], 'tint_b': tint[2]}


def box(hx, hy, hz):
    return {'shape': 1, 'half_x': hx, 'half_y': hy, 'half_z': hz}


STONE = (0.55, 0.52, 0.5)
WOOD = (0.55, 0.38, 0.24)
DARKWOOD = (0.38, 0.26, 0.17)
BRASS = (0.9, 0.72, 0.35)
GOLD = (1.0, 0.82, 0.3)
STRATUM_TINT = {'0': (0.6, 0.4, 0.25), 'I': (1.0, 0.8, 0.3), 'II': (0.3, 0.7, 0.7), 'III': (0.65, 0.55, 0.95),
                'IV': (0.35, 0.08, 0.08)}


HAS_RICH = False     # the engine's UI offers a "rich" node (engine branch mm/rich-text)
HAS_FONTS = False    # the engine's UiText has "font" (engine branch mm/project-fonts)
HAS_FX = False       # the engine has ParticleEmitter and Decal (engine branch mm/atmosphere)

# FX presets (docs/atmosphere.md): the game switches an item's "<name> FX" on and off (its curse,
# a hot Forbidden book, Gleam) and puffs it for spells; the Advanced lighting model draws them.
CURSE_WISPS = {'on': 0, 'rate': 6, 'lifetime': 2.5, 'speed': 0.12, 'spread': 60, 'turbulence': 0.25,
               'size': 0.05, 'size_end': 0.015, 'col_r': 0.55, 'col_g': 0.35, 'col_b': 0.9,
               'col_end_r': 0.2, 'col_end_g': 0.1, 'col_end_b': 0.5, 'alpha': 0.8, 'alpha_end': 0,
               'shape': 1, 'extent': 0.12, 'blend': 1, 'max': 64, 'emissive': 0.4}
EMBERS = {'on': 0, 'rate': 10, 'lifetime': 1.6, 'speed': 0.35, 'spread': 30, 'turbulence': 0.15,
          'size': 0.025, 'size_end': 0.01, 'col_r': 1.0, 'col_g': 0.55, 'col_b': 0.15,
          'col_end_r': 0.6, 'col_end_g': 0.1, 'col_end_b': 0.0, 'alpha': 1, 'alpha_end': 0,
          'shape': 1, 'extent': 0.1, 'blend': 1, 'max': 64, 'emissive': 1.0}
SPELL_SPARKS = {'on': 0, 'rate': 0, 'lifetime': 0.8, 'speed': 0.6, 'spread': 180, 'turbulence': 0.1,
                'size': 0.03, 'size_end': 0.005, 'col_r': 0.95, 'col_g': 0.85, 'col_b': 0.5,
                'col_end_r': 0.4, 'col_end_g': 0.8, 'col_end_b': 0.6, 'alpha': 1, 'alpha_end': 0,
                'shape': 1, 'extent': 0.1, 'blend': 1, 'max': 128, 'emissive': 0.8}
SOOT = {'on': 1, 'size_x': 0.9, 'size_y': 0.5, 'size_z': 0.9, 'opacity': 0.7, 'mode': 0,
        'col_r': 0.12, 'col_g': 0.1, 'col_b': 0.09}


def build():
    # ---- the frame of the world ----
    obj('Environment', (0, 0, 0), {'Environment': {'sky_r': 0.06, 'sky_g': 0.05, 'sky_b': 0.07}})
    obj('Library', (0, 0, 0), {'MMLibrary': {}})

    # rooms: bounds, restoration, locks
    # mess: a seeded run (OP_NEW_RUN, or MMLibrary.seed) scatters these rooms' loose items
    obj('Room: Reading Room', (0, 15, 0), {'MMRoom': {'room_id': 'gb.hall', 'half_x': 50, 'half_y': 15, 'half_z': 40, 'mess': 1}})
    obj('Room: Annex', (0, 15, 60), {'MMRoom': {'room_id': 'gb.annex', 'half_x': 20, 'half_y': 15, 'half_z': 20, 'mess': 1}})
    obj('Room: Severed Stacks', (0, -500, 0), {'MMRoom': {'room_id': 'gb.vault', 'half_x': 5, 'half_y': 5, 'half_z': 5}})

    # floor: hall 5x4 tiles, annex 2x2
    obj('Floor', (0, 0, 0), ref='$floor')
    tiles = [(x, z) for x in (-40, -20, 0, 20, 40) for z in (-30, -10, 10, 30)] + [(x, z) for x in (-10, 10) for z in (50, 70)]
    for i, (x, z) in enumerate(tiles):
        obj(f'Tile {i}', (x, -0.5, z), {'MeshRenderer': mesh('gb_floor_tile', STONE if z < 40 else (0.5, 0.47, 0.44)),
                                        'Collider': box(10, 0.5, 10)}, parent='$floor')

    # walls (panels 20 wide, 30 tall, 2 thick)
    obj('Walls', (0, 0, 0), ref='$walls')
    walls = []
    walls += [((x, 15, -41), 0) for x in (-40, -20, 0, 20, 40)]          # south
    walls += [((x, 15, 41), 0) for x in (-40, -20, 20, 40)]              # north (door at x=0)
    walls += [((51, 15, z), 90) for z in (-30, -10, 10, 30)]             # east
    walls += [((-51, 15, z), 90) for z in (-30, -10, 10, 30)]            # west
    walls += [((-21, 15, z), 90) for z in (50, 70)] + [((21, 15, z), 90) for z in (50, 70)]   # annex sides
    walls += [((x, 15, 81), 0) for x in (-10, 10)]                       # annex north
    for i, (p, r) in enumerate(walls):
        obj(f'Wall {i}', p, {'MeshRenderer': mesh('gb_wall_panel', (0.62, 0.58, 0.52)), 'Collider': box(10, 15, 1)},
            parent='$walls', rot=yaw(r) if r else None)

    # the locked door to the Annex (the explicit puzzle opens it)
    obj('Brass Door', (0, 15, 41), {'MeshRenderer': mesh('gb_door', BRASS), 'Collider': box(10, 15, 0.75),
                                    'MMReveal': {'shown_at_start': 1}})

    # ---- light ----
    sun = [-0.5, 0.15, 0.0, 0.85]
    n = math.sqrt(sum(v * v for v in sun))
    obj('Ceiling Lamp', (0, 27, 0), {'MeshRenderer': mesh('gb_lamp', (1.4, 1.2, 0.8)),
                                     'Light': {'on': 1, 'intensity': 1.0, 'col_r': 1.0, 'col_g': 0.9, 'col_b': 0.75},
                                     'MMLamp': {'fuel': 'lamp_oil', 'cost': 1, 'lit_at_start': 1, 'intensity': 1.0,
                                                'dim': 0.2, 'radius': 2.5}},
        rot=[round(v / n, 4) for v in sun])

    # ---- furniture ----
    obj('Reading Desk', (0, 4, 0), {'MeshRenderer': mesh('gb_desk', DARKWOOD), 'Collider': box(7, 4, 3.5)})
    obj('Reading Lamp', (4, 9.5, 1.5), {'MeshRenderer': mesh('gb_lamp', (0.4, 0.4, 0.4)),
                                        'MMLamp': {'fuel': 'candle', 'cost': 1, 'lit_at_start': 0, 'radius': 1.5}})
    obj('Oversize Table', (44, 4, 0), {'MeshRenderer': mesh('gb_desk', DARKWOOD), 'Collider': box(7, 4, 3.5)}, rot=yaw(90))
    obj('Key Plinth Stand', (-12, 5, 34), {'MeshRenderer': mesh('gb_plinth', STONE), 'Collider': box(2.5, 5, 2.5)})

    # ---- bookcases: boards, uprights, slots ----
    def bookcase(name, cx, cz, rot_deg, boards):
        ref = '$' + name.replace(' ', '_').lower()
        obj(name, (cx, 0, cz), ref=ref, rot=yaw(rot_deg) if rot_deg else None)
        for side in (-8.3, 8.3):
            obj(f'{name} upright', (side, 12, 0), {'MeshRenderer': mesh('gb_shelf_side', WOOD), 'Collider': box(0.3, 12, 1.5)},
                parent=ref)
        for (y, label, rule, run, count) in boards:
            obj(f'{name} board {label}', (0, y, 0), {'MeshRenderer': mesh('gb_shelf_board', WOOD), 'Collider': box(8, 0.25, 1.5)},
                parent=ref)
            for k in range(count):
                x = (k - (count - 1) / 2) * 2.0
                sref = f'$slot_{label}_{k}'.replace('.', '_')
                comps = {'MMSlot': {'rule': rule, 'run': run, 'order': k, 'radius': 1.0}}
                obj(f'Slot {label}.{k + 1}', (x, y + 0.25 + 1.15, 0), comps, parent=ref, ref=sref)
                obj(f'Slot {label}.{k + 1} marker', (0, -1.11, 0.2), {'MeshRenderer': mesh('gb_slot', (0.3, 0.3, 0.3))}, parent=sref)

    bookcase('Bookcase A', -30, -38.5, 0, [
        (8, '0', 'shelf:gb.hall/0', 'hall.0', 4),
        (14, 'I', 'shelf:gb.hall/I', 'hall.I', 3),
        (20, 'III', 'shelf:gb.hall/III', 'hall.III', 2),
    ])
    bookcase('Bookcase B', 0, -38.5, 0, [
        (10, 'II', 'shelf:gb.hall/II', 'hall.II', 4),
    ])
    bookcase('Annex Case', 0, 78.5, 180, [
        (12, 'L', 'shelf:gb.annex/*', 'annex', 2),
    ])
    # the Annex shelf's two slots want different bays: tighten them
    op({'op': 'component.set', 'id': '$slot_L_0', 'type': 'MMSlot', 'fields': {'rule': 'shelf:gb.annex/0'}})
    op({'op': 'component.set', 'id': '$slot_L_1', 'type': 'MMSlot', 'fields': {'rule': 'shelf:gb.annex/III'}})

    # oversize storage: two flat slots on the table (rotated with it)
    obj('Oversize', (44, 8.4, 0), ref='$oversize', rot=yaw(90))
    for k, z in enumerate((-3, 3)):
        obj(f'Slot Oversize.{k + 1}', (z, 0, 0), {'MMSlot': {'rule': 'shelf:gb.hall/oversize', 'run': 'hall.over', 'order': k,
                                                            'radius': 2.0}}, parent='$oversize', ref=f'$ov{k}')
        obj(f'Slot Oversize.{k + 1} marker', (0, -0.36, 0), {'MeshRenderer': mesh('gb_slot', (0.3, 0.3, 0.3))}, parent=f'$ov{k}')

    # single-purpose slots: the key's plinth, the candlestick's place on the desk
    obj('Key Plinth', (-12, 10.15, 34), {'MMSlot': {'rule': 'id:gb.key.hours', 'radius': 1.5}}, ref='$kp')
    obj('Key Plinth marker', (0, -0.11, 0), {'MeshRenderer': mesh('gb_slot', (0.3, 0.3, 0.3))}, parent='$kp')
    obj('Candlestick Place', (-4, 9.25, 1.5), {'MMSlot': {'rule': 'kind:candlestick', 'radius': 1.4}}, ref='$cp')
    obj('Candlestick Place marker', (0, -1.21, 0), {'MeshRenderer': mesh('gb_slot', (0.3, 0.3, 0.3))}, parent='$cp')

    # ---- what the puzzles reveal ----
    obj('Candle Drawer', (-30, 3, -37.5), {'MeshRenderer': mesh('gb_drawer', BRASS), 'MMReveal': {'shown_at_start': 0}})
    obj('Hidden Niche', (-49.4, 12, 0), {'MeshRenderer': mesh('gb_niche', GOLD), 'MMReveal': {'shown_at_start': 0}}, rot=yaw(90))
    obj('Wall Writing', (-49.8, 21, -18), {'MeshRenderer': mesh('gb_writing', GOLD), 'MMReveal': {'shown_at_start': 0}}, rot=yaw(90))

    # ---- the books (the mess) ----
    books = json.load(open(os.path.join(ROOT, 'project', 'data', 'books', 'graybox.json'), encoding='utf-8'))['books']
    form_mesh = {'': ('gb_book_o', 1.15, 1.0), 'q': ('gb_book_q', 1.5, 1.3), 'f': ('gb_book_f', 0.4, 2.2), 't': ('gb_book_t', 0.3, 1.6)}
    where = {
        'gb.calderan.hours': ('slot', '$slot_0_0'),          # already home
        'gb.babbage.engine': ('slot', '$slot_0_1'),          # misplaced: a Divergent book on the Attested shelf
        'gb.hephaestus.daybook': ('slot', '$slot_II_3'),     # misplaced
        'gb.hartwell.orrery': (-20, -20), 'gb.okonkwo.lenses': (2, -1.5, 9.2), 'gb.mercer.inks': (10, -25),
        'gb.daedalus.charts': (-40, 10), 'gb.talos.making': (-38, 28), 'gb.vanloo.recantation': (40, -20),
        'gb.ada.notes': (25, 15), 'gb.zosimos.furnaces': (-2, 1.5, 9.2), 'gb.sunward.almanac': (15, -10),
        'gb.kepler.familiar': (30, -30), 'gb.alexandria.automata': (35, 25), 'gb.ninefold.tablet': (-15, 15),
        'gb.rosewater.sonnets': (-25, 0), 'gb.lumen.novel': (20, 30), 'gb.unwritten.index': (-5.5, -1.5, 9.2),
        'gb.ashen.charter': (40, 10),
    }
    slot_pos = {}   # filled from the bookcase layout below
    for b in books:
        call = b['call'].replace('·', ' ').split()
        stratum, form = call[0], (call[3] if len(call) > 3 else '')
        m, half, rad = form_mesh[form]
        w = where[b['id']]
        comps = {'MeshRenderer': mesh(m, STRATUM_TINT[stratum]), 'MMItem': {'item_id': b['id'], 'radius': rad, 'half_h': half}}
        name = b['title']
        ref = f"$book_{b['id'].replace('.', '_')}"
        if w[0] == 'slot':
            # authored on the slot: the slot takes it up at start (a child would move with the
            # case; items are root objects, so it is placed at the slot's world position)
            sx, sy, sz = SLOT_WORLD[w[1]]
            obj(name, (sx, sy + 0.05, sz), comps, ref=ref)
        elif len(w) == 3:
            obj(name, (w[0], w[2] + half - 1.15 + 0.1, w[1]), comps, ref=ref)
        else:
            obj(name, (w[0], half + 0.1, w[1]), comps, ref=ref)
        if HAS_FX and (b.get('curse') or b.get('forbidden') == 'hot'):
            hot = b.get('forbidden') == 'hot'
            obj(f'{name} FX', (0, half, 0), {'ParticleEmitter': dict(EMBERS if hot else CURSE_WISPS)}, parent=ref)
            if hot and len(w) == 2:                                   # soot on the floor where it lies
                obj(f'{name} Soot', (w[0], 0.25, w[1]), {'Decal': dict(SOOT)})

    # things that are not books
    obj("Keeper's Note", (0, 8.2, -1.5), {'MeshRenderer': mesh('gb_note', (0.9, 0.85, 0.7)),
                                          'MMItem': {'item_id': 'gb.note.keeper', 'radius': 1.0, 'half_h': 0.05}})
    obj('The Key of Hours', (-25, 20.6, -38.5), {'MeshRenderer': mesh('gb_key', BRASS),
                                                 'MMItem': {'item_id': 'gb.key.hours', 'radius': 0.9, 'half_h': 0.15}})
    obj('Brass Candlestick', (-8, 1.35, -15), {'MeshRenderer': mesh('gb_candle', BRASS),
                                               'MMItem': {'item_id': 'gb.candlestick', 'radius': 1.0, 'half_h': 1.25}})

    # ---- bodies ----
    obj('Librarian', (0, 0, -20), {'MMPlayer': {}, 'AudioListener': {}}, ref='$librarian')
    if HAS_FX:                                                          # spells puff at the keeper's hands
        obj('Librarian FX', (0.25, 1.3, 0.4), {'ParticleEmitter': dict(SPELL_SPARKS)}, parent='$librarian')
    obj('Simulacrum Template', (6, 0, -20), {'MMPlayer': {'is_host': 0, 'peer': 0}}, ref='$sim', active=False)
    obj('Body', (0, 8.5, 0), {'MeshRenderer': mesh('gb_body', (0.6, 0.75, 1.0))}, parent='$sim')

    # ---- HUD (tools/hud_ops.py, shared with the slice) ----
    hud_ops(op, obj, HAS_RICH, HAS_FONTS)
    op({'op': 'scene.finish'})


# the world positions of the bookcase slots the misplaced books start in (mirrors build())
SLOT_WORLD = {
    '$slot_0_0': (-30 - 3, 8 + 1.4, -38.5), '$slot_0_1': (-30 - 1, 8 + 1.4, -38.5),
    '$slot_II_3': (0 + 3, 10 + 1.4, -38.5),
}
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--server', default='http://127.0.0.1:8315')
    ap.add_argument('--token-file', default=os.environ.get('BLISS_TOKEN_FILE', ''))
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--units', type=int, default=0, help='units per metre (default: src/mm_units.h)')
    a = ap.parse_args()
    global SCALE
    upm = a.units or units_per_metre()
    SCALE = upm / 10.0
    print(f'world scale: {upm} units per metre')
    token = os.environ.get('BLISS_API_TOKEN') or (open(a.token_file).read().strip() if a.token_file else '')
    H = {'Content-Type': 'application/json', 'Authorization': 'Bearer ' + token}

    def call(method, path, body=None):
        r = urllib.request.Request(a.server + path, data=json.dumps(body).encode() if body is not None else None,
                                   method=method, headers=H)
        try:
            return json.loads(urllib.request.urlopen(r, timeout=300).read())
        except urllib.error.HTTPError as e:
            return json.loads(e.read() or b'{}')

    scenes = call('GET', f'/api/scenes?project={PROJECT}')
    names = [s if isinstance(s, str) else s.get('name', '') for s in (scenes.get('scenes', []) if isinstance(scenes, dict) else scenes)]
    if not any(n.startswith(SCENE) for n in names):
        print('scene_new:', call('POST', '/api/scene_new', {'project': PROJECT, 'name': SCENE, 'title': 'Graybox Reading Room'}))
    tree = call('GET', f'/api/tree?project={PROJECT}&scene={SCENE}')
    t = tree.get('tree', {}) if isinstance(tree, dict) else {}
    roots = t.get('roots', []) if isinstance(t, dict) else []
    destroy = []
    for r in roots if isinstance(roots, list) else []:
        if isinstance(r, dict) and 'id' in r: destroy.append({'op': 'object.destroy', 'id': r['id']})
    global HAS_RICH, HAS_FONTS
    schema = call('GET', '/api/schema')
    HAS_RICH = 'rich' in ((schema.get('ui') or {}).get('types') or [])
    ui_text = ((schema.get('components') or {}).get('UiText') or {}).get('fields') or []
    HAS_FONTS = 'font' in [f.get('name') if isinstance(f, dict) else f for f in ui_text]   # UiText "font": mm/project-fonts
    print('HUD fonts:', 'yes' if HAS_FONTS else 'no (the UI font)')
    global HAS_FX
    comps_known = schema.get('components') or {}
    HAS_FX = 'ParticleEmitter' in comps_known and 'Decal' in comps_known
    print('particles and decals:', 'yes' if HAS_FX else 'no')
    print('rich text:', 'yes' if HAS_RICH else 'no (line reader)')
    build()
    batch = destroy + [{'op': 'scene.set', 'name': 'Graybox Reading Room'}] + ops
    print(f'{len(destroy)} old roots, {len(ops)} ops')
    res = call('POST', '/api/author', {'project': PROJECT, 'scene': SCENE, 'save': not a.dry_run, 'ops': batch})
    if not res.get('ok'):
        print('author failed:', res.get('error'))
        sys.exit(1)
    print('saved:', res.get('saved'))


if __name__ == '__main__':
    main()
