"""The menu panels' icons (the lead, 2026-11-28), in the HUD's own style (docs/ui/library-hud/hud.html): 24-unit line
icons, stroke 1.7, round caps and joins, one colour (`currentColor`: the accent). The five resources are the HUD's
own SVGs, unchanged.

Covers: the bag's item kinds (the book forms, keys, documents and notes, the consumables), the resources, the four
upgrade kinds every spell has, every crafting recipe, the spell parts (eight verbs, seven matters) and every composed
spell (built from its parts: the matter's glyph in the middle, the verb's motif round it, so a new spell needs no
new drawing), Novel's tricks, the journal's entry kinds, and the curse and boon kinds.

Writes art/ui/icons/<id>.svg (stroke in currentColor), art/ui/icons_atlas.png (white on transparent, 48 px cells,
for tinting), art/ui/icons_atlas@2x.png (96 px), art/ui/icons.json (atlas rects, and the mapping from game core's
data ids to icon ids) and art/renders/ui/icons_sheet.png (brass on the HUD's panel, for review).

    python art/tools/ui_icons.py           # rasterises with headless Edge (BLISS_CHROMIUM or the default Edge path)
"""
import json
import math
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
OUT = os.path.join(ART, 'ui', 'icons')
SW = 1.7


def svg(body, sw=SW):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" '
            f'stroke-width="{sw}" stroke-linecap="round" stroke-linejoin="round">{body}</svg>')


def P(d):
    return f'<path d="{d}"/>'


def C(cx, cy, r, fill=False):
    return f'<circle cx="{cx}" cy="{cy}" r="{r}"' + (' fill="currentColor" stroke="none"' if fill else '') + '/>'


def G(body, s=1.0, tx=0.0, ty=0.0):
    """A group scaled by s about (12, 12) then moved: the composed spells' matter in its frame."""
    return f'<g transform="translate({tx + 12 - 12 * s:.2f} {ty + 12 - 12 * s:.2f}) scale({s})">{body}</g>'


# ------------------------------------------------------------------ the HUD's own (resources) --
HUD = {
    'teja': C(12, 12, 4) + P('M12 2v3M12 19v3M2 12h3M19 12h3M4.9 4.9l2.1 2.1M17 17l2.1 2.1M4.9 19.1L7 17M17 7l2.1-2.1'),
    'pamor': P('M3 7c3-3 6 3 9 0s6-3 9 0') + P('M3 12c3-3 6 3 9 0s6-3 9 0') + P('M3 17c3-3 6 3 9 0s6-3 9 0'),
    'candle': P('M9 11h6v10H9z') + P('M12 2.5c2 2.2 2 4.3 0 5.5-2-1.2-2-3.3 0-5.5z'),
    'lamp_oil': P('M12 3c4 5 6 8 6 11a6 6 0 0 1-12 0c0-3 2-6 6-11z'),
    'renown': C(12, 9, 5.5) + P('M8.5 13.3L7 22l5-3 5 3-1.5-8.7'),
}

