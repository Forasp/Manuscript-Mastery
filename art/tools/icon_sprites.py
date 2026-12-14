#!/usr/bin/env python3
"""The menu panels' icons as the engine's UI sprites: one white-on-transparent PNG per icon, cut from
art/ui/icons_atlas@2x.png (96 px cells; art/tools/ui_icons.py draws it), into project/sprites/icon_<id>.png with the
id's dots as underscores ("spell.kindle" -> icon_spell_kindle.png). The HUD tints them with the accent
(src/mm_hud.cpp set_lines: a panel line that begins "\\x01<icon id>\\x02").

    python -I art/tools/icon_sprites.py [<repo root>]
"""
import json
import os
import sys

from PIL import Image


def main():
    root = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', '..'))
    meta = json.load(open(os.path.join(root, 'art', 'ui', 'icons.json'), encoding='utf-8'))
    atlas = Image.open(os.path.join(root, 'art', 'ui', 'icons_atlas@2x.png')).convert('RGBA')
    scale = atlas.width // meta['size'][0]
    out = os.path.join(root, 'project', 'sprites')
    os.makedirs(out, exist_ok=True)
    n = 0
    for icon_id, (x, y, w, h) in sorted(meta['rects'].items()):
        cell = atlas.crop((x * scale, y * scale, (x + w) * scale, (y + h) * scale))
        if cell.getbbox() is None:
            raise SystemExit(f'{icon_id}: empty cell')
        # white strokes, the alpha the drawing's: the UI's tint multiplies the colour
        _, _, _, a = cell.split()
        white = Image.new('RGBA', cell.size, (255, 255, 255, 0))
        white.putalpha(a)
        white.save(os.path.join(out, 'icon_' + icon_id.replace('.', '_') + '.png'), optimize=True)
        n += 1
    print(n, 'icons ->', out)


if __name__ == '__main__':
    main()
