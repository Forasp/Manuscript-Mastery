"""the director's look rules over audit_raw.json (audit_scene.py): per room, strewn books' resting pose, piles' shape, the mess
count, shelved books' pose and set order. Writes audit_rules.json and prints a table."""
import collections, json, math, re, sys
import numpy as np

d = json.load(open(sys.argv[1]))
OUT = sys.argv[2]
rooms = d['rooms']


def room_of(p):
    best = None
    for k, r in rooms.items():
        c, h = r['pos'], r['half']
        if all(abs(p[i] - c[i]) <= h[i] + 0.05 for i in range(3)):
            vol = h[0] * h[1] * h[2]
            if best is None or vol < best[1]:
                best = (k, vol)
    return best[0] if best else '?'


# slots by grid for the shelved test
grid = collections.defaultdict(list)
for s in d['slots']:
    p = s['pos']
    grid[(round(p[0] / 0.5), round(p[2] / 0.5))].append(s)


def near_slot(p):
    gx, gz = round(p[0] / 0.5), round(p[2] / 0.5)
    best = None
    for dx in (-1, 0, 1):
        for dz in (-1, 0, 1):
            for s in grid.get((gx + dx, gz + dz), []):
                q = s['pos']
                dd = math.dist(p, q)
                if best is None or dd < best[0]:
                    best = (dd, s)
    return best


per = collections.defaultdict(lambda: {'strewn': 0, 'flat': 0, 'standing': 0, 'edge': 0, 'leaning': 0, 'shelved': 0,
                                       'upright': 0, 'not_upright': 0, 'face_out': 0, 'spine_in': 0, 'kinds': collections.Counter(),
                                       'bad_strewn': [], 'piles': [], 'order_breaks': 0, 'works_shelved': 0})
strewn_by_room = collections.defaultdict(list)
shelf_rows = collections.defaultdict(list)
for it in d['items']:
    p, R = it['pos'], np.array(it['R'])
    rm = room_of(p)
    it['room'] = rm
    P = per[rm]
    up = np.abs(R[1])                       # world-up component of each local axis (columns: X thick, Y height, Z depth)
    ax = int(np.argmax(up))
    ns = near_slot(p)
    shelved = ns is not None and ns[0] < 0.08
    if shelved:
        P['shelved'] += 1
        if ax == 1 and up[1] > 0.95:
            P['upright'] += 1
        else:
            P['not_upright'] += 1
        sR = np.array(ns[1]['R'])
        front = -sR[:, 2]                    # a slot's front is its -Z (author_slice: the spine's side)
        thick = R[:, 0]
        if abs(float(np.dot(thick, front))) > 0.7:
            P['face_out'] += 1
        spine = R[:, 2]
        if float(np.dot(spine, front)) < -0.7:
            P['spine_in'] += 1
        m = re.match(r'(.+)\.v(\d+)$', it['id'] or '')
        if m:
            right = sR[:, 0]
            shelf_rows[(rm, m.group(1), round(p[1], 2), tuple(np.round(sR[:, 2], 2)))].append((float(np.dot(p, right)), int(m.group(2))))
        continue
    P['strewn'] += 1
    P['kinds'][it['mesh']] += 1
    kind = 'flat' if ax == 0 else 'standing' if ax == 1 else 'edge'
    if up[ax] < 0.9:
        P['leaning'] += 1
    P[kind] += 1
    if kind != 'flat':
        P['bad_strewn'].append({'id': it['id'], 'mesh': it['mesh'], 'pos': [round(v, 3) for v in p], 'rest': kind,
                                'up': [round(float(v), 2) for v in up]})
    h = it['half'] or [0.02, 0.115, 0.077]
    top = p[1] + float(np.dot(up, [2 * h[0], 2 * h[1], 2 * h[2]])) * (0.5 if False else 1.0)
    strewn_by_room[rm].append((p, top, it))

# set order: within one shelf row a work's volumes run in index order left to right (either way consistently)
for (rm, work, y, fz), lst in shelf_rows.items():
    if len(lst) < 2:
        continue
    per[rm]['works_shelved'] += 1
    lst.sort()
    idx = [i for _, i in lst]
    inc = all(a < b for a, b in zip(idx, idx[1:]))
    dec = all(a > b for a, b in zip(idx, idx[1:]))
    if not (inc or dec):
        per[rm]['order_breaks'] += 1

# piles: strewn books whose footprints touch (xz within 0.3 m), chained
for rm, lst in strewn_by_room.items():
    n = len(lst)
    parent = list(range(n))

    def f(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i
    cell = collections.defaultdict(list)
    for i, (p, _, _) in enumerate(lst):
        cell[(round(p[0] / 0.3), round(p[2] / 0.3))].append(i)
    for (cx, cz), ids in cell.items():
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                for j in cell.get((cx + dx, cz + dz), []):
                    for i in ids:
                        if i < j and math.hypot(lst[i][0][0] - lst[j][0][0], lst[i][0][2] - lst[j][0][2]) < 0.3:
                            parent[f(i)] = f(j)
    groups = collections.defaultdict(list)
    for i in range(n):
        groups[f(i)].append(i)
    for g in groups.values():
        if len(g) < 4:
            continue
        ps = [lst[i] for i in g]
        y0 = min(p[1] for p, _, _ in ps)
        y1 = max(t for _, t, _ in ps)
        xs = [p[0] for p, _, _ in ps]; zs = [p[2] for p, _, _ in ps]
        width = max(max(xs) - min(xs), max(zs) - min(zs)) + 0.25
        height = y1 - y0
        sizes = len({it['mesh'] for _, _, it in ps})
        per[rm]['piles'].append({'n': len(g), 'height': round(height, 2), 'width': round(width, 2), 'sizes': sizes,
                                 'at': [round(sum(xs) / len(xs), 2), round(y0, 2), round(sum(zs) / len(zs), 2)],
                                 'tower': height > 0.5 or height > width, 'uniform': sizes == 1})

out = {}
print(f"{'room':20s} {'strewn':>6s} {'flat':>5s} {'stand':>5s} {'edge':>5s} {'lean':>5s} {'piles':>5s} {'tower':>5s} {'shelv':>6s} {'!upr':>5s} {'face':>5s} {'sp-in':>5s} {'order':>5s}")
for rm in sorted(per):
    P = per[rm]
    towers = sum(1 for x in P['piles'] if x['tower'])
    print(f"{rm:20s} {P['strewn']:6d} {P['flat']:5d} {P['standing']:5d} {P['edge']:5d} {P['leaning']:5d} {len(P['piles']):5d} {towers:5d} "
          f"{P['shelved']:6d} {P['not_upright']:5d} {P['face_out']:5d} {P['spine_in']:5d} {P['order_breaks']:5d}")
    out[rm] = {k: (dict(v) if isinstance(v, collections.Counter) else v) for k, v in P.items()}
json.dump(out, open(OUT, 'w'), indent=1)
