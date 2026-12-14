"""Audit a slice.bscene against the director's look rules: strewn books lie on a cover, piles are low slumped heaps, rooms are
not barren; shelved books stand upright spine out, a work's volumes side by side in order. Writes audit.json.

An item's local axes (its collider): X thickness, Y height, Z depth (spine toward +Z), origin at its foot. World up is
+Y (engine). The axis most nearly vertical says how it rests: X -> on a cover, Y -> standing, Z -> on its spine or
fore-edge."""
import collections, json, math, sys
import xml.etree.ElementTree as ET
import numpy as np

SCENE = sys.argv[1]
OUT = sys.argv[2]


def qmat(q):
    x, y, z, w = q
    n = math.sqrt(x * x + y * y + z * z + w * w) or 1
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


items, slots, rooms, cases, doors = [], [], {}, [], []


def walk(el, R, t, room, path):
    for o in el.findall('o'):
        p = np.array([float(v) / 1000 for v in o.get('pos', '0 0 0').split()])
        q = [float(v) / 1000 for v in o.get('rot', '0 0 0 1000').split()]
        R2 = R @ qmat(q)
        t2 = t + R @ p
        comps = {c.get('n'): c for c in o.findall('c')}
        rm = room
        if 'MMRoom' in comps:
            c = comps['MMRoom']
            rm = c.get('room_id') or o.get('name')
            rooms[rm] = {'pos': t2.tolist(), 'half': [float(c.get(k, 0)) / 1000 for k in ('half_x', 'half_y', 'half_z')],
                         'R': R2.tolist()}
        if 'MMItem' in comps:
            body = next((b for b in o.findall('o') if b.get('name') == 'body'), None)
            half = None
            if body is not None:
                col = next((c for c in body.findall('c') if c.get('n') == 'Collider'), None)
                if col is not None:
                    half = [float(col.get(k, 0)) / 1000 for k in ('half_x', 'half_y', 'half_z')]
            mr = comps.get('MeshRenderer')
            items.append({'id': comps['MMItem'].get('item_id'), 'mesh': mr.get('mesh') if mr is not None else '',
                          'pos': t2.tolist(), 'R': R2.tolist(), 'half': half, 'room': rm,
                          'kin': comps.get('RigidBody') is not None and comps['RigidBody'].get('kinematic') not in ('0', None)})
        if 'MMSlot' in comps:
            slots.append({'pos': t2.tolist(), 'R': R2.tolist(), 'room': rm, 'rule': comps['MMSlot'].get('rule'),
                          'run': comps['MMSlot'].get('run'), 'order': comps['MMSlot'].get('order')})
        if 'MMDoor' in comps:
            doors.append({'pos': t2.tolist(), 'name': o.get('name')})
        mr = comps.get('MeshRenderer')
        if mr is not None and 'Bookcase' in (mr.get('mesh') or ''):
            cases.append({'pos': t2.tolist(), 'R': R2.tolist(), 'room': rm, 'mesh': mr.get('mesh')})
        walk(o, R2, t2, rm, path + [o.get('name')])


root = ET.parse(SCENE).getroot()
walk(root, np.eye(3), np.zeros(3), '?', [])
print('items', len(items), 'slots', len(slots), 'rooms', len(rooms), 'cases', len(cases))
json.dump({'items': items, 'slots': slots, 'rooms': rooms, 'cases': cases, 'doors': doors},
          open(OUT, 'w'))