# ------------------------------------------------------------------ the bag --
ITEMS = {
    'form.codex': P('M6 4h10a2 2 0 0 1 2 2v14H8a2 2 0 0 1-2-2z') + P('M6 18a2 2 0 0 1 2-2h10') + P('M9.5 7.5h5'),
    'form.folio': P('M4 3h13l3 3v15H4z') + P('M4 3v18') + P('M7.5 7h8M7.5 10h8M7.5 13h5'),
    'form.scroll': P('M7 5h11a2 2 0 0 1 0 4H7') + P('M7 5a2 2 0 0 0 0 4v10a2 2 0 0 0 4 0v-2h7V9') + P('M11 17H6a2 2 0 0 0 0 4h5'),
    'form.tablet': P('M7 3h10l1 18H6z') + P('M9 7l1.5 1.5M12 7l1.5 1.5M15 7l-1 1M9 11.5l1.5 1.5M12.5 11.5l1.5 1.5M9 16h6'),
    'form.case': P('M4 7h16v13H4z') + P('M4 7l2-3h12l2 3') + P('M10 12h4'),
    'key': C(7.5, 12, 3.5) + P('M11 12h10M17 12v3M20 12v2.5'),
    'document': P('M6 3h9l4 4v14H6z') + P('M15 3v4h4') + P('M9 11h7M9 14h7M9 17h4'),
    'note': P('M5 5h14v10l-5 5H5z') + P('M14 20v-5h5') + P('M8 9h8M8 12h5'),
    'card': P('M3 6h18v12H3z') + P('M3 9h18', ) + P('M6 12.5h8M6 15h5'),
    'candlestick': P('M10 10h4v7h-4z') + P('M12 3c1.6 1.8 1.6 3.4 0 4.4-1.6-1-1.6-2.6 0-4.4z') + P('M7 20h10M9 17h6l1 3H8z'),
    # the consumables (crafting's materials)
    'ink': P('M8 9h8v11H8z') + P('M10 9V6h4v3') + P('M8 14h8'),
    'binding_thread': P('M8 4h8M8 20h8') + P('M9 4v16M15 4v16') + P('M9 8l6 2M9 12l6 2M9 16l6 2'),
    'wax': P('M5 9h14l-2 10H7z') + P('M9 9c0-3 6-3 6 0') + P('M9 13h6'),
    'salt': P('M7 8h10l-1.5 12h-7z') + P('M9 8V5h6v3') + C(10.5, 4, 0.4, True) + C(13.5, 4, 0.4, True),
    'chalk': P('M4 15l9-9 5 5-9 9H4z') + P('M8.5 10.5l5 5'),
    'paste': P('M6 10h12v10H6z') + P('M8 10V7h8v3') + P('M15 4l-2 5') + P('M6 14h12'),
    'leather': P('M6 4c2 1 4 1 6 0 2 1 4 1 6 0-1 3-1 5 0 8-1 3-1 5 0 8-2-1-4-1-6 0-2-1-4-1-6 0 1-3 1-5 0-8 1-3 1-5 0-8z'),
    'wick': P('M12 3v4') + P('M12 7c-4 2-4 5 0 7s4 5 0 7'),
    'key_card': P('M4 5h16v14H4z') + C(9, 11, 2) + P('M11 11h6M15 11v2.5'),
    'pressed_flower': C(12, 9, 2) + P('M12 7c-1-3 2-3 0 0M14 9c3-1 3 2 0 0M12 11c1 3-2 3 0 0M10 9c-3 1-3-2 0 0') + P('M12 11v9M12 16l-3-2'),
    'item': P('M6 8l6-4 6 4v8l-6 4-6-4z') + P('M6 8l6 4 6-4M12 12v8'),
}

# ------------------------------------------------------------------ upgrades (every spell has these four) --
UPGRADES = {
    'upgrade.reach': P('M4 12h14') + P('M14 8l4 4-4 4') + P('M4 8v8'),
    'upgrade.ease': C(12, 12, 8) + P('M8.5 12.5l2.5 2.5 4.5-5'),
    'upgrade.breadth': P('M12 12l-7-6M12 12l7-6M12 12V3') + C(12, 15, 3),
    'upgrade.major': P('M12 3l2.6 5.6 6 .7-4.5 4.1 1.2 6-5.3-3-5.3 3 1.2-6L3.4 9.3l6-.7z'),
}

