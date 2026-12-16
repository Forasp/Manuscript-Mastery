# SPDX-License-Identifier: CC-BY-NC-4.0
"""A SCENE BUILD MOVES NO LOOSE THING WHOSE SPOT IS STILL FREE (tools/floor_places.py).

  1. the list of places says what the committed scene holds;
  2. against the list on main (MM_FLOOR_BASE: another commit), every dealt thing that moved had to: its spot is taken by something
     new, or it lay in a heap with one that is. Prints how many moved and in which rooms (a scene PR quotes it);
  3. a trial on the real list: a table put on a heap moves that heap alone, whole, to clear floor, though the build dealt the
     whole room elsewhere; with nothing changed nothing moves.

  python tests/test_floor_places.py
"""
import collections
import os
import subprocess
import sys
import xml.etree.ElementTree as ET

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import floor_places as F  # noqa: E402

failed = 0


def check(ok, what):
    global failed
    if not ok:
        failed += 1
        print('FAIL:', what)


def scene_things():
    out = {}
    for _ev, o in ET.iterparse(os.path.join(ROOT, 'project', 'scenes', 'slice.bscene')):
        if o.tag != 'o':
            continue
        for c in o.findall('c'):
            if c.get('n') == 'MMItem':
                out.setdefault(c.get('item_id'), []).append((tuple(int(v) for v in o.get('pos').split()), tuple(int(v) for v in o.get('rot').split())))
                break
    return out


def at_commit(rev, path):
    r = subprocess.run(['git', 'show', f'{rev}:{path}'], cwd=ROOT, capture_output=True)
    return r.stdout.decode('utf-8') if r.returncode == 0 else None


places, rooms = F.load()
check(len(places) > 30000 and len(rooms) >= 30, f'{len(places)} places in {len(rooms)} rooms')
check(F.read_places(F.write_places(places)) == places and F.read_rooms(F.write_rooms(rooms)) == rooms, 'the files read back as written')

# ---- 1 ----
scene = scene_things()
wrong = [i for i, p in places.items() if (p.pos, p.rot) not in scene.get(i, [])]
check(not wrong, f'{len(wrong)} things lie elsewhere in the scene than in the list, {wrong[:5]}: build the scene (tools/author_slice.py), it writes both')
print(f'floor places: {len(places)} things ({sum(p.dealt for p in places.values())} dealt), as the scene has them')

# ---- 2 ----
base = os.environ.get('MM_FLOOR_BASE', 'origin/main')
texts = [at_commit(base, 'tools/scene/' + os.path.basename(f)) for f in (F.PLACES, F.ROOMS)]
if None in texts:
    print(f'floor places: no list at {base} to compare with')
else:
    old, was = F.read_places(texts[0]), F.read_rooms(texts[1])
    had_to = F.must_move(old, was, places, rooms)
    moved = [i for i, p in places.items() if p.dealt and i in old and old[i].dealt and (old[i].pos, old[i].rot) != (p.pos, p.rot)]
    afresh = {r for r in rooms if r in was and rooms[r]['deal'] != was[r]['deal']}
    free = [i for i in moved if i not in had_to and old[i].room == places[i].room and old[i].half == places[i].half and places[i].room not in afresh]
    check(not free, f'{len(free)} things moved whose spot is still free: ' + ', '.join(f'{i} ({places[i].room})' for i in sorted(free)[:8]))
    by = collections.Counter(places[i].room for i in moved)
    print(f'floor places: {len(moved)} moved since {base}' + (': ' + ', '.join(f'{r} {n}' + (' (dealt afresh)' if r in afresh else '') for r, n in sorted(by.items())) if by else ''))

# ---- 3 ----
room = 'vestibule'
ids = [i for i, p in places.items() if p.room == room]
mine = {i: places[i] for i in ids}
bodies = {i: F.Body(mine[i].pos, mine[i].rot, mine[i].half) for i in ids}
dealt = F.Near((i, bodies[i]) for i in ids if mine[i].dealt)
heap = max((F.heap_with(i, bodies, dealt) for i in sorted(ids)[::25] if mine[i].dealt), key=len)
elsewhere = {i: p._replace(pos=(p.pos[0] + 777, p.pos[1], p.pos[2] - 555)) if p.dealt else p for i, p in mine.items()}
quiet = lambda *_: None
_, same = F.keep(elsewhere, {room: rooms[room]}, quiet, (mine, {room: rooms[room]}))
check(same == mine, 'with nothing new in the room nothing moves, wherever the build dealt it')
seed = min(heap, key=lambda i: bodies[i].low)
x, z = bodies[seed].fp[0] * 100, bodies[seed].fp[1] * 100
table = (int(x) - 5, int(z) - 5, int(x) + 5, int(z) + 5)
now = dict(rooms[room], avoid=sorted(rooms[room]['avoid'] + [table]))
under = {i for i in ids if mine[i].dealt and F.meet(F.rect_fp(table), bodies[i].fp)}
with_it = set().union(*(F.heap_with(i, bodies, dealt) for i in under))
_, after = F.keep(elsewhere, {room: now}, quiet, (mine, {room: rooms[room]}))
went = {i for i in ids if after[i] != mine[i]}
check(went == with_it and len(went) > 1, f'a table on a heap moves that heap alone: {len(went)} moved, {len(with_it)} in it')
new = {i: F.Body(after[i].pos, after[i].rot, after[i].half) for i in ids}
check(not any(F.meet(F.rect_fp(table), new[i].fp) for i in went), 'none of it lies under the table')
rest = F.Near((i, new[i]) for i in ids if i not in went)
check(not any(rest.meeting(new[i]) for i in went), 'none of it lies on what stayed')
shifts = {(after[i].pos[0] - mine[i].pos[0], after[i].pos[2] - mine[i].pos[2]) for i in went}
print(f'floor places: a trial table in the {room}: {len(went)} of {len(ids)} moved, ' + ('the heap whole' if len(shifts) == 1 else 'laid out singly'))
check(F.must_move(mine, {room: rooms[room]}, after, {room: now}).keys() >= went, 'the test of what had to move agrees')
afresh = dict(rooms[room], deal=rooms[room]['deal'] + 1)
_, dealt_again = F.keep(elsewhere, {room: afresh}, quiet, (mine, {room: rooms[room]}))
check(dealt_again == elsewhere, 'a room dealt afresh on purpose takes the new deal')

print('FAILED' if failed else 'ok')
sys.exit(1 if failed else 0)
