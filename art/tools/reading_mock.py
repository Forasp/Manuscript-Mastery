"""A reading-UI mock: a book's real text set on a page background, so the director can judge legibility (art/concepts/reading-ui).

    python art/tools/reading_mock.py <background> <book.yaml> <out.jpg> [--layout <background>.docview.json]
        [--pages "x0,y0,x1,y1;x0,y0,x1,y1"] [--font garamond|fell] [--size 30] [--start 1] [--ink #2A211B]
        [--width 1920] [--title]

The layout sidecar, `<background>.docview.json`, is what the engine's document view (bliss/docs/docview.md) reads too:

    {"kind": "spread" | "page" | "scroll" | "tablet",
     "rects": [[x0, y0, x1, y1], ...],   # text-safe areas, normalised to the image (0..1, origin top left, y down),
                                         # inside the margins; a spread's left page first; a scroll has one tall
                                         # rect whose text scrolls
     "scroll": false,                    # true: the text scrolls within the one rect
     "ink": "#2A211B", "font": "garamond"}

--pages overrides the sidecar's rects.

--pages are the text areas as fractions of the image (one per page, left to right), inside the page margins.
The text is the book's `text:` from paragraph --start, flowing page to page. *Italics* in writing's markdown are
set in the italic face, a `---` line is a section break. The ink is multiplied into the paper (it takes the paper's
grain and light, as print does), never laid over it.
"""
import argparse
import json
import os
import re

import yaml
from PIL import Image, ImageDraw, ImageFont

ART = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONTS = {'garamond': ('ebgaramond/EBGaramond[wght].ttf', 'ebgaramond/EBGaramond-Italic[wght].ttf'),
         'fell': ('imfellenglish/IMFeENrm28P.ttf', 'imfellenglish/IMFeENit28P.ttf')}