# ------------------------------------------------------------------ recipes (by their outputs) --
RECIPES = {
    'recipe.chandlery.candle': HUD['candle'] + P('M5 21h14'),
    'recipe.scriptorium.copy-key': P('M3 7h12v10H3z') + C(7, 12, 1.6) + P('M8.6 12H13') + P('M17 9l4 3-4 3'),
    'recipe.scriptorium.oak-copper': ITEMS['ink'] + P('M17 4c3 0 4 3 2 5-2-1-3-3-2-5z'),
    'recipe.still-room.lens-spirit': P('M10 3h4M11 3v5l-5 9a2 2 0 0 0 2 3h8a2 2 0 0 0 2-3l-5-9V3') + P('M8 15h8'),
    'recipe.hearth-hall.bannocks': C(12, 12, 8) + P('M12 4v16M4 12h16'),
    'recipe.lens-room.stratum-lens': C(10, 10, 6) + P('M14.5 14.5L20 20') + P('M7.5 8.5a3 3 0 0 1 3-2'),
    'recipe.bindery.mend': P('M5 19L17 7') + C(18.5, 5.5, 1.5) + P('M5 19c2-6 8-2 10-8'),
}

# ------------------------------------------------------------------ spell parts --
MATTER = {
    'book': ITEMS['form.codex'],
    'flame': P('M12 3c3 4 5 6 5 10a5 5 0 0 1-10 0c0-2 1-4 2-5 0 2 1 3 2 3 0-3 0-5 1-8z'),
    'thread': P('M6 18L18 6') + P('M16 4l4 4') + P('M6 18c-3-3 1-6 4-3s-1 6-4 3'),
    'dust': ''.join(C(x, y, r, True) for x, y, r in ((8, 9, 1.1), (13, 7, 0.9), (16, 11, 1.2), (10, 14, 0.9), (14, 16, 1.1), (7, 17, 0.8), (17, 17, 0.8), (11, 10.5, 0.7))),
    'weight': P('M8 9h8l3 11H5z') + C(12, 6, 2.5),
    'name': P('M4 9h16v8H4z') + P('M4 13H2M20 13h2') + P('M7.5 13h9'),
    'ink': P('M12 3c3 4.5 5 7.5 5 10.5a5 5 0 0 1-10 0C7 10.5 9 7.5 12 3z') + P('M10 15a2 2 0 0 0 2 2'),
}
VERB_FRAME = {                     # the verb's motif, drawn round the matter (the matter at 0.62, centred)
    'draw': P('M2 8l3 4-3 4M22 8l-3 4 3 4'),
    'light': P('M12 1v2.5M5 3.5l1.5 2M19 3.5l-1.5 2M2 9.5h2M20 9.5h2'),
    'join': P('M3 9l2 2M5 9l-2 2M3 14l2 2M5 14l-2 2M19 9l2 2M21 9l-2 2M19 14l2 2M21 14l-2 2'),
    'lift': P('M7 22l5-3 5 3'),
    'seek': C(12, 12, 10.5),
    'still': P('M5 2.5h14M5 21.5h14'),
    'send': P('M17 3h4v4M21 3l-5 5'),
    'guard': P('M3.5 4.5L12 2l8.5 2.5V12c0 5-3.5 8.5-8.5 10C7 20.5 3.5 17 3.5 12z'),
}
VERB_SOLO = {                      # the verbs alone (spell_parts in the journal and the crafting panel)
    'draw': P('M4 6l5 6-5 6M20 6l-5 6 5 6') + C(12, 12, 1.4, True),
    'light': C(12, 13, 3.5) + P('M12 3v3M5 6l2 2M19 6l-2 2M3 13h3M18 13h3'),
    'join': P('M5 12a4 4 0 0 1 4-4h2a4 4 0 0 1 0 8h-1') + P('M19 12a4 4 0 0 1-4 4h-2a4 4 0 0 1 0-8h1'),
    'lift': P('M12 20V5M6 11l6-6 6 6') + P('M8 20h8'),
    'seek': C(10.5, 10.5, 6) + P('M15 15l5.5 5.5'),
    'still': P('M4 9h16M4 15h16'),
    'send': P('M4 20L20 4M12 4h8v8'),
    'guard': VERB_FRAME['guard'],
}
PARTS = {f'part.{k}': v for k, v in VERB_SOLO.items()}
PARTS.update({f'part.{k}': v for k, v in MATTER.items()})


