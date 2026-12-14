#!/usr/bin/env python3
"""Bindings for works, not books (the director's scale ruling, 2026-11-26: a room holds 40-60 works, each
split into ordered volumes; 200-1000 volumes a room; ~1,500 works and ~20,000 volumes in all).

A WORK has one binding (covering, colour, bands, tooling, label, edges). Every volume of the work
wears it. A volume differs only by its thickness (a mesh of its thickness class), its numeral (a
small plate on the spine) and its stratum band (a strip at the spine's foot, identified or rubbed).
So a shelf of 1000 volumes is three instanced layers of a handful of meshes:

  body     SM_Vol_<Format>_<T>       material bind_<room>.bmat        variant = the work's layer
  numeral  SM_VolNumeral_<T>         material bind_numerals_<scheme>   variant = the numeral
  band     SM_VolBand_<T>            material bind_bands.bmat          variant = the stratum state

Everything is procedural (no generation). A binding is DATA (art/books/BINDINGS.md): writing's
per-work `binding:` block when there is one, else parsed from the book's free-text
`physical.binding` / `physical.colour`, else derived from the work's id, class and stratum.

Outputs
  project/assets/bind_<room>.bmat                      one material per room: base/normal/orm layers by work
  project/assets/bind_<room>_<k>.jpg                  a room's atlas pages: 4 x 2 work tiles a page (40 x 160 + 4 px pad);
                                                       painted at 128 x 512, relief and gilt baked into the colour
  project/assets/bind_numerals.bmat                    numeral plates: one atlas of the (plate scheme, numeral) pairs in use
  project/assets/bind_bands.bmat                       stratum bands: rubbed, still, 0, I, II, III, IV (128 x 32)
  project/assets/binding_variants.json                 work -> room, material, variant, resolved binding;
                                                       numeral and band variant tables; meshes by format
  art/books/binding_variants.lock.json                 stable layer slots per room (new works appended;
                                                       a work gone from its room gives up its slot)

    python art/tools/bindings.py works <works.json>            # the works list (BINDINGS.md § Works list)
    python art/tools/bindings.py writing writing/works [--volumes writing/works/volumes.json] [--rooms a,b]
    python art/tools/bindings.py books "writing/books/**/*.yaml"   # today's books, one work each
    python art/tools/bindings.py demo                         # a 50-work, ~1000-volume test room
    python art/tools/bindings.py sheet <room> <out.png>       # the room's spines side by side
"""
import argparse
import glob
import hashlib
import json
import math
import os
import re
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
REPO = os.path.dirname(ART)
ASSETS = os.path.join(REPO, 'project', 'assets')
LOCK = os.path.join(ART, 'books', 'binding_variants.lock.json')
FONTS = os.path.join(ART, 'fonts')

# ---------------------------------------------------------------- layout --
W, H = 128, 512                      # a work's layer: u across, v down (head at the top)
SPINE = (0, 64)                      # u px: the spine strip, drawn for the thickest class (5.5 cm); half the layer,
                                     # so a spine title has texels enough to read at shelf distance (playtest 2026-11-27b)
BOARD = (64, 112)                    # the boards (front and back share it) and the board edges
EDGES = (112, 128)                   # the text block: fore-edge, head, tail
MAPS = (64, 256)                     # normal / ORM layer size (the first build's; the atlas build has none)
# the GPU budget (2026-11-27): a work is one 40 x 160 tile (the 128 x 512 layer scaled by 0.3125, so the meshes'
# UVs are unchanged), its raised bands and gilt baked into the colour; no per-work normal or ORM. Tiles ride
# the engine's material atlas (integration3 5e41990): variant v is tile v % 8 of page v // 8.
TILE = (48, 128)                     # squarer than the old 40 x 160: the spine gets 24 texels across, not 15
PAD = 4                              # edge-extended texels round every tile: the renderer caps the mip at log2(2 PAD)
ATLAS = (4, 2)                       # tiles a page (cols, rows): small pages waste little at a room's last page
NUM_TILE, NUM_ATLAS = 32, (8, 8)     # numeral plates
BUDGET_MIB = 96                      # the whole library resident, every room's covers and the shared plates
SPINE_REF_M = 0.055                  # the strip's full width in metres; thinner volumes crop the middle
FORMATS = {                          # height, width (m), as kit_spec book_forms
    'duodecimo': (0.17, 0.105), 'octavo': (0.23, 0.15), 'quarto': (0.30, 0.235), 'folio': (0.42, 0.29)}
THICK = [0.015, 0.02, 0.028, 0.036, 0.045, 0.055]   # thickness classes (m): SM_Vol_<Format>_<cm*10>

PALETTE = {
    'oxblood': '#5E1F1C', 'red': '#8A2A22', 'scarlet': '#A3322A', 'maroon': '#5A2230', 'madder': '#9C4A3E',
    'brown': '#5C3B24', 'calf': '#7A4E2C', 'tan': '#A27445', 'fawn': '#B89670', 'chestnut': '#6E3A22',
    'black': '#1E1B19', 'grey': '#6E6C68', 'dove-grey': '#8C8A86', 'slate': '#4A5058', 'ash-grey': '#8A8782',
    'green': '#2F4A30', 'dark-green': '#22382A', 'olive': '#5A5A2E', 'sage': '#7E8A68', 'verdigris': '#3F7A6A',
    'blue': '#2C3E66', 'navy': '#1E2A48', 'dark-blue': '#1F2C4A', 'grey-blue': '#5E7288', 'indigo': '#2A2F5A',
    'purple': '#4A2A4E', 'violet': '#5A3A6E', 'plum': '#3D2436',
    'cream': '#E3D8BC', 'vellum': '#DDCFA8', 'white': '#E9E4D8', 'ivory': '#E6DCC4', 'buff': '#CDB487',
    'ochre': '#B0802E', 'yellow': '#B89A3A', 'gold': '#B8963A', 'orange': '#B0602A', 'rust': '#8A4426',
    'sea-grey': '#6F7A7C', 'lead-grey': '#5A5C5E', 'smoke-grey': '#77736E', 'pale-grey': '#A8A6A0', 'blue-grey': '#5E6E80',
    'grey-green': '#6A7A66', 'bottle-green': '#1F4A32', 'dark-brown': '#3E2818', 'dark-red': '#5E1C1A',
    'wheat': '#C8B27A', 'straw': '#CDB57A', 'russet': '#7A3A22', 'umber': '#5A4028',
    'pink': '#B88A8E', 'clover-pink': '#B98692', 'blue-black': '#1C2230', 'tobacco': '#6A4A2C',   # writing b37ba7e
    'amber': '#B98330', 'terracotta': '#A4583C',                                                  # writing 0282175
    # writing's own colour words across the works (2026-11-28): each to a near swatch, so none falls back to random
    'claret': '#6A1E2A', 'crimson': '#8E1C2C', 'rose': '#AE6E76', 'persimmon': '#BE5E36', 'saffron': '#CC962E',
    'honey': '#C29A52', 'biscuit': '#C8A878', 'bone': '#DAD0BA', 'oatmeal': '#CBBC9A', 'sand': '#CBB68C',
    'linen': '#D6CAAE', 'birch': '#D4C6A2', 'linden': '#C6BA8A', 'apple-wood': '#C6AC84', 'cypress': '#BCA078',
    'ash': '#C0B69C', 'parchment': '#D8C9A0', 'drab': '#887C60', 'dun': '#98825E', 'tea': '#9C7C50', 'oak': '#765634',
    'bronze': '#6C5030', 'goatskin': '#9C7650', 'leather': '#86603C', 'lavender': '#9888AC', 'lilac': '#A68EB6',
    'silver': '#989896', 'basalt': '#383A3C', 'soot': '#2A2624', 'marble': '#86786A',
    'ox-blood': '#5E1F1C', 'resin': '#B88E48', 'wood': '#A88660', 'tortoiseshell': '#6E4626', 'duck-egg': '#A6C4BE',
    'primrose': '#DCCB78', 'oyster': '#D6D0C2',                                                    # writing 804fa49
    'charcoal': '#2E2E30', 'cedar': '#8A4E32', 'tawny': '#A06A34', 'browns': '#5C3B24',
    'sea-blue': '#4E7C8E', 'iron-grey': '#4A4D50', 'brick-red': '#9A4634',                        # writing 67d228f
    'wine-red': '#6A1F2B', 'mustard': '#C29A2E', 'olive-brown': '#5E4E2E',
    'red-brown': '#6A3524', 'slate-blue': '#4E5F72',                                    # writing 901753d5 (24 works)                                                   # writing 0bdb8b2
}
COVERINGS = ('calf', 'morocco', 'roan', 'vellum', 'cloth', 'buckram', 'paper', 'wood', 'silk', 'lead')
FONT_TITLE = os.path.join(FONTS, 'imfellenglishsc', 'IMFeENsc28P.ttf')
FONT_SPINE = os.path.join(FONTS, 'cinzel', 'Cinzel[wght].ttf')   # the spine title: bold Roman capitals
FONT_NUM = os.path.join(FONTS, 'librebaskerville', 'LibreBaskerville[wght].ttf')
NUMERAL_SCHEMES = {                   # plate colour, numeral ink, ink is gilt?
    'black': ('#1C1A18', '#D4B060', True), 'red': ('#7E2420', '#D8B466', True),
    'green': ('#24402A', '#D4B060', True), 'navy': ('#1E2848', '#D4B060', True),
    'tan': ('#9A6C40', '#2A1E14', False), 'paper': ('#E4DAC0', '#2A241E', False)}
ROMAN_MAX, ARABIC_MAX = 50, 99
BANDS = ['rubbed', 'still', '0', 'I', 'II', 'III', 'IV']


def rgb(h):
    h = PALETTE.get(h, h)
    h = h.lstrip('#')
    return np.array([int(h[i:i + 2], 16) for i in (0, 2, 4)], np.float32) / 255.0


def seeded(key):
    return np.random.default_rng(int(hashlib.sha1(key.encode()).hexdigest()[:8], 16))


def roman(n):
    out = ''
    for v, s in ((1000, 'M'), (900, 'CM'), (500, 'D'), (400, 'CD'), (100, 'C'), (90, 'XC'), (50, 'L'), (40, 'XL'),
                 (10, 'X'), (9, 'IX'), (5, 'V'), (4, 'IV'), (1, 'I')):
        while n >= v:
            out += s; n -= v
    return out


# ------------------------------------------------------------- resolving --
WORDS = {'one': 1, 'two': 2, 'three': 3, 'four': 4, 'five': 5, 'six': 6, 'seven': 7}


