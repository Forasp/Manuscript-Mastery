"""Find a reading-UI background's text-safe rectangles and write its `<name>.reading.json` sidecar (the format in
art/concepts/reading-ui/PROMPTS.md, read by the engine's reading view and by reading_mock.py).

    python art/tools/reading_rects.py <image> --kind spread|page|scroll|tablet [--margin 0.1] [--show out.jpg]

The page is the image's large bright, low-saturation region (paper, parchment, clay). A spread is split at its
gutter: the darkest column band near the middle. Each page (or the scroll's column, or the tablet's face) is then
inset by --margin of its own width and height, so the text keeps clear of edges, curl and the gutter's shadow.
--show draws the rects on the image, to check them by eye.
"""
import argparse
import json
import os

import numpy as np
from PIL import Image, ImageDraw


def page_mask(a):
    """Paper against the desk: a threshold midway between the bright and the dark (the candle's fall-off leaves the
    far page dimmer, so a fixed or high threshold clips it)."""
    lum = a.mean(-1)
    hi, lo = np.percentile(lum, 85), np.percentile(lum, 10)
    return lum > lo + 0.42 * (hi - lo)


def bbox_rows_cols(m, frac=0.5):
    """The span of rows and columns where at least `frac` of the line is page."""
    rows = np.where(m.mean(1) > frac * m.mean(1).max())[0]
    cols = np.where(m.mean(0) > frac * m.mean(0).max())[0]
    return cols[0], rows[0], cols[-1], rows[-1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('image'); ap.add_argument('--kind', required=True, choices=('spread', 'page', 'scroll', 'tablet'))
    ap.add_argument('--margin', type=float, default=0.1); ap.add_argument('--show')
    ap.add_argument('--outer', type=float, default=0.02, help='a spread: extra outer margin, as a fraction of the image')
    ap.add_argument('--rules', action='store_true', help='a ruled page: measure its rule pitch and first rule')
    ap.add_argument('--ink', default='#2A211B'); ap.add_argument('--font', default='garamond')
    a = ap.parse_args()
    src = Image.open(a.image)
    if src.mode == 'RGBA':                                    # a held-book cut-out: judge it over black
        im = Image.new('RGB', src.size, (0, 0, 0))
        im.paste(src, mask=src.split()[3])
    else:
        im = src.convert('RGB')
    W, H = im.size
    arr = np.asarray(im.resize((W // 4, H // 4)), np.float32)
    h, w = arr.shape[:2]
    m = page_mask(arr)
    x0, y0, x1, y1 = bbox_rows_cols(m, 0.55)
    pages = []
    if a.kind == 'spread':
        lum = arr[y0:y1, :, :].mean(-1).mean(0)
        lo, hi = int(x0 + 0.4 * (x1 - x0)), int(x0 + 0.6 * (x1 - x0))
        g = lo + int(np.argmin(lum[lo:hi]))
        for sx0, sx1 in ((0, g), (g, w)):                     # each page's own extent
            sub = np.zeros_like(m)
            sub[:, sx0:sx1] = m[:, sx0:sx1]
            pages.append(bbox_rows_cols(sub, 0.55))
    else:
        pages = [(x0, y0, x1, y1)]
    rects = []
    for px0, py0, px1, py1 in pages:
        mx = a.margin * (px1 - px0)
        my = a.margin * (1.6 if a.kind == 'scroll' else 0.9) * (py1 - py0)      # a scroll: clear of its rollers
        rects.append([round(float((px0 + mx) / w), 4), round(float((py0 + my) / h), 4),
                      round(float((px1 - mx) / w), 4), round(float((py1 - my) / h), 4)])
    if a.kind == 'spread' and len(rects) == 2:          # a printed book's outer margins are wider than its gutter's
        rects[0][0] = round(rects[0][0] + a.outer, 4)
        rects[1][2] = round(rects[1][2] - a.outer, 4)
    side = {'kind': a.kind, 'rects': rects, 'scroll': a.kind == 'scroll', 'ink': a.ink, 'font': a.font}
    if a.rules:                                           # the pale-blue rules: per page, pitch and first rule (fractions)
        full = np.asarray(im, np.float32)
        pitches, firsts = [], []
        for r in rects:
            X0, Y0, X1, Y1 = int(r[0] * W), int(r[1] * H), int(r[2] * W), int(r[3] * H)
            third = (X1 - X0) // 3                           # the rules slope with the page's curl: measure mid-line
            band = full[Y0:Y1, X0 + third:X1 - third]
            prof = (band[..., 2] - band[..., 0]).mean(1)      # blue over red: a rule's row stands out
            prof = np.convolve(prof - np.convolve(prof, np.ones(31) / 31, 'same'), np.ones(3) / 3, 'same')
            ac = np.correlate(prof, prof, 'full')[len(prof) - 1:]
            lag = int(np.argmax(ac[8:len(ac) // 3])) + 8
            peaks = [i for i in range(1, len(prof) - 1) if prof[i] >= prof[i - 1] and prof[i] >= prof[i + 1]
                     and prof[i] > prof.std()]
            pitch = (peaks[-1] - peaks[0]) / max(1, round((peaks[-1] - peaks[0]) / lag)) if len(peaks) > 1 else lag
            pitches.append(round(pitch / H, 5))
            firsts.append(round((Y0 + peaks[0]) / H, 5) if peaks else round(Y0 / H, 5))
        side['rule_pitch'], side['rule_first'] = pitches, firsts
    out = os.path.splitext(a.image)[0] + '.reading.json'
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(side, f, indent=1)
        f.write('\n')
    print(out, rects)
    if a.show:
        d = ImageDraw.Draw(im)
        for r in rects:
            d.rectangle([r[0] * W, r[1] * H, r[2] * W, r[3] * H], outline=(220, 30, 30), width=4)
        im.save(a.show, quality=85)


if __name__ == '__main__':
    main()
