"""ROOMS 4-8 of the slice scene (writing/rooms.md: Act I continued and the start of Act II), built by
tools/author_slice.py from art's block-outs: the Long Stair, the Map Gallery, the Chandlery, the
Scriptorium and the Chronicle Stacks. Each room's layout pieces are placed as art placed them; game
core names the ones the puzzles use and adds their components, at the sockets art put in the pieces
(tools/kit_sockets.py). Object names here are the ones project/data/rooms/act1.json uses.

  build(S, rooms, bays, slots, books_by_room, shelf_books) -> {book id: placement} for the specials
  FLOORS(rooms) -> {room id: the floor rect the mess drifts over}

S is the author_slice module (its helpers: obj, at, Room.piece, rigid_item ...).
"""
import math
import re

import kit_sockets

LANDING_DIVISIONS = {1: '1.00', 2: '1.10', 3: '1.20', 4: '1.30'}


def q_mul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def q_axis(axis, deg):
    a = math.radians(deg) / 2
    s = math.sin(a)
    return (axis[0] * s, axis[1] * s, axis[2] * s, math.cos(a))


def q_rot(q, v):
    x, y, z, w = q
    vx, vy, vz = v
    tx, ty, tz = 2 * (y * vz - z * vy), 2 * (z * vx - x * vz), 2 * (x * vy - y * vx)
    return (vx + w * tx + (y * tz - z * ty), vy + w * ty + (z * tx - x * tz), vz + w * tz + (x * ty - y * tx))


def sock(piece, name):
    """A socket's engine-local position (art's numbered duplicates carry a .001 suffix)."""
    ss = kit_sockets.sockets(piece)
    for k, v in ss.items():
        if k.split('.')[0] == name:
            return v['pos']
    raise SystemExit(f'{piece}: no {name}')


def mark_used(R, mesh):
    for i, p in enumerate(R.L['pieces']):
        if p['mesh'] == mesh:
            R.used.add(i)