def parse_freetext(text, colour=None):
    """A binding from writing's free-text physical.binding (and physical.colour). Only the first clause
    (to the first ';') is read: the rest usually describes the leaves, not the covering."""
    full = (text or '').lower()
    # wood-pulp is a paper, and a woodcut, woodblock or wood-engraving is a print, not a wooden binding (writing,
    # the Catalogue Hall pass): say them without the wood
    full = re.sub(r'(?<![a-z])wood[- ]?pulp', 'pulp paper', full)
    full = re.sub(r'(?<![a-z])wood[- ]?(cut|block|engrav)', r'print-\1', full)
    t = full.split(';')[0]
    b = {}
    # volumes carried in a case show the case on the shelf (writing 8e2f00e: Gondar's books of goatskin parchment
    # between olive boards live in a case of red goatskin): the case's material is the covering
    # (only a case the volumes are carried, kept or housed in: "sewn into a case of marbled paper" is the binder's
    # word for the covers, and stays a binding)
    case = re.search(r'\b(?:carried|kept|housed|held|outer|slip|two-part|box|travelling)\b[a-z\- ,]{0,40}?'
                     r'\bcase of [a-z\- ,]{0,30}?(morocco|goatskin|goat|calf|leather|roan|sheep|buckram|cloth|linen|silk|'
                     r'vellum|parchment|wood|paper|card)\b', full) or \
        re.search(r'\bin a case of [a-z\- ,]{0,30}?(morocco|goatskin|goat|calf|leather|roan|sheep|buckram|cloth|linen|silk|'
                  r'vellum|parchment|wood|paper|card)\b', full)    # "a thread-bound book ... in a case of plum silk brocade"
    # a material that only names the sewing or the fastenings ("stitched with white silk thread", "linen tapes") is not
    # the covering (writing c8b7994: the sleepless-autumn notes are sand paper sewn with silk)
    bare = re.sub(r'\b(silk|linen|cotton|hemp|leather|vellum|parchment|cloth)(?= (thread|threads|ties|tie|cord|cords|ribbon|'
                  r'ribbons|tape|tapes|thong|thongs|string|strings|clasps?|loops?|button)(?![a-z]))', ' ', t)
    MATS = ('morocco', 'vellum', 'parchment', 'roan', 'sheep', 'buckram', 'cloth', 'linen', 'satin', 'silk', 'canvas',
            'sacking', 'felt', 'calf', 'leather', 'hide', 'sealskin', 'pigskin', 'doeskin', 'shagreen', 'goat', 'wood', 'paper', 'card')
    ALIAS = {'parchment': 'vellum', 'sheep': 'roan', 'linen': 'cloth', 'leather': 'calf', 'hide': 'calf', 'sealskin': 'calf', 'pigskin': 'calf', 'doeskin': 'calf', 'shagreen': 'morocco', 'felt': 'cloth', 'goat': 'morocco',
             'card': 'paper', 'wrapper': 'paper', 'boards': 'paper', 'satin': 'silk', 'canvas': 'cloth', 'sacking': 'cloth'}
    # the house's grown covers (writing da5f17d: "covers of grown pulp", "a cover of grown film") read as paper
    bare = re.sub(r'(?<![a-z])grown (?:pulp|film|board|leaf)(?![a-z\-])', 'grown paper', bare)   # leaf-leather stays
    # pasteboard is paper, a veneer is wood, and tawed skin is leather (writing 348c2537's whole-house pass: 27 codices
    # named no covering the reader knew)
    bare = re.sub(r'(?<![a-z])pasteboard', 'paper board', bare)
    bare = re.sub(r'(?<![a-z])veneer', 'wood veneer', bare)
    bare = re.sub(r'(?<![a-z])tawed skin', 'tawed leather', bare)
    # and a grown board (writing 901753d5: Kochi's "covers of grown palm-board", Ruovesi's "grown lichen-board") is a
    # paper board
    bare = re.sub(r'(?<![a-z])grown [a-z]+-board', 'grown paper-board', bare)
    # what the book is COVERED with, or a wrapper or cover OF, is the covering, before the first material named
    # (writing da5f17d: notepaper "sewn into a soft wrapper of black cotton cloth" is cloth; "boards of limewood
    # covered with red leather" is leather)
    # and what the leaves are SEWN INTO (writing 092614a2's Ash Stack: "good cream paper sewn into red leather", "brown
    # paper sewn into soft brown leather with a wrap-round thong")
    said = re.search(r'(?<![a-z])(?:covered (?:with|in)|(?:wrapper|wrappers|cover|covers|covering|sleeve) of|'
                     r'sewn (?:through the fold )?into(?: an?| the)?)\s+(?:[a-z\-]+\s+){0,4}?'
                     r'(' + '|'.join(MATS + ('felt',)) + r')(?:skin)?(?![a-z])', bare)     # goatskin too
    if re.search(r'(?<![a-z])(?:half|quarter)(?![a-z])', t):
        said = None                                      # "half red roan over boards covered in brown cloth": the leather
    # boards sheathed in sheet lead, or a book in a lead case, wear lead (writing 1bd6f251's Lead Stack: "four
    # lead-cased ledgers; oak boards sheathed in sheet lead hammered over the edges"; the paper or parchment named
    # after it is the letters inside). Lead-grey, a lead pencil or a lead seal is no covering
    lead = re.search(r'(?<![a-z])(?:sheet[- ]lead|lead[- ](?:cased|sheathed)|lead cases?|cases? of (?:sheet )?lead|'
                     r'(?:sheathed|cased|wrapped) in (?:sheet )?lead|under (?:sheet )?lead|leaden case)(?![a-z\-])', t) or \
        re.search(r'(?<![a-z])(?:sheathed in sheet lead|under sheet lead)(?![a-z])', full)
    if lead:
        b['covering'] = 'lead'
    elif case:                                           # a case the volumes live in: its material is the covering
        c = case.group(1).replace('goatskin', 'goat')
        b['covering'] = ALIAS.get(c, c)
    elif said:
        b['covering'] = {'felt': 'cloth'}.get(said.group(1), ALIAS.get(said.group(1), said.group(1)))
    else:
        # the material named FIRST (writing c5b27daa: "boards of dark red leather ... a square of white vellum behind
        # it" is leather; by a fixed order vellum won); "boards" and "wrapper" only when no material is named
        # wooden boards COVERED with a material wear that material (writing 67d228f: the Janiculum mill-book's boards
        # are covered with brick-red leather); boards merely faced with metal stay wood
        woodsrc = re.sub(r'wood[- ]?(?:cut|engrav|block|pulp)[a-z]*|cut [a-z ]{0,10}in wood|wooden (?:button|rattle|rods?)|'
                         r'wood(?:en)? boards,? covered with', ' ', bare)
        found = []
        for c in MATS:
            m = re.search(r'(?<![a-z])wood' if c == 'wood' else r'(?<![a-z])hides?(?![a-z])' if c == 'hide' else
                          r'(?<![a-z])felt(?![a-z]|[- ]paper)' if c == 'felt' else re.escape(c),   # felt-paper is paper
                          woodsrc if c == 'wood' else bare)
            if c == 'wood' and not m:
                m = re.search('wood', woodsrc)
            if m:
                found.append((m.start(), MATS.index(c), c))
        if found:
            c = min(found)[2]
            b['covering'] = ALIAS.get(c, c)
        else:
            for c in ('wrapper', 'boards'):
                if c in bare:
                    b['covering'] = 'paper'
                    break
    # wooden boards UNDER hide or leather wear the hide (writing 092614a2: "boards of black-stained wood under black hide")
    if b.get('covering') == 'wood' and re.search(r'(?<![a-z])wood[a-z\- ]{0,20}? under [a-z\- ]{0,20}?'
                                                 r'(?:hide|leather|calf|goatskin|sheepskin)(?![a-z])', t):
        b['covering'] = 'calf'
    # leather with the wool still on is sheepskin (writing 901753d5: the Mesta's "rough brown leather with the wool
    # still faintly on the flesh side")
    if b.get('covering') == 'calf' and re.search(r'(?<![a-z])with the wool (?:[a-z]+ ){0,2}on(?![a-z])', t):
        b['covering'] = 'roan'
    # no covering in the first clause: one named later ("...; bound in river-grey kelp-leather", "...; slid into a
    # sleeve of grey fireproof felt"), else the house's stranger books on the surface nearest theirs, unbanded
    # (writing 348c2537: they are glass, silver, slate, ceramic, film, laminate, rush or letters, and stay so in the
    # text): smooth ones on vellum's, stone on paper's, rush woven as cloth, a bundle of letters paper
    if 'covering' not in b and ';' in full:              # only a later clause that says what it is bound in (not
        rest = full.split(';', 1)[1]                     # "no boards", nor "the pages a ... leaf-paper")
        if re.search(r'(?<![a-z])(?:bound (?:in|with)|covered (?:in|with)|sleeve of|wrapper of|cover of|covers of|case of)'
                     r'(?![a-z])', rest):
            later = parse_freetext(rest)
            if later.get('covering'):
                b['covering'] = later['covering']
    if 'covering' not in b:
        STRANGE = (('glass', 'vellum'), ('ceramic', 'vellum'), ('porcelain', 'vellum'), ('laminate', 'vellum'),
                   ('film', 'vellum'), ('silver', 'vellum'), ('bronze', 'vellum'), ('steel', 'vellum'),
                   ('slate', 'paper'), ('stone', 'paper'), ('rush', 'cloth'), ('reed', 'cloth'), ('letters?', 'paper'),
                   ('letter-sheets', 'paper'), ('cellulose', 'paper'), ('board books?', 'paper'))
        hits = [(m.start(), cov, word) for word, cov in STRANGE
                for m in [re.search(r'(?<![a-z])' + word + r'(?![a-z])', bare)] if m]
        if hits:
            _, cov, word = min(hits)
            b.update(covering=cov, bands=0, made_of=re.sub(r's\?$', '', word))   # what the book is, for the record
    for s in ('quarter', 'half'):                        # as a word: a box-office book's "half-price" is no binding
        if re.search(r'(?<![a-z])' + s + r'(?![a-z]|-(?:price|hour|way|title|tone|light|length|sheet|crown|year))', t):
            b['style'] = s
    if 'style' not in b and re.search(r'(?<![a-z])full(?![a-z])', t):
        b['style'] = 'full'
    # paper or cloth boards with a spine (or back) of another material: a quarter binding, that material on the spine
    # ("grey-blue paper boards with a calf spine", "plum cloth boards with a black roan spine")
    SPM = r'(calf|roan|sheep|morocco|goatskin|goat|vellum|parchment|leather|cloth|linen|buckram)'
    sp = re.search(SPM + r'[a-z\- ]{0,12}?\b(?:spine|spines|back)\b', bare)
    # or the other way about (writing 67d228f): "with a back of brown linen", "the corners and spine in brown sheep"
    # (corners too: a half binding)
    sp2 = re.search(r'\b((?:the )?corners and )?(?:spine|back) (?:of|in) [a-z\- ]{0,16}?' + SPM, bare)
    inner = False
    if sp2 and (not sp or sp2.start() < sp.start()):
        sp, inner = sp2, True
    quarter_spine = None
    if sp and b.get('covering') in ('paper', 'cloth', 'buckram') and not case:
        g = sp.group(sp.lastindex).replace('goatskin', 'goat')
        c = ALIAS.get(g, g)
        if c != b['covering']:
            quarter_spine = sp
            if inner and sp.group(1):
                b['style'] = 'half'
            b['boards'] = 'marbled' if 'marbled' in t else ('cloth' if b['covering'] in ('cloth', 'buckram') else 'paper')
            b['covering'] = c
            b.setdefault('style', 'quarter')
    m = re.search(r'(\w+)\s+raised\s+bands', t)
    if m:
        b['bands'] = WORDS.get(m.group(1), int(m.group(1)) if m.group(1).isdigit() else 5)
    elif 'raised band' in t or 'bands' in t:
        b['bands'] = 5
    if 'gilt' in t or 'gold' in t:
        b['tooling'] = 'gilt'
    elif 'blind' in t:
        b['tooling'] = 'blind'
    if 'marbled' in t:
        b['boards'] = 'marbled'
    if 'gilt edges' in t or 'all edges gilt' in t or 'gilt top' in t or 'top edge gilt' in t:
        b['edges'] = 'gilt'
    elif 'sprinkled' in t:
        b['edges'] = 'sprinkled'
    if 'label' in t:
        b['label'] = 'black' if 'black label' in t else ('red' if 'red label' in t else 'paper' if 'paper label' in t else 'black')
    col = re.sub(r'\s+', '-', (colour or '').lower().strip())
    t = re.sub(r'(dove|sea|lead|smoke|pale|blue|bottle|dark|iron|brick|wine|olive|slate|red) (grey|green|brown|red|blue)', r'\1-\2', t)
    # the first colour word written, as a whole word ("honey brown" is honey, "brown vellum and blue" brown); at the
    # same place the longer name wins ("dark-brown" over "dark")
    def first_key(s):
        best = None
        for k in PALETTE:
            m = re.search(r'(?<![a-z])' + re.escape(k) + r'(?![a-z])', s)
            if m and (best is None or (m.start(), -len(k)) < best[0]):
                best = ((m.start(), -len(k)), k)
        return best[1] if best else None
    def last_key(s):
        best = None
        for k in PALETTE:
            for m in re.finditer(r'(?<![a-z])' + re.escape(k) + r'(?![a-z])', s):
                if best is None or (m.end(), len(k)) > best[0]:
                    best = ((m.end(), len(k)), k)
        return best[1] if best else None
    k = first_key(col) if col else first_key(t)
    if k:
        b['colour'] = k
    if quarter_spine:                                    # the colour named is the boards'; the spine's is the word
        if k:                                            # just before its material, or that material's own colour
            b['boards_colour'] = k
        # (the match itself when the material follows the spine; a material word is no colour here)
        span = bare[quarter_spine.start():quarter_spine.end()] if inner else \
            bare[max(0, quarter_spine.start() - 18):quarter_spine.end()]
        span = re.sub(r'(dove|sea|lead|smoke|pale|blue|bottle|dark|iron|brick|wine|olive)[ -](grey|green|brown|red|blue)', r'\1-\2', span)
        pick = first_key if inner else last_key
        near = pick(re.sub(r'(?<![a-z])(leather|vellum|wood|calf)(?![a-z])', ' ', span)) or pick(span)
        natural = {'calf': 'brown', 'roan': 'brown', 'morocco': 'red', 'vellum': 'vellum', 'cloth': 'brown',
                   'buckram': 'brown'}.get(b['covering'], 'brown')
        b['colour'] = near if near and near in PALETTE else natural
    elif b.get('style') in ('half', 'quarter') and b.get('covering') in ('calf', 'roan', 'morocco', 'vellum'):
        # "half black roan over grey buckram boards", "quarter brown calf and blue-grey paper boards" (writing 0f2c093):
        # the leather takes the colour named with it, and the book's own colour goes to the boards
        m = re.search(r'(?<![a-z])(?:half|quarter)\s+((?:[a-z\-]+\s+){1,2}?)(?:calf|roan|morocco|goatskin|goat|sheepskin|'
                      r'sheep|vellum|parchment|leather)(?![a-z])', t)
        lc = first_key(m.group(1)) if m else None
        if lc:
            if k and k != lc:
                b['boards_colour'] = k
            b['colour'] = lc
            if 'marbled' not in t:
                if re.search(r'(?<![a-z])(?:cloth|buckram|linen|canvas)(?![a-z])', t[m.end():]):
                    b['boards'] = 'cloth'
                elif re.search(r'(?<![a-z])(?:paper|card|boards)(?![a-z])', t[m.end():]):
                    b['boards'] = 'paper'
    return b


