"""Open-floor audit: where each room's ground floor is bare of furniture (design ruling, 12-04: rooms still read as big empty
floors). Usage: python audit_floor.py <slice.bscene> <models dir> <out dir>

Floor = cells under an SM_Floor_* / SM_CompassFloor_* tile at the room's ground level. Furniture = any other mesh whose
bounds reach from within 1 m of that floor to at least 0.3 m above it (walls, cases, tables, props). Strewn books
(MMItem) are counted apart: a heap is not furniture. Writes floor_audit.json (per room: floor m², furniture cover,
book cover, the bare patches as the largest empty discs) and one top-down map per room (<room>_floor.png: dark = no
floor, grey = bare floor, brown = furniture, orange = books, red rings = the bare discs)."""
import json, math, os, struct, sys, zlib
import xml.etree.ElementTree as ET
import numpy as np

SCENE, MODELS, OUT = sys.argv[1:4]
CELL = 0.25
os.makedirs(OUT, exist_ok=True)


def qmat(q):
    x, y, z, w = q
    n = math.sqrt(x * x + y * y + z * z + w * w) or 1
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


_bounds = {}


def bounds(mesh):
    """The visual mesh's local AABB (COL_ nodes skipped), from the glb's accessor min/max and node translations."""
    if mesh in _bounds:
        return _bounds[mesh]
    p = os.path.join(MODELS, mesh + '.glb')
    b = None
    if os.path.exists(p):
        data = open(p, 'rb').read()
        n = struct.unpack_from('<I', data, 12)[0]
        g = json.loads(data[20:20 + n])
        lo, hi = np.full(3, 1e9), np.full(3, -1e9)
        for nd in g.get('nodes', []):
            if 'mesh' not in nd or nd.get('name', '').startswith('COL_'):
                continue
            t = np.array(nd.get('translation', [0, 0, 0]))
            s = np.array(nd.get('scale', [1, 1, 1]))
            for pr in g['meshes'][nd['mesh']]['primitives']:
                a = g['accessors'][pr['attributes']['POSITION']]
                if 'min' in a:
                    lo = np.minimum(lo, np.array(a['min']) * s + t)
                    hi = np.maximum(hi, np.array(a['max']) * s + t)
        if lo[0] < 1e8:
            b = (lo, hi)
    _bounds[mesh] = b
    return b


root = ET.parse(SCENE).getroot()
rooms, meshes = {}, []


def walk(el, R, t, S):
    for o in el.findall('o'):
        p = np.array([float(v) / 1000 for v in o.get('pos', '0 0 0').split()])
        q = [float(v) / 1000 for v in o.get('rot', '0 0 0 1000').split()]
        s = float(o.get('scale', '1000')) / 1000
        R2, t2, S2 = R @ qmat(q), t + R @ (p * S), S * s
        comps = {c.get('n'): c for c in o.findall('c')}
        if 'MMRoom' in comps:
            c = comps['MMRoom']
            rooms[c.get('room_id')] = {'name': o.get('name')[6:], 'c': t2,
                                       'half': np.array([float(c.get(k)) / 1000 for k in ('half_x', 'half_y', 'half_z')])}
        mr = comps.get('MeshRenderer')
        if mr is not None and float(t2[1]) > -1000:
            sc = np.array([float(mr.get(k, '1000')) / 1000 for k in ('scale_x', 'scale_y', 'scale_z')])
            meshes.append((mr.get('mesh'), R2, t2, S2 * sc, 'MMItem' in comps))
        walk(o, R2, t2, S2)


walk(root, np.eye(3), np.zeros(3), 1.0)


def world_box(mesh, R, t, sc):
    b = bounds(mesh)
    if b is None:
        return None
    lo, hi = b
    corners = np.array([[x, y, z] for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]) * sc
    w = corners @ R.T + t
    return w.min(0), w.max(0)


def write_png(path, rgb):
    h, w, _ = rgb.shape
    raw = b''.join(b'\0' + rgb[y].tobytes() for y in range(h))
    def chunk(k, d):
        return struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
                           + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def edt(mask):
    """Euclidean distance (cells) from each True cell to the nearest False cell (brute force by chamfer passes)."""
    INF = 1e9
    d = np.where(mask, INF, 0.0)
    h, w = d.shape
    a, b = 1.0, math.sqrt(2)
    for y in range(h):
        for x in range(w):
            if d[y, x]:
                m = d[y, x]
                if y: m = min(m, d[y - 1, x] + a, d[y - 1, x - 1] + b if x else INF, d[y - 1, x + 1] + b if x < w - 1 else INF)
                if x: m = min(m, d[y, x - 1] + a)
                d[y, x] = m
    for y in range(h - 1, -1, -1):
        for x in range(w - 1, -1, -1):
            if d[y, x]:
                m = d[y, x]
                if y < h - 1: m = min(m, d[y + 1, x] + a, d[y + 1, x - 1] + b if x else INF, d[y + 1, x + 1] + b if x < w - 1 else INF)
                if x < w - 1: m = min(m, d[y, x + 1] + a)
                d[y, x] = m
    return d


