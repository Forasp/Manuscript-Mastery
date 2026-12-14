"""Fill facts.yaml `puzzles:` steps' `books:` lists: the books that teach each step's
`needs` (their `teaches`, less the fact's `not_from`). Run from the repo root:
python writing/tools/puzzle_books.py --write   (without --write it only counts).

VOLUMES (hint audit 2026-11-30): in the game a book cut into volumes is one item per volume,
and a bare book id means its primary volume (src/logic/catalog.cpp find_item), which often
is not the volume that holds the fact. So for a book in one of the importer's volume rooms
(tools/import_writing.py --volume-rooms) the list names the volumes that teach the need
(writing/works/volumes.json `teaches`). The game reads at most 6 books a step, so the needs
take turns: every need gets its first teaching volume before any gets a second."""
import json, yaml, collections, re, sys
from pathlib import Path
T = collections.defaultdict(list)
for p in sorted(Path('writing/books').glob('*/*.yaml')):
    if p.parent.name == 'briefs':
        continue
    try:
        d = yaml.safe_load(p.read_text(encoding='utf-8'))
    except Exception:
        continue
    if not isinstance(d, dict) or 'id' not in d:
        continue
    for t in d.get('teaches') or []:
        T[t].append(d['id'])
src = Path('writing/facts.yaml').read_text(encoding='utf-8')
F = yaml.safe_load(src)
nf = {f['id']: set(f.get('not_from') or []) for f in F['facts']}
c = collections.Counter()
lists = []
# the importer's volume rooms (its --volume-rooms default), else every room
m = re.search(r"'--volume-rooms', default='([^']*)'", Path('tools/import_writing.py').read_text(encoding='utf-8'))     if Path('tools/import_writing.py').exists() else None
VR = set(m.group(1).split(',')) if m else None
V = collections.defaultdict(list)           # book -> [(part, volume id, teaches)], books cut into 2+ volumes
for v in json.loads(Path('writing/works/volumes.json').read_text(encoding='utf-8'))['volumes']:
    if v.get('parts', 1) > 1 and (VR is None or v.get('room') in VR):
        V[v['book']].append((v['part'], v['id'], set(v.get('teaches') or [])))


def teachers(n):
    """The items the game will have that teach need n: a volume where the book is cut, else the book."""
    out = []
    for b in sorted(x for x in T[n] if x not in nf[n]):
        if b in V:
            ids = [vid for _, vid, t in sorted(V[b]) if n in t]
            if not ids:
                print('NO VOLUME', b, n)
            out += ids
        else:
            out.append(b)
    return out


for pz in F['puzzles']:
    for s in pz['steps']:
        per = [teachers(n) for n in s['needs']]
        b = []
        for k in range(max((len(x) for x in per), default=0)):
            for x in per:
                if k < len(x) and x[k] not in b:
                    b.append(x[k])
        if len(b) > 6:
            print('OVER 6, cut', pz['id'], b[6:])
            b = b[:6]
        c[len(b)] += 1
        if not b and s['needs']:
            print('NO BOOK', pz['id'], s['needs'])
        lists.append(b)
print(sorted(c.items()))
if '--write' in sys.argv:
    head, sep, tail = src.partition('\npuzzles:\n')
    out = []
    it = iter(lists)
    for line in tail.split('\n'):
        if re.match(r'^\s+books: \[', line):
            continue                      # regenerated below
        out.append(line)
        m = re.match(r'^(\s+)needs: \[', line)
        if m:
            b = next(it)
            if b:
                out.append(f"{m.group(1)}books: [{', '.join(b)}]")
    assert next(it, None) is None
    Path('writing/facts.yaml').write_text(head + sep + '\n'.join(out), encoding='utf-8', newline='\n')
    print('written')