# The spines' surface by covering (lighting, 2026-11-28, materials/VALUES.md; engine mm/material-polish): roughness,
# sheen, sheen_tint. A room's spines are one material (an atlas of its works), so it takes the mean over its volumes.
SURFACE = {'leather': (0.66, 0.55, 0.6), 'cloth': (0.85, 0.7, 0.8), 'paper': (0.92, 0.3, 0.2), 'vellum': (0.75, 0.4, 0.3),
           'other': (0.72, 0.0, 0.0)}      # wood, lead, clay, bronze, slate...: as before, no sheen
FAMILY = {'calf': 'leather', 'morocco': 'leather', 'roan': 'leather', 'cloth': 'cloth', 'buckram': 'cloth', 'silk': 'cloth',
          'paper': 'paper', 'papyrus': 'paper', 'palm': 'paper', 'bark': 'paper', 'vellum': 'vellum'}


def spine_surface(coverings):
    """[(covering, volumes)] -> the room's {roughness, sheen, sheen_tint}, each the volume-weighted mean."""
    tot = sum(n for _, n in coverings) or 1
    acc = [0.0, 0.0, 0.0]
    for cov, n in coverings:
        for i, v in enumerate(SURFACE[FAMILY.get(cov, 'other')]):
            acc[i] += v * n / tot
    return {'roughness': round(acc[0], 3), 'sheen': round(acc[1], 3), 'sheen_tint': round(acc[2], 3)}


def default_binding(work_id, cls=0, stratum=0, form='octavo'):
    """A believable binding from a work's id (deterministic), nudged by its class and stratum."""
    r = seeded('bind:' + work_id)
    covering = r.choice(['calf', 'calf', 'calf', 'morocco', 'roan', 'cloth', 'cloth', 'buckram', 'vellum', 'paper'])
    leathers = ['calf', 'brown', 'tan', 'chestnut', 'oxblood', 'black', 'dark-green', 'red', 'maroon', 'navy', 'olive']
    cloths = ['dark-green', 'navy', 'maroon', 'grey-blue', 'olive', 'slate', 'dove-grey', 'indigo', 'rust', 'plum']
    colour = {'vellum': 'vellum', 'paper': r.choice(['grey-blue', 'buff', 'dove-grey', 'sage'])}.get(
        covering, r.choice(leathers if covering in ('calf', 'morocco', 'roan') else cloths))
    leather = covering in ('calf', 'morocco', 'roan')
    b = {'covering': covering, 'colour': colour,
         'style': r.choice(['full', 'full', 'half', 'quarter']) if leather else 'full',
         'bands': int(r.choice([0, 4, 5, 5, 6])) if leather else 0,
         'tooling': r.choice(['gilt', 'gilt', 'blind', 'none']) if leather else r.choice(['gilt', 'blind', 'none']),
         'label': r.choice(['black', 'red', 'green', 'none']) if leather else r.choice(['paper', 'none']),
         'edges': r.choice(['plain', 'sprinkled', 'gilt', 'marbled']),
         'boards': r.choice(['marbled', 'cloth', 'paper'])}
    return b


def resolve(work):
    """Fill a work's binding: its own block over the parsed free text over the default."""
    b = default_binding(work['id'], work.get('class', 0), work.get('stratum', 0), work.get('format', 'octavo'))
    own = parse_freetext(work.get('binding_text'), work.get('colour'))
    if own.get('covering') and 'style' not in own:
        own['style'] = 'full'
    b.update(own)
    b.update({k: v for k, v in (work.get('binding') or {}).items() if v is not None})
    explicit = set(own) | set(work.get('binding') or {})
    r = seeded('bands:' + work['id'])
    if b.get('covering') in ('cloth', 'buckram', 'paper', 'silk', 'wood', 'lead') and 'bands' not in explicit:
        b['bands'] = 0
    elif b.get('covering') in ('calf', 'morocco', 'roan') and 'bands' not in explicit:
        b['bands'] = int(r.choice([0, 4, 5, 5, 5, 6]))
        if 'tooling' not in explicit:
            b['tooling'] = r.choice(['gilt', 'gilt', 'gilt', 'blind'])
    b.setdefault('shade', float(r.uniform(-0.1, 0.1)))       # a work's own shade of its named colour
    # writing's house rule (volumes.md): roman for strata 0 and I, arabic for II and up; a work's naming pattern
    # ({R} roman, {n} arabic) or its own block wins; a dated series shows its years (the volume's numeral_text)
    b.setdefault('numeral', work.get('numeral') or ('roman' if int(work.get('stratum', 0) or 0) <= 1 else 'arabic'))
    if b['numeral'] == 'roman' and work.get('volumes_count', 1) > ROMAN_MAX:
        b['numeral'] = 'arabic'
    b.setdefault('numeral_label', b['label'] if b.get('label') in NUMERAL_SCHEMES else ('black' if b['covering'] in ('calf', 'morocco', 'roan') else 'paper'))
    b['spine_title'] = (spine_word(work.get('spine')) or b.get('spine_title') or short_title(work.get('title', work['id'])))[:14]
    return b


EDITION_KEYS = ('rewrite_of', 'edition_of', 'variant_of', 'retelling_of')
HUES = {'red': ('oxblood', 'ox-blood', 'red', 'scarlet', 'maroon', 'madder', 'dark-red', 'russet', 'rust', 'pink', 'clover-pink', 'terracotta',
                'claret', 'crimson', 'rose'),
        'brown': ('brown', 'calf', 'tan', 'fawn', 'chestnut', 'dark-brown', 'umber', 'tobacco', 'drab', 'dun', 'tea', 'oak', 'bronze',
                  'goatskin', 'leather', 'wood', 'tortoiseshell', 'cedar', 'tawny', 'browns', 'olive-brown', 'red-brown'),
        'green': ('green', 'dark-green', 'olive', 'sage', 'verdigris', 'bottle-green', 'grey-green'),
        'blue': ('blue', 'navy', 'dark-blue', 'grey-blue', 'indigo', 'blue-grey', 'blue-black', 'duck-egg', 'slate-blue'),
        'purple': ('purple', 'violet', 'plum', 'lavender', 'lilac'),
        'pale': ('cream', 'vellum', 'white', 'ivory', 'buff', 'wheat', 'straw', 'biscuit', 'bone', 'oatmeal', 'sand', 'linen', 'birch',
                 'linden', 'apple-wood', 'cypress', 'ash', 'parchment', 'oyster'),
        'dark': ('black', 'slate', 'grey', 'dove-grey', 'ash-grey', 'sea-grey', 'lead-grey', 'smoke-grey', 'pale-grey', 'silver',
                 'basalt', 'soot', 'marble', 'charcoal'),
        'gold': ('ochre', 'yellow', 'gold', 'orange', 'amber', 'persimmon', 'saffron', 'honey', 'resin', 'primrose')}


def hue_of(colour):
    return next((h for h, cs in HUES.items() if colour in cs), 'other')


def edition(orig, work):
    """A rewrite of another work (the same story from another side, or another ending: the director, 2026-11-26) wears a
    visibly different EDITION of the same title: the original's spine word, but another covering (a fine
    leather edition of a cloth original, a cloth edition of a leather one), a colour from another hue family,
    other bands, label and edges, and an edition star at the spine's head. The rewrite's own binding_note and
    binding block still apply on top; if they leave covering and colour family both unchanged, the colour moves."""
    r = seeded('edition:' + work['id'])
    b = dict(orig)
    b.pop('made_of', None)                               # an edition is its own object
    leather = orig.get('covering') in ('calf', 'morocco', 'roan')
    if leather:
        b.update(covering=str(r.choice(['cloth', 'cloth', 'buckram', 'paper'])), style='full', bands=0,
                 tooling=str(r.choice(['gilt', 'blind', 'none'])), label=str(r.choice(['paper', 'none'])))
    else:
        b.update(covering=str(r.choice(['morocco', 'calf', 'calf'])), style=str(r.choice(['full', 'half'])),
                 bands=int(r.choice([4, 5, 5, 6])), tooling='gilt', label=str(r.choice(['black', 'red', 'green'])))
    other = [h for h in HUES if h != hue_of(orig.get('colour')) and (leather or h != 'pale')]
    b['colour'] = str(r.choice(HUES[str(r.choice(other))]))
    b['edges'] = str(r.choice([e for e in ('plain', 'sprinkled', 'gilt', 'marbled') if e != orig.get('edges')]))
    own = parse_freetext(work.get('binding_text'), work.get('colour'))
    if own.get('covering') and 'style' not in own:       # writing names its covering: a full binding of it, not a
        own['style'] = 'full'                            # half one rolled for the edition (writing c5b27daa)
    b.update(own)
    b.update({k: v for k, v in (work.get('binding') or {}).items() if v is not None})
    if b.get('covering') == orig.get('covering') and hue_of(b.get('colour')) == hue_of(orig.get('colour')):
        b['colour'] = str(r.choice(HUES[str(r.choice([h for h in HUES if h != hue_of(orig.get('colour'))]))]))
    b['numeral_label'] = b['label'] if b.get('label') in NUMERAL_SCHEMES else ('black' if b['covering'] in ('calf', 'morocco', 'roan') else 'paper')
    b['spine_title'] = (spine_word(work.get('spine')) or orig.get('spine_title') or '')[:14]   # its own spine if it names one
    b['edition_mark'] = True
    b['edition_of'] = work.get('edition_of')
    b['shade'] = float(r.uniform(-0.1, 0.1))
    return b