def composed(verb, matter):
    m = G(MATTER[matter], 0.62, 0, 1 if verb == 'lift' else 0)
    return m + VERB_FRAME[verb]


CAT = P('M5 9l1-5 4 3h4l4-3 1 5c0 6-3 10-7 10S5 15 5 9z') + C(9.5, 12, 0.8, True) + C(14.5, 12, 0.8, True) + P('M11 15l1 1 1-1')
NOVEL = {
    'spell.novel': CAT,
    'spell.novel-fetch': G(CAT, 0.7, -3, -2) + P('M15 15h6v6h-6z'),
    'spell.novel-nose': G(CAT, 0.7, -3, -2) + C(18, 17, 3) + P('M20 19l2.5 2.5'),
    'spell.novel-mouse': G(CAT, 0.7, -3, -2) + P('M14 19c1-3 6-3 7 0z') + P('M14 19c-1 1-2 1-3 0'),
}

# MARK SHELF (design ruling, 2026-12-13; game core's spell "mark", taught at the tenth book shelved): a shelf, its books, and the
# ribbon of a bookmark hung from the board: the shelf that is marked. Its own drawing (the spell has no verb and matter)
MARK = {
    'spell.mark': P('M2.5 14h19') + P('M5 14V6h3v8M9 14V4h3v10M13 14V7h2.5v7') + P('M16.5 14v7l2.25-1.75L21 21v-7'),
}
# THE OBJECTIVE LINE (design ruling, 2026-12-13; under the spell line, src/mm_hud.cpp): a bookmark beside the objective, and a check
# in a ring beside the note as one is done
HUD_MARKS = {
    'hud.objective': P('M7 3h10v18l-5-4-5 4z'),
    'hud.objective_done': C(12, 12, 9.5) + P('M7.5 12.5l3 3 6-6.5'),
}

# ------------------------------------------------------------------ journal --
JOURNAL = {
    'journal.note': ITEMS['note'],
    'journal.lore': P('M4 5c3-1.5 5-1.5 8 0v15c-3-1.5-5-1.5-8 0z') + P('M20 5c-3-1.5-5-1.5-8 0v15c3-1.5 5-1.5 8 0z'),
    'journal.lead': P('M4 20L20 4') + P('M14 4h6v6') + C(6, 18, 0.3) + P('M4 12h4M12 20v-4'),
}

JOURNAL_LORE_BOOK = P('M4 9c3-1.5 5-1.5 8 0v11c-3-1.5-5-1.5-8 0z') + P('M20 9c-3-1.5-5-1.5-8 0v11c3-1.5 5-1.5 8 0z')    # an open book, low

