#!/usr/bin/env python3
"""The re-layout's before/after sheet: tests/e2e_relayout_shots.js's shots of one camera, before (left) and after (right),
one row each, in pages of eight rows; the shots only one side has (game core's shrine and hearth, after) at the end.

  python tools/relayout_sheet.py [--shots build/review-shots/relayout] [--out build/review-shots/relayout/sheet]
"""
import argparse
import os

from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--shots', default=os.path.join(ROOT, 'build', 'review-shots', 'relayout'))
    ap.add_argument('--out', default=None)
    ap.add_argument('--rows', type=int, default=8)
    a = ap.parse_args()
    out = a.out or os.path.join(a.shots, 'sheet')
    os.makedirs(out, exist_ok=True)
    bdir, adir = os.path.join(a.shots, 'before'), os.path.join(a.shots, 'after')
    before = set(os.listdir(bdir)) if os.path.isdir(bdir) else set()
    after = set(os.listdir(adir)) if os.path.isdir(adir) else set()
    names = sorted(n for n in before | after if n.endswith('.png'))
    pairs = [n for n in names if n in before and n in after] + [n for n in names if not (n in before and n in after)]
    W, H, LBL = 640, 360, 22
    pages = [pairs[i:i + a.rows] for i in range(0, len(pairs), a.rows)]
    for k, page in enumerate(pages, 1):
        sheet = Image.new('RGB', (2 * W + 10, len(page) * (H + LBL)), (24, 24, 28))
        d = ImageDraw.Draw(sheet)
        for i, n in enumerate(page):
            y = i * (H + LBL)
            d.text((6, y + 4), f'{n[:-4]}   before | after', fill=(230, 230, 230))
            for j, src in enumerate((bdir, adir)):
                p = os.path.join(src, n)
                if os.path.exists(p):
                    sheet.paste(Image.open(p).convert('RGB').resize((W, H)), (j * (W + 10), y + LBL))
                else:
                    d.text((j * (W + 10) + W // 2 - 30, y + LBL + H // 2), '(none)', fill=(160, 160, 160))
        f = os.path.join(out, f'relayout_sheet_{k:02d}.jpg')
        sheet.save(f, quality=85)
        print(f)


if __name__ == '__main__':
    main()
