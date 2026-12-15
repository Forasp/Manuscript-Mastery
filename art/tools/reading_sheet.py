"""The reading view's SHEET: a single loose sheet of letter paper, held like the other
forms (project/assets/sprites/reading_<form>.png), for letters and loose documents, which opened as a bound book. Front and back (a two-sided letter).

An interim cut-out made from the octavo's own painted page (project/assets/sprites/reading_octavo.png), so the paper,
the paint and the light are the house's: its right-hand page (near a letter's proportions) is lifted out, the gutter's
shadow and the page's uneven light are divided out, the upper-left light is laid back on evenly, two faint creases of a
letter folded in three are pressed in, and the edge is softly deckled. The back is the front turned over: mirrored,
a shade dimmer, the creases where they were.

    python art/tools/reading_sheet.py [--out project/assets/sprites] [--scale 1.3]

Writes reading_sheet.png, reading_sheet_back.png and their .reading.json sidecars (kind "page", one text rect, the
form's scale given in the sidecar).
"""
import argparse
import json
import os

import numpy as np
from PIL import Image, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, 'project', 'assets', 'sprites', 'reading_octavo.png')
CROP = (0.515, 0.03, 0.897, 0.904)       # the right-hand page, inside the page block's edges, as fractions of the cut-out
RECT = [0.13, 0.09, 0.87, 0.91]          # the text-safe area, as fractions of the sheet's cut-out
SCALE_IN_VIEW = 0.86                     # the sheet's size in the held view (the forms' table: octavo 0.88, tablet 0.85)


def blur(a, r):
    return np.asarray(Image.fromarray(np.clip(a, 0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(r)), np.float32)


def make(scale):
    src = Image.open(SRC).convert('RGBA')
    w, h = src.size
    x0, y0, x1, y1 = (int(CROP[0] * w), int(CROP[1] * h), int(CROP[2] * w), int(CROP[3] * h))
    page = src.crop((x0, y0, x1, y1)).convert('RGB')
    page = page.resize((int(page.width * scale), int(page.height * scale)), Image.LANCZOS)
    a = np.asarray(page, np.float32)
    H, W = a.shape[:2]
    # the page's light, very low frequency (the gutter's shadow, the candle's fall-off): divided out, keeping the grain
    # and the foxing; then one gentle light from the upper left
    lum = a.mean(-1, keepdims=True)
    low = blur(np.repeat(lum, 3, -1), max(W, H) / 9)[..., :1]
    flat = a / np.maximum(low, 1) * np.median(low)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    # the foxing at the page's outer edge, mirrored onto its inner (gutter) edge too: a loose sheet ages all round
    ratio = flat / np.maximum(blur(flat, max(W, H) / 40), 1)
    ramp = np.clip(1 - xx / (W * 0.28), 0, 1)[..., None]
    flat = flat * (1 + (np.minimum(ratio[:, ::-1], 1.0) - 1) * ramp)
    light = 1.03 - 0.07 * (xx / W * 0.6 + yy / H * 0.4)
    out = flat * light[..., None]
    # two creases (a letter folded in three): a faint shadow line with a light line under it
    for fy in (1 / 3, 2 / 3):
        d = (yy - fy * H) / (H * 0.004)
        out *= (1 - 0.06 * np.exp(-(d + 0.8) ** 2) + 0.035 * np.exp(-(d - 1.2) ** 2))[..., None]
    out = np.clip(out, 0, 255)
    # the edge: a soft deckle (a little noise on the outline) and a thin darker rim
    rng = np.random.default_rng(7)
    edge_noise = blur(rng.uniform(0, 255, (H, W, 3)), 2.2)[..., 0] / 255 - 0.5
    inset = np.minimum.reduce([xx, W - 1 - xx, yy, H - 1 - yy]) + edge_noise * 7
    alpha = np.clip((inset - 3) / 2.5, 0, 1)
    rim = np.clip(1 - (inset - 4) / 10, 0, 1) * 0.18
    out = out * (1 - rim[..., None])
    front = np.dstack([out, alpha * 255]).astype(np.uint8)
    back = front[:, ::-1].copy()
    back[..., :3] = np.clip(back[..., :3].astype(np.float32) * 0.95, 0, 255).astype(np.uint8)
    return Image.fromarray(front, 'RGBA'), Image.fromarray(back, 'RGBA')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(ROOT, 'project', 'assets', 'sprites'))
    ap.add_argument('--scale', type=float, default=1.3)
    a = ap.parse_args()
    front, back = make(a.scale)
    side = {'kind': 'page', 'rects': [RECT], 'scroll': False, 'ink': '#2A211B', 'font': 'garamond', 'scale': SCALE_IN_VIEW}
    for name, im in (('reading_sheet', front), ('reading_sheet_back', back)):
        p = os.path.join(a.out, name + '.png')
        im.save(p, optimize=True)
        with open(os.path.join(a.out, name + '.reading.json'), 'w', encoding='utf-8', newline='\n') as f:
            json.dump(side, f, indent=1)
            f.write('\n')
        print(p, im.size)


if __name__ == '__main__':
    main()
