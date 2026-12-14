"""Bring writing's binding strings in line with the volumes that exist (writing/works/volumes.json), after a
lengthening or a re-cut: the numbering ranges and the counts that name the old volumes.

    python art/tools/refresh_binding_ranges.py [--apply] [--writing DIR]

What it rewrites, in each book's `physical.binding` and each work's `binding_note`:
- a numbering range: "(1.1 to 1.4)", "(I to IV)", "Quire 1 to Quire 4", "numbered 1 to 12". The first must be the
  book's (or work's) first volume numeral; the range becomes first to last as volumes.json numbers them;
- a container count near the start: "five small octavo copy-books", "four paper wrappers", "twelve folded
  letters". A number that is the size of the book's set ("the first of three slim books", where the work has three
  books) is the set, not the volumes, and is left.
Counts of what is inside one volume ("twelve leaves", "six sheets") are left alone.

The text is replaced byte for byte in place (only the binding string's own line changes). A string written as a
folded or multi-line YAML scalar is reported and left. Without --apply, it lists what would change.
"""
import argparse
import collections
import glob
import json
import os
import re

import yaml

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
WORDS = ['zero', 'one', 'two', 'three', 'four', 'five', 'six', 'seven', 'eight', 'nine', 'ten', 'eleven', 'twelve',
         'thirteen', 'fourteen', 'fifteen', 'sixteen', 'seventeen', 'eighteen', 'nineteen', 'twenty']
TENS = {20: 'twenty', 30: 'thirty', 40: 'forty', 50: 'fifty', 60: 'sixty', 70: 'seventy', 80: 'eighty', 90: 'ninety'}
CONTAINERS = ('volumes', 'books', 'copy-books', 'copybooks', 'notebooks', 'wrappers', 'fascicles', 'quires', 'booklets',
              'parts', 'gatherings', 'cahiers', 'pamphlets', 'letters', 'leaflets', 'instalments', 'numbers', 'issues',
              'rolls', 'tablets', 'scrolls', 'folders', 'sections', 'cases', 'packets', 'bundles', 'files', 'tracts')


def word(n):
    if n < 21:
        return WORDS[n]
    t, u = divmod(n, 10)
    return TENS[t * 10] + ('-' + WORDS[u] if u else '') if t * 10 in TENS else str(n)


def number(w):
    w = w.lower()
    if w.isdigit():
        return int(w)
    if w in WORDS:
        return WORDS.index(w)
    for t, s in TENS.items():
        if w == s:
            return t
        if w.startswith(s + '-') and w[len(s) + 1:] in WORDS:
            return t + WORDS.index(w[len(s) + 1:])
    return None


