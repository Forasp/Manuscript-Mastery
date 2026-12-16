#!/usr/bin/env python3
"""The full-screen menus' own sprites (src/mm_menu_frame.cpp), white on transparent so the menu tints them, in project/sprites:

  icon_menu_<kind>   the upgrade tree's symbols: reach, time, count, ease, room, star, satchel, and lock, warn, unknown
  icon_recipe_bindery_satchel-mend   the satchel again, for the recipe that mends it
  menu_glow          a soft disc, behind a node that can be taken now
  menu_page_left, menu_page_right   the journal's paper, shaded toward the fold
  menu_ground        the menus' ground: near-black with a faint warm centre (the one that is not tinted)

    python art/tools/menu_sprites.py        # the symbols are drawn by headless Edge, as ui_icons.py's are
"""
import math
import os
import subprocess
import sys
import tempfile
import time

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ui_icons as U

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.join(ROOT, 'project', 'sprites')
P, C = U.P, U.C
KINDS = {
    'reach': P('M3 12h16') + P('M14.5 7.5L19 12l-4.5 4.5') + P('M3 8.5v7'),
    'time': P('M7 3h10') + P('M7 21h10') + P('M8 3c0 5 8 6 8 9s-8 4-8 9') + P('M16 3c0 5-8 6-8 9s8 4 8 9'),
    'count': P('M4 7.5h9v12H4z') + P('M8 4.5h9v12') + P('M12 2h8v11'),
    'ease': C(12, 12, 8) + P('M8.5 12.2l2.5 2.5 4.7-5'),
    'room': P('M4 20V10l8-6 8 6v10z') + P('M10 20v-5.5h4V20'),
    'star': P('M12 3l2.4 6.1 6.6.5-5 4.2 1.6 6.4L12 16.7 6.4 20.2 8 13.8 3 9.6l6.6-.5z'),
    'satchel': P('M9 7h6') + P('M9.5 7C6 9.5 4.5 13 5.2 16.4 5.8 19.6 18.2 19.6 18.8 16.4 19.5 13 18 9.5 14.5 7') + P('M9.5 4l2.5 3 2.5-3'),
    'lock': P('M6 11h12v9H6z') + P('M8.5 11V8a3.5 3.5 0 0 1 7 0v3'),
    'warn': P('M12 4.2l8.8 15.3H3.2z') + P('M12 10v4.6') + P('M12 17v.1'),
    'unknown': P('M8.8 9.2a3.3 3.3 0 1 1 4.9 2.9c-1.1.7-1.7 1.3-1.7 2.6') + P('M12 18.2v.1'),
}
CELL = 128


def symbols():
    """One sheet, drawn by headless Edge in a profile of its own (never the one a person has open)."""
    edge = os.environ.get('BLISS_CHROMIUM') or r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        page, shot = os.path.join(tmp, 'sheet.html'), os.path.join(tmp, 'sheet.png')
        pad = CELL // 16
        cells = ''.join(f'<div style="padding:{pad}px;box-sizing:border-box">' +
                        U.svg(v).replace('<svg ', f'<svg width="{CELL - 2 * pad}" height="{CELL - 2 * pad}" ') + '</div>' for v in KINDS.values())
        with open(page, 'w', encoding='utf-8') as f:
            f.write(f'<body style="margin:0"><div style="display:grid;grid-template-columns:repeat({len(KINDS)},{CELL}px);color:#fff">{cells}</div>')
        subprocess.run([edge, '--headless=new', '--no-first-run', '--disable-gpu', '--hide-scrollbars', '--user-data-dir=' + os.path.join(tmp, 'profile'),
                        f'--window-size={len(KINDS) * CELL},{CELL}', '--default-background-color=00000000', '--screenshot=' + shot,
                        'file:///' + page.replace('\\', '/')], check=True, capture_output=True, timeout=120)
        for _ in range(60):                      # (Edge may return before the picture is written)
            if os.path.exists(shot) and os.path.getsize(shot):
                break
            time.sleep(0.5)
        time.sleep(0.5)
        sheet = Image.open(shot).convert('RGBA')
    for k, name in enumerate(KINDS):
        a = sheet.crop((k * CELL, 0, (k + 1) * CELL, CELL)).split()[3]
        if a.getbbox() is None:
            raise SystemExit(name + ': empty')
        save('icon_menu_' + name, a)
        if name == 'satchel':                    # (the recipe that mends it, at the recipes' size)
            save('icon_recipe_bindery_satchel-mend', a.resize((96, 96), Image.LANCZOS))


def save(name, alpha):
    im = Image.new('RGBA', alpha.size, (255, 255, 255, 0))
    im.putalpha(alpha)
    im.save(os.path.join(OUT, name + '.png'), optimize=True)


def glow(n=256):
    """Full to the node's edge (0.62 of the radius), then falling away to nothing at the sprite's, fast at first."""
    a = Image.new('L', (n, n))
    px = a.load()
    for y in range(n):
        for x in range(n):
            r = math.hypot(x + .5 - n / 2, y + .5 - n / 2) / (n / 2)
            t = max(0.0, min(1.0, (1.0 - r) / 0.38))
            px[x, y] = round(255 * t * t)
    save('menu_glow', a)


def pages(w=682, h=16):
    """The journal's two pages: paper shaded toward the fold and the edge. Only across, so a thin strip drawn tall is enough."""
    sides = {'menu_page_left': ((0.0, (0xE7, 0xDB, 0xBF)), (0.6, (0xEF, 0xE5, 0xCC)), (1.0, (0xDC, 0xCF, 0xB1))),
             'menu_page_right': ((0.0, (0xD6, 0xC8, 0xA8)), (0.3, (0xEE, 0xE4, 0xCB)), (1.0, (0xE8, 0xDC, 0xC0)))}
    for name, stops in sides.items():
        im = Image.new('RGB', (w, h))
        px = im.load()
        for x in range(w):
            t = x / (w - 1)
            (p0, c0), (p1, c1) = next(p for p in zip(stops, stops[1:]) if t <= p[1][0])
            k = (t - p0) / (p1 - p0)
            for y in range(h):
                px[x, y] = tuple(round(c0[i] + (c1[i] - c0[i]) * k) for i in range(3))
        im.save(os.path.join(OUT, name + '.png'), optimize=True)


def ground(w=960, h=540):
    stops = ((0.0, (0x1d, 0x18, 0x13)), (0.48, (0x10, 0x0e, 0x0f)), (1.0, (0x09, 0x09, 0x0c)))
    cx, cy = 0.5 * w, 0.6 * h
    far = math.hypot(max(cx, w - cx), max(cy, h - cy))
    bayer = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))     # the steps of so dark a fade show as rings
    im = Image.new('RGB', (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            t = min(1.0, math.hypot(x - cx, y - cy) / far)
            (t0, c0), (t1, c1) = next((a, b) for a, b in zip(stops, stops[1:]) if t <= b[0])
            k, dither = (t - t0) / (t1 - t0), (bayer[y & 3][x & 3] + 0.5) / 16
            px[x, y] = tuple(int(a + (b - a) * k + dither) for a, b in zip(c0, c1))
    im.save(os.path.join(OUT, 'menu_ground.png'), optimize=True)


if __name__ == '__main__':
    symbols()
    glow()
    ground()
    pages()
    print('the menus\' sprites ->', OUT)
