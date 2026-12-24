#!/usr/bin/env python3
"""Import the writing stream's data into the game's data format.

The writing stream owns the book specs (writing/books/<room>/<id>.yaml, schema 2 — see
writing/books/SCHEMA.md), the fact registry (writing/facts.yaml) and the room index
(writing/rooms.md, "Room index" block). The game reads JSON in its own catalogue format
(docs/game-core.md, "Data files"). This turns one into the other, so there is one source of
truth (writing/) and no second schema:

  rooms.json            id, name, holds, strata, roles   (from the room index)
  facts.json            id, kind, hint, needed_in        (from facts.yaml)
  curses.json           one game curse per distinct effect (id + trigger + ends + params),
                        with the remedy hints from facts that serve "curse:<id>"
  books/<room>.json     the books: derived call number, divergence, yields ($lore = the lore
                        currency, named by the economy), curse/boon, Forbidden handling,
                        teaches, room/found_in, set index, text (chapters joined by page turns)

VOLUMES (the director's series ruling; writing/volumes.md, writing/works/volumes.json): in a VOLUME ROOM
(--volume-rooms, the Vestibule and the Reading Room first) a book cut into several volumes becomes
one game item per volume: its own id (<book>.v<n>) and title ("<book title>, <numeral>"), its book's
call number, its text the book's paragraphs [a, b] (writing's own count), the facts, clue, puzzles
and margin notes that land in it, its book's effects, arrival and season, and
  set       {id: the work, index: set index * 100 + part}: the shelf order within the work
  place_as  the book's id: every volume teaches (and asks) its book's one place fact
  book      the book's id: a condition or a rule naming the book means its primary volume
  primary   true on that volume (the one carrying the book's puzzles, else part 1)
A one-volume book stays as it was (its set index scaled the same way in a volume room).

Run by CMake at configure time when writing/books exists in the tree; or by hand against a
branch that has not been merged yet:

  python tools/import_writing.py --out build/generated/writing_data [--writing writing]
  python tools/import_writing.py --out <dir> --ref origin/claude/writing-lore-77e4dd

Needs PyYAML (the writing stream's validator does too). Writes only files that changed.
"""
import argparse
import hashlib
import json
import os
import re
import glob
import subprocess
import sys

try:
    import yaml
except ImportError:
    sys.stderr.write('import_writing: PyYAML is not installed (pip install pyyaml); writing data not imported\n')
    sys.exit(3)

# THE C LOADER when PyYAML has it (libyaml): the same safe loader, ~8x faster. At writing's re-cut (18k volumes,
# 2,000 book files) the pure-Python one spent ~13 s of the import, and CMake runs the import on every configure.
def yaml_load(text):
    return yaml.load(text, Loader=getattr(yaml, 'CSafeLoader', yaml.SafeLoader))


# The writing vocabulary -> the game's curse kinds (src/logic/curses.cpp accepts both spellings;
# the ids not built yet load as "unimplemented" and are carried).
HANDLING = {'hot': 'hot', 'immovable': 'heavy', 'recursive': 'recursive'}
SPEED = {'slow': 0.6, 'fast': 1.2}       # m/s
# effects the director has cut: dropped on import until writing's books lose them
CUT_EFFECTS = {'rewrites-card': 'design ruling 2026-11-27: never signed off', 'reveals-slot': 'design ruling 2026-11-27: boon cut',
               'lightens': 'design ruling 2026-11-27: boon cut', 'lights-room': 'design ruling 2026-11-27: boon cut',
               'extends-reach': 'design ruling 2026-11-27: boon cut'}


def credits_text(text, out, notes):
    """THE CREDITS (writing/credits.txt, plain text so no name sits in code or the YAML): blocks parted by a blank line --
    the roles ("Role: names" a line), the thanks (a heading ending ':', then each name with its note on the next line,
    indented), the closing line. Into the messages as credits.roles.N.role/.name, credits.thanks.heading,
    credits.thanks.people.N.name/.note and credits.closing (src/mm_hud.cpp lays the card out from them)."""
    blocks, cur = [], []
    for raw in text.replace('\r\n', '\n').split('\n'):
        if raw.lstrip().startswith('#'):
            continue
        if not raw.strip():
            if cur:
                blocks.append(cur)
            cur = []
            continue
        cur.append(raw.rstrip())
    if cur:
        blocks.append(cur)
    if len(blocks) < 2:
        notes.append(f'credits.txt: {len(blocks)} block(s); want the roles, (the thanks,) the closing line')
        return
    roles, closing = blocks[0], blocks[-1]
    for i, line in enumerate(roles):
        role, _, names = line.partition(':')
        if not names.strip():
            notes.append(f'credits.txt: role line without names: {line!r}')
        out[f'credits.roles.{i}.role'] = role.strip()
        out[f'credits.roles.{i}.name'] = names.strip()
    if len(blocks) >= 3:
        thanks = blocks[1]
        out['credits.thanks.heading'] = thanks[0].strip().rstrip(':').strip()
        k = -1
        for line in thanks[1:]:
            if line[:1] in (' ', '\t'):
                if k < 0:
                    notes.append(f'credits.txt: a note before any name: {line.strip()!r}')
                    continue
                key = f'credits.thanks.people.{k}.note'
                out[key] = (out.get(key, '') + ' ' + line.strip()).strip()
            else:
                k += 1
                out[f'credits.thanks.people.{k}.name'] = line.strip()
    out['credits.closing'] = ' '.join(l.strip() for l in closing)


