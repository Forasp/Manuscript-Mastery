#!/usr/bin/env python3
"""THE MODEL THE GAME DRAWS IS THE ONE THE ROOMS WERE LAID OUT FOR. The kit's pieces are exported twice: the plain .glb
(project/assets/models), whose sockets the authoring tools place things by, and the tiled one (models/tiled), which is compiled and
drawn. The Register Case's tiled export was left on an older design, and its dividers cut through the books.

1. Each tiled model has the sockets of its plain one: the same names, places (1 mm), turns and properties.
2. In the authored scene, each book with a slot of its own in a piece of furniture stands clear of that piece's upright faces
   across its thickness (dividers and sides), as they are drawn. A small made-up case checks the test itself first.

Standard library only. Exit 1 naming what differs."""
import json
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, 'project', 'assets')
MODELS = os.path.join(ASSETS, 'models')
SCENE = os.path.join(ROOT, 'project', 'scenes', 'slice.bscene')
TOUCH = 0.002     # m: a face this little inside a book's box is not a cut

# Known differences, each to be taken out when it is put right:
KNOWN = {
    # the plain export lost its sockets' places (they are at the origin); the tiled one is right, and nothing is placed by these
    'SM_CandleStand': 'plain', 'SM_Lectern': 'plain', 'SM_RollingLadder': 'plain',
    # the tiled export is an older design with five parts; the current one has four, so the scene has to change with it
    'SM_WakefulCollar': 'tiled',
}
# The Bindery's Five-Slot Shelf: its slots are turned a quarter too far, so its books stand across its bays (the scene's to change)
KNOWN_SLOTS = {'SM_FiveSlotShelf'}

bad = []


def fail(what):
    bad.append(what)
    print('  FAIL', what)


def sockets(path):
    with open(path, 'rb') as f:
        head = f.read(20)
        if head[:4] != b'glTF':
            raise SystemExit(f'{path}: not a glb (git lfs pull?)')
        g = json.loads(f.read(struct.unpack('<I', head[12:16])[0]))
    return {n['name']: (n.get('translation', [0, 0, 0]), n.get('rotation', [0, 0, 0, 1]),
                        {k: v for k, v in (n.get('extras') or {}).items() if k != 'note'})
            for n in g.get('nodes', []) if n.get('name', '').startswith('SOCKET_')}


def differ(a, b):
    """The sockets that are not the same in both."""
    def same(p, q):
        return (max(abs(x - y) for x, y in zip(p[0], q[0])) <= 0.001 and max(abs(x - y) for x, y in zip(p[1], q[1])) <= 0.001
                and p[2] == q[2])
    return sorted(k for k in set(a) | set(b) if k not in a or k not in b or not same(a[k], b[k]))


def upright(mesh):
    """The mesh's triangles that face along x: [(three corners)], in metres, in the piece's own frame."""
    path = os.path.join(ASSETS, mesh + '.bmesh')
    if not os.path.exists(path):
        return []
    d = open(path, 'rb').read()
    _, _, nv, ni, _ = struct.unpack('<4sIIII', d[:20])
    v = [struct.unpack_from('<3f', d, 20 + 32 * i) for i in range(nv)]
    idx = struct.unpack_from('<%dH' % ni, d, 20 + 32 * nv)
    out = []
    for k in range(0, ni, 3):
        t = tuple(v[i] for i in idx[k:k + 3])
        e, f = [t[1][m] - t[0][m] for m in range(3)], [t[2][m] - t[0][m] for m in range(3)]
        n = (e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0])
        if abs(n[0]) > 0.95 * (n[0] ** 2 + n[1] ** 2 + n[2] ** 2) ** 0.5 > 0:
            out.append(t)
    return out


def cuts(tris, lo, hi):
    """How deep the worst upright face stands inside the box lo..hi across x (m); 0 when none does."""
    worst = 0.0
    for t in tris:
        x = sum(p[0] for p in t) / 3
        if x <= lo[0] or x >= hi[0] or any(min(p[a] for p in t) >= hi[a] or max(p[a] for p in t) <= lo[a] for a in (1, 2)):
            continue
        worst = max(worst, min(x - lo[0], hi[0] - x))
    return worst


def turned(half, q):
    """A box's half sizes turned by a quaternion (its bounds)."""
    x, y, z, w = q
    r = ((1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)),
         (2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)),
         (2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)))
    return [sum(abs(r[i][j]) * half[j] for j in range(3)) for i in range(3)]


