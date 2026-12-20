# SPDX-License-Identifier: CC-BY-NC-4.0
"""WHERE EVERY LOOSE THING LIES, kept from one scene build to the next.

A room's floor is dealt from one random sequence, so any change to what stands in it (a table moved, a rule of where a book may
lie) used to deal the whole floor again: thousands of books elsewhere, in players' saves too. Now tools/author_slice.py reads the
last build's places here and keeps them. A thing is moved only when its spot is no longer free: something new stands there, a
door or a thing to use now needs the room, the floor is gone. What lies in a heap with it goes along, the heap as it was, to
the nearest clear floor. A thing set down by hand in the tool (not dealt) follows the tool when its place there changes.

Two files, plain text, for building the scene only (they are outside project/, so no build ships them):
  tools/scene/floor_places.tsv   a line a thing, by id: room, dealt or set, its place (mm), its turn (x 1000), its half sizes (mm) and,
                                 for a set one, the place it was asked for
  tools/scene/floor_rooms.json   what each room's floor had to keep clear of when it was dealt (cm)

TO DEAL A ROOM AFRESH ON PURPOSE: `python tools/author_slice.py --offline --deal <room id>` (again for another room). Its places are
forgotten, the room is dealt as if for the first time and its `deal` number in floor_rooms.json goes up by one, which tells
tests/test_floor_places.py that the moves are meant. Every player's untouched things in that room move with it.
"""
import collections
import json
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
PLACES = os.path.join(HERE, 'scene', 'floor_places.tsv')
ROOMS = os.path.join(HERE, 'scene', 'floor_rooms.json')

Place = collections.namedtuple('Place', 'room dealt pos rot half asked')      # mm, x 1000, mm; asked: (pos, rot) of a set one


def mm(v):
    return tuple(int(math.floor(c * 1000 + 0.5)) for c in v)


# ---------------------------------------------------------------- the files
def read_places(text):
    out = {}
    for line in text.splitlines():
        if not line or line[0] == '#':
            continue
        f = line.split('\t')
        n = [tuple(int(v) for v in c.split()) for c in f[3:]]
        out[f[0]] = Place(f[1], f[2] == 'd', n[0], n[1], n[2], (n[3], n[4]) if len(n) > 4 else None)
    return out


def write_places(places):
    s = lambda v: ' '.join(str(c) for c in v)
    rows = ['# id, room, d(ealt) or s(et), place mm, turn x1000, half sizes mm, a set one: the place and turn asked for (tools/floor_places.py)']
    for i in sorted(places):
        p = places[i]
        rows.append('\t'.join([i, p.room, 'd' if p.dealt else 's', s(p.pos), s(p.rot), s(p.half)] + ([s(p.asked[0]), s(p.asked[1])] if p.asked else [])))
    return '\n'.join(rows) + '\n'


def read_rooms(text):
    return {r: dict(v, **{k: [tuple(q) for q in v[k]] for k in ('avoid', 'squares', 'doors')}) for r, v in json.loads(text).items()}


def write_rooms(rooms):
    rows = []
    for r in sorted(rooms):
        v = rooms[r]
        inner = [f'  "{k}": {json.dumps(v[k])}' for k in ('deal', 'round')]
        inner += [f'  "{k}": [\n' + ',\n'.join('   ' + json.dumps(list(q)) for q in sorted(set(v[k]))) + '\n  ]' if v[k] else f'  "{k}": []'
                  for k in ('avoid', 'squares', 'doors')]
        rows.append(f' "{r}": {{\n' + ',\n'.join(inner) + '\n }')
    return '{\n' + ',\n'.join(rows) + '\n}\n'


def load():
    if not os.path.exists(PLACES) or not os.path.exists(ROOMS):
        return {}, {}
    return read_places(open(PLACES, encoding='utf-8').read()), read_rooms(open(ROOMS, encoding='utf-8').read())


def save(places, rooms):
    os.makedirs(os.path.dirname(PLACES), exist_ok=True)
    for path, text in ((PLACES, write_places(places)), (ROOMS, write_rooms(rooms))):
        with open(path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)


# ---------------------------------------------------------------- shapes
def turned(q, v):
    n = math.sqrt(sum(c * c for c in q)) or 1.0
    x, y, z, w = (c / n for c in q)
    tx, ty, tz = 2 * (y * v[2] - z * v[1]), 2 * (z * v[0] - x * v[2]), 2 * (x * v[1] - y * v[0])
    return (v[0] + w * tx + y * tz - z * ty, v[1] + w * ty + z * tx - x * tz, v[2] + w * tz + x * ty - y * tx)


