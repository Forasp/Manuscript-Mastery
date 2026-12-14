#!/usr/bin/env python3
"""Generated cover art for books: prompts from the book YAML, and ingest.

ElevenLabs is driven through its MCP tools (an agent runs the generations);
this script is the deterministic half on either side of that:

    cover_art.py prompts writing/books/**/*.yaml   -> art/books/cover_art/manifest.json
    cover_art.py ingest <id> <url> <credits> [--model M] [--flow F] [--generation G]
                                                   -> art/textures/cover_art/<id>.jpg + ledger

The model paints the FRONT BOARD of the book, flat and straight-on, in the
house painterly style, from `physical.cover`, `binding`, `colour`,
`condition` and the date. It paints NO lettering: quoted text in the cover
description (runs of capitals, e.g. THE GLASS ORCHARD) is cut from the
prompt and recorded as an overlay, with where it sits and what it is made
of, so book_covers.py sets it in the shipped OFL fonts. That keeps
spelling exact, and a misspelt generation never has to be re-run.

Credits: every ingest appends to art/books/cover_art/ledger.json, which is
summarised into docs/art-pipeline.md (`ledger` command).
"""
import argparse
import datetime
import glob
import json
import os
import re
import sys
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
REPO = os.path.dirname(ART)
MANIFEST = os.path.join(ART, 'books', 'cover_art', 'manifest.json')
LEDGER = os.path.join(ART, 'books', 'cover_art', 'ledger.json')
OUTDIR = os.path.join(ART, 'textures', 'cover_art')
sys.path.insert(0, HERE)
import book_covers as bc  # noqa: E402

MODEL = 'gpt-image-2.5-sunburst'
PARAMS = {'aspect_ratio': '2:3', 'resolution': '1K', 'quality': 'medium'}

STYLE = ("The front cover of a single old book, seen perfectly flat and straight-on, as if scanned: "
         "the cover board fills the entire frame edge to edge, with no background, no table, no hands, "
         "no spine, no page edges and no perspective. Hand-painted painterly texture for a stylized 3D "
         "game: visible confident brush strokes, simplified shapes, soft painted-in shading in recesses, "
         "even diffuse light, no cast shadows, no glare.")
NO_TEXT = ("There are no legible letters, words or numbers anywhere on it: every title, label or "
           "inscription is painted as an empty, plain area (a blank paper label, a blank gilt panel or bare "
           "leather), because the lettering is added afterwards. Script in other writing systems may appear "
           "only as soft, illegible painterly marks.")
STYLE_CASE = ("The front face of a storage case that holds an old manuscript, seen perfectly flat and "
              "straight-on, as if scanned: the face fills the entire frame edge to edge (a round case is shown "
              "as its curved side unrolled flat), with no background, no table, no hands and no perspective. "
              "Hand-painted painterly texture for a stylized 3D game: visible confident brush strokes, "
              "simplified shapes, soft painted-in shading in recesses, even diffuse light, no cast shadows, "
              "no glare.")
CJK = re.compile(r"[　-ヿ㐀-䶿一-鿿가-힯]+(?:[ 　]+[　-ヿ㐀-䶿一-鿿가-힯]+)*")
ERA_CUES = {
    'mythic': 'It belongs to no known century: archaic, hand-made, faintly strange.',
    'ancient': 'Ancient craft: hand-worked materials, simple tools.',
    'medieval': 'Medieval binding craft.',
    'renaissance': 'Sixteenth- to seventeenth-century binding craft.',
    'georgian': 'Eighteenth-century binding craft.',
    'victorian': 'Nineteenth-century publisher\'s binding.',
    'modern': 'Twentieth-century binding.',
}
_UP = "A-Z0-9ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏÑÒÓÔÕÖØÙÚÛÜÝÞ"
_TOK = "[" + _UP + "][" + _UP + "’'&.\\-]*(?![a-zß-ÿ])"   # an all-caps word or initials (not the "L" of "Low")
CAPS = re.compile(_TOK + "(?:,? +(?:[—–·] +)?" + _TOK + ")*")
WHERE = [(r'\b(top|upper|head|above)\b', 0.18), (r'\b(centre|center|middle)\b', 0.45),
         (r'\b(low|lower|bottom|foot|below)\b', 0.80)]
