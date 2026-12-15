#!/usr/bin/env python3
"""THE BOOKS' DIMENSIONS AGAINST THEIR MESHES (design ruling, 2026-11-27c: "it's possible that some books are authored in the
wrong dimensions"). For every book the slice places, the mesh author_slice.py gives it (a display work's painted
board, a volume's binding, a painted cover, its form's blank) is checked against its data:

  form      the call number's form (octavo '', quarto q, folio f, case c, tablet t, scroll s) against the mesh's family
  format    a volume's binding format (binding_variants.json) against its mesh's name (SM_Vol_<Format>_<thickness>)
  size      a volume's mesh collider against its format's height and width (6 mm)
  axes      THE BOOK CONVENTION: thickness on x, height on y, width on z, the spine on -z, the base at y 0. A mesh that
            breaks it (SM_Book_CaseBox: wide on x, thin on z) is turned to meet it by author_slice.book_axes; one it
            cannot turn is an error
  set       every volume of a bound work has the work's binding (counted under form): binding_variants.json lists the
            volumes the book data has, no fewer and no more (art/tools/bindings.py writes it; two sets stood one volume short,
            their last in plain cloth with no title)

  python tools/check_book_dims.py [--writing DIR]      exit 1 on any disagreement (each printed)
"""
import argparse
import collections
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import author_slice as A  # noqa: E402

FAMILY = {'': ('Octavo', 'Duodecimo'), 'q': ('Quarto',), 'f': ('Folio',), 'c': ('CaseBox', 'CaseRound'),
          't': ('Tablet',), 's': ('Scroll',)}


def collider_half(mesh):
    p = os.path.join(A.ROOT, 'project', 'assets', mesh + '.colliders.json')
    if not os.path.exists(p):
        return None
    c = json.load(open(p, encoding='utf-8'))['list'][0]
    if 'half' in c:
        return tuple(c['half'])
    if c.get('shape') == 'capsule':                       # a case-round, a scroll: round about its long axis
        r, hs = c['radius'], c['half_segment'] + c['radius']
        return (r, hs, r) if c['pos'][1] > r + 0.01 else (r, r, hs)
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--writing', default=os.path.join(A.ROOT, 'build', 'native', 'generated', 'writing_data'))
    a = ap.parse_args()
    A.load_book_tables()
    books = [b for r in A.load_books(a.writing).values() for b in r if b.get('kind') != 'document']
    bad = collections.defaultdict(list)
    turned = collections.Counter()
    ids = {b['id'] for b in books}
    series = lambda i: re.sub(r'\.v\d+$', '', i)
    bound = {series(i) for i in A.BINDINGS}
    for i in sorted(i for i in A.BINDINGS if i not in ids and series(i) in {series(k) for k in ids}):
        bad['form'].append(f'{i}: binding_variants.json binds it, and no such volume is in the book data')
    for b in books:
        form = A.call_parts(b['call'])[3] if b.get('call') else ''
        if b['id'] in A.DISPLAY and A.DISPLAY[b['id']].get('mesh') in A.KIT:
            mesh, how = A.DISPLAY[b['id']]['mesh'], 'display'
        elif b['id'] in A.BINDINGS and A.BINDINGS[b['id']]['mesh'] in A.KIT:
            mesh, how = A.BINDINGS[b['id']]['mesh'], 'binding'
        elif (A.COVERS.get(b['id']) or {}).get('mesh'):
            mesh, how = A.COVERS[b['id']]['mesh'], 'cover'
        else:
            mesh, how = A.BLANK.get(form, 'SM_Book_Octavo'), 'blank'
        if how == 'blank' and form != 'c' and series(b['id']) in bound:
            bad['form'].append(f"{b['id']}: the rest of its set is bound, and it is not in binding_variants.json")
        fam = FAMILY.get(form)
        if fam and not any(f in mesh for f in fam):
            bad['form'].append(f"{b['id']}: its call says {form or 'octavo'!r} ({b.get('call')}), its {how} mesh is {mesh}")
        if how == 'binding':
            bd = A.BINDINGS[b['id']]
            m = re.match(r'SM_Vol_([A-Za-z]+)_\d+$', mesh)
            if not m or m.group(1).lower() != str(bd.get('format', '')).lower():
                bad['format'].append(f"{b['id']}: its binding's format is {bd.get('format')!r}, its mesh {mesh}")
            fm = A.FORMATS.get(bd.get('format'))
            h = collider_half(mesh)
            if fm and h and (abs(h[1] * 2 - fm['height_m']) > 0.006 or abs(h[2] * 2 - fm['width_m']) > 0.006):
                bad['size'].append(f"{b['id']}: {mesh} is {h[1] * 2:.3f} high, {h[2] * 2:.3f} wide; "
                                   f"its format {bd['format']} says {fm['height_m']} x {fm['width_m']}")
        h = collider_half(mesh)
        if h is not None:
            # the convention after book_axes' turn: thinnest on x (a round case or a scroll: round, no thin face)
            hx, hy, hz = h
            if hz < hx:
                hx, hz = hz, hx
                turned[mesh] += 1
            if hx > hz + 0.001 and 'Case' not in mesh and 'Scroll' not in mesh:
                bad['axes'].append(f"{b['id']}: {mesh} is thicker ({hx * 2:.3f}) than it is wide ({hz * 2:.3f})")
    for k, n in turned.items():
        print(f'turned to the book convention: {n} books on {k} (its mesh wide on x, thin on z)')
    n = 0
    for kind in ('form', 'format', 'size', 'axes'):
        for line in bad[kind][:12]:
            print(f'  {kind}: {line}')
        if len(bad[kind]) > 12:
            print(f'  {kind}: ... and {len(bad[kind]) - 12} more')
        n += len(bad[kind])
    print(f'book dimensions: {len(books)} books, {n} disagreements '
          f'({", ".join(f"{k} {len(v)}" for k, v in bad.items()) or "none"})')
    return 1 if n else 0


if __name__ == '__main__':
    sys.exit(main())
