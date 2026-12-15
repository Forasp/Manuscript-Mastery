#!/usr/bin/env python3
"""Per-book cover compositor: book YAML (writing/books, schema 1) -> textures
laid out on the shared book UVs (art/kit_spec.json `uv_layouts`).

For each book it writes art/textures/books/<id>_{basecolor,normal,orm}.png
(+ _emissive.png for strata III and IV) at the layout's texture size:

  * base material from the binding text (leather, cloth, vellum, boards...)
    tinted to `physical.colour`, tiled at real-world scale;
  * era cues from `date.year`: bosses and blind tooling (medieval), gilt
    panels and raised bands (renaissance), lettering-pieces and sprinkled
    edges (18th c.), blocked cloth (19th c.), plain printed cloth (modern);
  * the spine: legible `spine` text, the stratum band (colour + pattern from
    kit_spec.json `stratum`) and a library call-number label at the foot;
  * condition: worn / torn / burned / water-damaged;
  * stratum tells: shifting gilt (I), glowing inlay (III), ember cracks (IV).

Usage
    book_covers.py writing/books/**/*.yaml           # books
    book_covers.py --blanks                          # one neutral blank per form
    book_covers.py --sheet out.png <ids or yaml...>  # review sheet
Deterministic: the same YAML always gives the same pixels (seeded by id).
"""
import argparse
import glob
import hashlib
import json
import math
import os
import random
import re
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import texture_tool as tt  # noqa: E402  (shared normal/AO helpers)

SPEC = json.load(open(os.path.join(ART, 'kit_spec.json'), encoding='utf-8'))
MATS = json.load(open(os.path.join(ART, 'textures', 'materials.json'), encoding='utf-8'))['materials']
MATDIR = os.path.join(ART, 'textures', 'materials')
OUT = os.path.join(ART, 'textures', 'books')
SS = 2                       # supersampling factor
ROMAN = ['0', 'I', 'II', 'III', 'IV']
FORM_KEY = {'': 'o', 'o': 'o', 'q': 'q', 'f': 'f', 's': 's', 't': 't', 'c': 'q'}

FONTDIR = os.path.join(ART, 'fonts')
FONTS = {   # kind -> (file under art/fonts, weight for variable fonts). All SIL OFL; licences beside them.
    'serif': ('ebgaramond/EBGaramond[wght].ttf', 400),
    'serif_bold': ('ebgaramond/EBGaramond[wght].ttf', 700),
    'serif_italic': ('ebgaramond/EBGaramond-Italic[wght].ttf', 400),
    'fell': ('imfellenglish/IMFeENrm28P.ttf', None),          # 17th-c. English types
    'fell_sc': ('imfellenglishsc/IMFeENsc28P.ttf', None),
    'display': ('cormorant/Cormorant[wght].ttf', 600),         # Victorian display titles
    'baskerville': ('librebaskerville/LibreBaskerville[wght].ttf', 700),
    'gothic': ('unifrakturmaguntia/UnifrakturMaguntia-Book.ttf', None),
    'uncial': ('uncialantiqua/UncialAntiqua-Regular.ttf', None),
    'roman': ('cinzel/Cinzel[wght].ttf', 600),                 # inscriptional capitals
    'future': ('spacegrotesk/SpaceGrotesk[wght].ttf', 500),
    'label': ('courierprime/CourierPrime-Bold.ttf', None),     # typed library labels
    # the keepers' hands (writing/bible/glossary.md "Hands"); same faces as project/assets/fonts.json
    'hand_green': ('kalam/Kalam-Regular.ttf', None),            # the Green Hand: slanted, its 4 open at the top
    'hand_flett': ('architectsdaughter/ArchitectsDaughter-Regular.ttf', None),   # pencil logbook hand, 4 closed
    'hand_tull': ('cedarvillecursive/Cedarville-Cursive.ttf', None),            # loops and flourishes
    'hand_yusuf': ('caveat/Caveat[wght].ttf', 400),            # a copyist's quick hand
    'hand_jaladri': ('gochihand/GochiHand-Regular.ttf', None),  # fine, rounded
    'hand_wen': ('kaushanscript/KaushanScript-Regular.ttf', None),   # brush
}
_FONT_CACHE = {}


def title_kind(era, stratum, bold=False):
    """The face a book's lettering is set in: by stratum first (Legendary,
    Projected and Severed books look like nothing on our shelves), then era."""
    if stratum == 3:
        return 'future'
    if stratum == 4:
        return 'gothic'
    if stratum == 1:
        return 'uncial' if era in ('mythic', 'ancient', 'medieval') else 'roman'
    return {'mythic': 'roman', 'ancient': 'roman', 'medieval': 'gothic', 'renaissance': 'fell_sc',
            'georgian': 'fell_sc', 'victorian': 'display', 'modern': 'baskerville'}.get(
        era, 'serif_bold' if bold else 'serif')


COLOUR_NAMES = {
    'oxblood': '#5E2A22', 'red': '#7A2A22', 'crimson': '#8A1E24', 'scarlet': '#9A2A20',
    'brown': '#5A3A24', 'tan': '#9A6E44', 'calf': '#7A5232', 'black': '#241E1C',
    'green': '#2F4A3A', 'olive': '#55552E', 'blue': '#2A3A5A', 'navy': '#1E2840',
    'purple': '#4A2A48', 'violet': '#4A2A58', 'grey': '#5A5856', 'gray': '#5A5856',
    'cream': '#D9C7A0', 'white': '#DCD2BC', 'ivory': '#E3D6B4', 'ochre': '#A6782E',
    'yellow': '#B08A30', 'gold': '#B08A30', 'teal': '#2E5A56', 'ash': '#6A6460',
    'terracotta': '#9A5A3A', 'clay': '#9A6A48', 'slate': '#4A4E52', 'bone': '#D8CCB0',
}
BINDINGS = [   # (keywords, base material, default colour); first match wins, so
    # covering materials come before fittings ("leather over boards, brass bosses" is leather)
    (('vellum', 'parchment', 'limp', 'papyrus', 'paper', 'wrapper', 'wrappers', 'card', 'laminate', 'glass'), 'vellum', '#D9C7A0'),
    (('cloth', 'buckram', 'linen', 'silk', 'velvet', 'canvas', 'felt', 'batik'), 'cloth', '#2F4A3A'),
    (('calf', 'leather', 'morocco', 'goat', 'sheep', 'roan', 'russia', 'skin', 'hide'), 'leather', '#5E2A22'),
    (('clay', 'terracotta', 'stone', 'slate', 'wax'), 'plaster', '#9A6A48'),
    (('wood', 'oak', 'cedar'), 'wood_dark', '#3B2618'),
    (('brass', 'metal', 'copper', 'bronze', 'iron', 'steel', 'tin'), 'brass', '#A6823F'),
]
GILT = np.array([0.80, 0.63, 0.24])
GILT_HEX = '#CBA040'


# ------------------------------------------------------------------ utils --
def hex_rgb(h):
    h = h.lstrip('#')
    return np.array([int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)], dtype=np.float32)


def font(kind, px):
    """Shipped OFL fonts only (art/fonts). Never system fonts: covers ship."""
    key = (kind, max(int(px), 6))
    if key not in _FONT_CACHE:
        rel, weight = FONTS[kind]
        f = ImageFont.truetype(os.path.join(FONTDIR, rel), key[1])
        if weight is not None:
            try:
                f.set_variation_by_axes([weight])
            except (OSError, ValueError):
                pass
        _FONT_CACHE[key] = f
    return _FONT_CACHE[key]


def era_of(year):
    if year is None:
        return 'mythic'
    if year < 500:
        return 'ancient'
    if year < 1450:
        return 'medieval'
    if year < 1650:
        return 'renaissance'
    if year < 1830:
        return 'georgian'
    if year < 1920:
        return 'victorian'
    return 'modern'


