#!/usr/bin/env python3
"""The labels on the books kept in cases (form c: SM_Book_CaseBox, SM_Book_CaseRound): the work's short title, large, with its
division and mark small under it (the call number without its stratum, which a book hides until it is identified), and the
volume's numeral. Done as the volumes' bands and numeral plates are (bindings.py): the case's label
faces are the two regions of its material (bliss/docs/lighting.md, Material regions), each a small atlas every case shares.

  project/assets/case_titles.bmat      region 1 (MeshRenderer.variant2): a tile a title and call number. Tile 0 is blank paper
  project/assets/case_numerals.bmat    region 2 (variant3): a tile a numeral. Tile 0 is blank paper
  project/data/case_labels.json        item id -> [title tile, numeral tile]; the game sets the two variants from it

The short title is the work's own spine lettering (`spine` in writing/books), else OWN's. Titles start at 1: the game reads
variant2 0 as a volume's rubbed band; the last tile is blank paper too, for a case with no row (`blank`).

    python art/tools/case_labels.py [--writing build/native/generated/writing_data]
"""
import argparse
import glob
import io
import itertools
import json
import os
import re
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path[:0] = [HERE, os.path.join(REPO, 'tools')]
import bindings as B  # noqa: E402

ASSETS = os.path.join(REPO, 'project', 'assets')
TITLE, TITLE_ATLAS = (256, 120), (4, 8)       # on the box 18 x 8.4 cm: 14 texels a cm
NUMERAL, NUMERAL_ATLAS = (64, 48), (16, 8)    # 8.4 x 6.3 cm
SS = 4
PAPER, INK, RED, RULE, FAINT = (232, 223, 198), (38, 28, 22), (122, 32, 28), (120, 96, 70), (90, 66, 48)
# Works whose spine lettering is a call number or not in Latin letters: words from their titles (writing to confirm)
OWN = {'house-by-subject': 'THE HOUSE BY SUBJECT', 'shelf-dedications': 'NAMES OF THE SHELVES', 'pergamon-shelf-list': 'PERGAMON'}
REGISTERS = {'first': 'I', 'second': 'II', 'third': 'III', 'sixth': 'VI'}


def font(px):
    f = B.font(B.FONT_SPINE, px)
    try:
        f.set_variation_by_name('Bold')
    except Exception:
        pass
    return f


def fit(text, w, h, lines):
    """(px, the lines) of the largest lettering that fits: the words on up to `lines` lines."""
    best, words = None, text.split()
    for n in range(1, min(lines, len(words)) + 1):
        for cut in itertools.combinations(range(1, len(words)), n - 1):
            c = (0,) + cut + (len(words),)
            rows = [' '.join(words[a:b]).strip(' ·') for a, b in zip(c, c[1:])]        # (a dot between two lines goes)
            if not all(rows):
                continue
            px = int(h / n / 0.74)
            while px > 6:
                f = font(px)
                if max(f.getbbox(r)[2] - f.getbbox(r)[0] for r in rows) <= w:
                    break
                px -= 1
            if best is None or px > best[0]:
                best = (px, rows)
    return best