class Body:
    """A thing's box, from above: its footprint (cx, cz, two axes, two half lengths; metres), its underside and its top."""
    def __init__(self, pos, rot, half):
        h = [c / 1000.0 for c in half]
        ax = [turned(rot, a) for a in ((1, 0, 0), (0, 1, 0), (0, 0, 1))]
        up = [c * h[1] for c in ax[1]]
        cx, cy, cz = (pos[k] / 1000.0 + up[k] for k in range(3))
        ey = sum(abs(ax[k][1]) * h[k] for k in range(3))
        flat = sorted(range(3), key=lambda k: abs(ax[k][1]))[:2]           # the two axes that lie along the floor
        u = ax[flat[0]]
        n = math.hypot(u[0], u[2]) or 1.0
        a = (u[0] / n, u[2] / n)
        b = (-a[1], a[0])
        self.fp = (cx, cz, a, b, sum(abs(ax[k][0] * a[0] + ax[k][2] * a[1]) * h[k] for k in range(3)),
                   sum(abs(ax[k][0] * b[0] + ax[k][2] * b[1]) * h[k] for k in range(3)))
        self.low, self.top = cy - ey, cy + ey

    def moved(self, dx, dz):
        o = Body.__new__(Body)
        o.fp = (self.fp[0] + dx, self.fp[1] + dz) + self.fp[2:]
        o.low, o.top = self.low, self.top
        return o


def meet(a, b, gap=0.0):
    dx, dz = b[0] - a[0], b[1] - a[1]
    for ax in (a[2], a[3], b[2], b[3]):
        ra = a[4] * abs(a[2][0] * ax[0] + a[2][1] * ax[1]) + a[5] * abs(a[3][0] * ax[0] + a[3][1] * ax[1])
        rb = b[4] * abs(b[2][0] * ax[0] + b[2][1] * ax[1]) + b[5] * abs(b[3][0] * ax[0] + b[3][1] * ax[1])
        if abs(dx * ax[0] + dz * ax[1]) > ra + rb - gap:
            return False
    return True


def rect_fp(r):
    return ((r[0] + r[2]) / 200.0, (r[1] + r[3]) / 200.0, (1.0, 0.0), (0.0, 1.0), abs(r[2] - r[0]) / 200.0, abs(r[3] - r[1]) / 200.0)


class Near:
    """Footprints by place, in 1 m cells."""
    def __init__(self, items=()):
        self.g = collections.defaultdict(list)
        self.all = {}
        for k, b in items:
            self.add(k, b)

    def cells(self, fp, more=0.0):
        r = math.hypot(fp[4], fp[5]) + more
        for i in range(math.floor(fp[0] - r), math.floor(fp[0] + r) + 1):
            for j in range(math.floor(fp[1] - r), math.floor(fp[1] + r) + 1):
                yield i, j

    def add(self, k, b):
        self.all[k] = b
        for c in self.cells(b.fp):
            self.g[c].append(k)

    def take(self, k):
        b = self.all.pop(k)
        for c in self.cells(b.fp):
            self.g[c].remove(k)

    def meeting(self, b, gap=0.0):
        seen = set()
        for c in self.cells(b.fp):
            for k in self.g.get(c, ()):
                if k not in seen and meet(self.all[k].fp, b.fp, gap):
                    seen.add(k)
        return seen


# ---------------------------------------------------------------- what must move
def blocked(body, was, now, walls=None):
    """Why this spot is no longer free ('' it is): judged only by what is new in the room since it was dealt."""
    x, z = body.fp[0], body.fp[1]
    for r in (walls if walls is not None else set(now['avoid']) - set(was['avoid'])):
        if meet(rect_fp(r), body.fp):
            return 'something stands there now'
    for d in set(now['doors']) - set(was['doors']):
        if math.hypot(x - d[0] / 100.0, z - d[2] / 100.0) < d[1] / 100.0:
            return 'a door or a thing to use is there now'
    inside = lambda sq: any(a[0] <= x * 100 <= a[2] and a[1] <= z * 100 <= a[3] for a in sq)
    if now['squares'] and not inside(now['squares']) and (not was['squares'] or inside(was['squares'])):
        return 'no floor there now'
    return ''