class Source:
    """Files under writing/, from the working tree or from a git ref."""

    def __init__(self, root, writing, ref):
        self.root, self.writing, self.ref = root, writing, ref

    def list_books(self):
        if self.ref:
            out = subprocess.run(['git', '-C', self.root, 'ls-tree', '-r', '--name-only', self.ref, 'writing/books'],
                                 capture_output=True, text=True, check=True).stdout
            return sorted(p for p in out.split('\n') if re.match(r'^writing/books/[a-z0-9-]+/[^/]+\.yaml$', p))
        base = os.path.join(self.root, self.writing, 'books')
        found = []
        for room in sorted(os.listdir(base)) if os.path.isdir(base) else []:
            d = os.path.join(base, room)
            if not os.path.isdir(d):
                continue
            for f in sorted(os.listdir(d)):
                if f.endswith('.yaml'):
                    found.append(f'writing/books/{room}/{f}')
        return found

    def read(self, rel):
        if self.ref:
            return subprocess.run(['git', '-C', self.root, 'show', f'{self.ref}:{rel}'], capture_output=True,
                                  check=True).stdout.decode('utf-8')
        path = os.path.join(self.root, self.writing, rel[len('writing/'):]) if rel.startswith('writing/') else rel
        return open(path, encoding='utf-8').read()


def call_number(b):
    roman = ['0', 'I', 'II', 'III', 'IV'][b['stratum']]
    s = f"{roman} · {b['class']}.{int(b['division']):02d} · {b['mark']}"
    if b.get('form'):
        s += f" · {b['form']}"
    return s


def book_text(b):
    if b.get('text'):
        return b['text'].strip()
    parts = []
    for ch in b.get('chapters') or []:
        parts.append(f"# {ch.get('title', '')}\n\n{ch.get('text', '').strip()}")
    return '\n\n---\n\n'.join(parts)


def curse_id(e):
    params = e.get('params') or {}
    key = json.dumps([e['id'], e.get('trigger'), e.get('ends'), params], sort_keys=True)
    return f"w.{e['id']}.{hashlib.sha1(key.encode()).hexdigest()[:8]}"


def paragraphs(text):
    """Paragraphs as writing/books/SCHEMA.md counts them: blank-line blocks; a '---' page turn is not one."""
    return sum(1 for blk in re.split(r'\n\s*\n', (text or '').strip()) if blk.strip() and blk.strip() != '---')


def marginalia(b, notes):
    """The book's margin notes, each placed after an ABSOLUTE paragraph of the joined text (book_text)."""
    out = []
    chapters = b.get('chapters') or []
    for i, m in enumerate(b.get('marginalia') or []):
        after = int(m.get('after_paragraph', 0))
        if chapters:
            c = int(m.get('chapter', 1))
            before = sum(1 + paragraphs(ch.get('text', '')) for ch in chapters[:c - 1])
            after = before + 1 + after               # each chapter opens with its "# title" paragraph
        n = {'hand': m.get('hand', 'unknown'), 'after_paragraph': after, 'text': (m.get('text') or '').strip()}
        if m.get('clues'):
            n['clues'] = list(m['clues'])          # found when the note shows (flags "clue:C-nn")
        if m.get('appears_when'):
            n['appears_when'] = writing_condition(m['appears_when'], notes, f"{b['id']} marginalia {i + 1}")
        out.append(n)
    return out