GENERIC = {'catalogue', 'book', 'books', 'index', 'register', 'list', 'ledger', 'notes', 'account', 'history', 'survey',
           'inventory', 'report', 'volume', 'part', 'collection', 'treatise', 'essay', 'essays', 'letters', 'works'}


def spine_word(spine):
    """A book's authored spine lettering (writing's `spine`), as the tile can carry it: whole when it is short
    ("ROUND CITY"); else None, and the title's distinctive word stands."""
    if not spine:
        return None
    t = str(spine).strip()
    # only lettering the tile can carry whole, in the spine face's Latin letters; otherwise the title's word stays
    letters = sum(ch.isalpha() for ch in t)                 # writing counts letters (STANDING STAR is 12)
    ok = 3 <= letters <= 12 and len(t) <= 14 and re.fullmatch(r"[A-Za-z][A-Za-z '’.&-]*", t) is not None
    return t.upper() if ok else None


def short_title(title):
    """The spine's word: the first distinctive word of the title (not an article, not a generic word
    like Catalogue or Register, which a shelf of works would share), else the first word."""
    words = [w.strip('"‘’“”\'.()') for w in re.split(r"[\s,:;]+", title)]
    words = [w for w in words if w and w.lower() not in ('the', 'a', 'an', 'of', 'and', 'on', 'in', 'to', 'for', 'with', 'from', 'by',
                                                 'how', 'what', 'when', 'why', 'who', 'was', 'were', 'is', 'shall',
                                                 'will', 'them', 'they', 'we', 'it', 'little', 'small')]
    pick = next((w for w in words if w.lower() not in GENERIC and len(w) > 1), words[0] if words else title)
    return pick.upper()