def material_for(book):
    phys = book.get('physical') or {}
    base_mat, base_col = 'leather', '#5E2A22'
    # the binding text decides; the cover text only if the binding names nothing
    # (whole words, so "copper letters" on a cover never makes a brass book)
    for text in (str(phys.get('binding', '')).lower(), str(phys.get('cover', '')).lower()):
        words = set(re.findall(r'[a-z]+', text))
        hit = next(((mat, col) for keys, mat, col in BINDINGS if words & set(keys)), None)
        if hit:
            base_mat, base_col = hit
            break
    form = FORM_KEY.get(book.get('form', ''), 'o')
    if form == 't' and base_mat not in ('plaster', 'brass', 'wood_dark'):
        base_mat, base_col = 'plaster', '#9A6A48'
    if form == 's':
        base_mat = 'vellum' if base_mat in ('leather', 'cloth') else base_mat
    colour = phys.get('colour')
    if colour:
        c = str(colour).strip().lower()
        if c.startswith('#'):
            base_col = c
        else:
            for word in c.replace('-', ' ').split():
                if word in COLOUR_NAMES:
                    base_col = COLOUR_NAMES[word]
    return base_mat, base_col


def call_number(book):
    s = book.get('stratum', 0)
    form = book.get('form', '') or ''
    parts = [ROMAN[s] if isinstance(s, int) and 0 <= s <= 4 else str(s),
             f"{book.get('class', 0)}.{int(book.get('division', 0)):02d}",
             str(book.get('mark', '???'))]
    if form:
        parts.append(form)
    st = book.get('set') or {}
    if isinstance(st, dict) and st.get('index'):          # sets show their volume (writing: ` · v.N`)
        parts.append(f"v.{st['index']}")
    return parts


# -------------------------------------------------------------- the canvas --
class Canvas:
    """Material layers at SS x the output size; regions draw in metres."""

    def __init__(self, px):
        self.px = px * SS
        n = self.px
        self.col = np.zeros((n, n, 3), np.float32)
        self.hgt = np.full((n, n), 0.5, np.float32)
        self.rough = np.full((n, n), 0.7, np.float32)
        self.metal = np.zeros((n, n), np.float32)
        self.emis = np.zeros((n, n, 3), np.float32)

    def fill_material(self, mat, tint_hex, rect, phys_w, phys_h, rng, tint=0.75):
        """Tile a material over rect (pixel box) at real-world scale and tint
        it, keeping the painted value structure."""
        m = MATS[mat]
        base = tt.load_rgb(os.path.join(MATDIR, f'{mat}_basecolor.png'))
        orm = tt.load_rgb(os.path.join(MATDIR, f'{mat}_orm.png'))
        x0, y0, x1, y1 = rect
        w, h = x1 - x0, y1 - y0
        tile = m['tile_m']
        # pixel -> texture coordinate at real scale, random offset per book
        ox, oy = rng.random(), rng.random()
        us = (ox + np.arange(w) / w * phys_w / tile) % 1.0
        vs = (oy + np.arange(h) / h * phys_h / tile) % 1.0
        iy = (vs * base.shape[0]).astype(int)[:, None]
        ix = (us * base.shape[1]).astype(int)[None, :]
        b = base[iy, ix]
        lum = tt.luminance(b)[..., None]
        target = hex_rgb(tint_hex)
        mean = max(float(lum.mean()), 1e-3)
        tinted = target * (lum / mean) ** 1.1
        self.col[y0:y1, x0:x1] = np.clip(b * (1 - tint) + tinted * tint, 0, 1)
        self.rough[y0:y1, x0:x1] = orm[iy, ix][..., 1]
        self.metal[y0:y1, x0:x1] = orm[iy, ix][..., 2]
        self.hgt[y0:y1, x0:x1] = 0.5 + (lum[..., 0] - mean) * 0.6

    def paint(self, mask, col=None, alpha=1.0, height=None, rough=None, metal=None, emis=None):
        a = (np.asarray(mask, np.float32) / 255.0) * alpha
        a3 = a[..., None]
        if col is not None:
            c = hex_rgb(col) if isinstance(col, str) else np.asarray(col, np.float32)
            self.col = self.col * (1 - a3) + c * a3
        if height is not None:
            self.hgt = self.hgt * (1 - a) + height * a
        if rough is not None:
            self.rough = self.rough * (1 - a) + rough * a
        if metal is not None:
            self.metal = self.metal * (1 - a) + metal * a
        if emis is not None:
            e = hex_rgb(emis) if isinstance(emis, str) else np.asarray(emis, np.float32)
            self.emis = np.maximum(self.emis, e * a3)

    def multiply(self, mask, factor):
        a = (np.asarray(mask, np.float32) / 255.0)[..., None]
        self.col = self.col * (1 - a + a * factor)

    def mask(self):
        return Image.new('L', (self.px, self.px), 0)

    def save(self, stem, need_emissive):
        n = self.px // SS

        def down(a):
            if a.ndim == 2:
                im = Image.fromarray(np.clip(a * 255 + 0.5, 0, 255).astype(np.uint8), 'L')
            else:
                im = Image.fromarray(np.clip(a * 255 + 0.5, 0, 255).astype(np.uint8), 'RGB')
            return np.asarray(im.resize((n, n), Image.LANCZOS), np.float32) / 255.0

        col = down(self.col)
        hgt = down(self.hgt)
        nrm = tt.normal_from_height(hgt, 10.0)
        ao = np.ones_like(hgt)                              # no baked AO (design ruling, 2026-12-07: no baked lighting)
        orm = np.stack([ao, down(self.rough), down(self.metal)], axis=-1)
        tt.save_rgb(col, stem + '_basecolor.png')
        tt.save_rgb(nrm, stem + '_normal.png')
        tt.save_rgb(orm, stem + '_orm.png')
        if need_emissive:
            tt.save_rgb(down(self.emis), stem + '_emissive.png')
        elif os.path.exists(stem + '_emissive.png'):
            os.remove(stem + '_emissive.png')


WORDS = [True]        # off while a stand-in is painted (compose)


class Region:
    """Maps physical coordinates (metres, origin top-left, as you look at
    the face) into a pixel rect. Non-uniform scale is fine: the mesh UVs
    stretch the same way, so it cancels out in-game."""

    def __init__(self, canvas, frac, phys_w, phys_h):
        n = canvas.px
        self.rect = (int(frac[0] * n), int(frac[1] * n), int(frac[2] * n), int(frac[3] * n))
        self.w_m, self.h_m = phys_w, phys_h
        self.sx = (self.rect[2] - self.rect[0]) / phys_w
        self.sy = (self.rect[3] - self.rect[1]) / phys_h

    def p(self, x, y):
        return (self.rect[0] + x * self.sx, self.rect[1] + y * self.sy)

    def box(self, x0, y0, x1, y1):
        a, b = self.p(x0, y0), self.p(x1, y1)
        return [a[0], a[1], b[0], b[1]]

    def text(self, canvas_mask, s, cx, cy, size_m, kind='serif', max_w=None, rotate=0, fill=255):
        """Draw text centred at (cx, cy) metres, cap height ~size_m, keeping
        the glyphs' true proportions in physical space. Nothing on a stand-in: it belongs to no book, so it has no words."""
        if not WORDS[0]:
            return
        ppm = 4000.0                                  # working resolution
        f = font(kind, size_m * ppm)
        tmp = Image.new('L', (8, 8))
        bb = ImageDraw.Draw(tmp).textbbox((0, 0), s, font=f)
        tw, th = bb[2] - bb[0], bb[3] - bb[1]
        if max_w and tw / ppm > max_w:
            scale = max_w / (tw / ppm)
            f = font(kind, size_m * ppm * scale)
            bb = ImageDraw.Draw(tmp).textbbox((0, 0), s, font=f)
            tw, th = bb[2] - bb[0], bb[3] - bb[1]
        im = Image.new('L', (tw + 8, th + 8), 0)
        ImageDraw.Draw(im).text((4 - bb[0], 4 - bb[1]), s, font=f, fill=fill)
        if rotate:
            im = im.rotate(rotate, expand=True, resample=Image.BICUBIC)
        w_m, h_m = im.width / ppm, im.height / ppm
        a = self.p(cx - w_m / 2, cy - h_m / 2)
        tw_px = max(int(w_m * self.sx), 1)
        th_px = max(int(h_m * self.sy), 1)
        im = im.resize((tw_px, th_px), Image.LANCZOS)
        canvas_mask.paste(im, (int(a[0]), int(a[1])), im)
        return w_m, h_m