# ------------------------------------------------------------------ curses and boons (a held book, identified) --
CURSES = {
    'curse.flee': ITEMS['form.codex'].replace('M6 4h10', 'M6 4h10') + P('M20 8l2 2-2 2M20 14l2 2-2 2'),
    'curse.heavy': MATTER['weight'] + P('M3 21h18'),
    'curse.darken': P('M12 3a9 9 0 1 0 9 9 7 7 0 0 1-9-9z'),
    'curse.repel': P('M12 12m-3 0a3 3 0 1 0 6 0 3 3 0 1 0-6 0') + P('M2 12h4M18 12h4M4 7l3 2M20 7l-3 2M4 17l3-2M20 17l-3-2'),
    'curse.possess': VERB_SOLO['join'].replace('M5 12', 'M5 12') + C(12, 5, 1.2, True) + P('M12 6.5v2'),
    'curse.scatter': C(12, 12, 1.6, True) + P('M12 7V3M12 17v4M7 12H3M17 12h4M8.5 8.5L6 6M15.5 15.5L18 18M8.5 15.5L6 18M15.5 8.5L18 6'),
    'curse.attract': C(12, 12, 1.6, True) + P('M12 3v4M10.5 5.5L12 7l1.5-1.5M12 21v-4M10.5 18.5L12 17l1.5 1.5M3 12h4M5.5 10.5L7 12l-1.5 1.5M21 12h-4M18.5 10.5L17 12l1.5 1.5'),
    'curse.whisper': P('M4 6h12v8H9l-4 3v-3H4z') + P('M18 9c2 1 2 4 0 5M20 7c3 2 3 7 0 9'),
    'curse.hot': MATTER['flame'] + P('M4 21h16'),
    'curse.recursive': P('M5 8h11a3 3 0 0 1 0 6H8a3 3 0 0 0 0 6h11') + P('M16 17l3 3-3 3'),
    'boon.lighten': P('M12 20V7M7 12l5-5 5 5') + P('M4 4h16'),
    'boon.light_room': P('M4 20h16') + P('M6 20V10l6-5 6 5v10') + C(12, 13, 2) + P('M12 9.5v-1'),
    'boon.grants': JOURNAL_LORE_BOOK + G(P('M12 3l2.6 5.6 6 .7-4.5 4.1 1.2 6-5.3-3-5.3 3 1.2-6L3.4 9.3l6-.7z'), 0.42, 0, -6),
    'boon.auto_sort': P('M5 20V12M9 20V9M13 20V7M17 20V4') + P('M3 20h18'),
    'boon.extend_reach': UPGRADES['upgrade.reach'] + P('M20 8v8'),
    'boon.reveal_slot': P('M2 12s4-6 10-6 10 6 10 6-4 6-10 6S2 12 2 12z') + C(12, 12, 2.5),
}
MARKERS = {                        # the frames a held, identified book's marker sits in
    'marker.curse': P('M12 2l9 5v10l-9 5-9-5V7z'),
    'marker.boon': C(12, 12, 9.5),
}


def all_icons():
    out = {}
    out.update({f'res.{k}': v for k, v in HUD.items()})
    out.update(ITEMS)
    out.update(UPGRADES)
    out.update(RECIPES)
    out.update(PARTS)
    out.update(JOURNAL)
    out.update(CURSES)
    out.update(MARKERS)
    out.update(NOVEL)
    out.update(MARK)
    out.update(HUD_MARKS)
    return out


def spells_from_data(path):
    d = json.load(open(path, encoding='utf-8'))
    out = {}
    for s in d['spells']:
        if s.get('parts'):
            out[f"spell.{s['id']}"] = composed(*s['parts'])
    return out, d


def mapping(spells_data):
    """Game core's data ids -> icon ids."""
    m = {'resources': {k: f'res.{k}' for k in HUD},
         'consumables': {k: k if k in ITEMS else 'item' for k in ('candle', 'lamp_oil', 'ink', 'binding_thread', 'wax', 'salt', 'chalk', 'paste',
                                                                  'leather', 'wick', 'key_card', 'pressed_flower')},
         'item_kinds': {'key': 'key', 'note': 'note', 'document': 'document', 'card': 'card', 'candlestick': 'candlestick', '*': 'item'},
         'book_forms': {'': 'form.codex', 'o': 'form.codex', 'q': 'form.codex', 'd': 'form.codex', 'f': 'form.folio', 's': 'form.scroll',
                        't': 'form.tablet', 'c': 'form.case'},
         'spell_parts': {p['id']: f"part.{p['id']}" for p in spells_data['spell_parts']},
         'spells': {s['id']: f"spell.{s['id']}" for s in spells_data['spells']},
         'upgrades': {'*.reach': 'upgrade.reach', '*.ease': 'upgrade.ease', '*.breadth': 'upgrade.breadth', '*.major': 'upgrade.major',
                      '_note': "a spell's upgrade shows its spell's icon with the upgrade kind's icon as a badge; Novel's upgrades teach a trick: its spell icon"},
         'recipes': {k.split('.', 1)[1]: k for k in RECIPES},
         'journal': {'note': 'journal.note', 'lore': 'journal.lore', 'lead': 'journal.lead'},
         'curse_kinds': {k.split('.', 1)[1]: k for k in CURSES if k.startswith('curse.')},
         'boon_kinds': {k.split('.', 1)[1]: k for k in CURSES if k.startswith('boon.')},
         'curse_kind_aliases': {'immovable': 'curse.heavy', 'leaden': 'curse.heavy', 'possession': 'curse.possess', 'hot': 'curse.hot',
                                'recursive': 'curse.recursive', 'light_room': 'boon.light_room'},
         'markers': {'curse': 'marker.curse', 'boon': 'marker.boon'}}
    return m