report = {}
for rid, r in rooms.items():
    c, hf = r['c'], r['half']
    x0, z0 = c[0] - hf[0], c[2] - hf[2]
    W, H = int(math.ceil(2 * hf[0] / CELL)), int(math.ceil(2 * hf[2] / CELL))
    y_floor = c[1] - hf[1]
    floor = np.zeros((H, W), bool)
    furn = np.zeros((H, W), bool)
    books = np.zeros((H, W), bool)
    boxes = []
    for mesh, R, t, sc, item in meshes:
        if abs(t[0] - c[0]) > hf[0] + 6 or abs(t[2] - c[2]) > hf[2] + 6:
            continue
        wb = world_box(mesh, R, t, sc)
        if wb is None:
            continue
        lo, hi = wb
        if hi[0] < x0 or lo[0] > x0 + W * CELL or hi[2] < z0 or lo[2] > z0 + H * CELL:
            continue
        boxes.append((mesh, lo, hi, item))
    # the ground level: the lowest floor tiles in the box (Room boxes include galleries above)
    fl = [b for b in boxes if b[0].startswith(('SM_Floor_', 'SM_CompassFloor'))]
    if fl:
        # the level with the most tile area (a stair foot or gallery deck below or above it doesn't count)
        area = {}
        for b in fl:
            k = round(float(b[2][1]), 1)
            area[k] = area.get(k, 0) + (b[2][0] - b[1][0]) * (b[2][2] - b[1][2])
        y_floor = max(area, key=area.get)
    for mesh, lo, hi, item in boxes:
        i0, i1 = int((lo[0] - x0) / CELL), int(math.ceil((hi[0] - x0) / CELL))
        j0, j1 = int((lo[2] - z0) / CELL), int(math.ceil((hi[2] - z0) / CELL))
        i0, j0, i1, j1 = max(i0, 0), max(j0, 0), min(i1, W), min(j1, H)
        if i1 <= i0 or j1 <= j0:
            continue
        if mesh.startswith(('SM_Floor_', 'SM_CompassFloor')):
            if abs(hi[1] - y_floor) < 0.3:
                floor[j0:j1, i0:i1] = True
            continue
        if lo[1] > y_floor + 1.0 or hi[1] < y_floor + 0.3 and not item:
            continue
        if item:
            if lo[1] < y_floor + 1.0 and hi[1] - lo[1] < 0.6:
                books[j0:j1, i0:i1] = True
            continue
        # skip room-size shells (ceilings, whole-room meshes) that would blanket the floor
        if (hi[0] - lo[0]) * (hi[2] - lo[2]) > 0.5 * (2 * hf[0]) * (2 * hf[2]):
            continue
        furn[j0:j1, i0:i1] = True
    open_ = floor & ~furn
    bare = open_ & ~books
    # bare discs: greedily take the largest empty disc in the open floor (books count as open: a heap is not furniture)
    d = edt(open_) * CELL
    discs, dd = [], d.copy()
    while True:
        j, i = np.unravel_index(np.argmax(dd), dd.shape)
        rad = dd[j, i]
        if rad < 1.5 or len(discs) >= 6:
            break
        discs.append({'x': round(float(x0 + (i + 0.5) * CELL), 2), 'z': round(float(z0 + (j + 0.5) * CELL), 2),
                      'r': round(float(rad), 2)})
        yy, xx = np.ogrid[:H, :W]
        dd[(yy - j) ** 2 + (xx - i) ** 2 <= ((rad + 1.0) / CELL) ** 2] = 0
    fa = floor.sum() * CELL * CELL
    report[rid] = {'name': r['name'], 'floor_m2': round(float(fa)), 'furniture_pct': round(100 * float((floor & furn).sum()) / max(floor.sum(), 1)),
                   'books_pct': round(100 * float((open_ & books).sum()) / max(floor.sum(), 1)),
                   'bare_pct': round(100 * float(bare.sum()) / max(floor.sum(), 1)),
                   'open_discs': discs, 'origin': [round(float(x0), 2), round(float(z0), 2)], 'y_floor': round(float(y_floor), 2)}
    img = np.zeros((H, W, 3), np.uint8)
    img[:] = (28, 24, 22)
    img[floor] = (120, 116, 108)
    img[floor & books] = (214, 140, 60)
    img[furn] = (92, 60, 36)
    yy, xx = np.ogrid[:H, :W]
    for dsc in discs:
        ci, cj, cr = (dsc['x'] - x0) / CELL, (dsc['z'] - z0) / CELL, dsc['r'] / CELL
        ring = np.abs(np.sqrt((yy - cj) ** 2 + (xx - ci) ** 2) - cr) < 0.8
        img[ring] = (220, 40, 40)
    big = np.kron(img, np.ones((3, 3, 1), np.uint8))
    write_png(os.path.join(OUT, f'{rid}_floor.png'), big)
    print(f"{rid:20s} floor {report[rid]['floor_m2']:5d} m2  furniture {report[rid]['furniture_pct']:3d}%  books {report[rid]['books_pct']:3d}%  bare {report[rid]['bare_pct']:3d}%  discs {[(d_['x'], d_['z'], d_['r']) for d_ in discs]}")
json.dump(report, open(os.path.join(OUT, 'floor_audit.json'), 'w'), indent=1)