def scene():
    """(books: {item id: half sizes}, slots: [(piece name, its meshes, slot name, item id, place, turn)])"""
    obj = re.compile(r'<o name="([^"]*)" pos="(-?\d+) (-?\d+) (-?\d+)" rot="(-?\d+) (-?\d+) (-?\d+) (-?\d+)"')
    books, slots, stack = {}, [], []
    for line in open(SCENE, encoding='utf-8'):
        s = line.strip()
        if s.startswith('<o '):
            m = obj.match(s)
            stack.append({'name': m.group(1), 'pos': [int(m.group(i)) / 1000 for i in (2, 3, 4)],
                          'rot': [int(m.group(i)) / 1000 for i in (5, 6, 7, 8)], 'meshes': [], 'item': None, 'slots': []})
        elif s.startswith('</o>') or not stack:
            o = stack.pop() if stack else None
            if o and stack and re.fullmatch(r'~\d+', o['name']):
                stack[-1]['meshes'] += o['meshes']
            if o and o['meshes']:
                slots += [(o['name'], o['meshes'], *x) for x in o['slots']]
            continue
        elif 'n="MeshRenderer"' in s:
            stack[-1]['meshes'].append(re.search(r' mesh="([^"]*)"', s).group(1))
        elif 'n="MMItem"' in s:
            stack[-1]['item'] = re.search(r' item_id="([^"]*)"', s).group(1)
        elif 'n="Collider"' in s and len(stack) > 1 and stack[-1]['name'] == 'body' and stack[-2]['name'] == 'Book':
            books[stack[-2]['item']] = [int(re.search(rf' half_{a}="(-?\d+)"', s).group(1)) / 1000 for a in 'xyz']
        elif 'n="MMSlot" rule="id:' in s and len(stack) > 1:
            o = stack[-1]
            stack[-2]['slots'].append((o['name'], re.search(r' rule="id:([^"]*)"', s).group(1), o['pos'], o['rot']))
        if s.startswith('<o ') and s.endswith('/>'):
            stack.pop()
    return books, slots


# the test itself, on a made-up divider and a made-up socket
wall = [((0.1, 0, -.2), (0.1, 0, .2), (0.1, .4, .2))]
if cuts(wall, (0.05, 0, -.1), (0.12, .3, .1)) < 0.019 or cuts(wall, (0.11, 0, -.1), (0.2, .3, .1)) or cuts(wall, (0.05, .5, -.1), (0.12, .8, .1)):
    fail('a divider through a book is found, and one beside or under it is not')
one = {'SOCKET_A': ([0, 1, 0], [0, 0, 0, 1], {'slot': 'a'})}
if differ(one, one) or not differ(one, {'SOCKET_A': ([0, 1.01, 0], [0, 0, 0, 1], {'slot': 'a'})}) or not differ(one, {}):
    fail('a socket that moved or is missing is found')

pairs = 0
for f in sorted(os.listdir(os.path.join(MODELS, 'tiled'))):
    if not f.endswith('.glb') or not os.path.exists(os.path.join(MODELS, f)):
        continue
    pairs += 1
    d = differ(sockets(os.path.join(MODELS, f)), sockets(os.path.join(MODELS, 'tiled', f)))
    if d and f[:-4] not in KNOWN:
        fail(f'{f}: the tiled model\'s sockets are not its plain one\'s ({", ".join(d[:4])}{" ..." if len(d) > 4 else ""}): export it again')
    if not d and f[:-4] in KNOWN:
        fail(f'{f}: agrees now; take it out of KNOWN')

books, slots = scene()
seen = unknown = 0
faces, cut = {}, set()
for piece, meshes, slot, item, pos, rot in slots:
    if item not in books:
        unknown += 1                                    # (not a book: a letter, a coat)
        continue
    seen += 1
    for m in meshes:
        if m not in faces:
            faces[m] = upright(m)
    h = turned(books[item], rot)
    lo = [pos[0] - h[0], pos[1] + 0.01, pos[2] - h[2]]
    hi = [pos[0] + h[0], pos[1] + 2 * h[1], pos[2] + h[2]]
    deep = max(cuts(faces[m], lo, hi) for m in meshes)
    if deep > TOUCH and meshes[0] in KNOWN_SLOTS:
        cut.add(meshes[0])
    elif deep > TOUCH:
        fail(f'{piece}, "{slot}": {item} has an upright of {meshes[0]} {deep * 100:.1f} cm inside it')
for m in sorted(KNOWN_SLOTS - cut):
    fail(f'{m}: its books stand clear now; take it out of KNOWN_SLOTS')
if not any(m[0] == 'SM_RegisterCase' for _, m, *_ in slots):
    fail('the scene has no Register Case with slots: the check reads nothing')
print(f'tiled models: {pairs} pairs compared, {len(KNOWN) + len(KNOWN_SLOTS)} known faults; {seen} books in slots of their own checked '
      f'({unknown} other things passed over), {len(bad)} failures')
sys.exit(1 if bad else 0)