def strata_by_floor(R, z=0.0):
    """Cases that carry no stratum in the block-out: the ground floor's in layout order, split into
    four runs for strata 0, I, II, III (the rest are free capacity)."""
    idx = [i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Bookcase_Standard' and abs(p['pos'][2] - z) < 0.01
           and p.get('stratum') is None]
    out = {}
    n = len(idx)
    for k, i in enumerate(idx):
        out[i] = ('0', 'I', 'II', 'III')[min(3, k * 4 // max(1, n))]
    return out


def loft_side(R, i, h):
    """Which way along the ladder's own z its loft lies (+1, -1) and how far the loft's edge is (m): the first point, out
    from the ladder, over one of the room's decks at the loft's height h (art's block-out: a mezzanine or a floor tile,
    a square its name sizes, set square to the room). (None, None) when neither side has one."""
    p = R.L['pieces'][i]
    x0, y0 = p['pos'][0], p['pos'][1]
    t = math.radians(p['yaw'])
    dx, dy = -math.sin(t), math.cos(t)                    # the ladder's local +z, in the block-out's plan (x east, y north)
    decks = []
    for q in R.L['pieces']:
        m = re.search(r'_(\d+)m(?:_|$)', q['mesh'])
        if q['mesh'].startswith(('SM_Mezzanine', 'SM_Floor')) and m and abs(q['pos'][2] - h) < 0.1:
            decks.append((q['pos'][0], q['pos'][1], int(m.group(1)) / 2))
    best = (None, None)
    for side in (1, -1):
        for k in range(1, 61):                                # out to 3 m, 5 cm a step
            d = k * 0.05
            x, y = x0 + side * dx * d, y0 + side * dy * d
            if any(abs(x - cx) <= hh + 1e-6 and abs(y - cy) <= hh + 1e-6 for cx, cy, hh in decks):   # (a ladder on two tiles' seam)
                if best[1] is None or d < best[1]:
                    best = (side, d)
                break
    return best


def ladder(S, R, door, mesh_n=0):
    """A loft ladder: a portal within the room (the keeper does not climb), its foot and its top. The top end puts the
    keeper on the loft, 0.8 m past its edge (game core's arrivals survey: the Map Gallery's and the Chandlery's ladders
    stand with their lofts behind them, so a top end in front of the ladder landed him off the loft, 3 m up)."""
    i, lad, lady = R.find('SM_Ladder_Fixed_3m', mesh_n)
    foot = S.at(lad, lady, (0, 0, -0.9))
    side, edge = loft_side(R, i, 3.0)
    side, edge = (side, edge) if side else (1, 0.0)
    arrive = edge + 0.8
    tyaw = lady % 360 if side > 0 else (lady + 180) % 360  # the top door's -z (its arrival) points back onto the loft
    top = S.at(lad, lady, (0, 3.0, side * (arrive + 0.6)))
    S.obj('Loft Ladder (foot)' if R.id == 'bindery' else f'{R.title} Loft Ladder (foot)', foot,
          {'MMDoor': {'door': door, 'end': 0, 'spawn': 0.3, 'radius': 1.2, 'face': (lady + 180) % 360}},
          parent=R.root, yaw=(lady + 180) % 360)
    S.obj('Loft Ladder (top)' if R.id == 'bindery' else f'{R.title} Loft Ladder (top)', top,
          {'MMDoor': {'door': door, 'end': 1, 'spawn': 0.6, 'radius': 1.2, 'face': tyaw}}, parent=R.root, yaw=tyaw)
    # the patch a door keeps clear of the mess has no height: this one is on the ground floor, 3 m under the door. It stays
    # 1.2 m in front of the ladder, where the mess was laid out and settled round it (moved with the door, it re-laid the
    # Chandlery's mess and two books settled on end)
    was = S.at(lad, lady, (0, 3.0, 1.2))
    assert S.CLEAR_SPOTS[-1][0] == float(top[0]) and S.CLEAR_SPOTS[-1][2] == float(top[2])
    S.CLEAR_SPOTS[-1] = (float(was[0]), 1.5, float(was[2]))


def wheel(S, R, piece_pos, piece_yaw, local, name, group, answer, start, faces=10, face0=0.0):
    S.Room.piece(R, 'SM_DateWheel', name, S.at(piece_pos, piece_yaw, local), piece_yaw, colliders=False,
                 comps={'MMUse': {'use': group, 'kind': 2, 'faces': faces, 'answer': answer, 'start': start,
                                  'face0': face0, 'radius': 0.07}})


def card(S, R, name, pos, yaw, shown, tint=(1, 1, 1), flat=False):
    """A note. `flat`: lying at `pos`, its face up (else standing or pinned there)."""
    if flat:
        pos = S.at((pos[0], pos[1] + 0.001, pos[2]), yaw, (0, 0, -0.0375))     # (its origin is its foot)
    S.obj(name, pos, {'MeshRenderer': {'mesh': S.KIT['SM_CatalogueCard']['parts'][0], 'tint_r': tint[0], 'tint_g': tint[1],
                                       'tint_b': tint[2]},
                      'MMReveal': {'shown_at_start': 1 if shown else 0},
                      # (a few centimetres, to be looked at and read: writing's endings check G12)
                      'Collider': {'shape': 1, 'half_x': 0.07, 'half_y': 0.07 if flat else 0.03, 'half_z': 0.03 if flat else 0.07}},
          parent=R.root, rot=S.on_its_back(yaw) if flat else S.q_yaw(yaw))


def hidden_item(S, R, name, item_id, mesh, pos, yaw, half, mass, mr=None, flat=False):
    return S.rigid_item(R, name, item_id, mesh, dict({'mesh': mesh}, **(mr or {})), pos, yaw, half, mass,
                        radius=0.12, extra={'MMReveal': {'shown_at_start': 0}}, flat=flat)


# ============================================================================ 4. THE LONG STAIR
def long_stair(S, R, bays, slots, books, special):
    # the flights: one per storey up the spiral, a portal within the room (the stair takes you; the
    # flight to landing 2 is locked by the toppled case). Landing k is north (+y) when k is odd.
    for k in range(1, 5):
        sy = 1 if k % 2 else -1
        head, head_yaw = R.E(1.0, 3.2 * sy, 3.0 * k), (180 if sy > 0 else 0)
        if k == 1:
            foot, foot_yaw = R.E(-1.0, -3.2, 0.0), 0
        else:
            py = 1 if (k - 1) % 2 else -1
            foot, foot_yaw = R.E(-1.0, 3.2 * py, 3.0 * (k - 1)), (180 if py > 0 else 0)
        S.obj(f'Flight {k} (foot)', foot, {'MMDoor': {'door': f'long-stair.flight-{k}', 'end': 0, 'spawn': 0.5, 'radius': 1.4,
                                                       'face': (foot_yaw + 180) % 360}}, parent=R.root, yaw=foot_yaw)
        S.obj(f'Flight {k} (head)', head, {'MMDoor': {'door': f'long-stair.flight-{k}', 'end': 1, 'spawn': 0.5, 'radius': 1.4,
                                                       'face': (head_yaw + 180) % 360}}, parent=R.root, yaw=head_yaw)
    # the toppled case across the flight to landing 2: crammed with misshelved books (holding slots
    # that are no room's home), EMPTY BEFORE MOVING; emptied, it is set upright on landing 2
    ti = next(i for i, p in enumerate(R.L['pieces']) if 'toppled' in p.get('note', ''))
    R.used.add(ti)
    tp = R.L['pieces'][ti]
    tpos = R.E(*tp['pos'])
    # (on its side on landing 1, across flight 2's foot, its books facing the landing: art's pose; at 78 degrees it was propped across
    #  the spiral, its books seen only from a 6 cm band at the 6 m deck's edge)
    trot = q_mul(q_axis((0, 1, 0), tp['yaw']), q_axis((0, 0, 1), 90))
    tref = S.newref('Toppled Case')
    S.obj('Toppled Case', tpos, {'MeshRenderer': {'mesh': S.KIT['SM_Bookcase_Standard']['parts'][0]},
                                 'MMUse': {'use': 'long-stair.case-upright', 'kind': 0, 'radius': 1.6},
                                 'MMReveal': {'shown_at_start': 1}}, parent=R.root, ref=tref, rot=[round(c, 6) for c in trot])
    for i, part in enumerate(S.KIT['SM_Bookcase_Standard']['parts'][1:], 1):
        S.obj(f'~{i}', (0, 0, 0), {'MeshRenderer': {'mesh': part}}, parent=tref)
    S.op({'op': 'collider.from_mesh', 'id': tref})
    orow = [r for r in bays.lay['rows'] if r['form'] == 'o'][1]
    toppled = ['on-rising', 'the-ethics-of-keeping', 'a-lantern-for-the-honest', 'sleepless-logic', 'the-number-of-worlds',
               'of-the-good-life-under-glass']
    for n, bid in enumerate(toppled, 1):
        sp = orow['slot_positions'][n]
        local = (sp[0], orow['top'], sp[2])
        nm = f'Toppled Case {n}'
        S.obj(nm, local, {'MMSlot': {'rule': 'kind:toppled', 'room': '-', 'radius': 0.12}}, parent=tref, yaw=0)   # spine out (was -90)
        w = q_rot(trot, local)
        slots[nm] = ((tpos[0] + w[0], tpos[1] + w[1], tpos[2] + w[2]), 0)    # the slot seats the book at its own pose
        S.SEAT_ROT[bid] = [round(c, 6) for c in trot]      # ... turned with the case (round 41's gate: authored upright, 6 not across)
        special[bid] = ('long-stair', 'slot', nm)
    # (set upright against landing 2's west wall, facing east, on open deck: at the south wall's 6.6 it stood inside the landing's
    #  stratum-0 gallery bay once revealed, and no gap in that run takes a 1 m case)
    R.piece('SM_Bookcase_Standard', 'Landing Case (upright)', R.E(7.85, -6.0, 6.0), 270, comps={'MMReveal': {'shown_at_start': 0}})
    # the seventh step (Tull's hidey-hole) and his spectacles on it: on its tread (1.50 m there; the block-out's mark, 0.17 m
    # lower, is inside the step's hull -- round 41's inside-statics check)
    si = next(i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_Spectacles')
    R.used.add(si)
    step = R.E(*R.L['pieces'][si]['pos'])
    S.obj('The Seventh Step', (step[0], step[1] - 0.05, step[2]), {'MMUse': {'use': 'long-stair.seventh-step', 'kind': 0, 'radius': 0.7}},
          parent=R.root)
    S.rigid_item(R, "Tull's Spectacles", 'long-stair.spectacles', 'SM_Spectacles', {'mesh': 'SM_Spectacles'},
                 (step[0] + 0.12, step[1] + 0.19, step[2]), 20, (0.07, 0.015, 0.03), 0.05, radius=0.1)
    # DOOR LANDINGS (game core's, noted to art): the block-out's landing-3, landing-4 and top doors stand
    # in the tower's east and west walls at by = +-2, over the stairwell; the landings are north and
    # south. A run of deck from each door to its landing puts a floor under the door.
    for bx, by, bz in ((6, -2, 9), (6, 2, 9),                         # landing-3-door (east, 9 m) to landing 3 (north)
                       (6, 6, 12), (6, 2, 12), (6, -2, 12),           # top-door (east, 12 m) to landing 4 (south)
                       (-6, 2, 12), (-6, -2, 12)):                    # landing-4-door (west, 12 m) to landing 4
        R.piece('SM_Mezzanine_4m', f'{R.title} Door Landing', R.E(bx, by, bz), 0)
    # the stair's windows brighten when it argues itself
    S.obj('Stair Windows (bright)', R.E(0, 0, 9.0), {'PointLight': {'on': 1, 'intensity': 1.6, 'col_r': 0.95, 'col_g': 0.95,
                                                                     'col_b': 1.0, 'range': 22, 'flicker': 0, 'shadows': 0, 'bounce': 0.4},
                                                     'MMReveal': {'shown_at_start': 0}}, parent=R.root)
    R.lights({'landing 1': 'Landing Lamp 1', 'landing 2': 'Landing Lamp 2', 'landing 3': 'Landing Lamp 3', 'landing 4': 'Landing Lamp 4'})
    R.portals({'long-stair.foot': 'Long Stair Foot Door', 'long-stair.top-door': 'Map Gallery Door',
               'long-stair.landing-3-door': 'Chronicle Stacks Door', 'long-stair.landing-4-door': 'Dream Gallery Door'})
    bays.landings(R, books, LANDING_DIVISIONS)
    R.build_rest()


# ============================================================================ 5. THE MAP GALLERY
def map_gallery(S, R, bays, slots, books, special):
    gr, gpos, gyaw = R.special('SM_GlobeStand', 'Great Globe')
    gi, _, _ = R.find('SM_Globe')
    R.used.add(gi)
    gs = sock('SM_GlobeStand', 'SOCKET_Globe')
    S.obj('The Globe', gs, {'MeshRenderer': {'mesh': S.KIT['SM_Globe']['parts'][0]}}, parent=gr,
          rot=[round(c, 6) for c in q_axis((0, 0, 1), 23.5)])
    for n, (ans, start) in enumerate(((6, 3), (1, 7), (1, 4)), 1):    # 1611 under an engraved 1: 6 / 1 / 1
        wheel(S, R, gpos, gyaw, sock('SM_GlobeStand', f'SOCKET_DateWheel_{n}'), f'Date Wheel {n}', 'map-gallery.globe', ans, start)
    plate = S.at(gpos, gyaw, (0.3, S.FLOOR_LIFT, -0.6))   # on the floor at the stand's foot
    S.obj('Globe Plate', plate, {'MMSlot': {'rule': 'id:the-great-globe-makers-plate', 'radius': 0.2}}, parent=R.root, yaw=gyaw)
    slots['Globe Plate'] = (plate, gyaw)
    special['the-great-globe-makers-plate'] = ('map-gallery', 'slot', 'Globe Plate')
    hidden_item(S, R, 'A Brass Spyglass', 'map-gallery.spyglass', 'SM_Lantern', S.at(gpos, gyaw, (0.55, S.FLOOR_LIFT, -0.55)), gyaw,
                (0.04, 0.04, 0.18), 0.6, mr={'tint_r': 1.3, 'tint_g': 1.0, 'tint_b': 0.4})
    # the plan chest in the alcove: drawer four stuck half open, the drowned coast's chart in it
    pc, ppos, pyaw = R.special('SM_MapChest', 'Plan Chest')
    for n in range(1, 7):
        ds = sock('SM_MapChest', f'SOCKET_Drawer_{n}')
        if n == 4:
            out = (ds[0], ds[1], ds[2] - 0.35)
            R.piece('SM_MapDrawer', 'Drawer Four (stuck)', S.at(ppos, pyaw, out), pyaw, colliders=False,
                    comps={'MMReveal': {'shown_at_start': 1}})
            R.piece('SM_MapDrawer', 'Drawer Four (closed)', S.at(ppos, pyaw, ds), pyaw, colliders=False)
            hold = S.at(ppos, pyaw, (out[0], out[1] + 0.06, out[2]))
            S.obj('Drawer Four', hold, {'MMSlot': {'rule': 'kind:drawer', 'room': '-', 'radius': 0.3}}, parent=R.root, yaw=pyaw - 90)
            slots['Drawer Four'] = (hold, pyaw - 90)
            special['a-chart-of-the-drowned-coast'] = ('map-gallery', 'slot', 'Drawer Four')
        else:
            R.piece('SM_MapDrawer', f'Plan Chest Drawer {n}', S.at(ppos, pyaw, ds), pyaw, colliders=False)
    hidden_item(S, R, "Tull's Map of the House", 'map-gallery.tulls-map', 'SM_CatalogueCard', S.at(ppos, pyaw, (0, 0.942, 0)), pyaw,
                S.CARD, 0.05, flat=True)
    # the chart rail: five hooks, the room's special storage for the Selvar sheets (west to east)
    cr, cpos, cyaw = R.special('SM_ChartRail', 'Chart Rail')
    for n in range(1, 6):
        mark_used(R, f'SM_Chart_{n}')
        hook = S.at(cpos, cyaw, sock('SM_ChartRail', f'SOCKET_Chart_{n}'))
        hook = (hook[0], hook[1] - 0.35, hook[2])
        nm = f'Chart Hook {n}'
        S.obj(nm, hook, {'MMSlot': {'rule': f'id:selvar-coast-{n}', 'run': 'map-gallery.chart-rail', 'order': n - 1, 'radius': 0.25}},
              parent=R.root, yaw=cyaw)
        slots[nm] = (hook, cyaw)
    light_at = S.at(cpos, cyaw, (-1.2, -0.6, -0.25))
    R.lamp('Selvar Light', light_at, fuel='kindle', lit=0, flame_mesh=None,
           light={'intensity': 1.4, 'range': 3.5, 'col_r': 1.0, 'col_g': 0.85, 'col_b': 0.5, 'flicker': 0.05, 'shadows': 0})
    card(S, R, 'Rail Card (pencil)', S.at(cpos, cyaw, (1.6, -0.2, -0.05)), cyaw, False, tint=(0.85, 0.82, 0.75))
    ladder(S, R, 'map-gallery.loft-ladder')
    R.lights({'over the globe': 'Globe Lamp'})
    R.portals({'map-gallery.east-door': 'Long Stair Top Door', 'map-gallery.globe-end-door': 'Orrery Door'})
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 6. THE CHANDLERY
def chandlery(S, R, bays, slots, books, special):
    vr, vpos, vyaw = R.special('SM_WaxVat', 'Wax Vat')
    S.obj('Wax Vat Station', S.at(vpos, vyaw, sock('SM_WaxVat', 'SOCKET_Station')), {'MMUse': {'use': 'chandlery', 'kind': 1, 'radius': 0.7}},
          parent=R.root)
    R.special('SM_WaxVat', 'Wax Vat (old wax)', n=1, comps={'MMUse': {'use': 'chandlery.wax', 'kind': 0, 'radius': 0.7}})
    R.special('SM_DippingRack', 'Dipping Rack', comps={'MMUse': {'use': 'chandlery.wicks', 'kind': 0, 'radius': 0.8}})
    # the candle tree: four holders, one per stratum's wax (writing: four-flames)
    ct, ctpos, cty = R.special('SM_CandleStand', 'Candle Tree')
    COL = {'0': (1.0, 0.72, 0.42), 'I': (1.0, 0.84, 0.3), 'II': (0.35, 0.8, 0.7), 'III': (0.3, 0.45, 1.0)}
    for k, s in enumerate(('0', 'I', 'II', 'III')):
        a = math.radians(45 + 90 * k)
        pos = S.at(ctpos, cty, (0.14 * math.cos(a), 1.28, 0.14 * math.sin(a)))
        c = COL[s]
        ref = S.newref(f'Candle Tree {s}')
        S.obj(f'Candle Tree {s}', pos, {'MMUse': {'use': f'chandlery.tree-{s}', 'kind': 0, 'radius': 0.25},
                                         'MMLamp': {'fuel': 'use', 'cost': 0, 'lit_at_start': 0, 'intensity': 0.9, 'dim': 0,
                                                    'radius': 0.25, 'room': R.id},
                                         'PointLight': {'on': 0, 'intensity': 0.9, 'col_r': c[0], 'col_g': c[1], 'col_b': c[2],
                                                        'range': 4, 'flicker': 0.25, 'flicker_speed': 7, 'shadows': 0, 'bounce': 0.2}},
              parent=R.root, ref=ref)
        S.obj(f'Candle Tree {s} Flame', (0, 0, 0), {'MeshRenderer': {'mesh': S.KIT['SM_Flame_Small']['parts'][0]}}, parent=ref)
    # the good spares in the mould pantry, and a brazier under the shelf to warm them
    cm, cmpos, cmy = R.special('SM_CandleMould', 'Candle Mould', comps={'MMUse': {'use': 'chandlery.good-spares', 'kind': 0, 'radius': 0.7}})
    lab = S.at(cmpos, cmy, sock('SM_CandleMould', 'SOCKET_Label'))
    S.obj('Mould Label', lab, {'MMSlot': {'rule': 'id:the-good-spares-label', 'radius': 0.12}}, parent=R.root, yaw=cmy)
    slots['Mould Label'] = (lab, cmy)
    special['the-good-spares-label'] = ('chandlery', 'slot', 'Mould Label')
    R.lamp('Mould Shelf Brazier', S.at(cmpos, cmy, (0.7, 0.05, 0.0)), fuel='kindle', lit=0, flame_mesh='SM_FireFlames',
           flame_at=(0, 0.02, 0), light={'intensity': 1.6, 'range': 3, 'col_r': 1.0, 'col_g': 0.55, 'col_b': 0.22, 'flicker': 0.3})
    ladder(S, R, 'chandlery.loft-ladder')
    S.SPECIAL_LAMPS.setdefault('Vat Fire', {'fuel': 'kindle', 'flame': 'SM_FireFlames', 'flame_at': (0, -0.4, 0),
                                            'light': {'col_r': 1, 'col_g': 0.55, 'col_b': 0.22, 'flicker': 0.3, 'flicker_speed': 5}})
    S.SPECIAL_LAMPS.setdefault('Chandlery Hearth', dict(S.SPECIAL_LAMPS['Vat Fire']))
    R.lights({'coals under a vat': ['Vat Fire', 'Chandlery Hearth']})
    R.portals({'chandlery.draught-door': 'Bindery Back Door', 'chandlery.flue-door': 'Still Room Door'})
    bays.room(R, books, strata=strata_by_floor(R))
    R.build_rest()


# ============================================================================ 7. THE SCRIPTORIUM
def scriptorium(S, R, bays, slots, books, special):
    sd, sdpos, sdy = R.special('SM_ScribeDesk_Four', "Scribes' Desk")
    S.obj("Scribes' Desk Station", S.at(sdpos, sdy, sock('SM_ScribeDesk_Four', 'SOCKET_Station')),
          {'MMUse': {'use': 'scriptorium', 'kind': 1, 'radius': 0.8}}, parent=R.root)
    for n in range(1, 5):
        st = sock('SM_ScribeDesk_Four', f'SOCKET_Seat_{n}')
        pushed = n != 1                                   # art: seat 1 tucked in, 2-4 pushed back
        R.piece('SM_Stool', f'Stool {n}', S.at(sdpos, sdy, (st[0], 0, st[2] - (0.35 if pushed else 0))), sdy)
        if not pushed:
            S.obj('Fourth Seat', S.at(sdpos, sdy, (st[0], 0.45, st[2])),
                  {'MMUse': {'use': 'scriptorium.fourth-seat', 'kind': 0, 'radius': 0.6}}, parent=R.root)
            card(S, R, 'Green Note on the Desk', S.at(sdpos, sdy, (st[0], 0.757, -0.1)), sdy, False, tint=(0.55, 0.9, 0.6), flat=True)
    # (found, not made: the director, 2026-12-26, "I don't want to be crafting any findable resources for anything")
    # (on the desk's flat back ridge, its top at 1.0: the writing slope below it rises to 1.0 at the back, and 0.93 was inside it)
    S.rigid_item(R, 'Tuscan Oak-and-Copper Ink', 'scriptorium.ink-oak-copper', 'SM_Inkwell', {'mesh': 'SM_Inkwell'}, S.at(sdpos, sdy, (0.25, 1.035, 0.308)), 0,
                 (0.035, 0.03, 0.035), 0.3, radius=0.12)
    # the ink rack: four wells, one per stratum (the well that never dries)
    ir, irpos, iry = R.special('SM_InkRack', 'Ink Rack')
    for k, (s, ink) in enumerate((('0', 'iron-gall'), ('I', 'cuttlefish'), ('II', 'oak-copper'), ('III', 'lumen'))):
        w = S.at(irpos, iry, sock('SM_InkRack', f'SOCKET_Ink_{s}'))
        nm = f'Ink Well {s}'
        S.obj(nm, w, {'MMSlot': {'rule': f'id:scriptorium.ink-{ink}', 'run': 'scriptorium.ink-rack', 'order': k, 'radius': 0.06}},
              parent=R.root, yaw=iry)
        slots[nm] = (w, iry)
    cardp = S.at(irpos, iry, (0.0, S.FLOOR_LIFT, -0.16))   # at the rack's foot
    S.obj('Ink Rack Card', cardp, {'MMSlot': {'rule': 'id:the-four-inks-card', 'radius': 0.12}}, parent=R.root, yaw=iry)
    slots['Ink Rack Card'] = (cardp, iry)
    special['the-four-inks-card'] = ('scriptorium', 'slot', 'Ink Rack Card')
    # the press cupboard (its door drawn with a keyhole) in the first single doorway
    _, dpos, dyaw = R.find('SM_Wall_Door_D1_4m_6', 0)
    R.piece('SM_CageDoor', 'Press Door (locked)', S.at(dpos, dyaw, (0.45, 0, 0)), dyaw,
            comps={'MMReveal': {'shown_at_start': 1}}, mr={'tint_r': 0.55, 'tint_g': 0.38, 'tint_b': 0.22})
    R.piece('SM_CageDoor', 'Press Door (open)', S.at(dpos, dyaw, (0.45, 0, 0)), dyaw + 100, colliders=False,
            comps={'MMReveal': {'shown_at_start': 0}}, mr={'tint_r': 0.55, 'tint_g': 0.38, 'tint_b': 0.22})
    _, d1, d1y = R.find('SM_ScribeDesk', 0)
    _, d2, d2y = R.find('SM_ScribeDesk', 1)
    ink, box = S.newref('Ink Cupboard'), S.newref('Card Box')
    S.obj('Ink Cupboard', S.at(d1, d1y, (0, 0.928, 0.3)), {'MeshRenderer': {'mesh': S.KIT['SM_Inkwell']['parts'][0]},
                                                     'MMUse': {'use': 'scriptorium.ink-cupboard', 'kind': 0, 'radius': 0.6}}, parent=R.root, ref=ink)
    S.rest_of(ink, 'SM_Inkwell')
    S.obj('Card Box', S.at(d2, d2y, (0, 0.928, 0.3)), {'MeshRenderer': {'mesh': S.KIT['SM_DocumentBox']['parts'][0], 'vis_scale': 0.6},
                                                  'MMUse': {'use': 'scriptorium.card-box', 'kind': 0, 'radius': 0.6}}, parent=R.root, ref=box)
    S.rest_of(box, 'SM_DocumentBox', {'vis_scale': 0.6})
    R.lights({})
    R.portals({'scriptorium.stair-head': 'Reading Room Gallery Door', 'scriptorium.press-door': 'Cipher Cabinet Door'})
    bays.room(R, books)
    R.build_rest()


# ============================================================================ 8. THE CHRONICLE STACKS
CAGE_START = {2: 2, 3: 4, 4: 1, 5: 5, 6: 3}      # letter n starts in cage slot k (0-based): in the wrong order


def chronicle_stacks(S, R, bays, slots, books, special):
    cb, cbpos, cby = R.special('SM_CageBay', 'The Cage')
    R.special('SM_CageDoor', 'Cage Door', comps={'MMReveal': {'shown_at_start': 1}})
    for n, (ans, start) in enumerate(((0, 3), (9, 2), (4, 8), (7, 1)), 1):   # its own call number: 0 / 9 / 4 / 7
        wheel(S, R, cbpos, cby, sock('SM_CageBay', f'SOCKET_LockWheel_{n}'), f'Lock Wheel {n}', 'chronicle-stacks.cage', ans, start,
              face0=162.0)                          # (art's socket: face 0 shows at 162 degrees about +X)
    for k in range(6):
        local = (0.25 - 0.1 * k, 1.0, 0.05)
        nm = f'Cage Slot {k + 1}'
        p = S.at(cbpos, cby, local)
        S.obj(nm, p, {'MMSlot': {'rule': f'id:flett-letters-{k + 1}', 'run': 'chronicle-stacks.cage', 'order': k, 'radius': 0.07}},
              parent=R.root, yaw=cby - 90)
        slots[nm] = (p, cby - 90)
    for n, k in CAGE_START.items():
        special[f'flett-letters-{n}'] = ('chronicle-stacks', 'slot', f'Cage Slot {k + 1}', None, {'extra': {'MMReveal': {'shown_at_start': 0}}})
    ch, chpos, chy = R.special('SM_ArmChair', 'Reading Chair')
    li = next(i for i, p in enumerate(R.L['pieces']) if p['mesh'] == 'SM_LetterBundle')
    R.used.add(li)
    # on the cushion, 0.52 m up, where the chair's seat collider has its top
    lp = R.E(*R.L['pieces'][li]['pos'])
    special['flett-letters-1'] = ('chronicle-stacks', 'at', (lp[0], chpos[1] + 0.522, lp[2]), chy, {'mesh': 'SM_LetterBundle'})
    drawer = S.newref('chronicle-stacks.chair-drawer')
    S.obj('chronicle-stacks.chair-drawer', S.at(chpos, chy, (0, 0.19, -0.40)),
          {'MeshRenderer': {'mesh': S.KIT['SM_ChairDrawer']['parts'][0]},
           'MMUse': {'use': 'chronicle-stacks.chair-drawer', 'kind': 0, 'radius': 0.6},
           'MMReveal': {'shown_at_start': 1}}, parent=R.root, yaw=chy, ref=drawer)   # always there now (the lighthouse's reveals-slot boon is cut)
    S.rest_of(drawer, 'SM_ChairDrawer')
    # where it has slid to, once it has been opened (src/mm_hands.cpp chair_drawer_tick)
    S.obj('Chair Drawer (out)', S.at(chpos, chy, (0, 0.19, -0.54)), parent=R.root, yaw=chy)
    card(S, R, 'Pencil Note on the Chair Arm', S.at(chpos, chy, (0.33, 0.66, 0.0)), chy, False, tint=(0.85, 0.85, 0.85), flat=True)
    S.SPECIAL_LAMPS.setdefault('Cage Lamp', {'fuel': 'kindle', 'light': {'shadows': 1, 'intensity': 2.0, 'range': 7}})
    for n in range(1, 5):
        S.SPECIAL_LAMPS.setdefault(f'Stacks Lamp {n}', {'fuel': 'kindle', 'light': {'intensity': 2.6, 'range': 12}})
    R.lights({'the cage lamp': 'Cage Lamp', '*': ['Stacks Lamp 1', 'Stacks Lamp 2', 'Stacks Lamp 3', 'Stacks Lamp 4']})
    R.portals({'chronicle-stacks.south-door': 'Long Stair Landing Door', 'chronicle-stacks.north-door': 'Hearth Hall Door',
               'chronicle-stacks.east-door': 'Counting House Door'})
    bays.room(R, books, strata=strata_by_floor(R))
    R.build_rest()


# ============================================================================
CAGED = {f'flett-letters-{n}' for n in range(1, 7)}
RAILED = {f'selvar-coast-{n}' for n in range(1, 6)}


def build(S, rooms, bays, slots, books_by_room, shelf_books):
    special = {}
    for rid, fn in (('long-stair', long_stair), ('map-gallery', map_gallery), ('chandlery', chandlery),
                    ('scriptorium', scriptorium), ('chronicle-stacks', chronicle_stacks)):
        books = [b for b in shelf_books(rid) if b['id'] not in CAGED and b['id'] not in RAILED]
        fn(S, rooms[rid], bays, slots, books, special)
    # the inks nobody makes in the house: the iron-gall and the lumen in the Scriptorium's mess, the
    # world-sea cuttlefish on the Bindery's floor (from its shelf of inks of the unwritten world)
    return special


def place_extras(S, rooms, rng, floors):
    """The rooms' things that are not books and lie in the mess."""
    SC = rooms['scriptorium']
    for name, item, room in (('Iron-Gall Ink', 'scriptorium.ink-iron-gall', SC), ('Lumen Ink', 'scriptorium.ink-lumen', SC),
                             ('World-Sea Cuttlefish Ink', 'scriptorium.ink-cuttlefish', rooms['bindery'])):
        p = S.scatter(rng, room, floors[room.id], 1)[0]
        tint = {'scriptorium.ink-lumen': {'tint_r': 0.6, 'tint_g': 0.8, 'tint_b': 1.6}}.get(item, {})
        S.rigid_item(room, name, item, 'SM_Inkwell', dict({'mesh': 'SM_Inkwell'}, **tint), p, rng.uniform(0, 360),
                     (0.035, 0.03, 0.035), 0.3, radius=0.1)


def FLOORS(rooms):
    """Where each room's mess drifts: the ground floor's open rect (the Long Stair's books drift at its
    foot, round the stair)."""
    out = {}
    for rid in ('map-gallery', 'chandlery', 'scriptorium', 'chronicle-stacks'):
        R = rooms[rid]
        w, d = R.L['size_m'][0], R.L['size_m'][1]
        out[rid] = (R.ox - w / 2 + 1.5, -d / 2 + 1.5, R.ox + w / 2 - 1.5, d / 2 - 1.5)
    R = rooms['long-stair']
    # (the re-cut, 2026-11-30: 1,187 books on the south strip alone, 789 with no clear spot: the whole ground floor round the
    #  stair; the spiral's own 3 m and the wall bays stay clear by the room's avoid rects)
    out['long-stair'] = (R.ox - 6.5, -6.5, R.ox + 6.5, 6.5)
    return out