def refresh(text, numerals, set_size):
    """The binding text with its ranges and counts brought to these volume numerals. Returns (new, changes)."""
    first, last, n = numerals[0], numerals[-1], len(numerals)
    changes = []

    def rng(m):
        a, b = m.group('a'), m.group('b')
        if a != first or b == last:
            return m.group(0)
        changes.append(f'{a} to {b} -> {first} to {last}')
        return m.group(0).replace(b, last)
    word_ = r'(?P<w>[A-Z][a-z]+ )?'
    text = re.sub(r'\b' + word_ + r'(?P<a>[\dIVXLC]+(?:\.\d+)?) to (?P=w)?(?P<b>[\dIVXLC]+(?:\.\d+)?)\b', rng, text)

    def cnt(m):
        k = number(m.group('n'))
        if k is None or k == n or k == set_size or k <= 1:
            return m.group(0)
        new = str(n) if m.group('n').isdigit() else word(n)
        if m.group('n')[0].isupper():
            new = new[0].upper() + new[1:]
        changes.append(f"{m.group('n')} {m.group('noun')} -> {new}")
        return new + m.group(0)[len(m.group('n')):]
    numw = r'(?P<n>\d+|' + '|'.join(sorted({word(i) for i in range(2, 100)} | {w.capitalize() for w in WORDS[2:]}, key=len, reverse=True)) + r')'
    pat = re.compile(r'\b' + numw + r'\b(?P<mid>(?:\s+[\w\'-]+){0,4}?)\s+(?P<noun>' + '|'.join(CONTAINERS) + r')\b')
    head = text[:120]                                # a count that names the volumes comes early: "five copy-books ..."
    m = pat.search(head)
    if m:
        text = text[:m.start()] + cnt(m) + text[m.end():]
    return text, changes


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--writing', default=os.path.join(REPO, 'writing')); ap.add_argument('--apply', action='store_true')
    a = ap.parse_args()
    vj = json.load(open(os.path.join(a.writing, 'works', 'volumes.json'), encoding='utf-8'))['volumes']
    by_book, by_work = collections.defaultdict(list), collections.defaultdict(list)
    for v in vj:
        by_book[v['book']].append(v)
        by_work[v['work']].append(v)
    order = lambda vs: [str(v.get('numeral') or '') for v in sorted(vs, key=lambda v: (int(v.get('index') or 0), int(v.get('part') or 0)))]
    edits, skipped = 0, []

    def apply(path, old, new):
        """Replace the string in the file as written: on one line, or folded over several (then each changed word
        is replaced inside the folded span, so the folding stays)."""
        raw = open(path, 'rb').read().decode('utf-8')
        if raw.count(old) == 1:
            out = raw.replace(old, new)
        else:
            span = re.compile(r'\s+'.join(re.escape(t) for t in old.split()))
            ms = list(span.finditer(raw))
            if len(ms) != 1:
                return False
            s, e = ms[0].span()
            seg = raw[s:e]
            ow, nw = old.split(), new.split()
            if len(ow) != len(nw):
                return False
            for x, y in zip(ow, nw):                    # word by word, keeping the folds and indents between them
                if x != y:
                    seg = re.sub(r'(?<![\w.])' + re.escape(x) + r'(?![\w.])', y, seg, count=1)
            out = raw[:s] + seg + raw[e:]
        if a.apply:
            with open(path, 'wb') as f:
                f.write(out.encode('utf-8'))
        return True

    for p in sorted(glob.glob(os.path.join(a.writing, 'books', '**', '*.yaml'), recursive=True)):
        try:
            b = yaml.safe_load(open(p, encoding='utf-8'))
        except Exception:
            continue
        if not isinstance(b, dict) or not by_book.get(b.get('id')):
            continue
        bind = (b.get('physical') or {}).get('binding')
        if not bind:
            continue
        nums = order(by_book[b['id']])
        sets = {int(v.get('of') or 1) for v in by_book[b['id']]}
        new, ch = refresh(bind, nums, max(sets))
        if ch:
            ok = apply(p, bind, new)
            print(('' if ok else 'SKIPPED (multi-line) ') + os.path.relpath(p, a.writing), '|', '; '.join(ch))
            edits += ok
            if not ok:
                skipped.append(p)
    for p in sorted(glob.glob(os.path.join(a.writing, 'works', '*.yaml'))):
        d = yaml.safe_load(open(p, encoding='utf-8')) or {}
        for w in d.get('works') or []:
            note = w.get('binding_note')
            if not note or not by_work.get(w['id']):
                continue
            books = w.get('books') or []
            vs = by_book.get(books[0]) if len(books) > 1 and by_book.get(books[0]) else by_work[w['id']]
            new, ch = refresh(note, order(vs), len(books) or 1)      # a set's note speaks for its first book
            if ch:
                ok = apply(p, note, new)                    # a folded note won't match as one string: reported
                print(('' if ok else 'SKIPPED (folded) ') + os.path.basename(p) + ':' + w['id'], '|', '; '.join(ch))
                edits += ok
                if not ok:
                    skipped.append(f"{p}:{w['id']}")
    print(f"{'applied' if a.apply else 'would apply'} {edits}; skipped {len(skipped)}")


if __name__ == '__main__':
    main()
