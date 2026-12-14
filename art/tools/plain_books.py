#!/usr/bin/env python3
"""PLAIN BOOKS GET A SURFACE (FP-12, the playtest 2026-12-12, shots 16-17: "soft and plain"; the director's yes 2026-12-13). A book
with no cover of its own (author_slice: no entry in cover_variants.json) draws on its form's blank, SM_Book_<Form>, whose
material had no base map: flat white, coloured only by the stratum tint (MeshRenderer.tint, author_slice STRATUM_TINT).
Each codex blank now gets one shared base map in its UV layout (art/kit_spec.json uv_layouts.codex): its covering (the
octavo cloth, the quarto calf, the folio leather over boards) light and neutral, so the tint still colours it, with blind
rules on the boards, a plain spine, the leaves of the page block and edge wear; no title, label, band or tooling (a
plain book has none). Its normal and ORM stay the blank's.

    project/assets/plain_<mesh>_base.jpg     512², JPEG q90 (the kit's base maps)
    project/assets/<mesh>.bmat               base_map set to it (re-run after tools/import_kit.py re-imports a blank)

    python art/tools/plain_books.py [--preview out.png]
"""
import argparse
import hashlib
import json
import os
import random
import sys

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import book_covers as bc  # noqa: E402

ASSETS = os.path.join(bc.REPO if hasattr(bc, 'REPO') else os.path.dirname(bc.ART), 'project', 'assets')
SIZE = 512
# blank -> (form key, covering material, its neutral colour: light, so the stratum tint carries the colour)
PLAIN = {'SM_Book_Octavo': ('o', 'cloth', '#E4DED4'),
         'SM_Book_Quarto': ('q', 'leather', '#E2D9CC'),
         'SM_Book_Folio': ('f', 'leather', '#DCD2C4')}
CONTRAST = {'cloth': 0.45, 'leather': 0.5}       # how much of the material's value structure a plain covering keeps
PAPER = '#F2ECDF'                    # the leaves: near white, so the tint shows on the page block as it does today


def plain_texture(mesh, form, mat, colour):
    fs = bc.SPEC['book_forms'][form]
    lay = bc.SPEC['uv_layouts']['codex']
    rng = random.Random(int(hashlib.md5(mesh.encode()).hexdigest()[:8], 16))
    H, W, T = fs['height'], fs['width'], fs['thickness']
    cv = bc.Canvas(SIZE)
    R = lay['regions']
    back, spine, front = bc.Region(cv, R['back'], W, H), bc.Region(cv, R['spine'], T, H), bc.Region(cv, R['front'], W, H)
    edge = bc.Region(cv, R['edge'], 0.05, 0.05)
    for reg, pw, ph in ((back, W, H), (spine, T, H), (front, W, H), (edge, 0.05, 0.05)):
        cv.fill_material(mat, colour, reg.rect, pw, ph, rng, tint=0.85)
        x0, y0, x1, y1 = reg.rect                            # a plain covering: its grain half as loud
        c = cv.col[y0:y1, x0:x1]
        mean = c.reshape(-1, 3).mean(0)
        cv.col[y0:y1, x0:x1] = mean + (c - mean) * CONTRAST[mat]
    for key, pw, ph in (('fore_edge', H, T), ('head', W, T), ('tail', W, T)):
        reg = bc.Region(cv, R[key], pw, ph)
        cv.fill_material('vellum', PAPER, reg.rect, pw, ph, rng, tint=0.6)
        m = cv.mask(); d = ImageDraw.Draw(m)
        for i in range(28):                                  # the leaves
            y = ph * (i + 0.5) / 28
            d.line([reg.p(0, y), reg.p(pw, y)], fill=110, width=1)
        cv.multiply(m, 0.88)
    for board in (front, back):                              # a blind rule round each board, pressed, not gilt
        m = cv.mask(); bc.draw_rect(m, board, board.box(0.010, 0.010, W - 0.010, H - 0.010), 0.0008)
        cv.paint(m, None, height=0.38)
        cv.multiply(m, 0.9)
    if mat != 'cloth':                                       # a leather spine: four raised bands
        for i in range(4):
            y = 0.025 + (H * 0.85 - 0.025) * i / 3
            m = cv.mask(); ImageDraw.Draw(m).rectangle(spine.box(0, y - 0.0025, T, y + 0.0025), fill=255)
            cv.paint(m, None, height=0.85)
            cv.multiply(m, 1.06)
    bc.wear(cv, [front, back, spine], rng, 'sound')
    return cv


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--preview', help='also write the maps side by side here')
    a = ap.parse_args()
    import tempfile
    tmp = tempfile.mkdtemp(prefix='plain_books_')
    shots = []
    for mesh, (form, mat, colour) in PLAIN.items():
        cv = plain_texture(mesh, form, mat, colour)
        stem = os.path.join(tmp, mesh)
        cv.save(stem, False)
        name = f'plain_{mesh}_base.jpg'
        im = Image.open(stem + '_basecolor.png').convert('RGB')
        im.save(os.path.join(ASSETS, name), 'JPEG', quality=90, optimize=True)
        shots.append(im)
        p = os.path.join(ASSETS, mesh + '.bmat')
        raw = open(p, 'rb').read().decode('utf-8')
        bm = json.loads(raw)
        bm['base_map'] = name
        out = json.dumps(bm, indent=2) + ('\n' if raw.endswith('\n') else '')
        open(p, 'wb').write(out.encode('utf-8'))
        print(f'{mesh}: {name} ({os.path.getsize(os.path.join(ASSETS, name)) // 1024} KB)')
    if a.preview:
        sh = Image.new('RGB', (SIZE * len(shots), SIZE))
        for i, im in enumerate(shots):
            sh.paste(im, (i * SIZE, 0))
        sh.save(a.preview)


if __name__ == '__main__':
    main()