INK = [(r'\bcopper\b', '#B87333', 0.35, 1.0), (r'\b(gilt|gold|golden)\b', '#CBA040', 0.3, 1.0),
       (r'\bsilver\b', '#C8C8C0', 0.3, 1.0), (r'\b(label|paper|card|ink|hand-lettered|lettered)\b', '#2A221C', 0.85, 0.0),
       (r'\bblind\b', None, 0.7, 0.0), (r'\b(white|pale)\b', '#E6DCC4', 0.7, 0.0)]


def overlays(cover):
    """Lettering quoted in the cover text: [{text, y, ink, rough, metal, label}]."""
    out = []
    for m in CJK.finditer(cover):
        out.append({'text': m.group(0), 'y': 0.18, 'on': 'front', 'ink': '#1B1714', 'rough': 0.85,
                    'metal': 0.0, 'label': True, 'script': 'cjk'})
    for m in CAPS.finditer(cover):
        text = re.sub(r'(?<=\.)\s+[A-ZÀ-Þ]$', '', m.group(0))     # "E.T. A narrow…": next sentence's "A"
        text = text.strip(' ,:')
        if re.search(r'\b[A-ZÀ-Þ]{2,}\.$', text):                  # a sentence-ending full stop, not initials
            text = text[:-1]
        if len(re.sub(r'[^A-Z]', '', text)) < 3:
            continue
        # read the words just before the lettering, within its own sentence
        before = cover[max(0, m.start() - 140):m.start()]
        before = re.split(r'(?<=[a-z\)])\. ', before)[-1].lower()

        def nearest(table):
            best, at = None, -1
            for row in table:
                for mm in re.finditer(row[0], before):
                    if mm.start() > at:
                        best, at = row, mm.start()
            return best
        w = nearest(WHERE)
        y = w[1] if w else 0.20
        ink = nearest(INK) or (None, '#CBA040', 0.3, 1.0)
        on = 'spine' if re.search(r'\bspine\b', before) else 'front'
        out.append({'text': text, 'y': y, 'on': on, 'ink': ink[1], 'rough': ink[2], 'metal': ink[3],
                    'label': bool(re.search(r'\blabel\b', before))})
    return out


STRATUM_CUES = {
    1: 'It comes from a history in which the myths were literally true.',
    3: 'It comes from a possible future where craft and strange new technology mix.',
    4: 'It comes from a dark, twisted timeline: subtly wrong and unsettling.',
}


OVERRIDES = os.path.join(ART, 'books', 'cover_art', 'overrides.json')


def override(book_id):
    if not os.path.exists(OVERRIDES):
        return {}
    return json.load(open(OVERRIDES, encoding='utf-8')).get(book_id, {})


def _blank(m):
    """A run of capitals becomes '(left blank)'. The run can swallow the next
    sentence's opening 'A' / 'I' ('SELVAR. A brown ring', 'NUMERAL II. A
    knot'), which is given back so the prompt keeps its full stop."""
    t = m.group(0)
    tail = re.search(r'\.( +[AI])$', t)
    if tail:
        t = t[:tail.start() + 1]
    if len(re.sub(r'[^A-Z]', '', t)) < 3:
        return m.group(0)
    return '(left blank)' + ('.' if t.endswith('.') else '') + (tail.group(1) if tail else '')


def prompt_for(book):
    phys = book.get('physical') or {}
    date = book.get('date') or {}
    cover = str(phys.get('cover', '')).strip()
    for old, new in override(book['id']).get('replace', []):
        cover = cover.replace(old, new)
    cover = CJK.sub('(left blank)', cover)
    cut = CAPS.sub(_blank, cover)
    era = bc.era_of(date.get('year'))
    stratum = int(book.get('stratum', 0) or 0)
    cue = STRATUM_CUES.get(stratum) or (ERA_CUES.get(era, '') if date.get('year') is not None else '')
    parts = [STYLE_CASE if book.get('form') == 'c' else STYLE,
             f"Binding: {phys.get('binding', 'leather')}.",
             f"The cover: {cut}",
             f"Main colour: {phys.get('colour')}." if phys.get('colour') else '',
             f"Condition: {phys.get('condition', 'sound')}.",
             f"Made: {date.get('display')}." if date.get('display') else '',
             cue,
             NO_TEXT]
    return ' '.join(p for p in parts if p)