def writing_condition(s, notes, where):
    """appears_when / arrives_when (writing/books/SCHEMA.md): atoms joined by ' & '."""
    leaves = []
    for atom in [a.strip() for a in str(s).split('&') if a.strip()]:
        kind, _, rest = atom.partition(':')
        if kind == 'room_restored':
            room, _, pct = rest.rpartition(':')
            leaves.append({'room': room, 'restored_at_least': int(pct)})
        elif kind == 'flag':
            leaves.append({'flag': rest})
        elif kind == 'season':
            leaves.append({'season': rest})
        elif kind == 'hour':
            leaves.append({'phase': rest})
        elif kind == 'ability':
            leaves.append({'knows': rest})
        elif kind == 'book_shelved':
            leaves.append({'shelved': rest})
        elif kind == 'library':                 # "library:60": the house as a whole at least 60 % restored
            leaves.append({'library': int(rest)})
        elif kind == 'clue':
            leaves.append({'flag': atom})       # the runtime sets "clue:C-nn" when the clue is found
            notes.append(f"{where}: {atom} waits on a flag of that name (no clue system yet)")
        else:
            notes.append(f"{where}: unknown condition atom {atom!r}, ignored")
    return leaves[0] if len(leaves) == 1 else {'all': leaves}


def writing_paragraphs(b):
    """The book's paragraphs exactly as writing's split_volumes.py counts them (its volumes' [a, b] index these)."""
    parts = [b.get('text') or '']
    for ch in b.get('chapters') or []:
        parts.append(f"# {ch.get('title', '')}\n\n{ch.get('text', '')}")
    text = '\n\n'.join(p for p in parts if p.strip())
    return [p.strip() for p in re.split(r'\n\s*\n', text.strip()) if p.strip() and p.strip() != '---']


# A PARAGRAPH'S SENTENCES: writing/tools/split_volumes.py's sentences(), the same rule (a volume begun or ended inside a paragraph)
_SENT_END = re.compile(r'[.!?\u2026]["\u201d\u2019\')*_]*\s+(?=["\u201c\u2018\'(*_]?[A-Z0-9])')


def sentences(par):
    out, start = [], 0
    for m in _SENT_END.finditer(par):
        if re.search(r'\b(?:Mr|Mrs|Ms|Dr|St|Sgt|Lt|Capt|Col|Gen|Prof|vs|etc|e\.g|i\.e|No)\.$', par[start:m.start() + 1]):
            continue                                   # (an abbreviation's stop ends no sentence)
        out.append(par[start:m.end()].rstrip())
        start = m.end()
    out.append(par[start:].strip())
    return [s for s in out if s]


def volume_paragraphs(pars, v):
    """A volume's paragraphs: [a, z], its first from sentence s and its last to sentence e (0: to the end) when it says so."""
    a, z = v['paragraphs']
    out = list(pars[a - 1:z]) if z >= a else []
    if out and v.get('sentences'):
        s, e = v['sentences']
        if len(out) == 1:
            ss = sentences(out[0])
            out[0] = ' '.join(ss[s - 1:e or len(ss)])
        else:
            out[0] = ' '.join(sentences(out[0])[s - 1:])
            if e:
                out[-1] = ' '.join(sentences(out[-1])[:e])
    return out


def cut_volumes(b, whole, vols, notes):
    """One item per volume of a book (writing/works/volumes.json), from the book's whole item."""
    pars = writing_paragraphs(b)
    notes_all = whole.get('marginalia') or []
    primary = next((v['part'] for v in vols if v.get('puzzles')), vols[0]['part'])
    mass = float(whole.get('weight') or 0.4)
    out = []
    for v in vols:
        a, z = v['paragraphs']
        item = {k: val for k, val in whole.items() if k not in ('text', 'teaches', 'marginalia', 'mystery', 'turned', 'secret', 'set')}
        item['id'] = v['id']
        item['title'] = v['title']
        item['text'] = '\n\n'.join(volume_paragraphs(pars, v))
        item['set'] = {'id': v['work'], 'index': int(v.get('index', 1)) * 100 + int(v['part'])}
        item['place_as'] = b['id']
        item['book'] = b['id']
        item['book_title'] = whole['title']
        if v['part'] == primary:
            item['primary'] = True
        item['weight'] = round(max(0.25, mass / max(1, int(v.get('parts', 1)))), 3)   # a small book; lighter spins out in the engine
        if whole.get('read_yield'):                   # reading the whole book pays what it did: shared across its volumes
            item['read_yield'] = {k: max(1, round(n / max(1, int(v.get('parts', 1))))) for k, n in whole['read_yield'].items()}
        if v.get('unwritten'):                        # not yet written (Reaction Mass): no text; the game shows shifting symbols
            item['unwritten'] = True
        if v.get('teaches'):
            item['teaches'] = list(v['teaches'])
        if v.get('clues'):
            item['mystery'] = v['clues'][0]
        if v.get('puzzles'):
            item['puzzles'] = list(v['puzzles'])
        ms = []
        for k in v.get('marginalia') or []:
            if 0 <= k < len(notes_all):
                n = dict(notes_all[k])
                n['after_paragraph'] = max(0, min(z - a + 1, int(n.get('after_paragraph', 0)) - (a - 1)))
                ms.append(n)
        if ms:
            item['marginalia'] = ms
        if v['part'] == 1:
            for k in ('turned', 'secret'):
                if k in whole:
                    item[k] = whole[k]
        out.append(item)
    return out