# ------------------------------------------------------------- painting --
def noise(shape, rng, scale):
    h, w = shape
    g = rng.random((max(2, h // scale) + 1, max(2, w // scale) + 1)).astype(np.float32)
    im = Image.fromarray((g * 255).astype(np.uint8)).resize((w, h), Image.BICUBIC)
    return np.asarray(im, np.float32) / 255.0


def covering_texture(cov, colour, shape, rng):
    """(albedo, height, rough) for a covering: leather grain, cloth weave, vellum, paper."""
    h, w = shape
    base = rgb(colour)[None, None, :] * np.ones((h, w, 1), np.float32)
    n1, n2 = noise(shape, rng, 6), noise(shape, rng, 2)
    if cov in ('calf', 'roan'):                                   # smooth leather, mottled, worn
        alb = base * (0.86 + 0.22 * n1[..., None]) * (0.96 + 0.06 * n2[..., None])
        hgt, rough = n2 * 0.15, 0.55 + 0.1 * n1
    elif cov == 'morocco':                                       # pebbled grain
        peb = noise(shape, rng, 1)
        alb = base * (0.9 + 0.12 * peb[..., None])
        hgt, rough = peb * 0.6, 0.5 + 0.1 * peb
    elif cov in ('cloth', 'buckram', 'silk'):                    # woven
        y, x = np.mgrid[0:h, 0:w]
        p = 2 if cov != 'buckram' else 3
        weave = ((x // p + y // p) % 2).astype(np.float32)
        alb = base * (0.9 + 0.08 * weave[..., None] + 0.06 * n1[..., None])
        hgt, rough = weave * 0.3, 0.9 - 0.25 * (cov == 'silk')
    elif cov == 'vellum':
        alb = base * (0.9 + 0.14 * n1[..., None])
        hgt, rough = n1 * 0.1, 0.6 + 0.05 * n2
    elif cov == 'wood':
        y, x = np.mgrid[0:h, 0:w]
        grain = 0.5 + 0.5 * np.sin(y / 3.0 + n1 * 6)
        alb = base * (0.8 + 0.25 * grain[..., None])
        hgt, rough = grain * 0.2, 0.7
    elif cov == 'clay':                                          # sun-dried or fired: matte, mottled, a little pitted
        pit = (noise(shape, rng, 1) > 0.86).astype(np.float32)
        alb = base * (0.84 + 0.22 * n1[..., None] + 0.05 * n2[..., None]) * (1 - 0.18 * pit[..., None])
        hgt, rough = n1 * 0.3 - pit * 0.2, 0.95
    elif cov == 'bronze':                                        # cast, dark, with verdigris in the low places
        alb = base * (0.8 + 0.3 * n1[..., None])
        green = (n2 > 0.7)[..., None]
        alb = np.where(green, alb * 0.6 + rgb('#4E7A62') * 0.4, alb)
        hgt, rough = n2 * 0.2, 0.45
    elif cov == 'wax':                                           # a wooden leaf, its face a wax panel (painted later)
        y, x = np.mgrid[0:h, 0:w]
        grain = 0.5 + 0.5 * np.sin(y / 3.0 + n1 * 6)
        alb = rgb('#B89A6A')[None, None, :] * (0.8 + 0.25 * grain[..., None]) * np.ones((h, w, 1), np.float32)
        hgt, rough = grain * 0.2, 0.7
    elif cov == 'papyrus':                                       # strips laid across and along
        y, x = np.mgrid[0:h, 0:w]
        fib = 0.5 + 0.25 * np.sin(x * 1.7 + n1 * 5) + 0.25 * np.sin(y * 0.9 + n2 * 4)
        alb = base * (0.84 + 0.22 * fib[..., None])
        hgt, rough = fib * 0.15, 0.85
    elif cov == 'slate':                                         # split stone: fine grain, faint cleavage lines
        y, x = np.mgrid[0:h, 0:w]
        cleave = (np.sin(y / 7.0 + n1 * 3) > 0.92).astype(np.float32)
        alb = base * (0.88 + 0.12 * n2[..., None] + 0.08 * cleave[..., None])
        hgt, rough = cleave * 0.2 + n2 * 0.05, 0.75
    elif cov == 'palm':                                          # palm-leaf: long ribs
        y, x = np.mgrid[0:h, 0:w]
        rib = 0.5 + 0.5 * np.sin(x * 2.2 + n1 * 2)
        alb = base * (0.86 + 0.16 * rib[..., None])
        hgt, rough = rib * 0.15, 0.6
    elif cov == 'lead':                                          # sheet lead hammered over boards: soft dents, a pale bloom
        dent = noise(shape, rng, 3)
        alb = base * (0.82 + 0.2 * n1[..., None] + 0.06 * dent[..., None])
        bloom = np.clip((n2 - 0.62) * 3.0, 0, 1)[..., None]
        alb = alb * (1 - 0.4 * bloom) + rgb('#B4B8B6') * 0.4 * bloom
        hgt, rough = dent * 0.35 + n2 * 0.05, 0.5 + 0.15 * n1
    elif cov == 'bark':                                          # birch-bark: pale, with dark lenticels across it
        len_ = (noise(shape, rng, 2) > 0.88).astype(np.float32)
        alb = base * (0.9 + 0.12 * n1[..., None]) * (1 - 0.45 * len_[..., None])
        hgt, rough = n1 * 0.1, 0.7
    else:                                                        # paper boards
        alb = base * (0.92 + 0.1 * n1[..., None])
        hgt, rough = n2 * 0.08, 0.85
    return np.clip(alb, 0, 1), hgt.astype(np.float32), np.broadcast_to(rough, (h, w)).astype(np.float32)


# ---------------------------------------------------- rolls and tablets (forms s, t) --
# Their label words (writing's `spine`) on SM_Vol_Scroll's sillybos and SM_Vol_Tablet's aisle edge (lead,
# 2026-11-28: the Tablet Vault's tablets and rolls had no words): a work's layer as a codex's, its material read
# from writing's first clause.
ST_FORMATS = {'s': 'scroll', 't': 'tablet'}
ST_MESH = {'scroll': 'SM_Vol_Scroll_64', 'tablet': 'SM_Vol_Tablet_30'}   # the number: the thickness (mm) game core reads
ST_MATS = (                       # (pattern, material), the one named first wins
    (r'birch-?bark|bark', 'bark'), (r'terracotta|stoneware|ever-clay|clay', 'clay'), (r'bronze|copper|brass', 'bronze'),
    (r'wax', 'wax'), (r'papyrus|rush-pith', 'papyrus'), (r'palm-leaf|palm leaf', 'palm'),
    (r'slate|reef-stone|stone', 'slate'), (r'goatskin|parchment|vellum|membranes?', 'vellum'),
    (r'leather', 'calf'), (r'silk', 'silk'), (r'paper', 'paper'), (r'linen', 'cloth'),
    (r'wood(?:en)?|sycamore|cypress|poplar|oak|birch|hazel|alder|pine|lime-wood|limewood|boxwood|willow|ash|cedar|boards?|'
     r'slips|sticks|rods', 'wood'))
ST_COLOUR = {'clay': 'buff', 'bronze': 'bronze', 'wax': 'black', 'papyrus': 'straw', 'palm': 'straw', 'slate': 'slate',
             'bark': 'cream', 'vellum': 'vellum', 'calf': 'brown', 'silk': 'blue', 'paper': 'cream', 'cloth': 'linen',
             'wood': 'wood'}


def st_binding(work, orig=None):
    """A roll's or tablet's binding: its material from writing's first clause (after any 'none:'), its colour from
    writing's colour; no bands, label, numeral plate or edges of its own. A retelling keeps its own material and
    colour (writing 348c2537: Kanesh, Nippur and Eastgate are clay of clay, told apart by colour) with the edition
    star."""
    text = (work.get('binding_text') or '').lower()
    t = re.sub(r'^\s*none:\s*', '', text).split(';')[0]
    hits = []
    for pat, mat in ST_MATS:
        m = re.search(r'(?<![a-z])(?:' + pat + r')(?![a-z])', t)
        if m:
            hits.append((m.start(), ST_MATS.index((pat, mat)), mat))
    mat = min(hits)[2] if hits else ('papyrus' if work.get('format') == 'scroll' else 'clay')
    wax = re.search(r'(?:([a-z\-]+)\s+)?(?:bees)?wax(?![a-z])', t)
    if wax:                                                  # a wax tablet names its wooden leaf first: it is wax
        mat = 'wax'
    col = re.sub(r'\s+', '-', (work.get('colour') or '').lower().strip())
    if wax and wax.group(1) and wax.group(1).replace('golden-brown', 'honey') in PALETTE:
        col = wax.group(1).replace('golden-brown', 'honey')      # the wax's own colour (Hermopolis: "black wax")
    col = re.sub(r'(dove|sea|lead|smoke|pale|blue|bottle|dark|iron|brick|wine|olive|slate|red)-(grey|green|brown|red|blue)', r'\1-\2', col)
    k = None
    for key in PALETTE:
        m = re.search(r'(?<![a-z])' + re.escape(key) + r'(?![a-z])', col)
        if m and (k is None or (m.start(), -len(key)) < k[0]):
            k = ((m.start(), -len(key)), key)
    b = {'covering': mat, 'colour': k[1] if k else ST_COLOUR[mat], 'style': 'full', 'bands': 0, 'tooling': 'none',
         'label': 'none', 'edges': 'plain', 'boards': 'paper', 'numeral': 'arabic', 'numeral_label': 'paper',
         'shade': float(seeded('st:' + work['id']).uniform(-0.08, 0.08)), 'made_of': mat}
    b['spine_title'] = (spine_word(work.get('spine')) or (orig or {}).get('spine_title') or short_title(work.get('title', work['id'])))[:14]
    if orig is not None:
        b['edition_mark'] = True
        b['edition_of'] = work.get('edition_of')
    return b


def st_layer(work, b):
    """A roll's or tablet's layer. Tablet: the whole layer its material (the faces on the board region, the
    edges on the edges region), its word down the aisle edge (the spine strip) in ink or incised, on a paper slip
    where the material would swallow it. Roll: the roll on the board region, its ends on the edges region, and the
    spine strip's middle a parchment sillybos with the word across it, as the tag shows it (64 x 24 mm)."""
    rng = seeded('layer:' + work['id'])
    alb, hgt, rough = covering_texture(b['covering'], b['colour'], (H, W), rng)
    alb = np.clip(alb * (1 + b.get('shade', 0.0)), 0, 1).copy()
    s0, s1 = SPINE
    b0, b1 = BOARD
    e0, e1 = EDGES
    cx = (s0 + s1) // 2
    if b['covering'] == 'wax':                                   # the wax panel in the leaf's face
        alb[int(H * 0.06):int(H * 0.94), b0 + 4:b1 - 4] = rgb(b['colour']) * (0.92 + 0.08 * noise((int(H * 0.94) - int(H * 0.06), b1 - b0 - 8), rng, 4)[..., None])
    if work.get('format') == 'scroll':                           # the roll's ends: the spiral of the rolled sheet
        yy, xx = np.mgrid[0:H, 0:e1 - e0].astype(np.float32)
        rr = np.hypot((xx - (e1 - e0) / 2) / ((e1 - e0) / 2), (yy - H / 2) / (H / 2))
        alb[:, e0:e1] = alb[:, e0:e1] * (0.8 + 0.2 * (np.sin(rr * 40) > 0)[..., None])
    title = b['spine_title']
    f = font(FONT_SPINE, 64)
    try:
        f.set_variation_by_name('Bold')
    except Exception:
        pass
    box = f.getbbox(title, anchor='lt')
    timg = Image.new('L', (box[2] - box[0] + 8, box[3] - box[1] + 8), 0)
    ImageDraw.Draw(timg).text((4 - box[0], 4 - box[1]), title, font=f, fill=255, anchor='lt')
    aspect = timg.size[0] / timg.size[1]                         # the word's width over its height
    timg = timg.rotate(-90, expand=True)                         # reads head to tail (on the tag: left to right)
    img = Image.fromarray(np.uint8(np.clip(alb, 0, 1) * 255))
    d = ImageDraw.Draw(img)
    px_across = (s1 - s0) / SPINE_REF_M                          # strip px a metre across
    if work.get('format') == 'scroll':
        tw, th = 0.064, 0.024
        tag_w = int(round(th * px_across))                       # the strip's middle the tag samples
        d.rectangle((cx - tag_w // 2 - 1, 0, cx + tag_w // 2 + 1, H), fill=tuple(int(v * 255) for v in rgb('#E6D9B8')))
        along_px_m = H / tw                                      # strip px a metre along (the tag's width)
        hm = min(0.016, 0.056 / aspect)                          # the letters' height on the tag (m)
        cross, along = max(6, int(hm * px_across)), int(hm * aspect * along_px_m)
        ink = (52, 36, 26)
    else:
        T, Ht = 0.03, 0.20
        vis = T * px_across
        cross = max(6, int(vis * 0.8))
        along = min(int(timg.size[1] * cross / timg.size[0] * (H / Ht) / px_across), int(H * 0.8))
        lum = float(np.mean(rgb(b['colour']) * np.array([0.2126, 0.7152, 0.0722])) * 3)
        if b['covering'] in ('bronze',):
            ink = (226, 196, 140)                                # cleaned bright along the letters
        elif lum >= 0.5:
            ink = (40, 32, 26)
        elif lum < 0.25:
            ink = (226, 214, 188)
        else:                                                    # mid tones: a paper slip on the edge, ink on it
            pw = int(vis) - 2
            d.rectangle((cx - pw // 2, int(H * 0.08), cx + pw // 2, int(H * 0.92)), fill=(228, 218, 192))
            ink = (40, 32, 26)
    timg = timg.resize((cross, along), Image.LANCZOS)
    oy = (H - along) // 2
    img.paste(Image.new('RGB', timg.size, ink), (cx - cross // 2, oy), timg)
    if b.get('edition_mark'):
        sy, r5 = int(H * 0.035), 5
        star = [(cx + (r5 if k % 2 == 0 else r5 * 0.45) * math.sin(math.pi * k / 5),
                 sy - (r5 if k % 2 == 0 else r5 * 0.45) * math.cos(math.pi * k / 5)) for k in range(10)]
        d.polygon(star, fill=ink)
    alb = np.asarray(img, np.float32) / 255.0
    metal = np.zeros((H, W), np.float32)
    if b['covering'] == 'bronze':
        metal[:] = 0.6
    return alb, hgt, rough, metal


def marbled(shape, rng, colour):
    h, w = shape
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    n = noise(shape, rng, 8)
    v = np.sin(x / 5.0 + n * 9 + np.sin(y / 11.0) * 3)
    c1, c2, c3 = rgb(colour) * 0.6 + 0.25, rgb('cream'), rgb('slate')
    t = (v[..., None] + 1) / 2
    out = c1 * t + c2 * (1 - t)
    vein = (np.abs(v) < 0.08)[..., None]
    return np.where(vein, c3, out).astype(np.float32)


def font(path, px):
    return ImageFont.truetype(path, px)


def work_layer(work, b):
    """The work's layer: albedo (H x W), height, rough, metal."""
    rng = seeded('layer:' + work['id'])
    alb, hgt, rough = covering_texture(b['covering'], b['colour'], (H, W), rng)
    alb = np.clip(alb * (1 + b.get('shade', 0.0)), 0, 1)
    alb, hgt, rough = alb.copy(), hgt.copy(), rough.copy()
    metal = np.zeros((H, W), np.float32)
    gilt = rgb('#C9A24A')
    s0, s1 = SPINE
    b0, b1 = BOARD
    # half / quarter: the boards in another covering, the spine (and for half, the corners) in the leather
    if b.get('style') in ('half', 'quarter'):
        bt = b.get('boards', 'marbled')
        if bt == 'marbled':
            balb = marbled((H, b1 - b0), rng, b['colour'])
            bh, br = np.zeros((H, b1 - b0), np.float32), np.full((H, b1 - b0), 0.8, np.float32)
        else:
            balb, bh, br = covering_texture('cloth' if bt == 'cloth' else 'paper',
                                            b.get('boards_colour', 'dove-grey' if bt == 'paper' else b['colour']), (H, b1 - b0), rng)
        keep = 10 if b['style'] == 'half' else 6           # the leather's turn onto the boards at the spine side
        leather = alb.copy()
        alb[:, b0 + keep:b1] = balb[:, keep:]
        hgt[:, b0 + keep:b1] = bh[:, keep:]
        rough[:, b0 + keep:b1] = br[:, keep:]
        if b['style'] == 'half':                           # leather corners at the fore-edge
            yy, xx = np.mgrid[0:H, 0:W]
            k = 24
            corner = (xx >= b1 - k) & (xx < b1) & (((yy < k) & (b1 - xx + yy <= k)) | ((yy >= H - k) & (b1 - xx + (H - 1 - yy) <= k)))
            alb[corner] = leather[corner]
    # the text block's edges
    ec = {'gilt': gilt, 'sprinkled': rgb('#C8B48A'), 'marbled': None}.get(b.get('edges'), rgb('#E2D7BC'))
    e0, e1 = EDGES
    if b.get('edges') == 'marbled':
        alb[:, e0:e1] = marbled((H, e1 - e0), rng, b['colour'])
    else:
        alb[:, e0:e1] = ec
        if b.get('edges') == 'sprinkled':
            m = rng.random((H, e1 - e0)) < 0.08
            alb[:, e0:e1][m] = rgb('#8A2A22')
        if b.get('edges') == 'gilt':
            metal[:, e0:e1] = 1.0
            rough[:, e0:e1] = 0.3
    y = np.arange(H)[:, None]
    # spine: bands and compartments
    nb = int(b.get('bands', 0) or 0)
    tool = b.get('tooling', 'none')
    top, bot = int(H * 0.07), int(H * 0.93)
    if nb:
        ys = [int(H * f) for f in band_ys(nb)]                    # the numeral's compartment at NUMERAL_AT
        for yb in ys:
            prof = np.clip(1 - ((y - yb) / 5.0) ** 2, 0, 1)
            hgt[:, s0:s1] += prof * 1.0
            alb[:, s0:s1] = alb[:, s0:s1] * (1 - 0.15 * (np.abs(y - yb) == 6)[..., None])
            if tool in ('gilt', 'blind'):
                for off in (-8, 8):
                    row = yb + off
                    if tool == 'gilt':
                        alb[row:row + 1, s0:s1] = gilt; metal[row:row + 1, s0:s1] = 1; rough[row:row + 1, s0:s1] = 0.3
                    else:
                        hgt[row:row + 1, s0:s1] -= 0.4; alb[row:row + 1, s0:s1] *= 0.8
        comps = [top] + ys + [bot]
    else:
        comps = [top, bot]
        for row in (top, bot):                             # head and tail rules
            if tool == 'gilt':
                alb[row - 1:row + 2, s0:s1] = gilt; metal[row - 1:row + 2, s0:s1] = 1; rough[row - 1:row + 2, s0:s1] = 0.3
            elif tool == 'blind':
                hgt[row:row + 2, s0:s1] -= 0.4; alb[row:row + 2, s0:s1] *= 0.8
    # ornaments in each compartment (gilt or blind), skipping the label's
    label = b.get('label', 'none')
    label_comp = 1 if nb >= 2 else None
    cx = (s0 + s1) // 2
    img = Image.fromarray(np.uint8(np.clip(alb, 0, 1) * 255))
    d = ImageDraw.Draw(img)
    mimg = Image.new('L', (W, H), 0); md = ImageDraw.Draw(mimg)
    # the title: down the spine, head to tail, in bold Roman capitals as large as the work's thinnest volume can show
    # (a thin volume samples the strip's middle), on a lettering piece where the covering would swallow it
    # (playtest 2026-11-27b: the old 12-15 px title was 3-4 texels tall in the tile, unreadable at 1.6 m)
    tmin = min((v.get('thickness_cm', 3.0) / 100 for v in (work.get('volumes') or [{}])), default=0.03)
    vis = (s1 - s0) * min(1.0, THICK[thick_class(tmin)] / SPINE_REF_M)     # the strip's px the thinnest volume shows
    if nb >= 2:
        t0, t1 = comps[0] + 5, comps[numeral_comp(nb)] - 5            # the compartments above the numeral's
    else:
        t0, t1 = int(H * 0.11), int(H * 0.60)                         # head to 0.6 H: the numeral sits below
    for i in range(len(comps) - 1):                                   # ornaments where no title, numeral or band is
        cy = (comps[i] + comps[i + 1]) // 2
        if comps[i] < t1 or i == len(comps) - 2 or (nb and i == numeral_comp(nb)):
            continue
        if nb and tool in ('gilt', 'blind') and comps[i + 1] - comps[i] > 24:
            col = (201, 162, 74) if tool == 'gilt' else tuple(int(v * 200) for v in rgb(b['colour']))
            r_ = 4
            d.polygon([(cx, cy - r_), (cx + r_, cy), (cx, cy + r_), (cx - r_, cy)], fill=col)
            if tool == 'gilt':
                md.polygon([(cx, cy - r_), (cx + r_, cy), (cx, cy + r_), (cx - r_, cy)], fill=255)
    title = b['spine_title']
    f = font(FONT_SPINE, 64)
    try:
        f.set_variation_by_name('Bold')
    except Exception:
        pass
    box = f.getbbox(title, anchor='lt')
    timg = Image.new('L', (box[2] - box[0] + 8, box[3] - box[1] + 8), 0)
    ImageDraw.Draw(timg).text((4 - box[0], 4 - box[1]), title, font=f, fill=255, anchor='lt')
    timg = timg.rotate(-90, expand=True)                              # reads head to tail
    cross = max(6, int(vis * 0.8))                                    # the letters' height across the spine
    along = min(int(timg.size[1] * cross / timg.size[0]), t1 - t0)    # and the title's length down it
    timg = timg.resize((cross, along), Image.LANCZOS)
    lum = float(np.mean(rgb(b['colour']) * np.array([0.2126, 0.7152, 0.0722])) * 3)
    leather = b['covering'] in ('calf', 'morocco', 'roan')
    if label == 'paper':
        piece, ink = (228, 218, 192), (40, 32, 26)
    elif lum >= 0.5:                                                 # a light covering: dark letters, no piece
        piece, ink = None, (40, 32, 26)
    elif lum < 0.22 and (leather or tool == 'gilt'):                 # dark leather: gilt straight on it
        piece, ink = None, (214, 176, 84)
    else:                                                            # mid tones: a dark lettering piece, gilt on it
        piece = tuple(int(v * 255) for v in rgb(NUMERAL_SCHEMES.get(label, NUMERAL_SCHEMES['black'])[0]))
        ink = (214, 176, 84)
    oy = t0 + (t1 - t0 - along) // 2
    if piece:
        pw = min(int(vis) - 2, cross + 6)
        d.rectangle((cx - pw // 2, oy - 4, cx + (pw - pw // 2), oy + along + 4), fill=piece)
        hgt[oy - 4:oy + along + 4, cx - pw // 2:cx + (pw - pw // 2)] += 0.25
    ox = cx - cross // 2
    img.paste(Image.new('RGB', timg.size, ink), (ox, oy), timg)
    if ink == (214, 176, 84):
        mimg.paste(timg, (ox, oy), timg)
    if b.get('edition_mark'):                             # another edition of a title the shelf already has
        sy, r5 = int(H * 0.035), 5
        star = [(cx + (r5 if k % 2 == 0 else r5 * 0.45) * math.sin(math.pi * k / 5),
                 sy - (r5 if k % 2 == 0 else r5 * 0.45) * math.cos(math.pi * k / 5)) for k in range(10)]
        scol = (201, 162, 74) if tool == 'gilt' or b['covering'] in ('calf', 'morocco', 'roan') else (40, 32, 26)
        d.polygon(star, fill=scol)
        if scol == (201, 162, 74):
            md.polygon(star, fill=255)
    # board tooling: a ruled frame, gilt or blind
    if tool in ('gilt', 'blind'):
        col = (201, 162, 74) if tool == 'gilt' else tuple(int(v * 190) for v in rgb(b['colour']))
        d.rectangle((b0 + 6, 10, b1 - 6, H - 10), outline=col, width=1)
        d.rectangle((b0 + 9, 13, b1 - 9, H - 13), outline=col, width=1)
        if tool == 'gilt':
            md.rectangle((b0 + 6, 10, b1 - 6, H - 10), outline=255, width=1)
            md.rectangle((b0 + 9, 13, b1 - 9, H - 13), outline=255, width=1)
    alb = np.asarray(img, np.float32) / 255.0
    gm = np.asarray(mimg, np.float32) / 255.0
    metal = np.maximum(metal, gm)
    rough = np.where(gm > 0.5, 0.3, rough)
    # wear: rubbed spine edges and head/tail caps
    wear = np.zeros((H, W), np.float32)
    for xx in (s0, s0 + 1, s1 - 2, s1 - 1):
        wear[:, xx] = 0.25
    wear[:6, s0:s1] = wear[-6:, s0:s1] = 0.2
    alb = alb * (1 - wear[..., None] * 0.5) + rgb('#B8A080') * wear[..., None] * 0.5
    return alb, hgt, rough, metal


BAND_AT = 0.10                        # the stratum band's centre, as a fraction of the height from the base


NUMERAL_AT = 0.28                     # every numeral plate's centre, from the base (one merged volume mesh: lighting's
                                      # mm/book-scale, 2026-11-28: the plate is a region of SM_Vol_<F>_<T>, at one height)


def numeral_comp(nb):
    """The compartment (from the head, 0-based) that carries a banded spine's numeral: the one above the last band,
    so the title runs down the compartments above it (one band: the one below it)."""
    return 1 if nb == 1 else max(nb - 1, 0)


def band_ys(nb, top=0.07, bot=0.93):
    """The raised bands' heights (fractions from the head). The numeral's compartment is centred at NUMERAL_AT from
    the base, at an even compartment's height, and the other bands are spaced evenly between the head and it."""
    if not nb:
        return []
    h = (bot - top) / (nb + 1)
    c = 1 - NUMERAL_AT
    if nb == 1:
        return [c - h / 2]
    lo, hi = c - h / 2, c + h / 2
    return [top + (lo - top) * (i + 1) / (nb - 1) for i in range(nb - 2)] + [lo, hi]


def numeral_at(nb):
    """The numeral plate's centre as a fraction of the height from the base: the same on every spine."""
    return NUMERAL_AT


def normal_from_height(h, strength=2.0):
    gy, gx = np.gradient(h)
    n = np.stack([-gx * strength, gy * strength, np.ones_like(h)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return (n * 0.5 + 0.5)


def save_layers(stem, alb, hgt, rough, metal):
    Image.fromarray(np.uint8(np.clip(alb, 0, 1) * 255)).save(stem + '.jpg', quality=90)
    small = lambda a: np.asarray(Image.fromarray(a.astype(np.float32)).resize(MAPS, Image.BILINEAR))
    nrm = normal_from_height(small(hgt), 1.6)
    Image.fromarray(np.uint8(np.clip(nrm, 0, 1) * 255)).save(stem + '_normal.webp', lossless=True)
    orm = np.stack([np.ones_like(small(rough)), small(rough), small(metal)], -1)
    Image.fromarray(np.uint8(np.clip(orm, 0, 1) * 255)).save(stem + '_orm.webp', lossless=True)


def bake_tile(alb, hgt, metal, size=TILE, pad=PAD):
    """A work's tile: the painter's layer with its relief lit from the head (the bands and tooling read without a
    normal map) and its gilt lifted, scaled to `size`, edge-extended by `pad`."""
    gy, gx = np.gradient(hgt.astype(np.float32))
    lit = np.clip(1 - 3.0 * gy - 1.2 * gx, 0.7, 1.3)
    a = np.clip(alb * lit[..., None] * (1 + 0.3 * metal[..., None]), 0, 1)
    t = np.asarray(Image.fromarray(np.uint8(a * 255)).resize(size, Image.LANCZOS))
    return np.pad(t, ((pad, pad), (pad, pad), (0, 0)), mode='edge')


def pages(tiles, atlas, stem):
    """Pack padded tiles (all one size) into atlas pages, left to right then top to bottom; returns the files."""
    cols, rows = atlas
    th, tw = tiles[0].shape[:2]
    files = []
    for k in range(0, len(tiles), cols * rows):
        page = np.zeros((rows * th, cols * tw, 3), np.uint8)
        for i, t in enumerate(tiles[k:k + cols * rows]):
            r_, c_ = divmod(i, cols)
            page[r_ * th:(r_ + 1) * th, c_ * tw:(c_ + 1) * tw] = t
        name = f'{stem}_{k // (cols * rows):02d}.jpg'
        Image.fromarray(page).save(os.path.join(ASSETS, name), quality=92)
        files.append(name)
    return files


def page_mib(atlas, tile, pad, n_pages):
    """GPU bytes of n pages, RGBA8 with a full mip chain (4/3)."""
    w, h = atlas[0] * (tile[0] + 2 * pad), atlas[1] * (tile[1] + 2 * pad)
    return n_pages * w * h * 4 * 4 / 3 / 2 ** 20


def display_covers():
    """work -> its painted front board, from art/books/cover_art/option_b.json and cover_variants.json."""
    ob_p = os.path.join(ART, 'books', 'cover_art', 'option_b.json')
    cv_p = os.path.join(ASSETS, 'cover_variants.json')
    if not (os.path.exists(ob_p) and os.path.exists(cv_p)):
        return {}
    cv = json.load(open(cv_p, encoding='utf-8'))['books']
    out = {}
    for pk in json.load(open(ob_p, encoding='utf-8'))['picks']:
        book = pk.get('existing_painting') or pk.get('board_from_book')
        c = cv.get(book) if book else None
        if pk.get('existing_painting') and c:
            out[pk['work']] = {'room': pk['room'], 'book': book, 'mesh': c['mesh'], 'material': c['material'],
                               'variant': c['variant'], 'unid_variant': c['unid_variant'], 'hero': c.get('hero', False),
                               'status': 'painted'}
        else:
            out[pk['work']] = {'room': pk['room'], 'book': book, 'status': 'pending'}
    return out


def numeral_atlas(pairs):
    """One material for every (plate scheme, numeral) pair in use, in the lock's order: the plate's colour, its
    ink and rule, drawn at 64 and scaled to NUM_TILE."""
    tiles = []
    for key in pairs:
        scheme, txt = key.split('|', 1)
        bg, ink, is_gilt = NUMERAL_SCHEMES.get(scheme, NUMERAL_SCHEMES['black'])
        img = Image.new('RGB', (64, 64), tuple(int(v * 255) for v in rgb(bg)))
        d = ImageDraw.Draw(img)
        d.rectangle((2, 2, 61, 61), outline=tuple(int(v * 255) for v in rgb(ink)), width=3)
        size = 44
        while size > 7:
            f = font(FONT_NUM, size)
            if d.textlength(txt, font=f) <= 54:
                break
            size -= 1
        d.text((32, 33), txt, font=f, fill=tuple(int(v * 255) for v in rgb(ink)), anchor='mm')
        t = np.asarray(img.resize((NUM_TILE, NUM_TILE), Image.LANCZOS))
        tiles.append(np.pad(t, ((PAD, PAD), (PAD, PAD), (0, 0)), mode='edge'))
    files = pages(tiles, NUM_ATLAS, 'bind_numerals') if tiles else []
    write_json({'bmat': 1, 'base_color': [1, 1, 1], 'base_maps': files, 'atlas': list(NUM_ATLAS), 'atlas_pad': PAD,
                'wrap': 'clamp', 'roughness': 0.55, 'metallic': 0.0}, os.path.join(ASSETS, 'bind_numerals.bmat'))
    return page_mib(NUM_ATLAS, (NUM_TILE, NUM_TILE), PAD, len(files))


# ------------------------------------------------------ numerals, bands --
def numeral_layers(extra=()):
    """Per scheme: roman I..XX then arabic 1..99 -> variant = index into that list."""
    names = [roman(n) for n in range(1, ROMAN_MAX + 1)] + [str(n) for n in range(1, ARABIC_MAX + 1)] + list(extra)
    out = {}
    for scheme, (bg, ink, is_gilt) in NUMERAL_SCHEMES.items():
        files = []
        for k, txt in enumerate(names):
            img = Image.new('RGB', (64, 64), tuple(int(v * 255) for v in rgb(bg)))
            d = ImageDraw.Draw(img)
            d.rectangle((2, 2, 61, 61), outline=tuple(int(v * 255) for v in rgb(ink)), width=2)
            size = 40
            while size > 7:
                f = font(FONT_NUM, size)
                if d.textlength(txt, font=f) <= 52:
                    break
                size -= 1
            d.text((32, 33), txt, font=f, fill=tuple(int(v * 255) for v in rgb(ink)), anchor='mm')
            name = f'bind_num_{scheme}_{k:03d}.jpg'
            img.save(os.path.join(ASSETS, name), quality=92)
            files.append(name)
        bmat = {'bmat': 1, 'base_color': [1, 1, 1], 'base_maps': files, 'wrap': 'clamp',
                'roughness': 0.6 if not is_gilt else 0.45, 'metallic': 0.0}
        write_json(bmat, os.path.join(ASSETS, f'bind_numerals_{scheme}.bmat'))
        out[scheme] = f'bind_numerals_{scheme}'
    return names, out


BAND_SCALE = 2                       # the band layers at 128 x 32 (lighting, 2026-11-28: crisp at reading distance)


def band_layers():
    """The stratum band at the spine's foot (keepers-order.md § 1, art-bible): rubbed (unidentified),
    still (a glowless Stratum III), then 0, I, II, III, IV with a small blind numeral."""
    import json as _j
    strat = _j.load(open(os.path.join(ART, 'kit_spec.json'), encoding='utf-8'))['stratum']
    base, emis, tint, orm = [], [], [], []
    S = BAND_SCALE                                           # drawn on the 64 x 16 grid, at S x the pixels
    W_, H_ = 64 * S, 16 * S
    dot = lambda dr, x, y, c: dr.rectangle((x * S, y * S, x * S + S - 1, y * S + S - 1), fill=c)
    for k in BANDS:
        img = Image.new('RGB', (W_, H_), (0, 0, 0))
        e = Image.new('RGB', (W_, H_), (0, 0, 0))
        d, de = ImageDraw.Draw(img), ImageDraw.Draw(e)
        glow = None
        if k == 'rubbed':
            img.paste((96, 74, 52), (0, 0, W_, H_))
            for i in range(40):
                dot(d, (i * 37) % 64, (i * 11) % 16, (120, 96, 70))
        elif k == 'still':
            img.paste((84, 100, 122), (0, 0, W_, H_))
        else:
            s = strat[k]
            c = tuple(int(v * 255) for v in rgb(s['band']))
            img.paste(c, (0, 0, W_, H_))
            pat = s['pattern']
            if pat == 'gilt_rules':
                for y in (2, 13):
                    d.rectangle((0, y * S, W_ - 1, y * S + S - 1), fill=(230, 200, 110))
            elif pat == 'split':
                d.rectangle((0, 7 * S + S // 2, W_ - 1, 9 * S + S // 2 - 1), fill=(20, 40, 36))
            elif pat == 'circuit':
                for x in (4, 16, 40, 52):                # (not 28: the numeral sits there)
                    for dr, col in ((d, (150, 180, 255)), (de, (127, 168, 255))):
                        dr.rectangle((x * S, 3 * S, x * S + S - 1, 8 * S + S - 1), fill=col)
                        dr.rectangle((x * S, 8 * S, (x + 6) * S + S - 1, 8 * S + S - 1), fill=col)
                glow = 3.0
            elif pat == 'scorched':
                for i in range(30):
                    x = (i * 23) % 64; y = (i * 7) % 16
                    dot(d, x, y, (255, 110, 40)); dot(de, x, y, (255, 90, 31))
                glow = 3.5
            num = {'0': '0', 'I': 'I', 'II': 'II', 'III': 'III', 'IV': 'IV'}[k]
            d.text((W_ // 2, H_ // 2), num, font=font(FONT_NUM, 9 * S), fill=tuple(max(0, v - 50) for v in c), anchor='mm')
        name = f'bind_band_{k}.jpg'
        img.save(os.path.join(ASSETS, name), quality=92, subsampling=0)   # 4:4:4: the thin rules keep their colour
        base.append(name)
        # its ORM (lighting, materials/VALUES.md): the gilt rules metal (B 1) at roughness ~0.4, the rest matte cloth
        # (0.55, no metal); lossless, so the thin rules keep their channels apart
        om = np.zeros((H_, W_, 3), np.uint8)
        om[..., 0], om[..., 1] = 255, int(0.55 * 255)
        if k not in ('rubbed', 'still') and strat[k]['pattern'] == 'gilt_rules':
            for y in (2, 13):
                om[y * S:y * S + S, :, 1], om[y * S:y * S + S, :, 2] = int(0.4 * 255), 255
        on = f'bind_band_{k}_orm.webp'
        Image.fromarray(om).save(os.path.join(ASSETS, on), lossless=True)
        orm.append(on)
        en = f'bind_band_{k}_emissive.webp'
        e.save(os.path.join(ASSETS, en), lossless=True)
        emis.append(en)
        tint.append([1, 1, 1, glow] if glow else [0, 0, 0, 0])
    write_json({'bmat': 1, 'base_color': [1, 1, 1], 'base_maps': base, 'emissive_maps': emis, 'emissive_variants': tint,
                'orm_maps': orm, 'roughness': 1.0, 'metallic': 1.0, 'sheen': 0.2, 'sheen_tint': 0.5,
                'wrap': 'repeat'}, os.path.join(ASSETS, 'bind_bands.bmat'))
    return {k: i for i, k in enumerate(BANDS)}


# ---------------------------------------------------------------- output --
def write_json(obj, path, **kw):
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(obj, f, indent=1, **kw)
        f.write('\n')


def thick_class(t):
    return min(range(len(THICK)), key=lambda i: abs(THICK[i] - t))


def build(works, sheet_room=None):
    """works: [{id, room, title, format, class, stratum, binding{}, binding_text, colour, volumes: [{index, thickness_cm}]}]"""
    os.makedirs(ASSETS, exist_ok=True)
    lock = json.load(open(LOCK, encoding='utf-8')) if os.path.exists(LOCK) else {}
    lock.pop('_numerals_extra', None)                        # the first build's per-scheme lists
    pairs = lock.setdefault('_numeral_pairs', [])            # 'scheme|numeral' in use, appended, never moved
    bands = band_layers()
    out = {'_doc': 'art/tools/bindings.py: a work\'s binding layer in its room\'s material, its volumes\' meshes and '
                   'numeral / band variants. See art/books/BINDINGS.md.',
           'layout': {'layer_px': [W, H], 'spine_px': SPINE, 'board_px': BOARD, 'edges_px': EDGES, 'spine_ref_m': SPINE_REF_M,
                      'tile_px': list(TILE), 'atlas': list(ATLAS), 'atlas_pad': PAD,
                      '_note': 'the meshes\' UVs are fractions of layer_px; a work is one atlas tile (variant = slot)'},
           'formats': dict({k: {'height_m': v[0], 'width_m': v[1]} for k, v in FORMATS.items()},
                           scroll={'mesh': 'SM_Vol_Scroll_64', 'height_m': 0.064, 'width_m': 0.362,
                                   '_note': 'a roll lying along the shelf depth (width_m), the sillybos at the aisle end'},
                           tablet={'mesh': 'SM_Vol_Tablet_30', 'height_m': 0.20, 'width_m': 0.14}),
           'thickness_classes_m': THICK,
           'meshes': {'body': 'SM_Vol_<Format>_<T>', 'numeral': 'SM_VolNumeral_<T>', 'band': 'SM_VolBand_<T>',
                      '_T': 'thickness class as millimetres: ' + ', '.join(str(int(round(t * 1000))) for t in THICK)},
           'numerals': {'material': 'bind_numerals', 'variants': {}},
           'bands': {'material': 'bind_bands', 'variants': bands},
           'rooms': {}, 'works': {}}
    resolved = {}                                            # originals first, then their editions
    for w in works:
        w['volumes_count'] = len(w.get('volumes') or [1])
        if not w.get('edition_of'):
            resolved[w['id']] = st_binding(w) if w.get('format') in ST_MESH else resolve(w)
    for w in works:
        if w.get('edition_of'):
            o = resolved.get(w['edition_of'])
            if w.get('format') in ST_MESH:
                resolved[w['id']] = st_binding(w, o)
            else:
                resolved[w['id']] = edition(o, w) if o else resolve(w)
    by_room = {}
    for w in works:
        by_room.setdefault(w['room'], []).append(w)
    for room, ws in sorted(by_room.items()):
        slots = lock.setdefault(room, [])
        ids = {w['id'] for w in ws}                          # a room is always built whole: works gone from it
        slots[:] = [k for k in slots if k in ids]            # give up their slots (the order of the rest is kept)
        for w in ws:
            if w['id'] not in slots:
                slots.append(w['id'])
        tiles = {}
        for w in ws:
            b = resolved[w['id']]
            fmt = w.get('format', 'octavo')
            alb, hgt, rough, metal = st_layer(w, b) if fmt in ST_MESH else work_layer(w, b)
            tiles[w['id']] = bake_tile(alb, hgt, metal)
            vols = []
            for v in (w.get('volumes') or [{'index': 1, 'thickness_cm': 3.0}]):
                if fmt in ST_MESH:                           # a roll or tablet: one mesh, its word on it, no plates
                    vols.append({'id': v.get('id'), 'index': v['index'], 'mesh': ST_MESH[fmt], 'numeral_mesh': None,
                                 'band_mesh': None, 'numeral_variant': None})
                    continue
                t = v.get('thickness_cm', 3.0) / 100
                tc = thick_class(t)
                tmm = int(round(THICK[tc] * 1000))
                num = v['index']
                nkey = v.get('numeral_text') or (roman(num) if b['numeral'] == 'roman' and num <= ROMAN_MAX else str(num))
                nv = None
                if len(w.get('volumes') or []) > 1:
                    pk = f"{b['numeral_label'] if b['numeral_label'] in NUMERAL_SCHEMES else 'black'}|{nkey}"
                    if pk not in pairs:
                        pairs.append(pk)
                    nv = pairs.index(pk)
                vols.append({'id': v.get('id'), 'index': num, 'mesh': f"SM_Vol_{fmt.capitalize()}_{tmm}",
                             'numeral_mesh': f'SM_VolNumeral_{tmm}', 'band_mesh': f'SM_VolBand_{tmm}',
                             'numeral_variant': nv})
            out['works'][w['id']] = {'room': room, 'material': f'bind_{room}', 'variant': slots.index(w['id']),
                                     'format': fmt, 'numeral_at': numeral_at(int(b.get('bands', 0) or 0)), 'band_at': BAND_AT,
                                     'numeral_material': 'bind_numerals',
                                     'binding': b, 'volumes': vols}
        for old in glob.glob(os.path.join(ASSETS, f'bind_{room}_[0-9][0-9].jpg')):
            os.remove(old)
        files = pages([tiles[k] for k in slots], ATLAS, f'bind_{room}')
        bmat = {'bmat': 1, 'base_color': [1, 1, 1], 'base_maps': files, 'atlas': list(ATLAS), 'atlas_pad': PAD,
                'regions': ['bind_bands', 'bind_numerals'],     # the merged volumes (lighting's mm/book-scale): U 1-2 band, 2-3 plate
                'wrap': 'clamp', 'metallic': 0.0, **spine_surface([(resolved[w['id']].get('covering'),
                                                                     len(w.get('volumes') or [1])) for w in ws])}
        write_json(bmat, os.path.join(ASSETS, f'bind_{room}.bmat'))
        mib = page_mib(ATLAS, TILE, PAD, len(files))
        out['rooms'][room] = {'material': f'bind_{room}', 'works': len(slots), 'pages': len(files), 'gpu_mib': round(mib, 2),
                              'volumes': sum(len(w.get('volumes') or [1]) for w in ws)}
        print(f'bind_{room}.bmat: {len(slots)} works, {out["rooms"][room]["volumes"]} volumes, {len(files)} pages, {mib:.2f} MiB')
    # Cover option B (design ruling, 2026-11-27): about 80 hero and display works keep a painted front board, shown when the
    # work is face-out (a lectern, a desk, the hand). Reused paintings point at the book's existing cover variant
    # (cover_variants.json: already resident with its room); new ones are pending until generated.
    out['display'] = display_covers()
    for old in glob.glob(os.path.join(ASSETS, 'bind_numerals_[0-9][0-9].jpg')):
        os.remove(old)
    num_mib = numeral_atlas(pairs)
    out['numerals']['variants'] = {k: i for i, k in enumerate(pairs)}
    rooms_mib = sum(r['gpu_mib'] for r in out['rooms'].values())
    n_works = sum(r['works'] for r in out['rooms'].values())
    per_work = page_mib(ATLAS, TILE, PAD, 1) / (ATLAS[0] * ATLAS[1])
    band_mib = len(BANDS) * 64 * 16 * 4 * 2 * 4 / 3 / 2 ** 20
    proj = 1500 * per_work + 30 * 0.5 * page_mib(ATLAS, TILE, PAD, 1) + num_mib * 1500 / max(1, n_works) + band_mib
    out['memory'] = {'budget_mib': BUDGET_MIB, 'rooms_mib': round(rooms_mib, 1), 'numerals_mib': round(num_mib, 2),
                     'bands_mib': round(band_mib, 3), 'total_mib': round(rooms_mib + num_mib + band_mib, 1),
                     'per_work_kib': round(per_work * 1024, 1), 'projected_1500_works_mib': round(proj, 1),
                     '_note': 'RGBA8 with mips, as the engine holds them (no texture compression yet): every room resident'}
    print(f"memory: {out['memory']['total_mib']} MiB for {n_works} works ({out['memory']['per_work_kib']} KiB a work); "
          f"numerals {num_mib:.2f} MiB ({len(pairs)} plates); projected at 1,500 works {proj:.1f} MiB (budget {BUDGET_MIB})")
    os.makedirs(os.path.dirname(LOCK), exist_ok=True)
    write_json(lock, LOCK)
    write_json(out, os.path.join(ASSETS, 'binding_variants.json'))
    return out


# ---------------------------------------------------------------- inputs --
def works_from_books(pattern):
    import yaml
    sys.path.insert(0, HERE)
    works = []
    for f in sorted(glob.glob(pattern, recursive=True)):
        try:
            d = yaml.safe_load(open(f, encoding='utf-8'))
        except Exception:
            continue
        if not isinstance(d, dict) or not d.get('id') or d.get('kind') == 'document':
            continue
        p = d.get('physical') or {}
        dims = p.get('dimensions_cm') or [23, 15, 3]
        h = dims[0] if dims else 23
        fmt = 'duodecimo' if h < 19 else 'octavo' if h < 27 else 'quarto' if h < 36 else 'folio'
        s = d.get('set') or {}
        works.append({'id': d['id'], 'room': d.get('room', 'unknown'), 'title': d.get('title', d['id']), 'format': fmt,
                      'class': d.get('class', 0), 'stratum': d.get('stratum', 0), 'binding': d.get('binding_spec'),
                      'binding_text': p.get('binding'), 'colour': p.get('colour'),
                      'volumes': [{'index': s.get('index', 1), 'thickness_cm': dims[2] if len(dims) > 2 else 3}]})
    return works


FORM = {'': 'octavo', 'o': 'octavo', 'q': 'quarto', 'f': 'folio', 'd': 'duodecimo', '12': 'duodecimo'}
FORMAT_THICK = {'duodecimo': 0.8, 'octavo': 1.0, 'quarto': 1.15, 'folio': 1.3}


def works_from_writing(works_dir, volumes_json=None, rooms=None):
    """writing/works/<room>.yaml (writing/volumes.md): each work's `binding:` block and free-text `binding_note`,
    its call (stratum, class, form), its `volumes` count or `series`, and its naming ({R} roman, {n} arabic).
    Volumes come from writing/works/volumes.json when given (id, series, index, pages, numeral_text), else
    1..count. A volume is a few pages of text, so its thickness is the WORK's (a believable book for its
    format, from the work's id) varied a little by its share of pages: a series looks like a set.
    Scrolls, tablets and cases (forms s, t, c) are not codices and are left to their blanks."""
    import yaml
    vols_by_series = {}
    if volumes_json and os.path.exists(volumes_json):
        vj = json.load(open(volumes_json, encoding='utf-8'))
        for v in (vj.get('volumes', []) if isinstance(vj, dict) else vj):
            vols_by_series.setdefault(v.get('series') or v.get('work'), []).append(v)
    spines = {}                                    # a book's own `spine` (writing b37ba7e: "ROUND CITY") names its work
    for bf in glob.glob(os.path.join(os.path.dirname(os.path.abspath(works_dir)), 'books', '**', '*.yaml'), recursive=True):
        txt = open(bf, encoding='utf-8').read()
        if '\nspine:' in txt:
            bd = yaml.safe_load(txt) or {}
            if isinstance(bd, dict) and bd.get('id') and bd.get('spine'):
                spines[bd['id']] = str(bd['spine'])
    works = []
    for f in sorted(glob.glob(os.path.join(works_dir, '*.yaml'))):
        d = yaml.safe_load(open(f, encoding='utf-8')) or {}
        room = d.get('room') or os.path.splitext(os.path.basename(f))[0]
        if rooms and room not in rooms:
            continue
        for w in d.get('works') or []:
            call = w.get('call') or {}
            form = str(call.get('form') or '')
            if form == 'c':
                continue
            fmt = ST_FORMATS.get(form) or (w.get('binding') or {}).get('format') or FORM.get(form, 'octavo')
            pattern = str((w.get('naming') or {}).get('pattern') or '')
            numeral = 'roman' if '{R}' in pattern else 'arabic' if '{n}' in pattern else None
            r = seeded('thick:' + w['id'])
            base = float(r.uniform(1.8, 4.2)) * FORMAT_THICK.get(fmt, 1.0)
            vols = []
            series = w.get('series') or [{'id': w['id'], 'volumes': w.get('volumes', 1)}]
            for s_ in series:
                listed = sorted(vols_by_series.get(s_.get('id')) or [],    # a book's set index, then its part
                                key=lambda v: (int(v.get('index') or 0), int(v.get('part') or 0)))
                if listed:
                    pages = [max(1, int(v.get('pages', 3))) for v in listed]
                    mean = sum(pages) / len(pages)
                    for v, pg in zip(listed, pages):
                        jitter = float(seeded('v:' + str(v.get('id'))).uniform(0.94, 1.06))
                        vols.append({'id': v.get('id'), 'index': len(vols) + 1,
                                     'thickness_cm': base * (0.85 + 0.15 * min(2.0, pg / mean)) * jitter,
                                     'numeral_text': v.get('numeral_text') or v.get('numeral')})
                else:
                    for i in range(int(s_.get('volumes') or w.get('volumes') or 1)):
                        vols.append({'id': f"{s_.get('id')}-{i + 1}", 'index': len(vols) + 1,
                                     'thickness_cm': base * float(seeded(f"v:{s_.get('id')}:{i}").uniform(0.88, 1.12))})
            works.append({'id': w['id'], 'room': room, 'title': w.get('title', w['id']), 'format': fmt,
                          'class': call.get('class', 0), 'stratum': call.get('stratum', 0), 'binding': w.get('binding'),
                          'binding_text': w.get('binding_note'), 'colour': w.get('colour'), 'numeral': numeral, 'volumes': vols,
                          'edition_of': next((w[k] for k in EDITION_KEYS if w.get(k)), None),
                          'spine': next((spines[bk] for bk in (w.get('books') or []) if bk in spines), None)})
    return works


def demo_works(n=50, target=1000):
    """A test room: n works from today's books' bindings, volumes enough for `target` in all."""
    books = [w for w in works_from_books(os.path.join(REPO, 'writing', 'books', '**', '*.yaml'))
             if w['room'] != 'own-timeline-wing']                 # the wing's fair copies are identical by design
    rng = np.random.default_rng(7)
    pick = [books[i] for i in rng.choice(len(books), n, replace=False)]
    counts = rng.integers(1, 40, n).astype(float)
    counts = np.maximum(1, np.round(counts * target / counts.sum())).astype(int)
    works = []
    for w, c in zip(pick, counts):
        base = rng.uniform(1.6, 5.0)
        vols = [{'index': i + 1, 'thickness_cm': float(np.clip(base * rng.uniform(0.75, 1.25), 1.3, 5.6))} for i in range(c)]
        works.append(dict(w, id='demo-' + w['id'], room='demo', volumes=vols))
    return works


def sheet(room, out_png):
    data = json.load(open(os.path.join(ASSETS, 'binding_variants.json'), encoding='utf-8'))
    ws = [k for k, v in data['works'].items() if v['room'] == room]
    bm = json.load(open(os.path.join(ASSETS, f'bind_{room}.bmat'), encoding='utf-8'))
    cols, rows = bm['atlas']
    tw, th = TILE[0] + 2 * PAD, TILE[1] + 2 * PAD
    sw = int(round(SPINE[1] * TILE[0] / W))
    tiles = []
    for k in ws:
        v = data['works'][k]['variant']
        page = Image.open(os.path.join(ASSETS, bm['base_maps'][v // (cols * rows)]))
        r_, c_ = divmod(v % (cols * rows), cols)
        t = page.crop((c_ * tw + PAD, r_ * th + PAD, c_ * tw + PAD + sw, r_ * th + PAD + TILE[1]))
        tiles.append(t.resize((sw * 3, TILE[1] * 3), Image.NEAREST))        # shown at 3x, texel for texel
    s = Image.new('RGB', (len(tiles) * (sw * 3 + 2), TILE[1] * 3), (20, 20, 20))
    for i, t in enumerate(tiles):
        s.paste(t, (i * (sw * 3 + 2), 0))
    s.save(out_png)
    print('sheet', out_png, len(tiles))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    a = sub.add_parser('works'); a.add_argument('path')
    wr = sub.add_parser('writing'); wr.add_argument('works_dir'); wr.add_argument('--volumes'); wr.add_argument('--rooms')
    b = sub.add_parser('books'); b.add_argument('pattern')
    sub.add_parser('demo')
    c = sub.add_parser('sheet'); c.add_argument('room'); c.add_argument('out')
    args = ap.parse_args()
    if args.cmd == 'works':
        build(json.load(open(args.path, encoding='utf-8'))['works'])
    elif args.cmd == 'writing':
        build(works_from_writing(args.works_dir, args.volumes, args.rooms.split(',') if args.rooms else None))
    elif args.cmd == 'books':
        build(works_from_books(args.pattern))
    elif args.cmd == 'demo':
        build(demo_works())
    else:
        sheet(args.room, args.out)


if __name__ == '__main__':
    main()
