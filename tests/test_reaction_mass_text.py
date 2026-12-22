#!/usr/bin/env python3
"""REACTION MASS'S TEXT, WHOLE AND IN ORDER (the author on v0.1.23: volumes cut mid-sentence, text lost between them, a volume
of three lines). For every written chapter of writing/books/reaction-mass/:
  1. its volumes (writing/works/volumes.json), in shelf order, hold every word of its book files, in order, and nothing else;
  2. each volume ends at a sentence's end (a cut may fall inside a paragraph, at a sentence's end: the author, 2026-12-21);
  3. no written volume is shorter than MIN_WORDS (the volume size the author chose; 0 checks nothing);
  4. every volume, written or not, is numbered by its chapter, straight through its files: "Reaction Mass: Baldr, II.7";
  5. RENAMED, SAME IDS (the author, 2026-12-21: "Let's go with the Inquiring Mind"): Mímir III reads "The Inquiring Mind" wherever
     a player sees it (its book's title, its case's note, which names the case and makes its plaque), and its ids are the ones old
     saves hold -- the book, its file and every volume keep "inquisiting".

    python tests/test_reaction_mass_text.py [--min-words N]      exit 1 on any fault, each named"""
import json
import os
import re
import sys

import yaml

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from import_writing import volume_paragraphs  # noqa: E402  (the game's own cut: what a volume holds)
BOOKS = os.path.join(ROOT, 'writing', 'books', 'reaction-mass')
VOLS = os.path.join(ROOT, 'writing', 'works', 'volumes.json')
MIN_WORDS = 0
ENDS = ('.', '!', '?', '…', '"', '”', '’', "'", ')', '*', '—')


def paragraphs(text):
    """As split_volumes cuts a book: paragraphs on blank lines."""
    return [p.strip() for p in re.split(r'\n\s*\n', text or '') if p.strip()]


def words(text):
    return re.sub(r'[*_]', '', text).split()


def main():
    min_words = int(sys.argv[sys.argv.index('--min-words') + 1]) if '--min-words' in sys.argv else MIN_WORDS
    books = {}
    for f in sorted(os.listdir(BOOKS)):
        if f.startswith('reaction-mass-') and f.endswith('.yaml'):
            b = yaml.safe_load(open(os.path.join(BOOKS, f), encoding='utf-8'))
            books[b['id']] = b
    vols = [v for v in json.load(open(VOLS, encoding='utf-8'))['volumes'] if v['book'] in books]
    faults, chapters = [], {}
    for v in vols:
        m = re.match(r'reaction-mass-(\d)-(\d\d)-', v['book'])
        chapters.setdefault((int(m.group(1)), int(m.group(2))), []).append(v)
    for ch, vs in sorted(chapters.items()):
        vs.sort(key=lambda v: (int(v.get('index', 0)), int(v.get('part', 0))))
        part, numeral = ('Baldr', 'Skadi', 'Loki', 'Mímir', 'Fallen')[ch[0] - 1], ('I', 'II', 'III', 'IV', 'V')[ch[1] - 1]
        for k, v in enumerate(vs, 1):
            want = f'{numeral}.{k}'
            if v.get('numeral') != want or v['title'] != f'Reaction Mass: {part}, {want}':
                faults.append(f'{v["id"]}: reads "{v["title"]}" ({v.get("numeral")}), not "Reaction Mass: {part}, {want}"')
        written = [v for v in vs if not v.get('unwritten')]
        if not written:
            continue
        source, shelved = [], []
        for bid in sorted({v['book'] for v in written}, key=lambda b: int((books[b].get('set') or {}).get('index', 0))):
            source += words('\n\n'.join(paragraphs(books[bid].get('text', ''))))
        for v in written:
            pars = paragraphs(books[v['book']].get('text', ''))
            a, z = v['paragraphs']
            if not (1 <= a <= z <= len(pars)):
                faults.append(f'{v["id"]}: paragraphs {a}-{z} of {len(pars)}')
                continue
            text = '\n\n'.join(volume_paragraphs(pars, v))
            n = len(words(text))
            shelved += words(text)
            if not text.rstrip().endswith(ENDS):
                faults.append(f'{v["id"]}: ends mid-sentence: "...{text.rstrip()[-60:]}"')
            if n < min_words:
                faults.append(f'{v["id"]}: {n} words, under {min_words}')
        if shelved != source:
            k = next((i for i, (x, y) in enumerate(zip(shelved, source)) if x != y), min(len(shelved), len(source)))
            faults.append(f'chapter {ch}: the volumes hold {len(shelved)} words, the book files {len(source)}; they part at word {k}: '
                          f'{" ".join(shelved[k:k + 8])!r} against {" ".join(source[k:k + 8])!r}')
        print(f'chapter {ch[0]}.{ch[1]}: {len(written)} written volumes, {len(source)} words, the shortest '
              f'{min(len(words(chr(10).join(volume_paragraphs(paragraphs(books[v["book"]].get("text", "")), v)))) for v in written)}')
    old = 'reaction-mass-4-03-the-inquisiting-mind'
    if old not in books or not os.path.exists(os.path.join(BOOKS, old + '.yaml')):
        faults.append(f'Mímir III: its book is no longer {old} (old saves hold that id)')
    else:
        mine = [v for v in vols if v['book'] == old]
        if not mine or any(not v['id'].startswith(old + '.v') for v in mine):
            faults.append(f'Mímir III: {len(mine)} volumes, ids not all {old}.v<n> (old saves hold those)')
        if 'Inquiring Mind' not in books[old].get('title', '') or 'Inquisiting' in books[old].get('title', ''):
            faults.append(f'Mímir III: its title reads "{books[old].get("title")}", not "The Inquiring Mind"')
    lay = open(os.path.join(ROOT, 'art', 'layouts', 'reaction-mass.json'), encoding='utf-8').read()
    if 'Inquisiting' in lay or 'chapter case: Mímir 3: The Inquiring Mind (' not in lay:
        faults.append('Mímir III: its case is not named "The Inquiring Mind" (art/layouts/reaction-mass.json: its plaque, its name)')
    for f in faults:
        print('FAIL', f)
    print(f'reaction mass text: {len(faults)} fault(s)')
    return 1 if faults else 0


if __name__ == '__main__':
    sys.exit(main())