def runs(par):
    """A paragraph as [(word, italic)], from writing's *italic* markdown."""
    out, it = [], False
    for part in re.split(r'(\*)', par):
        if part == '*':
            it = not it
            continue
        for w in part.split():
            out.append((w, it))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('background'); ap.add_argument('book'); ap.add_argument('out')
    ap.add_argument('--pages'); ap.add_argument('--layout')
    ap.add_argument('--font'); ap.add_argument('--size', type=int, default=30)
    ap.add_argument('--start', type=int, default=1); ap.add_argument('--ink')
    ap.add_argument('--width', type=int, default=1920); ap.add_argument('--title', action='store_true')
    ap.add_argument('--backdrop', help='a game shot: the background is a held-book cut-out laid over it')
    ap.add_argument('--hold', type=float, default=0.8, help="the held book's height, as a fraction of the screen")
    a = ap.parse_args()

    src = Image.open(a.background)
    place = None
    if a.backdrop:                                   # the held book, over the world (design ruling, 2026-11-30)
        shot = Image.open(a.backdrop).convert('RGB')
        bg = shot.resize((a.width, round(shot.height * a.width / shot.width)), Image.LANCZOS)
        W, H = bg.size
        bh = round(a.hold * H)
        bw = round(src.width * bh / src.height)
        if bw > 0.96 * W:
            bw = round(0.96 * W); bh = round(src.height * bw / src.width)
        book = src.convert('RGBA').resize((bw, bh), Image.LANCZOS)
        bx, by = (W - bw) // 2, H - bh - round(0.02 * H)
        bg.paste(book, (bx, by), book)
        place = (bx / W, by / H, bw / W, bh / H)
    else:
        bg = src.convert('RGB')
        bg = bg.resize((a.width, round(bg.height * a.width / bg.width)), Image.LANCZOS)
        W, H = bg.size
    book = yaml.safe_load(open(a.book, encoding='utf-8'))
    pars = [p.strip() for p in re.split(r'\n\s*\n', book['text']) if p.strip()][a.start - 1:]

    mask = Image.new('L', (W, H), 0)
    d = ImageDraw.Draw(mask)
    lay = json.load(open(a.layout or os.path.splitext(a.background)[0] + '.docview.json', encoding='utf-8'))         if (a.layout or not a.pages) else {}
    pages = [[float(v) for v in r.split(',')] for r in a.pages.split(';')] if a.pages else lay['rects']
    if place:                                         # the cut-out's rects, onto the screen
        px, py, pw, ph = place
        pages = [[px + r[0] * pw, py + r[1] * ph, px + r[2] * pw, py + r[3] * ph] for r in pages]
    a.font = a.font or lay.get('font', 'garamond')
    a.ink = a.ink or lay.get('ink', '#2A211B')
    reg, ita = (os.path.join(ART, 'fonts', f) for f in FONTS[a.font])
    f_r, f_i = ImageFont.truetype(reg, a.size), ImageFont.truetype(ita, a.size)
    lead = round(a.size * 1.38)
    sp = f_r.getlength(' ')
    queue = [('title', book.get('title', ''))] if a.title else []
    queue += [('par', p) for p in pars]
    for x0, y0, x1, y1 in pages:
        X0, Y0, X1, Y1 = x0 * W, y0 * H, x1 * W, y1 * H
        y = Y0
        while queue and y + lead <= Y1:
            kind, p = queue[0]
            if kind == 'title':
                ft = ImageFont.truetype(ita, round(a.size * 1.15))
                tl, cur = [], ''
                for w in p.split():                                   # wrapped and centred
                    if cur and ft.getlength(cur + ' ' + w) > X1 - X0:
                        tl.append(cur)
                        cur = w
                    else:
                        cur = (cur + ' ' + w).strip()
                tl.append(cur)
                for t in tl:
                    d.text(((X0 + X1) / 2, y), t, font=ft, fill=255, anchor='ma')
                    y += lead * 1.1
                y += lead
                queue.pop(0)
                continue
            if p == '---':
                d.text(((X0 + X1) / 2, y + lead * 0.2), '*   *   *', font=f_r, fill=255, anchor='ma')
                y += lead * 1.5
                queue.pop(0)
                continue
            words = runs(p) if isinstance(p, str) else p
            line, lw, first = [], 0.0, isinstance(p, str)
            indent = a.size * 1.2 if first else 0.0
            i = 0
            while i < len(words) and y + lead <= Y1:
                w, it = words[i]
                wl = (f_i if it else f_r).getlength(w)
                if line and indent + lw + sp + wl > X1 - X0:
                    gap = sp + (X1 - X0 - indent - lw) / max(len(line) - 1, 1)      # justified
                    x = X0 + indent
                    for ww, wit, wwl in line:
                        d.text((x, y), ww, font=f_i if wit else f_r, fill=255)
                        x += wwl + gap
                    y += lead
                    line, lw, indent = [], 0.0, 0.0
                    continue
                lw += (sp if line else 0) + wl
                line.append((w, it, wl))
                i += 1
            if i >= len(words) and line and y + lead <= Y1:                     # the paragraph's last line, ragged
                x = X0 + indent
                for ww, wit, wwl in line:
                    d.text((x, y), ww, font=f_i if wit else f_r, fill=255)
                    x += wwl + sp
                y += lead
                queue.pop(0)
                y += lead * 0.25
            else:                                                            # carried over to the next page
                rest = [(ww, wit) for ww, wit, _ in line] + words[i:]
                queue[0] = ('par', rest)
                break
    ink = tuple(int(a.ink[k:k + 2], 16) for k in (1, 3, 5))
    m = mask.point(lambda v: v * 0.92)
    inked = Image.composite(Image.new('RGB', (W, H), ink), Image.new('RGB', (W, H), (255, 255, 255)), m)
    from PIL import ImageChops
    out = ImageChops.multiply(bg, inked)
    out.save(a.out, quality=90)
    print('wrote', a.out, out.size)


if __name__ == '__main__':
    main()