def rasterise(icons, cell, out_png, colour, bg, cols=12):
    """Headless Edge draws the SVGs (the same renderer the game's shell uses), one cell each."""
    edge = os.environ.get('BLISS_CHROMIUM') or r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
    ids = list(icons)
    rows = (len(ids) + cols - 1) // cols
    pad = max(2, cell // 16)
    html = [f'<html><body style="margin:0;background:{bg}"><div style="display:grid;grid-template-columns:repeat({cols},{cell}px);'
            f'grid-auto-rows:{cell}px;color:{colour}">']
    for i in ids:
        html.append(f'<div style="padding:{pad}px;box-sizing:border-box">{icons[i].replace("<svg ", f"<svg width=\"{cell - 2 * pad}\" height=\"{cell - 2 * pad}\" ")}</div>')
    html.append('</div></body></html>')
    tmp = os.path.join(os.environ.get('TEMP', '.'), 'mm_icons.html')
    open(tmp, 'w', encoding='utf-8').write(''.join(html))
    W, H = cols * cell, rows * cell
    flags = [edge, '--headless=new', '--disable-gpu', '--hide-scrollbars', f'--window-size={W},{H}',
             '--default-background-color=00000000' if bg == 'transparent' else '--default-background-color=ff0a0a0e',
             f'--screenshot={out_png}', 'file:///' + tmp.replace('\\', '/')]
    subprocess.run(flags, check=True, capture_output=True, timeout=120)
    rects = {i: [(k % cols) * cell, (k // cols) * cell, cell, cell] for k, i in enumerate(ids)}
    return rects, (W, H)


def main():
    os.makedirs(OUT, exist_ok=True)
    root = os.path.dirname(ART)
    spells_json = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, '..', 'game-core-316065', 'project', 'data', 'spells.json')
    sp, sdata = spells_from_data(spells_json)
    icons = all_icons()
    icons.update(sp)
    icons = {k: svg(v) for k, v in icons.items()}
    for k, v in icons.items():
        open(os.path.join(OUT, k + '.svg'), 'w', encoding='utf-8', newline='\n').write(v + '\n')
    rects, size = rasterise(icons, 48, os.path.join(ART, 'ui', 'icons_atlas.png'), '#FFFFFF', 'transparent')
    rasterise(icons, 96, os.path.join(ART, 'ui', 'icons_atlas@2x.png'), '#FFFFFF', 'transparent')
    os.makedirs(os.path.join(ART, 'renders', 'ui'), exist_ok=True)
    rasterise(icons, 64, os.path.join(ART, 'renders', 'ui', 'icons_sheet.png'), '#D4B26A', '#0a0a0e', cols=16)
    meta = {'_doc': 'art/tools/ui_icons.py: the menu panels\' icons. icons/<id>.svg draw in currentColor (the accent); the atlases '
                    'are white on transparent for tinting (48 px cells; @2x 96 px). "map" turns game core\'s data ids into icon ids. '
                    'docs/ui/title-and-menus.md § Icons.',
            'cell': 48, 'size': list(size), 'rects': rects, 'map': mapping(sdata)}
    json.dump(meta, open(os.path.join(ART, 'ui', 'icons.json'), 'w', encoding='utf-8', newline='\n'), indent=1)
    print(len(icons), 'icons', size)


if __name__ == '__main__':
    main()