def draw_rect(mask, r, box, width_m=None, fill=255):
    d = ImageDraw.Draw(mask)
    if width_m is None:
        d.rectangle(box, fill=fill)
    else:
        wpx = max(1, int(width_m * (r.sx + r.sy) / 2))
        d.rectangle(box, outline=fill, width=wpx)


# --------------------------------------------------------------- the codex --
def wear(cv, regions, rng, condition):
    """Edge rub, dust and damage, scaled by condition."""
    amt = {'pristine': 0.0, 'sound': 0.35, 'worn': 0.8, 'torn': 0.9,
           'burned': 0.7, 'water-damaged': 0.6}.get(condition, 0.35)
    for r in regions:
        x0, y0, x1, y1 = r.rect
        h, w = y1 - y0, x1 - x0
        yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
        edge = np.minimum(np.minimum(xx, w - 1 - xx) / max(w, 1), np.minimum(yy, h - 1 - yy) / max(h, 1))
        rub = np.clip(1.0 - edge / 0.06, 0, 1) ** 2 * amt
        noise = np.asarray(Image.effect_noise((w, h), 60).convert('L'), np.float32) / 255.0
        rub *= 0.5 + noise
        sl = (slice(y0, y1), slice(x0, x1))
        cv.col[sl] = cv.col[sl] * (1 - rub[..., None] * 0.35) + np.array([0.78, 0.66, 0.50]) * rub[..., None] * 0.35
        cv.rough[sl] = np.clip(cv.rough[sl] + rub * 0.15, 0, 1)
        # head dust: a soft grey film near the top
        dust = np.clip(1 - yy / (h * 0.25), 0, 1) * 0.18 * (0.3 + amt)
        cv.col[sl] = cv.col[sl] * (1 - dust[..., None]) + np.array([0.55, 0.52, 0.48]) * dust[..., None]
    if condition == 'burned':
        for r in regions:
            m = Image.new('L', (cv.px, cv.px), 0)
            d = ImageDraw.Draw(m)
            for _ in range(3):
                cx = rng.uniform(r.rect[0], r.rect[2]); cy = r.rect[3] - rng.uniform(0, (r.rect[3] - r.rect[1]) * 0.3)
                rad = rng.uniform(0.15, 0.35) * (r.rect[2] - r.rect[0])
                d.ellipse([cx - rad, cy - rad, cx + rad, cy + rad], fill=255)
            from PIL import ImageFilter
            m = m.filter(ImageFilter.GaussianBlur(cv.px / 60))
            clip = Image.new('L', m.size, 0)
            ImageDraw.Draw(clip).rectangle(r.rect, fill=255)
            m = Image.fromarray((np.asarray(m, np.float32) * np.asarray(clip, np.float32) / 255).astype(np.uint8))
            cv.paint(m, '#1A1210', alpha=0.85, rough=0.95, height=0.45)
    if condition == 'water-damaged':
        from PIL import ImageFilter
        for r in regions:
            m = Image.new('L', (cv.px, cv.px), 0)
            d = ImageDraw.Draw(m)
            y = r.rect[1] + (r.rect[3] - r.rect[1]) * rng.uniform(0.55, 0.75)
            d.rectangle([r.rect[0], y, r.rect[2], r.rect[3]], fill=255)
            m = m.filter(ImageFilter.GaussianBlur(cv.px / 200))
            cv.multiply(m, 0.82)
            line = Image.new('L', m.size, 0)
            ImageDraw.Draw(line).line([(r.rect[0], y), (r.rect[2], y)], fill=255, width=max(2, cv.px // 300))
            cv.multiply(line.filter(ImageFilter.GaussianBlur(2)), 0.6)


def ornament_front(cv, r, era, stratum, rng, gilt_ok, title):
    """Board decoration by era. r: the front (or back) region, in metres."""
    W, H = r.w_m, r.h_m
    m_blind, m_gilt = cv.mask(), cv.mask()
    if era in ('ancient', 'mythic', 'medieval'):
        draw_rect(m_blind, r, r.box(0.012, 0.012, W - 0.012, H - 0.012), 0.002)
        draw_rect(m_blind, r, r.box(0.020, 0.020, W - 0.020, H - 0.020), 0.0015)
        d = ImageDraw.Draw(m_blind)                      # diagonal lattice
        step = W / 4
        wpx = max(2, int(0.0022 * r.sx))
        for i in range(-4, 9):
            a = r.p(0.02 + i * step, 0.02); b = r.p(0.02 + i * step + (H - 0.04), H - 0.02)
            d.line([a, b], fill=255, width=wpx)
            a = r.p(0.02 + i * step, H - 0.02); b = r.p(0.02 + i * step + (H - 0.04), 0.02)
            d.line([a, b], fill=255, width=wpx)
        inner = Image.new('L', m_blind.size, 0)
        ImageDraw.Draw(inner).rectangle(r.box(0.020, 0.020, W - 0.020, H - 0.020), fill=255)
        m_blind = Image.fromarray((np.asarray(m_blind, np.float32) * (np.asarray(inner, np.float32) / 255
                                   + (np.asarray(m_blind) > 0) * 0)).astype(np.uint8))
        draw_rect(m_blind, r, r.box(0.012, 0.012, W - 0.012, H - 0.012), 0.002)
        cv.paint(m_blind, None, height=0.25)
        cv.multiply(m_blind, 0.55)
        # corner bosses and a centre boss
        mb = cv.mask(); d = ImageDraw.Draw(mb)
        for (cx, cy) in ((0.03, 0.03), (W - 0.03, 0.03), (0.03, H - 0.03), (W - 0.03, H - 0.03), (W / 2, H / 2)):
            rr = 0.009 if (cx, cy) != (W / 2, H / 2) else 0.013
            d.ellipse(r.box(cx - rr, cy - rr, cx + rr, cy + rr), fill=255)
        cv.paint(mb, '#8C6A30', height=0.95, rough=0.4, metal=1.0)
        return
    if era in ('renaissance', 'georgian'):
        draw_rect(m_gilt, r, r.box(0.010, 0.010, W - 0.010, H - 0.010), 0.0012)
        draw_rect(m_gilt, r, r.box(0.014, 0.014, W - 0.014, H - 0.014), 0.0006)
        if era == 'renaissance':
            d = ImageDraw.Draw(m_gilt)                   # central lozenge
            cx, cy, a, b = W / 2, H / 2, W * 0.22, H * 0.20
            d.polygon([r.p(cx, cy - b), r.p(cx + a, cy), r.p(cx, cy + b), r.p(cx - a, cy)], outline=255,
                      width=max(1, int(0.0015 * r.sx)))
            d.ellipse(r.box(cx - 0.008, cy - 0.008, cx + 0.008, cy + 0.008), fill=255)
            for (qx, qy) in ((0.03, 0.03), (W - 0.03, 0.03), (0.03, H - 0.03), (W - 0.03, H - 0.03)):
                d.ellipse(r.box(qx - 0.004, qy - 0.004, qx + 0.004, qy + 0.004), fill=255)
    elif era == 'victorian':
        draw_rect(m_gilt, r, r.box(0.008, 0.008, W - 0.008, H - 0.008), 0.0010)
        mt = cv.mask()
        r.text(mt, title.upper(), W / 2, H * 0.30, 0.010, title_kind(era, stratum, True), max_w=W * 0.8)
        cv.paint(mt, GILT_HEX if gilt_ok else '#1E1A18', height=0.35, rough=0.35 if gilt_ok else 0.8,
                 metal=1.0 if gilt_ok else 0.0)
        cv.paint(m_blind, None)
    elif era == 'modern':
        mt = cv.mask()
        r.text(mt, title, W / 2, H * 0.28, 0.009, title_kind(era, stratum), max_w=W * 0.8)
        cv.paint(mt, '#E6DCC4', height=0.42, rough=0.8)
    if gilt_ok:
        cv.paint(m_gilt, GILT_HEX, height=0.35, rough=0.3, metal=1.0)
    else:
        cv.paint(m_gilt, None, height=0.35)
        cv.multiply(m_gilt, 0.7)


def stratum_tell(cv, regions, stratum, rng, still=False):
    """III: glowing inlay lines; IV: ember cracks. Both emissive, except a
    still III book (writing: `still: true`), whose inlay is dull and dark."""
    st = SPEC['stratum'][ROMAN[stratum]]
    if stratum == 3:
        for r in regions:
            m = cv.mask(); d = ImageDraw.Draw(m)
            W, H = r.w_m, r.h_m
            wpx = max(1, int(0.0010 * r.sx))
            for _ in range(5):
                x, y = rng.uniform(0.02, W - 0.02), rng.uniform(H * 0.45, H - 0.02)
                pts = [r.p(x, y)]
                for _ in range(4):
                    if rng.random() < 0.5:
                        x = min(max(x + rng.choice((-1, 1)) * rng.uniform(0.01, 0.04), 0.015), W - 0.015)
                    else:
                        y = min(max(y + rng.choice((-1, 1)) * rng.uniform(0.01, 0.05), H * 0.42), H - 0.015)
                    pts.append(r.p(x, y))
                d.line(pts, fill=255, width=wpx)
                d.ellipse([pts[-1][0] - wpx * 1.5, pts[-1][1] - wpx * 1.5, pts[-1][0] + wpx * 1.5, pts[-1][1] + wpx * 1.5], fill=255)
            cv.paint(m, '#8C96A6' if still else '#9FB8E8', height=0.40, rough=0.25, metal=0.6,
                     emis=None if still else st['emissive'])
    elif stratum == 4:
        for r in regions:
            m = cv.mask(); d = ImageDraw.Draw(m)
            W, H = r.w_m, r.h_m
            wpx = max(1, int(0.0008 * r.sx))
            for _ in range(4):
                x, y = rng.uniform(0, W), rng.uniform(0, H)
                pts = [r.p(x, y)]
                for _ in range(6):
                    x += rng.uniform(-0.02, 0.02); y += rng.uniform(-0.025, 0.025)
                    pts.append(r.p(min(max(x, 0), W), min(max(y, 0), H)))
                d.line(pts, fill=255, width=wpx)
            cv.paint(m, '#3A0E08', height=0.35, rough=0.9, emis=st['emissive'])


def glows_by_stratum(book, stratum):
    return stratum == 4 or (stratum == 3 and not book.get('still'))


STILL_BAND = '#5F6E86'          # Stratum III whose future became impossible: dulled, no glow
RUBBED_TINT = 0.55              # bare leather where the band was rubbed off


def band_style(stratum, still=False):
    st = dict(SPEC['stratum'][ROMAN[stratum]])
    if still and stratum == 3:
        st.update(band=STILL_BAND, emissive=None)
    return st


def spine_band(cv, r, stratum, y0, y1, state='identified', still=False):
    """The stratum band (keepers-order.md § 1): colour, pattern and a small
    blind-tooled Roman numeral. state='rubbed' is the unidentified look:
    bare, lighter leather with no colour, pattern, numeral or glow."""
    W = r.w_m
    m = cv.mask()
    ImageDraw.Draw(m).rectangle(r.box(0, y0, W, y1), fill=255)
    if state == 'rubbed':
        x0, ya, x1, yb = (int(v) for v in r.box(0, y0, W, y1))
        reg = cv.col[ya:yb, x0:x1]
        cv.col[ya:yb, x0:x1] = reg * (1 - RUBBED_TINT) + (reg * 0.6 + np.array([0.55, 0.42, 0.30]) * 0.4) * RUBBED_TINT * 1.25
        cv.rough[ya:yb, x0:x1] = np.clip(cv.rough[ya:yb, x0:x1] + 0.15, 0, 1)
        cv.paint(m, None, height=0.52)
        return
    st = band_style(stratum, still)
    metal = st.get('metal', 0.0)
    cv.paint(m, st['band'], height=0.58, rough=0.35 if metal else 0.6, metal=metal)
    pat = st['pattern']
    m2 = cv.mask(); d = ImageDraw.Draw(m2)
    wpx = max(1, int(0.0008 * r.sy))
    if pat == 'gilt_rules':
        for yy in (y0 + 0.0015, y1 - 0.0015):
            d.line([r.p(0, yy), r.p(W, yy)], fill=255, width=wpx)
        cv.paint(m2, '#F0D27A', rough=0.2, metal=1.0, height=0.62)
    elif pat == 'split':
        ym = (y0 + y1) / 2
        d.rectangle(r.box(0, ym - 0.0015, W, ym + 0.0015), fill=255)
        cv.paint(m2, '#1E1A18', height=0.50)
    elif pat == 'circuit':
        n = 4
        for i in range(n):                     # dots stay left of the numeral
            x = W * 0.62 * (i + 0.5) / n
            d.ellipse(r.box(x - 0.0012, (y0 + y1) / 2 - 0.0012, x + 0.0012, (y0 + y1) / 2 + 0.0012), fill=255)
        d.line([r.p(0, (y0 + y1) / 2), r.p(W * 0.64, (y0 + y1) / 2)], fill=255, width=wpx)
        cv.paint(m2, '#CFE0FF' if st.get('emissive') else '#8C96A6', emis=st.get('emissive'), height=0.62)
    elif pat == 'scorched':
        pts = [r.p(0, y1)]
        for i in range(9):
            pts.append(r.p(W * (i + 0.5) / 9, y1 - (0.003 if i % 2 else 0.0)))
        pts.append(r.p(W, y1))
        d.line(pts, fill=255, width=wpx * 2)
        cv.paint(m2, '#2A0A06', emis=st.get('emissive'), height=0.45)
    # the tooled numeral: blind (pressed, darker), small, at the band's right end
    mn = cv.mask()
    r.text(mn, ROMAN[stratum], W * 0.78, (y0 + y1) / 2, (y1 - y0) * 0.55, 'roman', max_w=W * 0.3)
    cv.paint(mn, None, height=0.40)
    cv.multiply(mn, 0.62)


def label_line_h(W, H):
    # labels grow a little with the book so folio labels stay legible
    return min(0.0065 * max(1.0, H / 0.23) ** 0.8, (W * 0.76) * 0.45)


def call_label(cv, r, parts, y_top, kind_box=True):
    """Paper library label with the call number stacked, as on real spines."""
    W = r.w_m
    pad = W * 0.12
    lines = parts
    line_h = label_line_h(W, r.h_m)
    h = line_h * 1.35 * len(lines) + line_h * 0.6
    m = cv.mask()
    ImageDraw.Draw(m).rounded_rectangle(r.box(pad, y_top, W - pad, y_top + h), radius=3 * SS, fill=255)
    cv.paint(m, '#E8DFC6', height=0.62, rough=0.92, metal=0.0)
    mt = cv.mask()
    y = y_top + line_h * 0.9
    for s in lines:
        r.text(mt, s, W / 2, y, line_h, 'label', max_w=W - 2 * pad - 0.002)
        y += line_h * 1.35
    cv.paint(mt, '#1B1714', height=0.58, rough=0.9)
    return y_top + h


COVER_ART = os.path.join(ART, 'textures', 'cover_art')
COVER_MANIFEST = os.path.join(ART, 'books', 'cover_art', 'manifest.json')
GLOW_WORDS = ('glow', 'glowing', 'lit from within', 'luminous', 'shines', 'gleam')


def cover_art_for(book):
    """(PIL image, manifest entry) when generated cover art exists for this book.
    A manifest entry with `art` uses that shared painting instead of its own
    (the epilogue wing's identical house fair copies share one board)."""
    entry = {}
    if os.path.exists(COVER_MANIFEST):
        entry = json.load(open(COVER_MANIFEST, encoding='utf-8')).get(book['id'], {})
    stem = entry.get('art') or book['id']
    path = next((os.path.join(COVER_ART, stem + e) for e in ('.jpg', '.png')
                 if os.path.exists(os.path.join(COVER_ART, stem + e))), None)
    if path is None:
        return None, {}
    art = Image.open(path).convert('RGB')
    for box in entry.get('erase', []):
        art = erase_marks(art, box)
    return art, entry


def erase_marks(art, box):
    """Paint out marks the model drew where lettering belongs (a red numeral
    it was told to leave blank), so the overlay sets the right text instead
    of fighting a painted one. `box` is {"rect": [x0, y0, x1, y1] (fractions),
    "hue": "red" | "dark" | "all"}. Masked pixels are refilled with a smooth
    fill from their surroundings plus texture borrowed from a nearby patch of
    the same board, feathered in. The generated source stays untouched."""
    from PIL import ImageFilter
    a = np.asarray(art, np.float32)
    h, w = a.shape[:2]
    x0, y0, x1, y1 = [int(round(v * s)) for v, s in zip(box['rect'], (w, h, w, h))]
    R, G, B = a[..., 0], a[..., 1], a[..., 2]
    hue = box.get('hue', 'red')
    if hue == 'red':
        m = (R - G > 30) & (R > G * 1.25) & (R > B * 1.35)
    elif hue == 'dark':
        lum = 0.3 * R + 0.59 * G + 0.11 * B
        m = lum < np.median(lum[y0:y1, x0:x1]) - 40
    else:
        m = np.ones((h, w), bool)
    keep = np.zeros((h, w), bool)
    keep[y0:y1, x0:x1] = True
    m &= keep
    if not m.any():
        return art
    mi = Image.fromarray((m * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(9))
    M = np.asarray(mi, np.float32) / 255.0
    F = np.asarray(mi.filter(ImageFilter.GaussianBlur(4)), np.float32)[..., None] / 255.0
    known = 1.0 - M
    def blur(arr, r):                    # three box passes ~ a Gaussian; PIL can't blur float images
        k = max(1, int(r))
        out = arr.astype(np.float32)
        for _ in range(3):
            for ax in (0, 1):
                p = np.pad(out, [(k + 1, k) if i == ax else (0, 0) for i in range(2)], mode='edge')
                c = np.cumsum(p, axis=ax)
                out = (np.take(c, range(2 * k + 1, c.shape[ax]), axis=ax) - np.take(c, range(0, c.shape[ax] - 2 * k - 1), axis=ax)) / (2 * k + 1)
        return out
    smooth = None
    for r in (30, 90, 240):              # coarser until every masked pixel has known neighbours
        wgt = blur(known, r)
        s = np.stack([blur(a[..., c] * known, r) for c in range(3)], -1) / np.maximum(wgt, 1e-6)[..., None]
        if smooth is None:
            smooth, have = s, wgt > 0.05
        else:
            smooth = np.where(have[..., None], smooth, s)
            have |= wgt > 0.05
        if have[M > 0].all():
            break
    bw = x1 - x0
    for dx in (-(bw + 12), bw + 12, -2 * (bw + 12), 2 * (bw + 12)):   # a clean patch beside the box
        if 0 <= x0 + dx and x1 + dx <= w and not M[y0:y1, x0 + dx:x1 + dx].any():
            break
    else:
        dx = 0
    src = np.roll(a, -dx, axis=1)
    detail = src - np.stack([blur(src[..., c], 6) for c in range(3)], -1)
    fill = smooth + detail
    out = a * (1 - F) + fill * F
    return Image.fromarray(np.clip(out, 0, 255).astype(np.uint8))


def paint_cover_art(cv, region, art, glow):
    """Generated front board into its region, with height from the painting
    (painterly albedo carries its own relief) and, for glowing covers, an
    emissive mask from the bright saturated parts."""
    x0, y0, x1, y1 = region.rect
    a = np.asarray(art.resize((x1 - x0, y1 - y0), Image.LANCZOS), np.float32) / 255.0
    cv.col[y0:y1, x0:x1] = a
    lum = tt.luminance(a)
    hp = lum - tt.gaussian(lum, 18)
    cv.hgt[y0:y1, x0:x1] = np.clip(0.5 + hp * 1.2, 0, 1)
    if glow:
        mx, mn = a.max(axis=-1), a.min(axis=-1)
        sat = (mx - mn) / np.maximum(mx, 1e-4)
        m = np.clip((lum - 0.55) * 4, 0, 1) * np.clip((sat - 0.25) * 4, 0, 1)
        m = tt.gaussian(m, 1.5)
        cv.emis[y0:y1, x0:x1] = np.maximum(cv.emis[y0:y1, x0:x1], a * m[..., None])
    c = a[int(a.shape[0] * 0.25):int(a.shape[0] * 0.75), int(a.shape[1] * 0.25):int(a.shape[1] * 0.75)]
    med = np.median(c.reshape(-1, 3), axis=0)
    return '#%02x%02x%02x' % tuple(int(v * 255) for v in med)


def find_panel(art, y_guess):
    """The blank title panel the model painted: the calmest horizontal band
    near y_guess (fraction of height). Returns (cx, cy, w, h) as fractions."""
    a = np.asarray(art.convert('L').resize((128, 192), Image.BILINEAR), np.float32) / 255.0
    e = tt.gaussian(np.abs(a - tt.gaussian(a, 2.0)), 2.0)
    h_rows, best = 12, None
    for cy in range(int(192 * max(0.04, y_guess - 0.16)), int(192 * min(0.92, y_guess + 0.16))):
        band = e[max(0, cy - h_rows // 2):cy + h_rows // 2, 32:96]
        score = float(band.mean()) + 0.004 * abs(cy / 192 - y_guess) * 10
        if best is None or score < best[0]:
            best = (score, cy)
    cy = best[1]
    row = e[max(0, cy - 4):cy + 4].mean(axis=0)
    thr = float(np.median(row[32:96])) * 2.2 + 0.004
    x0 = x1 = 64
    while x0 > 2 and row[x0 - 1] < thr:
        x0 -= 1
    while x1 < 126 and row[x1 + 1] < thr:
        x1 += 1
    w = max((x1 - x0) / 128, 0.35)
    return (x0 + x1) / 256, cy / 192, min(w, 0.85), h_rows / 192


def contrast_ink(ink, bg_rgb):
    """Keep the described ink unless it would vanish into its panel."""
    def lum(c):
        return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]
    c = hex_rgb(ink)
    if abs(lum(c) - lum(bg_rgb)) >= 0.28:
        return ink, False
    return ('#2A1A10', True) if lum(bg_rgb) > 0.45 else ('#F0E2C0', True)


def paint_overlays(cv, region, overlays, era, stratum, art):
    """Lettering cut from the generation prompt, set in the shipped fonts,
    centred in the blank panel the model left for it."""
    W, H = region.w_m, region.h_m
    used = {}
    for o in overlays:
        if o.get('on') != 'front' or o.get('script') == 'cjk':
            continue                       # spine text comes from `spine`; CJK needs a CJK font
        n = used.get(o['y'], 0)
        used[o['y']] = n + 1
        if o.get('at'):                    # placed by hand (overrides.json): no panel search
            used[('panel', o['y'])] = (o.get('x', 0.5), o['y'], o.get('w', 0.6), o.get('h', 0.06))
        elif n == 0:
            used[('panel', o['y'])] = find_panel(art, o['y'])
        px, py, pw, ph = used[('panel', o['y'])]
        size = min(0.011 * max(1.0, W / 0.15), ph * H * 0.55) * (0.7 ** n) * o.get('scale', 1.0)
        y = H * py + n * size * 2.0
        kind = o.get('font') or ('label' if o.get('label') and era in ('modern', 'mythic') else title_kind(era, stratum, True))
        mt = cv.mask()
        region.text(mt, o['text'], W * px, y, size, kind, max_w=W * pw * 0.86)
        x0, y0, x1, y1 = region.rect
        row = y0 + int((y1 - y0) * py)
        bg = cv.col[row, x0 + int((x1 - x0) * (px - pw / 3)):x0 + int((x1 - x0) * (px + pw / 3))].mean(axis=0)
        if o.get('ink'):
            ink, swapped = (o['ink'], False) if o.get('keep_ink') else contrast_ink(o['ink'], bg)
            cv.paint(mt, ink, height=0.42, rough=0.8 if swapped else o.get('rough', 0.6),
                     metal=0.0 if swapped else o.get('metal', 0.0))
        else:                              # blind (pressed) lettering
            cv.paint(mt, None, height=0.38)
            cv.multiply(mt, 0.7)


def compose_codex(book, size=None, state='identified'):
    form = FORM_KEY.get(book.get('form', ''), 'o')
    fs = SPEC['book_forms'][form]
    lay = SPEC['uv_layouts']['codex']
    size = size or lay['texture_px']
    rng = random.Random(int(hashlib.md5(book['id'].encode()).hexdigest()[:8], 16))
    dims = (book.get('physical') or {}).get('dimensions_cm')
    H, W, T = (dims[0] / 100, dims[1] / 100, dims[2] / 100) if dims else (fs['height'], fs['width'], fs['thickness'])
    year = (book.get('date') or {}).get('year')
    era = era_of(year)
    stratum = int(book.get('stratum', 0) or 0)
    mat, colour = material_for(book)
    condition = (book.get('physical') or {}).get('condition', 'sound')
    title = book.get('title', '')
    spine_text = book.get('spine', title)
    gilt_ok = era in ('renaissance', 'georgian', 'victorian') or stratum == 1
    if mat == 'cloth' and era in ('medieval', 'ancient', 'mythic', 'renaissance'):
        era = 'victorian' if era != 'medieval' else era

    cv = Canvas(size)
    R = lay['regions']
    back = Region(cv, R['back'], W, H)
    spine = Region(cv, R['spine'], T, H)
    front = Region(cv, R['front'], W, H)
    edge = Region(cv, R['edge'], 0.05, 0.05)
    art, art_entry = cover_art_for(book)
    cover_text = str((book.get('physical') or {}).get('cover', '')).lower()
    if art is not None:
        # the binding takes its colour from the painted board
        colour = paint_cover_art(cv, front, art, glow=any(w in cover_text for w in GLOW_WORDS))
        regs = ((back, W, H), (spine, T, H), (edge, 0.05, 0.05))
    else:
        regs = ((back, W, H), (spine, T, H), (front, W, H), (edge, 0.05, 0.05))
    for reg, pw, ph in regs:
        cv.fill_material(mat, colour, reg.rect, pw, ph, rng)

    # page block: paper / vellum, sprinkled red or gilt edges by era
    paper = '#D8CBA8' if era not in ('modern', 'victorian') else '#E2D7BE'
    edge_col = GILT_HEX if (stratum == 1 or era == 'renaissance') else ('#A4553C' if era == 'georgian' else None)
    for key, pw, ph in (('fore_edge', H, T), ('head', W, T), ('tail', W, T)):
        reg = Region(cv, R[key], pw, ph)
        cv.fill_material('vellum', paper, reg.rect, pw, ph, rng, tint=0.5)
        m = cv.mask(); d = ImageDraw.Draw(m)
        n = 28
        for i in range(n):                    # leaf lines along the edge
            y = ph * (i + 0.5) / n
            d.line([reg.p(0, y), reg.p(pw, y)], fill=110, width=1)
        cv.multiply(m, 0.85)
        if edge_col:
            mm = cv.mask(); ImageDraw.Draw(mm).rectangle(reg.rect, fill=255)
            if edge_col == GILT_HEX:
                cv.paint(mm, GILT_HEX, alpha=0.85, rough=0.3, metal=1.0)
            else:
                sp = np.zeros((cv.px, cv.px), np.float32)
                x0, y0, x1, y1 = reg.rect
                sp[y0:y1, x0:x1] = (np.random.default_rng(rng.randint(0, 1 << 30)).random((y1 - y0, x1 - x0)) > 0.75) * 255
                cv.paint(Image.fromarray(sp.astype(np.uint8)), edge_col, alpha=0.8)

    # boards
    if art is not None:
        paint_overlays(cv, front, art_entry.get('overlays', []), era, stratum, art)
        # the back board echoes the front, softened, so the binding reads as one object
        bx0, by0, bx1, by1 = back.rect
        echo = np.asarray(art.transpose(Image.FLIP_LEFT_RIGHT).resize((bx1 - bx0, by1 - by0), Image.LANCZOS),
                          np.float32) / 255.0
        echo = tt.gaussian(echo, max(2.0, (bx1 - bx0) / 60))
        cv.col[by0:by1, bx0:bx1] = cv.col[by0:by1, bx0:bx1] * 0.45 + echo * 0.55
    else:
        ornament_front(cv, front, era, stratum, rng, gilt_ok, title)
    if art is not None:
        pass
    elif era in ('medieval', 'ancient', 'mythic'):
        ornament_front(cv, back, era, stratum, rng, gilt_ok, title)
    else:
        m = cv.mask(); draw_rect(m, back, back.box(0.010, 0.010, W - 0.010, H - 0.010), 0.0008)
        cv.paint(m, GILT_HEX if gilt_ok else None, height=0.38, rough=0.35 if gilt_ok else None,
                 metal=1.0 if gilt_ok else None)

    # spine: raised bands (pre-1830), lettering, band, label
    if era in ('medieval', 'renaissance', 'georgian', 'ancient', 'mythic') and mat != 'vellum':
        nb = 5 if H > 0.25 else 4
        top, bot = 0.025, H * 0.70
        for i in range(nb):
            y = top + (bot - top) * i / (nb - 1)
            m = cv.mask(); ImageDraw.Draw(m).rectangle(spine.box(0, y - 0.0025, T, y + 0.0025), fill=255)
            cv.paint(m, None, height=0.85)
            cv.multiply(m, 1.08)
            if gilt_ok:
                g = cv.mask(); d = ImageDraw.Draw(g)
                for dy in (-0.0035, 0.0035):
                    d.line([spine.p(0, y + dy), spine.p(T, y + dy)], fill=255, width=max(1, int(0.0006 * spine.sy)))
                cv.paint(g, GILT_HEX, rough=0.3, metal=1.0, height=0.4)
        # lettering-piece between the 1st and 2nd bands
        if spine_text:
            y0 = top + 0.004
            y1 = top + (bot - top) / (nb - 1) - 0.004
            lp = cv.mask(); ImageDraw.Draw(lp).rectangle(spine.box(0.003, y0, T - 0.003, y1), fill=255)
            cv.paint(lp, '#7A1E18' if mat != 'vellum' else '#3A2A1C', height=0.55, rough=0.5)
            words = spine_text.upper().split()
            short = ' '.join(w for w in words if w not in ('THE', 'OF', 'A', 'AN', 'ON', 'AND'))[:18] or spine_text[:18]
            mt = cv.mask()
            spine.text(mt, short, T / 2, (y0 + y1) / 2, 0.0045, title_kind(era, stratum, True), max_w=T - 0.008)
            cv.paint(mt, GILT_HEX if gilt_ok else '#E6DCC4', rough=0.3 if gilt_ok else 0.7,
                     metal=1.0 if gilt_ok else 0.0, height=0.45)
    elif spine_text and mat == 'vellum':
        mt = cv.mask()                          # limp vellum: titled in ink on the spine itself
        spine.text(mt, spine_text, T / 2, H * 0.32, min(T * 0.40, 0.010), title_kind(era, stratum),
                   max_w=H * 0.50, rotate=-90)
        cv.paint(mt, '#3A2A1C', height=0.47, rough=0.85)
    elif spine_text:
        mt = cv.mask()                                  # vertical title, top to bottom
        spine.text(mt, spine_text, T / 2, H * 0.36, min(T * 0.42, 0.012),
                   title_kind(era, stratum, True), max_w=H * 0.55, rotate=-90)
        gilt_title = era == 'victorian' or stratum == 1
        cv.paint(mt, GILT_HEX if gilt_title else '#E6DCC4', rough=0.3 if gilt_title else 0.7,
                 metal=1.0 if gilt_title else 0.0, height=0.42)

    label_top = H - 0.012 - (label_line_h(T, H) * 1.35 * len(call_number(book)) + label_line_h(T, H) * 0.6)
    spine_band(cv, spine, stratum, label_top - 0.016, label_top - 0.004, state, bool(book.get('still')))
    call_label(cv, spine, call_number(book), label_top)

    if art is None:
        stratum_tell(cv, [front, back], stratum, rng, bool(book.get('still')))
        wear(cv, [front, back, spine], rng, condition)
    else:
        stratum_tell(cv, [back], stratum, rng, bool(book.get('still')))
        wear(cv, [back, spine], rng, condition)
    glows = art is not None and not book.get('still') and any(w in cover_text for w in GLOW_WORDS)
    return cv, glows_by_stratum(book, stratum) or glows


def compose_scroll(book, size=None, state='identified'):
    fs = SPEC['book_forms']['s']
    lay = SPEC['uv_layouts']['scroll']
    size = size or lay['texture_px']
    rng = random.Random(int(hashlib.md5(book['id'].encode()).hexdigest()[:8], 16))
    stratum = int(book.get('stratum', 0) or 0)
    mat, colour = material_for(book)
    cv = Canvas(size)
    R = lay['regions']
    circ = 2 * math.pi * fs['radius']
    roll = Region(cv, R['roll'], circ, fs['length'])
    cv.fill_material(mat if mat in ('vellum', 'cloth') else 'vellum', colour if mat == 'vellum' else '#D9C7A0',
                     roll.rect, circ, fs['length'], rng, tint=0.6)
    ends = Region(cv, R['ends'], 0.08, 0.08)
    cv.fill_material('vellum', '#CDBB92', ends.rect, 0.08, 0.08, rng, tint=0.6)
    m = cv.mask(); d = ImageDraw.Draw(m)
    cx, cy = 0.04, 0.04
    for i in range(14):                               # rolled-sheet spiral
        rr = 0.004 + i * 0.0026
        d.ellipse(ends.box(cx - rr, cy - rr, cx + rr, cy + rr), outline=255, width=max(1, SS))
    cv.multiply(m, 0.7)
    band = Region(cv, R['band'], circ, 0.016)
    st = band_style(stratum, bool(book.get('still')))
    if state == 'rubbed':                      # unidentified: an undyed tie
        st = dict(st, band='#CFC6B0', emissive=None)
    cv.fill_material('cloth', st['band'], band.rect, circ, 0.016, rng, tint=0.9)
    if st.get('emissive'):
        mb = cv.mask(); ImageDraw.Draw(mb).rectangle(band.rect, fill=255)
        cv.paint(mb, None, emis=st['emissive'], alpha=0.35)
    knobs = Region(cv, R['knobs'], 0.1, 0.1)
    era = era_of((book.get('date') or {}).get('year'))
    cv.fill_material('brass' if stratum in (1, 3) else 'wood_dark', '#A6823F' if stratum in (1, 3) else '#3B2618',
                     knobs.rect, 0.1, 0.1, rng, tint=0.3)
    tag = Region(cv, R['tag'], 0.05, 0.05)
    cv.fill_material('vellum', '#E3D6B4', tag.rect, 0.05, 0.05, rng, tint=0.4)
    mt = cv.mask()
    parts = call_number(book)
    tag.text(mt, ' · '.join(parts[:2]), 0.025, 0.012, 0.0055, 'label', max_w=0.044)
    tag.text(mt, ' · '.join(parts[2:]), 0.025, 0.022, 0.0055, 'label', max_w=0.044)
    tag.text(mt, (book.get('spine', book.get('title', '')) or '')[:22], 0.025, 0.036, 0.0040, 'serif', max_w=0.044)
    cv.paint(mt, '#1B1714', height=0.45)
    mb = cv.mask(); ImageDraw.Draw(mb).rectangle(tag.box(0.0, 0.0, 0.05, 0.004), fill=255)
    cv.paint(mb, st['band'])
    stratum_tell(cv, [roll], stratum, rng, bool(book.get('still')))
    wear(cv, [roll], rng, (book.get('physical') or {}).get('condition', 'sound'))
    return cv, glows_by_stratum(book, stratum)


def compose_tablet(book, size=None, state='identified'):
    fs = SPEC['book_forms']['t']
    lay = SPEC['uv_layouts']['tablet']
    size = size or lay['texture_px']
    rng = random.Random(int(hashlib.md5(book['id'].encode()).hexdigest()[:8], 16))
    stratum = int(book.get('stratum', 0) or 0)
    mat, colour = material_for(book)
    cv = Canvas(size)
    R = lay['regions']
    H, W, T = fs['height'], fs['width'], fs['thickness']
    front = Region(cv, R['front'], W, H)
    back = Region(cv, R['back'], W, H)
    per = 2 * (W + H)
    edges = Region(cv, R['edges'], per, T)
    for reg, pw, ph in ((front, W, H), (back, W, H), (edges, per, T)):
        cv.fill_material(mat, colour, reg.rect, pw, ph, rng, tint=0.8)
    # incised wedge script in rows (front)
    m = cv.mask(); d = ImageDraw.Draw(m)
    y = 0.016
    while y < H - 0.016:
        x = 0.012
        while x < W - 0.012:
            if rng.random() < 0.8:
                w = rng.uniform(0.003, 0.006)
                if rng.random() < 0.5:
                    d.polygon([front.p(x, y - 0.003), front.p(x + w, y), front.p(x, y + 0.003)], fill=255)
                else:
                    d.polygon([front.p(x - 0.002, y - 0.003), front.p(x + 0.002, y - 0.003), front.p(x, y + 0.004)], fill=255)
            x += rng.uniform(0.006, 0.010)
        d.line([front.p(0.010, y + 0.006), front.p(W - 0.010, y + 0.006)], fill=160, width=max(1, SS))
        y += 0.014
    cv.paint(m, None, height=0.2)
    cv.multiply(m, 0.6)
    # the aisle edge (-Y, last H of the perimeter) works like a spine:
    # call label near the foot, stratum band above it. Text runs along the edge.
    st = SPEC['stratum'][ROMAN[stratum]]
    p0 = 2 * W + H
    parts = call_number(book)
    m2 = cv.mask(); ImageDraw.Draw(m2).rectangle(edges.box(p0 + 0.010, T * 0.10, p0 + 0.085, T * 0.90), fill=255)
    cv.paint(m2, '#E8DFC6', height=0.6, rough=0.92)
    mt = cv.mask()
    edges.text(mt, ' '.join(parts), p0 + 0.0475, T / 2, T * 0.32, 'label', max_w=0.070)
    cv.paint(mt, '#1B1714')
    if state != 'rubbed':                      # unidentified: no pigment band
        st = band_style(stratum, bool(book.get('still')))
        mb = cv.mask(); ImageDraw.Draw(mb).rectangle(edges.box(p0 + 0.090, 0, p0 + 0.104, T), fill=255)
        cv.paint(mb, st['band'], alpha=0.95, rough=0.6, metal=st.get('metal', 0.0), emis=st.get('emissive'))
    stratum_tell(cv, [front], stratum, rng, bool(book.get('still')))
    wear(cv, [front, back], rng, (book.get('physical') or {}).get('condition', 'sound'))
    return cv, glows_by_stratum(book, stratum)


ROUND_WORDS = ('cylinder', 'cylindrical', 'round', 'capsa', 'tube', 'bucket')


def case_kind(book):
    """Form c: which case blank. Round for cylinders and capsae, else a box."""
    phys = book.get('physical') or {}
    text = (str(phys.get('binding', '')) + ' ' + str(phys.get('cover', ''))).lower()
    return 'round' if any(w in text for w in ROUND_WORDS) else 'box'


def compose_case(book, size=None, state='identified'):
    """Codex cases (form c): the generated art is the case's face (box) or
    wraps its side (round); sides, lid and base take the material tinted to
    the art; the call-number tag sits on the edge region."""
    lay = SPEC['uv_layouts']['case']
    size = size or lay['texture_px']
    rng = random.Random(int(hashlib.md5(book['id'].encode()).hexdigest()[:8], 16))
    stratum = int(book.get('stratum', 0) or 0)
    mat, colour = material_for(book)
    kind = case_kind(book)
    cv = Canvas(size)
    R = lay['regions']
    art, entry = cover_art_for(book)
    if kind == 'round':
        band = [R['front'][0], R['front'][1], R['back'][2], R['back'][3]]
        face = Region(cv, band, 0.44, 0.34)
    else:
        face = Region(cv, R['front'], 0.24, 0.32)
        back = Region(cv, R['back'], 0.24, 0.32)
    edges = Region(cv, R['edges'], 0.6, 0.1)
    era = era_of((book.get('date') or {}).get('year'))
    if art is not None:
        colour = paint_cover_art(cv, face, art, glow=False)
        paint_overlays(cv, face, entry.get('overlays', []), era, stratum, art)
    else:
        cv.fill_material(mat, colour, face.rect, face.w_m, face.h_m, rng)
    if kind == 'box':
        cv.fill_material(mat, colour, back.rect, 0.24, 0.32, rng)
        if art is not None:
            bx0, by0, bx1, by1 = back.rect
            echo = np.asarray(art.transpose(Image.FLIP_LEFT_RIGHT).resize((bx1 - bx0, by1 - by0), Image.LANCZOS), np.float32) / 255.0
            cv.col[by0:by1, bx0:bx1] = cv.col[by0:by1, bx0:bx1] * 0.45 + tt.gaussian(echo, 4) * 0.55
    cv.fill_material(mat, colour, edges.rect, 0.6, 0.1, rng)
    # call-number tag and the stratum band as a ribbon on the tag
    parts = call_number(book)
    m = cv.mask(); ImageDraw.Draw(m).rounded_rectangle(edges.box(0.33, 0.012, 0.58, 0.088), radius=2 * SS, fill=255)
    cv.paint(m, '#E8DFC6', height=0.6, rough=0.92)
    mt = cv.mask()
    edges.text(mt, ' · '.join(parts[:2]), 0.455, 0.035, 0.012, 'label', max_w=0.23)
    edges.text(mt, ' · '.join(parts[2:]), 0.455, 0.065, 0.012, 'label', max_w=0.23)
    cv.paint(mt, '#1B1714', height=0.55)
    if state != 'rubbed':
        st = band_style(stratum, bool(book.get('still')))
        mb = cv.mask(); ImageDraw.Draw(mb).rectangle(edges.box(0.33, 0.0, 0.58, 0.01), fill=255)
        cv.paint(mb, st['band'], rough=0.6, metal=st.get('metal', 0.0), emis=st.get('emissive'))
    wear(cv, [edges], rng, (book.get('physical') or {}).get('condition', 'sound'))
    return cv, glows_by_stratum(book, stratum)


def compose(book, size=None, state='identified'):
    WORDS[0] = not book['id'].startswith('blank_')
    if (book.get('form') or '') == 'c':
        return compose_case(book, size, state)
    form = FORM_KEY.get(book.get('form', '') or '', 'o')
    kind = SPEC['book_forms'][form]['kind']
    return {'codex': compose_codex, 'scroll': compose_scroll, 'tablet': compose_tablet}[kind](book, size, state)


BLANKS = {   # neutral stand-ins baked into the exported blanks
    'o': {'id': 'blank_o', 'title': 'Octavo', 'spine': 'Octavo', 'stratum': 0, 'class': 0, 'division': 0, 'mark': 'BLK', 'form': '',
          'date': {'year': 1760}, 'physical': {'binding': 'calf', 'colour': 'brown', 'condition': 'sound'}},
    'q': {'id': 'blank_q', 'title': 'Quarto', 'spine': 'Quarto', 'stratum': 0, 'class': 0, 'division': 0, 'mark': 'BLK', 'form': 'q',
          'date': {'year': 1600}, 'physical': {'binding': 'calf', 'colour': 'oxblood', 'condition': 'sound'}},
    'f': {'id': 'blank_f', 'title': 'Folio', 'spine': 'Folio', 'stratum': 0, 'class': 0, 'division': 0, 'mark': 'BLK', 'form': 'f',
          'date': {'year': 1400}, 'physical': {'binding': 'leather over boards', 'colour': 'tan', 'condition': 'worn'}},
    's': {'id': 'blank_s', 'title': 'Scroll', 'spine': 'Scroll', 'stratum': 0, 'class': 0, 'division': 0, 'mark': 'BLK', 'form': 's',
          'date': {'year': -200}, 'physical': {'binding': 'parchment', 'colour': 'cream', 'condition': 'sound'}},
    'cb': {'id': 'blank_cb', 'title': 'Case', 'spine': '', 'stratum': 0, 'class': 0, 'division': 0, 'mark': 'BLK', 'form': 'c',
           'date': {'year': None}, 'physical': {'binding': 'a lidded box of dark wood', 'colour': 'brown', 'condition': 'sound'}},
    'cr': {'id': 'blank_cr', 'title': 'Case', 'spine': '', 'stratum': 0, 'class': 0, 'division': 0, 'mark': 'BLK', 'form': 'c',
           'date': {'year': None}, 'physical': {'binding': 'a cylindrical leather case', 'colour': 'brown', 'condition': 'sound'}},
    't': {'id': 'blank_t', 'title': 'Tablet', 'spine': '', 'stratum': 0, 'class': 0, 'division': 0, 'mark': 'BLK', 'form': 't',
          'date': {'year': -1800}, 'physical': {'binding': 'clay', 'colour': 'clay', 'condition': 'sound'}},
}


def load_book(path):
    import yaml
    with open(path, encoding='utf-8') as f:
        return yaml.safe_load(f)


def hero_size(book):
    """512 by default; 1024 for hero books (art/books/heroes.txt or art.hero)."""
    heroes_path = os.path.join(ART, 'books', 'heroes.txt')
    heroes = set()
    if os.path.exists(heroes_path):
        heroes = {l.split('#')[0].strip() for l in open(heroes_path, encoding='utf-8')} - {''}
    hero = book['id'] in heroes or bool((book.get('art') or {}).get('hero'))
    return 1024 if hero else None


def run(books, size=None, outdir=OUT):
    os.makedirs(outdir, exist_ok=True)
    stems = []
    for b in books:
        if b.get('kind', 'book') != 'book':
            continue
        cv, emissive = compose(b, size or hero_size(b))
        stem = os.path.join(outdir, b['id'])
        cv.save(stem, emissive)
        stems.append(stem)
        if not b['id'].startswith('blank_'):
            # the unidentified look (keepers-order.md § 1, rule 2): the runtime
            # swaps to this set until the book's stratum is identified
            cvu, _ = compose(b, size or hero_size(b), state='rubbed')
            cvu.save(stem + '_unid', False)
        print('wrote', os.path.relpath(stem, ART) + '_*.png')
    return stems


def sheet(stems, out, cell=384):
    cols = min(len(stems), 4)
    rows = (len(stems) + cols - 1) // cols
    im = Image.new('RGB', (cols * cell, rows * (cell + 24)), (24, 20, 18))
    d = ImageDraw.Draw(im)
    for i, s in enumerate(stems):
        t = Image.open(s + '_basecolor.png').convert('RGB').resize((cell, cell), Image.LANCZOS)
        x, y = (i % cols) * cell, (i // cols) * (cell + 24)
        im.paste(t, (x, y + 24))
        d.text((x + 4, y + 4), os.path.basename(s), fill=(230, 214, 180), font=font('serif', 16))
    im.save(out)
    print('wrote', out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('yaml', nargs='*', help='book YAML files or globs (writing/books/**/*.yaml)')
    ap.add_argument('--blanks', action='store_true', help='write the neutral per-form blanks')
    ap.add_argument('--size', type=int, help='override texture size (px)')
    ap.add_argument('--out', default=OUT)
    ap.add_argument('--sheet', help='also write a review sheet of the results to this path')
    a = ap.parse_args()
    books = []
    if a.blanks:
        books += list(BLANKS.values())
    for pat in a.yaml:
        for p in sorted(glob.glob(pat, recursive=True)) or [pat]:
            books.append(load_book(p))
    stems = run(books, a.size, a.out)
    if a.sheet and stems:
        sheet(stems, a.sheet)


if __name__ == '__main__':
    main()
