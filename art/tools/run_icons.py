#!/usr/bin/env python3
"""THE RUN PANEL'S ICONS (the lead, 2026-12-11: Run Info design C, its icons B): line drawings in the menu atlas's
manner (one stroke weight, round ends, white on transparent, 96 px like art/tools/icon_sprites.py's), tinted by the HUD
(src/mm_hud.cpp set_lines: a panel line that begins "\\x01run.<name>\\x02" wears project/sprites/icon_run_<name>.png).

  hourglass  the run's time, and Any%          books  All Books            door    All Rooms
  ending     an ending (a closed book, its ribbon out)   pencil  pencil notes      flag    a split (a room restored)
  seed       a die: the run's seed (drawn for the set; the run line wears the hourglass)
  done       a status disc with the tick knocked out (a record achieved: the panel shows through the tick)
  open       a status ring (a record not yet achieved)

    python -I art/tools/run_icons.py [<repo root>]
"""
import os
import sys

from PIL import Image, ImageDraw

PX = 96
OVER = 4                                     # drawn at 4x, then scaled down: smooth strokes


def draw(kind):
    W = PX * OVER
    im = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    u = W / 16.0
    w = int(round(u * 1.2))                  # the atlas's stroke: ~1.2 units of 16
    c = (255, 255, 255, 255)
    clear = (0, 0, 0, 0)
    P = lambda x, y: (x * u, y * u)
    if kind == 'hourglass':
        d.line([P(3.5, 2), P(12.5, 2)], fill=c, width=w)
        d.line([P(3.5, 14), P(12.5, 14)], fill=c, width=w)
        d.line([P(4.5, 2), P(4.5, 4), P(8, 8), P(4.5, 12), P(4.5, 14)], fill=c, width=w, joint='curve')
        d.line([P(11.5, 2), P(11.5, 4), P(8, 8), P(11.5, 12), P(11.5, 14)], fill=c, width=w, joint='curve')
        d.polygon([P(5.6, 13.3), P(10.4, 13.3), P(8, 10.6)], fill=c)
    elif kind == 'books':
        for i, (x0, x1) in enumerate(((2.5, 13.5), (3.5, 12.5), (2.5, 12.5))):
            y = 2.6 + i * 3.9
            d.rounded_rectangle([P(x0, y), P(x1, y + 3)], radius=u * 0.6, outline=c, width=w)
    elif kind == 'door':
        d.line([P(3, 14.5), P(3, 5.5)], fill=c, width=w)
        d.line([P(13, 14.5), P(13, 5.5)], fill=c, width=w)
        d.arc([P(3, 1.5), P(13, 9.5)], 180, 360, fill=c, width=w)
        d.line([P(1.5, 14.5), P(14.5, 14.5)], fill=c, width=w)
        d.ellipse([P(9.5, 9.3), P(11.1, 10.9)], fill=c)
    elif kind == 'ending':
        d.rounded_rectangle([P(3, 1.5), P(12.5, 12.5)], radius=u * 0.8, outline=c, width=w)
        d.line([P(5.2, 1.5), P(5.2, 12.5)], fill=c, width=w)
        d.line([P(9.5, 12.5), P(9.5, 15.2)], fill=c, width=w)
        d.line([P(8.3, 15.2), P(9.5, 14.2), P(10.7, 15.2)], fill=c, width=int(w * 0.8), joint='curve')
    elif kind == 'pencil':
        d.line([P(4.2, 11.8), P(12, 4)], fill=c, width=int(w * 2.3))
        d.polygon([P(2, 14), P(3.3, 10.5), P(5.5, 12.7)], fill=c)
        d.line([P(10.6, 2.6), P(13.4, 5.4)], fill=clear, width=int(w * 0.6))     # the ferrule's line
    elif kind == 'flag':
        d.line([P(4, 15), P(4, 1.5)], fill=c, width=w)
        d.polygon([P(4, 2), P(13, 4.6), P(4, 8.2)], outline=c, width=w)
    elif kind == 'seed':
        d.rounded_rectangle([P(2.5, 2.5), P(13.5, 13.5)], radius=u * 2, outline=c, width=w)
        for x, y in ((5.5, 5.5), (8, 8), (10.5, 10.5), (10.5, 5.5), (5.5, 10.5)):
            d.ellipse([P(x - 0.95, y - 0.95), P(x + 0.95, y + 0.95)], fill=c)
    elif kind == 'done':
        d.ellipse([P(1.2, 1.2), P(14.8, 14.8)], fill=c)
        d.line([P(4.4, 8.4), P(7, 11), P(11.8, 5.2)], fill=clear, width=int(w * 1.4), joint='curve')
    elif kind == 'open':
        d.ellipse([P(1.8, 1.8), P(14.2, 14.2)], outline=c, width=w)
    else:
        raise SystemExit(f'unknown icon {kind}')
    return im.resize((PX, PX), Image.LANCZOS)


KINDS = ('hourglass', 'books', 'door', 'ending', 'pencil', 'flag', 'seed', 'done', 'open')


def main():
    root = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', '..'))
    out = os.path.join(root, 'project', 'sprites')
    os.makedirs(out, exist_ok=True)
    for k in KINDS:
        draw(k).save(os.path.join(out, f'icon_run_{k}.png'))
    print('wrote', ', '.join(f'icon_run_{k}.png' for k in KINDS))


if __name__ == '__main__':
    main()