def above(k, bodies, near):
    """What rests on it, and on that, and so on."""
    out, todo = set(), [k]
    while todo:
        b = bodies[todo.pop()]
        for j in near.meeting(b, 0.001):
            if j not in out and j != k and bodies[j].low > b.low + 0.002 and bodies[j].low < b.top + 0.01:
                out.add(j)
                todo.append(j)
    return out


def heap_with(k, bodies, near):
    """Everything it touches, under it, over it and beside those: a heap moves as one."""
    out, todo = {k}, [k]
    while todo:
        b = bodies[todo.pop()]
        for j in near.meeting(b, 0.001):
            if j not in out and bodies[j].low < b.top + 0.01 and b.low < bodies[j].top + 0.01:
                out.add(j)
                todo.append(j)
    return out


def must_move(old, was, new, now):
    """The dealt things of the last build whose spot is not free in this one: {id: why}. `new`: this build's things, of which only who
    they are, their sizes and what the set ones ask for are read here."""
    out = {}
    by_room = collections.defaultdict(list)
    for i, p in old.items():
        by_room[p.room].append(i)
    for room, ids in by_room.items():
        if room not in now or room not in was or now[room]['deal'] != was[room]['deal']:
            continue
        bodies = {i: Body(old[i].pos, old[i].rot, old[i].half) for i in ids}
        near = Near((i, bodies[i]) for i in ids if old[i].dealt)
        walls = set(now[room]['avoid']) - set(was[room]['avoid'])
        first = {}
        for i in ids:
            here = i in new and new[i].room == room
            if not old[i].dealt:
                # a set thing that went elsewhere or is gone held up what lay on it; one that came may stand on something
                if not here or new[i].asked != old[i].asked or new[i].half != old[i].half:
                    for j in near.meeting(bodies[i], 0.001):
                        if bodies[j].low > bodies[i].low + 0.002:
                            first[j] = f'{i} under it is moved'
                continue
            if not here or not new[i].dealt or new[i].half != old[i].half:
                for j in above(i, bodies, near):
                    first[j] = f'{i} under it is gone or another size'
                continue
            why = blocked(bodies[i], was[room], now[room], walls)
            if why:
                for j in heap_with(i, bodies, near):
                    first.setdefault(j, why)
        for i, p in new.items():                           # a set thing new here, or asked for elsewhere: its new place is taken
            if p.room == room and not p.dealt and (i not in old or old[i].asked != p.asked or old[i].room != room):
                b = Body(p.pos, p.rot, p.half)
                for j in near.meeting(b, 0.001):
                    if bodies[j].low < b.top and b.low < bodies[j].top:
                        for q in heap_with(j, bodies, near):
                            first.setdefault(q, f'{i} lies there now')
        out.update((i, why) for i, why in first.items() if i in new and new[i].dealt and new[i].room == room and new[i].half == old[i].half)
    return out


# ---------------------------------------------------------------- the build
def spiral(step=0.1, far=24.0):
    yield 0.0, 0.0
    r = step
    while r <= far:
        n = max(8, int(2 * math.pi * r / step / 1.5))
        for k in range(n):
            a = 2 * math.pi * k / n
            yield r * math.cos(a), r * math.sin(a)
        r += step if r < 4 else step * 2.5