def paper(size):
    w, h = size[0] * SS, size[1] * SS
    im = Image.new('RGB', (w, h), PAPER)
    d = ImageDraw.Draw(im)
    d.rectangle((SS, SS, w - SS - 1, h - SS - 1), outline=RULE, width=SS // 2)
    return im, d, w, h


def title_tile(text, call):
    im, d, w, h = paper(TITLE)
    if text:
        foot = int(h * 0.17)                                  # the call number's line
        px, rows = fit(text, int(w * 0.92), int(h * 0.66), 2)
        step, mid = int(px * 0.82), (h - foot) // 2
        for i, r in enumerate(rows):
            d.text((w // 2, mid - (len(rows) - 1) * step // 2 + i * step), r, font=font(px), fill=INK, anchor='mm')
        small = ImageFont.truetype(os.path.join(B.FONTS, 'courierprime', 'CourierPrime-Bold.ttf'), int(foot * 0.85))
        d.text((w // 2, h - int(foot * 0.72)), call, font=small, fill=FAINT, anchor='mm')
    return im.resize(TITLE, Image.LANCZOS)


def numeral_tile(text):
    im, d, w, h = paper(NUMERAL)
    if text:
        px, _ = fit(text, int(w * 0.82), int(h * 0.70), 1)
        d.text((w // 2, h // 2), text, font=font(px), fill=RED, anchor='mm')
    return im.resize(NUMERAL, Image.LANCZOS)


def atlas(tiles, grid, name):
    """One page of padded tiles and its material."""
    if len(tiles) > grid[0] * grid[1]:
        raise SystemExit(f'{name}: {len(tiles)} tiles, the page holds {grid[0] * grid[1]}')
    p = B.PAD
    w, h = tiles[0].size[0] + 2 * p, tiles[0].size[1] + 2 * p
    page = Image.new('RGB', (grid[0] * w, grid[1] * h), PAPER)
    for i, t in enumerate(tiles):
        page.paste(Image.fromarray(np.pad(np.asarray(t), ((p, p), (p, p), (0, 0)), mode='edge')), (i % grid[0] * w, i // grid[0] * h))
    path = os.path.join(ASSETS, f'{name}_00.jpg')
    page.save(path, quality=92)
    B.write_json({'bmat': 1, 'base_color': [1, 1, 1], 'base_maps': [f'{name}_00.jpg'], 'atlas': list(grid), 'atlas_pad': p,
                  'wrap': 'clamp', 'roughness': 0.9, 'metallic': 0.0, 'source': 'art/tools/case_labels.py'},
                 os.path.join(ASSETS, f'{name}.bmat'))
    print(f'{name}: {len(tiles)} tiles, {page.size[0]} x {page.size[1]}, {os.path.getsize(path) // 1024} KB, '
          f'{page.size[0] * page.size[1] * 16 / 3 / 2 ** 20:.1f} MiB on the GPU')


def volumes(writing):
    """[(item id, short title, division and mark, numeral)] of every volume kept in a case, in order."""
    import yaml
    import author_slice as A
    A.load_book_tables()
    spine = {}
    for p in glob.glob(os.path.join(REPO, 'writing', 'books', '*', '*.yaml')):
        b = yaml.safe_load(open(p, encoding='utf-8'))
        if b.get('form') == 'c':
            spine[b['id']] = str(b.get('spine') or '')
    out = []
    for books in A.load_books(writing).values():
        for b in books:
            if not (b.get('call') or '').endswith('· c'):
                continue
            work = b['id'].rsplit('.v', 1)[0]
            title = OWN.get(work) or re.sub(r' · [IVX]+$', '', spine[work]).upper()
            if work.startswith('register-of-keepers-'):
                numeral = REGISTERS[work.rsplit('-', 1)[1]]
            else:
                numeral = re.search(r'(?:^|[ ,])((?:[IVXLC]+\.)?\d+|[IVXLC]+)$', b['title']).group(1)
            if not title:
                raise SystemExit(f'{work}: no spine lettering: give it one in OWN')
            # (never the stratum, the call number's first part: it is hidden until the book is identified, as a volume's band is
            #  rubbed until then: writing/keepers-order.md)
            call = ' · '.join(b['call'].split(' · ')[1:3])
            out.append((b['id'], title, call, numeral))
    return sorted(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--writing', default=os.path.join(REPO, 'build', 'native', 'generated', 'writing_data'))
    a = ap.parse_args()
    vols = volumes(a.writing)
    titles = [('', '')] + sorted({(t, c) for _, t, c, _ in vols})
    blank = len(titles)                                      # blank paper again, at a number that is not 0
    numerals = [''] + sorted({n for *_, n in vols}, key=lambda n: (len(n), n))
    atlas([title_tile(*t) for t in titles + [('', '')]], TITLE_ATLAS, 'case_titles')
    atlas([numeral_tile(n) for n in numerals], NUMERAL_ATLAS, 'case_numerals')
    rows = {i: [titles.index((t, c)), numerals.index(n)] for i, t, c, n in vols}
    s = io.StringIO()
    s.write('{\n "_doc": "GENERATED by art/tools/case_labels.py: a book kept in a case -> [its title, its numeral], the tiles of '
            'case_titles (variant2) and case_numerals (variant3) its label shows. blank: a clean label, for a case with no row.",\n '
            f'"blank": [{blank}, 0],\n "labels": {{\n')
    s.write(',\n'.join(f'  {json.dumps(k)}: {json.dumps(v)}' for k, v in rows.items()))
    s.write('\n }\n}\n')
    with open(os.path.join(REPO, 'project', 'data', 'case_labels.json'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(s.getvalue())
    print(f'case_labels.json: {len(rows)} volumes, {len(titles) - 1} titles, {len(numerals) - 1} numerals')


if __name__ == '__main__':
    main()