def cmd_prompts(a):
    books = []
    for pat in a.yaml:
        for p in sorted(glob.glob(pat, recursive=True)):
            b = bc.load_book(p)
            if b.get('kind', 'book') != 'book':
                continue
            books.append(b)
    man = json.load(open(MANIFEST, encoding='utf-8')) if os.path.exists(MANIFEST) else {}
    for b in books:
        e = man.get(b['id'], {})
        cover = str((b.get('physical') or {}).get('cover', ''))
        for old, new in override(b['id']).get('replace', []):     # text an override replaced is
            cover = cover.replace(old, new)                       # set by its own overlays instead
        ov = override(b['id'])
        p = prompt_for(b)
        if e.get('generation'):                 # keep the prompt as sent; flag a book that changed since
            e.pop('stale', None) if p == e.get('prompt') else e.update(stale=p)
        else:
            e.update(prompt=p, model=MODEL, params=PARAMS)
        auto = overlays(cover)
        for k, o in enumerate(auto):            # pin: {"<text>" or "<text>#n": {y, at, w, h, scale, ...}}
            fix = ov.get('pin', {}).get(f"{o['text']}#{k}") or ov.get('pin', {}).get(o['text'])
            if fix:
                o.update(fix)
        e.update(overlays=auto + ov.get('overlays', []), room=b.get('room'), hero=bool(bc.hero_size(b)))
        if ov.get('erase'):
            e['erase'] = ov['erase']
        if ov.get('art'):                       # shares another painting: never generated on its own
            e['art'] = ov['art']
        man[b['id']] = e
    os.makedirs(os.path.dirname(MANIFEST), exist_ok=True)
    json.dump(man, open(MANIFEST, 'w', encoding='utf-8', newline='\n'), indent=2, ensure_ascii=False)
    todo =[k for k, v in man.items() if not v.get('generation') and not v.get('art')]
    print(f'{len(man)} books in manifest, {len(todo)} without cover art')


def cmd_ingest(a):
    os.makedirs(OUTDIR, exist_ok=True)
    out = os.path.join(OUTDIR, a.id + '.jpg')
    if os.path.exists(a.url):                   # a file downloaded from Tripo Studio (art-pipeline.md section 1)
        data = open(a.url, 'rb').read()
    else:
        data = urllib.request.urlopen(a.url, timeout=120).read()
    import io
    from PIL import Image                       # sources kept as q93 JPEG: ~0.4 MB, not 3-7 MB of PNG
    Image.open(io.BytesIO(data)).convert('RGB').save(out, quality=93, optimize=True)
    man = json.load(open(MANIFEST, encoding='utf-8'))
    man[a.id].update(generation=a.generation, flow=a.flow, credits=a.credits, file=os.path.relpath(out, REPO))
    json.dump(man, open(MANIFEST, 'w', encoding='utf-8', newline='\n'), indent=2, ensure_ascii=False)
    led =json.load(open(LEDGER, encoding='utf-8')) if os.path.exists(LEDGER) else []
    led.append({'date': datetime.date.today().isoformat(), 'what': f'cover art: {a.id}', 'model': a.model,
                'credits': a.credits, 'flow': a.flow, 'generation': a.generation})
    json.dump(led, open(LEDGER, 'w', encoding='utf-8', newline='\n'), indent=2)
    print('ingested', a.id, len(data) // 1024, 'KB')


def cmd_ledger(a):
    led = json.load(open(LEDGER, encoding='utf-8')) if os.path.exists(LEDGER) else []
    by = {}
    for e in led:
        k = (e['date'][:7], e['what'].split(':')[0])
        by[k] = by.get(k, [0, 0])
        by[k][0] += 1
        by[k][1] += e['credits']
    for (month, what), (n, cr) in sorted(by.items()):
        print(f'{month}  {what:28s} {n:4d} generations  {cr:8.0f} credits')
    print('total', sum(e['credits'] for e in led))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('prompts'); p.add_argument('yaml', nargs='+')
    i = sub.add_parser('ingest')
    i.add_argument('id'); i.add_argument('url', help='a content URL, or a downloaded file'); i.add_argument('credits', type=float)
    i.add_argument('--model', default=MODEL); i.add_argument('--flow'); i.add_argument('--generation')
    sub.add_parser('ledger')
    a = ap.parse_args()
    {'prompts': cmd_prompts, 'ingest': cmd_ingest, 'ledger': cmd_ledger}[a.cmd](a)


if __name__ == '__main__':
    main()