def keep(new, now, say=print, last=None):
    """This build's things where the last one had them: {id: (pos mm, rot x1000)} for every one whose place differs from what this
    build dealt. The two files' contents for this build come with it."""
    old, was = last or load()
    if not old:
        say(f'floor places: none kept yet; {len(new)} things noted')
        return {}, new
    move = must_move(old, was, new, now)
    final = dict(new)
    counts = collections.defaultdict(collections.Counter)
    by_room = collections.defaultdict(list)
    for i, p in new.items():
        by_room[p.room].append(i)
    for room, ids in sorted(by_room.items()):
        if room not in was or now[room]['deal'] != was[room]['deal']:
            counts[room]['dealt afresh'] = len(ids)
            continue
        here, loose = Near(), []
        for i in sorted(ids):
            p, o = new[i], old.get(i)
            kept = o and o.room == room and o.half == p.half and o.dealt == p.dealt and (i not in move if p.dealt else o.asked == p.asked)
            if kept:
                final[i] = p._replace(pos=o.pos, rot=o.rot)
                counts[room]['kept'] += 1
            elif p.dealt:
                loose.append(i)
                continue
            here.add(i, Body(final[i].pos, final[i].rot, p.half))
        sq, av = now[room]['squares'], Near((n, _Wall(r)) for n, r in enumerate(now[room]['avoid']))

        def free(b):
            x, z = b.fp[0], b.fp[1]
            if av.meeting(b) or any(math.hypot(x - d[0] / 100.0, z - d[2] / 100.0) < d[1] / 100.0 for d in now[room]['doors']):
                return False
            if sq:                                          # its middle 15 cm inside the floor, as the deal has it
                if not any(a[0] + 15 <= x * 100 <= a[2] - 15 and a[1] + 15 <= z * 100 <= a[3] - 15 for a in sq):
                    return False
            elif now[room]['round'] and math.hypot(x - now[room]['round'][0] / 100.0, z) > now[room]['round'][1] / 100.0 - 0.15:
                return False
            return not here.meeting(b)
        # the heaps that must go, each as it was, to the nearest clear floor; what has no place of its own yet, where this build
        # dealt it if that is clear, else near by; a heap no floor takes whole is laid out singly
        poses = {i: (old[i].pos, old[i].rot) if i in move else (new[i].pos, new[i].rot) for i in loose}
        bodies = {i: Body(*poses[i], new[i].half) for i in loose}
        moving = Near((i, bodies[i]) for i in loose if i in move)
        done = set()
        for i in loose:
            if i in done:
                continue
            group = sorted(heap_with(i, bodies, moving) if i in move else {i})
            done.update(group)
            spot = next(((dx, dz) for dx, dz in spiral(far=24.0 if len(group) < 4 else 12.0)
                         if all(free(bodies[j].moved(dx, dz)) for j in group)), None)
            for j in group:
                (x, y, z), rot = poses[j]
                if spot is not None:
                    pos = (x + int(round(spot[0] * 1000)), y, z + int(round(spot[1] * 1000)))
                else:
                    pos, rot = lay_flat(poses[j], new[j].half, min(bodies[q].low for q in group))
                    b = Body(pos, rot, new[j].half)
                    one = next(((dx, dz) for dx, dz in spiral() if free(b.moved(dx, dz))), None)
                    if one is None:
                        say(f'  (floor places: no clear floor for {j} in {room}: left where it was dealt)')
                        pos, rot = new[j].pos, new[j].rot
                    else:
                        pos = (pos[0] + int(round(one[0] * 1000)), pos[1], pos[2] + int(round(one[1] * 1000)))
                final[j] = new[j]._replace(pos=pos, rot=rot)
                here.add(j, Body(pos, rot, new[j].half))
                counts[room]['moved' if j in move else 'new'] += 1
    report(counts, move, say)
    return {i: (p.pos, p.rot) for i, p in final.items() if (p.pos, p.rot) != (new[i].pos, new[i].rot)}, final


class _Wall:
    def __init__(self, r):
        self.fp = rect_fp(r)


def lay_flat(pose, half, floor):
    """A thing laid on its side of least height where it was, its middle over the same spot, turned as it was."""
    b = Body(*pose, half)
    yaw = math.atan2(b.fp[2][0], b.fp[2][1])
    s, c, r = math.sin(yaw / 2), math.cos(yaw / 2), math.sqrt(0.5)
    if half[0] <= half[2] and half[0] <= half[1]:            # a book: on its cover
        rot = (s * r, s * r, c * r, c * r)
    else:
        rot = (0.0, s, 0.0, c)
    rot = tuple(int(round(v * 1000)) for v in rot)
    up = turned(rot, (0, half[1], 0))
    low = Body((0, 0, 0), rot, half).low
    return (int(round(b.fp[0] * 1000 - up[0])), int(round((floor - low) * 1000)), int(round(b.fp[1] * 1000 - up[2]))), rot


def report(counts, move, say=print):
    kept = sum(c['kept'] for c in counts.values())
    line = []
    for room in sorted(counts):
        what = [f'{counts[room][k]} {k}' for k in ('moved', 'new', 'dealt afresh') if counts[room][k]]
        if what:
            line.append(f'{room} ' + ', '.join(what))
    say(f'floor places: {kept} kept, {sum(c["moved"] for c in counts.values())} moved' + (': ' + '; '.join(line) if line else ''))
    for why, n in collections.Counter(move.values()).most_common(12):
        say(f'  {n} because: {why}')