def write_if_changed(path, obj):
    text = json.dumps(obj, indent=1, ensure_ascii=False) + '\n'
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if not os.path.exists(path) or open(path, encoding='utf-8').read() != text:
        open(path, 'w', encoding='utf-8', newline='\n').write(text)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--writing', default='writing')
    ap.add_argument('--ref', default='')
    ap.add_argument('--root', default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap.add_argument('--volume-rooms', default='all',     # every room (art's review 2026-12-02: three were left off)
                    help='rooms whose books are imported as volumes (writing/works/volumes.json); "all" or ""')
    a = ap.parse_args()
    src = Source(a.root, a.writing, a.ref)
    notes = []
    volumes_by_book = {}
    try:
        for v in json.loads(src.read('writing/works/volumes.json')).get('volumes', []):
            volumes_by_book.setdefault(v['book'], []).append(v)
    except (OSError, ValueError, subprocess.CalledProcessError):
        notes.append('no writing/works/volumes.json: every book imports whole')
    volume_rooms = None if a.volume_rooms == 'all' else {r for r in a.volume_rooms.split(',') if r}

    # ---- rooms (the room index in rooms.md) ----
    rooms_md = src.read('writing/rooms.md')
    m = re.search(r'## Room index.*?```yaml\n(.*?)```', rooms_md, re.S)
    if not m:
        sys.stderr.write('import_writing: no "Room index" yaml block in writing/rooms.md\n')
        return 2
    rooms = []
    for r in sorted(yaml_load(m.group(1))['rooms'], key=lambda r: r.get('n', 0)):
        room = {'id': r['id'], 'name': r.get('name') or r['id'].replace('-', ' ').title(),
                'holds': r.get('holds', []), 'strata': r.get('strata', [0, 1, 2, 3])}
        if 4 in room['strata'] or r.get('forbidden'):
            room['roles'] = ['forbidden']
            room['strata'] = [4]
            room['holds'] = []
            room['unlock'] = False      # Forbidden rooms open late; the real condition comes with their puzzles
        # (no room is optional: the Lodestone Stack is always required, design ruling 2026-11-27, #14)
        if r.get('special_storage_for'):
            room['special_storage_for'] = list(r['special_storage_for'])   # keepers-order rule 2: their scrolls and tablets
        if r.get('roles'):
            room['roles'] = r['roles']
        if r.get('bonus'):
            room['bonus'] = True         # a room off the house's count: its own %, never the house's or the ending's
        if r.get('post_game'):
            room['unlock'] = {'ending': 'any'}   # the epilogue wing (GDD 6.1): it opens after any ending
        rooms.append(room)
    room_ids = {r['id'] for r in rooms}
    # rooms game core defines in its own data (the keeper's bedroom, project/data/rooms/bedroom.json): a fact may
    # be needed there too (the catalogue resolves needed_in once every file's rooms are loaded)
    for gp in sorted(glob.glob(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'project', 'data', 'rooms', '*.json'))):
        try:
            room_ids |= {r['id'] for r in json.load(open(gp, encoding='utf-8')).get('rooms', [])}
        except (ValueError, OSError):
            pass
    # the house's flag "three-stacks" (writing): Ash, Lead and Loop all restored
    stacks = {r.get('closed_stack'): r['id'] for r in yaml_load(m.group(1))['rooms'] if r.get('closed_stack')}
    house_puzzles = []
    if all(k in stacks for k in ('ash', 'lead', 'loop')):
        house_puzzles.append({'id': 'house.three-stacks', 'tier': 'silent',
                              'when': {'all': [{'room': stacks[k], 'restored_at_least': 100} for k in ('ash', 'lead', 'loop')]},
                              'effects': [{'flag': 'three-stacks'}]})

    # ---- the door graph (rooms.md "Door graph", GDD §4.1: rooms are distant, doors are portals) ----
    doors = []
    dm = re.search(r'### Door graph.*?```yaml\n(.*?)```', rooms_md, re.S)
    for d in ((yaml_load(dm.group(1)) or {}).get('doors', []) if dm else []):
        out = {'id': d['id'], 'kind': d.get('kind', 'portal'),
               'a': {'room': d['a']['room'], 'at': d['a'].get('at', '')},
               'b': {'room': d['b']['room'], 'at': d['b'].get('at', '')}}
        lock = str(d.get('lock') or 'none').strip()
        if lock and lock != 'none':
            out['lock'] = writing_condition(lock, notes, f"door {d['id']}")
        for end in ('a', 'b'):
            if out[end]['room'] not in room_ids:
                notes.append(f"door {d['id']}: room {out[end]['room']} is not in the room index")
        doors.append(out)

    # ---- facts ----
    facts_doc = yaml_load(src.read('writing/facts.yaml')) or {}
    facts, curse_hints = [], {}
    for f in facts_doc.get('facts', []):
        fact = {'id': f['id'], 'kind': f.get('kind', 'other'), 'hint': f.get('hint', '')}   # (the nudges retired: fccbeffc)
        if f.get('needed_in'):
            if f['needed_in'] not in room_ids:
                notes.append(f"fact {f['id']}: needed_in {f['needed_in']} is not in the room index")
            else:
                fact['needed_in'] = f['needed_in']
        facts.append(fact)
        serves = f.get('serves') or []
        for s in serves if isinstance(serves, list) else [serves]:
            if isinstance(s, str) and s.startswith('curse:'):
                curse_hints.setdefault(s[len('curse:'):], []).append(f['id'])

    # ---- books ----
    curses, by_room = {}, {}
    for rel in src.list_books():
        b = yaml_load(src.read(rel)) or {}
        if b.get('schema') != 2:
            notes.append(f"{rel}: schema {b.get('schema')} (expected 2), skipped")
            continue
        out = {'id': b['id'], 'title': b.get('title', b['id']), 'author': b.get('author', ''),
               'era': (b.get('date') or {}).get('display', ''), 'language': b.get('language', ''),
               'room': b.get('room', ''), 'text': book_text(b)}
        if b.get('found_in'):
            out['found_in'] = b['found_in']
        yr = b.get('shelf_year') or (b.get('date') or {}).get('year')
        if isinstance(yr, int) and b.get('room') == 'flett-shelves':
            out['shelf_year'] = yr                  # Flett's shelves run by year (the scene's year marks; rooms.md 30)
        is_book = b.get('kind', 'book') == 'book'
        if is_book:
            out['call'] = call_number(b)
            if b['stratum'] in (2, 3) and b.get('divergence'):
                out['divergence'] = b['divergence']['year']
        else:
            out['kind'] = 'document'
            out['name'] = out['title']
            out['home_slot'] = b.get('home_slot', '')
        y = b.get('yield') or {}
        if 'read' in y:
            out['read_yield'] = {'$lore': y['read']}
        if 'shelve' in y:
            out['shelve_yield'] = {'$lore': y['shelve']}
        mass = (b.get('physical') or {}).get('mass_kg')
        if mass:
            out['weight'] = round(float(mass), 3)
        if not b.get('drop_cap', is_book):         # a letter or a card opens without one unless it says otherwise
            out['drop_cap'] = False
        if b.get('show_title') is False:            # an engraving, a plate: its words alone, no heading (Reaction Mass's note)
            out['show_title'] = False
        if b.get('fixed') is True:                  # fixed in place: never taken, looked at close (Reaction Mass's note)
            out['fixed'] = True
        if (b.get('physical') or {}).get('condition') == 'torn':
            out['torn'] = True                     # a station (the bindery press) or Mend makes it whole
        if b.get('teaches'):
            out['teaches'] = b['teaches']
        if b.get('arrives_when'):
            out['arrives_when'] = writing_condition(b['arrives_when'], notes, b['id'])
        if b.get('marginalia'):
            out['marginalia'] = marginalia(b, notes)
        if b.get('musing'):
            out['musing'] = True
        if b.get('set'):
            out['set'] = {'index': b['set'].get('index', 0)}
            if b['set'].get('id'):
                out['set']['id'] = b['set']['id']           # which series: Novel fetches the next of it
        if b.get('turned'):                             # the object's state in a turned run (NG+ after a Turning)
            t = b['turned']
            out['turned'] = {k: (t[k].strip() if isinstance(t.get(k), str) else t.get(k)) for k in ('title', 'cover', 'text') if t.get(k)}
        if b.get('secret'):
            out['secret'] = True                            # a hidden thing Novel's nose points out
        if b.get('clues'):
            out['mystery'] = b['clues'][0]
        for e in b.get('effects') or []:
            if e['id'] in CUT_EFFECTS:
                notes.append(f"{b['id']}: effect {e['id']} is cut ({CUT_EFFECTS[e['id']]}); dropped")
                continue
            if e['id'] in HANDLING:
                out['forbidden'] = HANDLING[e['id']]
                ends = str(e.get('ends') or '')
                if ends.startswith('counter:'):
                    out['handled_by'] = ends[len('counter:'):]   # design ruling 2026-11-27: the spell (or thing) that handles it
                continue
            cid = curse_id(e)
            if cid not in curses:
                params = e.get('params') or {}
                c = {'id': cid, 'kind': e['id'], 'trigger': e.get('trigger', 'open'),
                     'remedy': e.get('ends', 'never'), 'text': e.get('note', '')}
                if e.get('kind') == 'boon':
                    c['boon'] = True
                if params.get('ability'):
                    c['ability'] = params['ability']          # "grants": the ability or spell it teaches
                if params.get('parts'):
                    c['parts'] = list(params['parts'])[:4]    # "grants": spell parts (verbs and matters)
                if 'speed' in params:
                    c['magnitude'] = SPEED.get(params['speed'], 0.8)
                if 'factor' in params:
                    c['magnitude'] = max(0.2, min(0.9, 1.8 / float(params['factor'])))
                elif e['id'] == 'heavy':
                    c['magnitude'] = 0.45
                if 'radius_m' in params:
                    c['radius'] = float(params['radius_m'])           # metres: the game scales
                elif e['id'] in ('flees', 'repels', 'attracts', 'scatters', 'whispers'):
                    c['radius'] = 2.0
                if e['id'] in ('flees', 'repels') and 'magnitude' not in c:
                    c['magnitude'] = 0.8
                if params.get('slot'):
                    c['slot'] = params['slot']                # "reveals-slot": the object it shows
                if params.get('count'):
                    c['count'] = int(params['count'])         # "auto-sort": how many neighbours it sets in order
                if curse_hints.get(e['id']):
                    c['hints'] = curse_hints[e['id']][:4]
                curses[cid] = c
            slot = 'boon' if e.get('kind') == 'boon' else 'curse'
            if slot in out:
                notes.append(f"{b['id']}: more than one {slot}; the game carries the first ({out[slot]}) today")
                continue
            out[slot] = cid
        vols = sorted(volumes_by_book.get(b['id'], []), key=lambda v: v['part'])
        in_volume_room = is_book and (volume_rooms is None or b.get('room') in volume_rooms)
        if in_volume_room and len(vols) > 1 and b.get('whole'):
            # writing's `whole: true` (a book a puzzle counts in one named place: Wen's five-slot shelf, the chart hooks)
            notes.append(f"{b['id']}: whole, but volumes.json cuts it in {len(vols)}: kept whole")
            vols = vols[:1]                               # one volume: its set index as any one-volume book's
        if in_volume_room and vols and 'set' not in out:
            out['set'] = {'index': 0, 'id': vols[0]['work']}
        if in_volume_room and len(vols) > 1:
            by_room.setdefault(b.get('room', 'unhomed'), []).extend(cut_volumes(b, out, vols, notes))
            continue
        if in_volume_room and vols:
            out['set']['index'] = int(vols[0].get('index', 1)) * 100 + 1
        by_room.setdefault(b.get('room', 'unhomed'), []).append(out)

    write_if_changed(os.path.join(a.out, 'rooms.json'), {'_doc': 'GENERATED by tools/import_writing.py from writing/rooms.md', 'rooms': rooms})
    if doors:
        write_if_changed(os.path.join(a.out, 'doors.json'), {'_doc': 'GENERATED from the door graph in writing/rooms.md (GDD 4.1: portal doors)',
                                                            'doors': doors})
    # THE NEXT STEPS (writing fccbeffc, facts.yaml `puzzles:`; the hints' form A): each puzzle's explicit steps, its
    # `found_by` (designer-facing) dropped
    steps = []
    fact_ids = {f['id'] for f in facts}
    for p in facts_doc.get('puzzles') or []:
        if not isinstance(p, dict) or not p.get('id'):
            continue
        rows = []
        for s in p.get('steps') or []:
            needs = [n for n in (s.get('needs') or []) if isinstance(n, str)]
            for n in needs:
                if n not in fact_ids:
                    notes.append(f"step of {p['id']}: needs {n}, no such fact")
            if len(needs) > 3:
                notes.append(f"step of {p['id']}: more than 3 needs, cut")
            if len(str(s.get('line', '')).encode('utf-8')) > 300:
                notes.append(f"step of {p['id']}: line over 300 bytes")
            books_ = [b for b in (s.get('books') or []) if isinstance(b, str)]
            if len(books_) > 6:
                notes.append(f"step of {p['id']}: more than 6 books, cut")
            rows.append({'line': str(s.get('line', '')), 'needs': needs[:3], 'books': books_[:6], 'done': str(s.get('done', ''))})
        if len(rows) > 6:
            notes.append(f"puzzle {p['id']}: more than 6 steps, cut")
        steps.append({'puzzle': p['id'], 'steps': rows[:6]})
    write_if_changed(os.path.join(a.out, 'facts.json'), {'_doc': 'GENERATED from writing/facts.yaml', 'facts': facts, 'steps': steps})
    if house_puzzles:
        write_if_changed(os.path.join(a.out, 'puzzles.json'), {'_doc': 'GENERATED: the house flags writing relies on (three-stacks)', 'puzzles': house_puzzles})
    write_if_changed(os.path.join(a.out, 'curses.json'), {'_doc': 'GENERATED from the effects in writing/books', 'curses': list(curses.values())})
    # LOOK TEXTS (writing/look-texts.yaml, design ruling 2026-11-27): the hover's name and the examine line (F), by puzzle and
    # item id; the catalogue skips an id the data does not have
    try:
        lk = yaml_load(src.read('writing/look-texts.yaml')) or {}
    except (OSError, subprocess.CalledProcessError):
        lk = {}
    looks = {k: {i: {f: str(e[f]) for f in ('name', 'examine', 'examine_done') if e and e.get(f)} for i, e in (lk.get(k) or {}).items()}
             for k in ('puzzles', 'items')}
    looks['messages'] = {k: str(v) for k, v in (lk.get('messages') or {}).items()}   # the game's own lines ({book}: its title)
    # THE PANELS' AND THE TEACHING'S LINES (writing bf0c4e04, onboarding.md gaps 1 and 15): panel-texts.yaml flattened
    # by its dotted path ("endings.tried", "run_info.musings"), teaching.yaml's prompts as "teach.<name>" (its second
    # line "teach.<name>.2"); {key:<Action>} filled here from project.json's bindings (the first key, named as the HUD
    # names keys: LMB, E, Shift), since the build has no rebinding
    try:
        pj = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'project', 'project.json')
        acts = {x['name']: x.get('keys') or [] for x in json.load(open(pj, encoding='utf-8')).get('actions', [])}
    except (OSError, subprocess.CalledProcessError, ValueError):
        acts = {}
    def key_name(k):
        named = {'MouseLeft': 'LMB', 'MouseRight': 'RMB', 'MouseMiddle': 'MMB', 'ShiftLeft': 'Shift', 'ShiftRight': 'Shift',
                 'ControlLeft': 'Ctrl', 'ControlRight': 'Ctrl', 'AltLeft': 'Alt', 'Space': 'Space', 'Escape': 'Esc',
                 'Enter': 'Enter', 'Tab': 'Tab', 'Backquote': '`', 'BracketLeft': '[', 'BracketRight': ']',
                 'Wheel': 'the wheel', 'ArrowLeft': 'Left', 'ArrowRight': 'Right', 'ArrowUp': 'Up', 'ArrowDown': 'Down',
                 'Minus': '-', 'Equal': '=', 'Slash': '/', 'Backslash': '\\', 'Comma': ',', 'Period': '.'}
        if k in named:
            return named[k]
        for pre in ('Key', 'Digit', 'Numpad'):
            if k.startswith(pre):
                return k[len(pre):]
        return k
    def fill_keys(s):
        def one(m):
            ks = acts.get(m.group(1))
            if not ks:
                notes.append(f'panel text: no action {m.group(1)}')
                return '[?]'
            return '[' + key_name(ks[0]) + ']'
        return re.sub(r'\{key:([A-Za-z0-9_]+)\}', one, s)
    def flat(x, path, out):
        if isinstance(x, dict):
            for k, v in x.items():
                flat(v, path + [str(k)], out)
        elif isinstance(x, list):                    # a list's rows by index: the Controls' rows; credits' roles and thanks by field
            for i, v in enumerate(x):
                if isinstance(v, dict) and 'keys' in v:
                    out['.'.join(path + [str(i)])] = fill_keys(str(v['keys'])) + '   ' + str(v.get('label', ''))
                else:
                    flat(v, path + [str(i)], out)
        elif isinstance(x, str) and path and path[0] != 'schema':
            out['.'.join(path)] = fill_keys(x)
    for rel, pre in (('writing/panel-texts.yaml', ''), ('writing/teaching.yaml', None)):
        try:
            doc = yaml_load(src.read(rel)) or {}
        except (OSError, subprocess.CalledProcessError):
            continue
        if pre is None:
            for name, lines in (doc.get('prompts') or {}).items():
                for i, line in enumerate(lines if isinstance(lines, list) else [lines]):
                    looks['messages'][f'teach.{name}' + (f'.{i + 1}' if i else '')] = fill_keys(str(line))
        else:
            flat(doc, [], looks['messages'])
            try:
                credits_text(src.read('writing/credits.txt'), looks['messages'], notes)
            except (OSError, subprocess.CalledProcessError):
                notes.append('panel text: no writing/credits.txt (the Credits card shows its title alone)')
            # THE STAGED CARDS (writing's endings check G12-G14): each `card:` is a scene object's name; it reads its
            # `text` in full when looked at, under a name by its hand (never the authoring shorthand in the object's name)
            HAND_NAMES = {'flett': 'A card in pencil', 'green': 'A card in green ink'}
            def cards(x, path):
                if isinstance(x, dict):
                    if 'card' in x and (x.get('text') or x.get('examine')):
                        # (a card writing has not named: game core's object is "<ending>.<beat>": turn-together.beat)
                        key = str(x['card'] or '.'.join(path[-2:]))
                        looks['cards'][key] = {
                            'name': str(x.get('name') or HAND_NAMES.get(str(x.get('hand', '')), 'A card')),
                            'examine': str(x.get('text') or x.get('examine'))}
                    for k, v in x.items():
                        cards(v, path + [str(k)])
            looks['cards'] = {}
            cards(doc.get('endings') or {}, [])
    # THE COMMONPLACE BOOK'S ROOM SECTIONS (writing/journal.yaml, c0ef92e4; design ruling 2026-11-28): a room's details as
    # "jy.d.<room>.<n>", the knowledge as read as "jy.r.<fact>" (the easy/normal lines are the facts' nudges, which
    # facts.yaml already gives the catalogue)
    try:
        jy = yaml_load(src.read('writing/journal.yaml')) or {}
    except (OSError, subprocess.CalledProcessError):
        jy = {}
    for rid, room in (jy.get('rooms') or {}).items():
        for i, line in enumerate((room or {}).get('details') or []):
            looks['messages'][f'jy.d.{rid}.{i}'] = fill_keys(str(line))
        for ent in (room or {}).get('entries') or []:
            if isinstance(ent, dict) and ent.get('fact') and ent.get('read'):
                looks['messages'][f'jy.r.{ent["fact"]}'] = fill_keys(str(ent['read']))
    if len(looks['messages']) > 1024:
        notes.append(f'messages: {len(looks["messages"])} over the catalogue\'s 1024')
    for k, v in looks['messages'].items():
        if len(k) >= 64 or len(v.encode('utf-8')) >= 480:
            notes.append(f'message {k}: key or text too long, cut')
    # THE ROOMS' PROPS (writing 74a4c462): by a layout piece's mesh, a room's own look over the house's
    def _look(e):
        return {f: str(e[f]) for f in ('name', 'examine') if e and e.get(f)}
    looks['props'] = {m: _look(e) for m, e in (lk.get('props') or {}).items()}
    looks['props_by_room'] = {r: {m: _look(e) for m, e in (ms or {}).items()} for r, ms in (lk.get('props_by_room') or {}).items()}
    # a thing by its object's own name (look-texts `objects`: Reaction Mass's portraits): read as the staged cards are
    looks.setdefault('cards', {}).update({str(k): _look(e) for k, e in (lk.get('objects') or {}).items()})
    if any(looks.values()):
        for k in ('puzzles', 'items'):
            for i, e in looks[k].items():
                if len(e.get('name', '')) >= 48 or any(len(e.get(f, '').encode('utf-8')) >= 200 for f in ('examine', 'examine_done')):
                    notes.append(f'look {k}.{i}: name or examine too long, cut')
        write_if_changed(os.path.join(a.out, 'looks.json'), {'_doc': 'GENERATED from writing/look-texts.yaml', 'looks': looks})
    for room, books in by_room.items():
        docs = [x for x in books if x.get('kind') == 'document']
        real = [x for x in books if x.get('kind') != 'document']
        doc = {'_doc': f'GENERATED from writing/books/{room}/', 'books': real}
        if docs:
            doc['items'] = docs
        write_if_changed(os.path.join(a.out, 'books', f'{room}.json'), doc)
    n = sum(len(v) for v in by_room.values())
    print(f'import_writing: {len(rooms)} rooms, {len(facts)} facts, {n} books in {len(by_room)} rooms, {len(curses)} effects')
    for line in notes:
        print('  note:', line)
    return 0


if __name__ == '__main__':
    sys.exit(main())
