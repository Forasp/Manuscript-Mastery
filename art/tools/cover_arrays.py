#!/usr/bin/env python3
"""Book covers as material variants (advanced lighting model), one set of
arrays per room, so only the rooms near the player are resident (one scene,
rooms streamed in: GDD 4.1).

The engine draws every book of one blank mesh + one material as a single
instanced draw, each book picking its cover with MeshRenderer.variant from
the material's `base_maps` (a texture array; each map slot is its own array,
sized by its first image). This tool turns the per-book cover sets from
book_covers.py into:

  project/assets/cover_<id>[_unid].webp                  base colour layers (512², heroes 1024²)
  project/assets/cover_<id>[_unid]_{normal,orm}.avif     per-variant normal / ORM layers (256², AVIF 4:4:4)
  project/assets/cover_<id>_emissive.webp                glow layer (strata III/IV, glowing art; 256²)
  project/assets/<Blank>_covers_<room>[_hero].bmat       one material per blank per room
  project/assets/cover_variants.json                     id -> mesh, material, room, variants
  art/books/cover_variants.lock.json                     stable index allocation per material

A book's material belongs to its HOME room (book YAML `room`), so that room's
arrays have to stay resident while any of its books is in a loaded room (a
carried or misshelved book). Hero books (art/books/heroes.txt) get their own
small `_hero` array at 1024² base. Groups with no glowing book carry no
emissive array at all.

Every book takes TWO consecutive layers: 2k = identified, 2k+1 = unidentified
(band rubbed off; keepers-order.md § 1). Indices are allocated once per
material and kept in the lock file, new books are appended, so a variant
never changes under a saved scene. Retired books keep their slot (the layer
is left as the blank).

Every map varies by layer (normal_maps, orm_maps, emissive_maps,
emissive_variants): the ORM layer carries a book's gilt (metal), the emissive
layer its Stratum III/IV glow. Emissive layers are already in the stratum's
colour (art-bible bands: III #7FA8FF, IV #FF5A1F), so emissive_variants tints
them white and sets the strength; unidentified and non-glowing variants share
one black layer at strength 0.

    python art/tools/book_covers.py "writing/books/**/*.yaml"      # first
    python art/tools/cover_arrays.py "writing/books/**/*.yaml"
"""
import argparse
import glob
import json
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
REPO = os.path.dirname(ART)
sys.path.insert(0, HERE)
import book_covers as bc  # noqa: E402
import compress_textures as ct  # noqa: E402

ASSETS = os.path.join(REPO, 'project', 'assets')
LOCK = os.path.join(ART, 'books', 'cover_variants.lock.json')
BOOKS = os.path.join(ART, 'textures', 'books')
GLOW = {3: 3.0, 4: 3.5}            # emissive strength by stratum (glowing cover art: 2.0)
NOGLOW = 'cover_noglow_emissive.webp'
BLANK = {'o': ('SM_Book_Octavo', 'blank_o'), 'q': ('SM_Book_Quarto', 'blank_q'), 'f': ('SM_Book_Folio', 'blank_f'),
         's': ('SM_Book_Scroll', 'blank_s'), 't': ('SM_Book_Tablet', 'blank_t'),
         'cb': ('SM_Book_CaseBox', 'blank_cb'), 'cr': ('SM_Book_CaseRound', 'blank_cr')}
MIB = 4 * 4 / 3 / 2 ** 20          # rgba8 with a full mip chain: bytes per texel, in MiB
# Rooms whose arrays would break the 80 MiB room budget at the default sizes: (base, maps).
# The epilogue wing's 49 house fair copies share one plain cloth board (overrides.json art),
# so their normal / ORM carry almost nothing and the title alone needs the base resolution.
ROOM_SIZES = {'own-timeline-wing': (384, 64)}


# Encodings by map (the web build's texture pass, 2026-11-28: art/tools/compress_textures.py; base colour was JPEG q90,
# the maps lossy WebP q92). Base colour and glow: WebP. Normal and ORM: AVIF coded in GBR, never lossy WebP or JPEG,
# whose 4:2:0 chroma bleeds the packed channels (the ORM's metal is the gilt: engine-audit and lighting).
QUALITY = {'base': 84, 'normal': 80, 'orm': 80, 'emissive': 85}


def layer(src, dst, size, quality=None):
    """One array layer: WebP, or AVIF 4:4:4 for a normal or ORM layer."""
    im = Image.open(src).convert('RGB').resize((size, size), Image.LANCZOS)
    kind = next((k for k in ('normal', 'orm', 'emissive') if dst.rsplit('.', 1)[0].endswith(f'_{k}')), 'base')
    if dst.endswith('.avif'):
        open(dst, 'wb').write(ct.avif(im))                          # GBR-coded: compress_textures.avif
    else:
        im.save(dst, 'WEBP', quality=quality or QUALITY[kind], method=6)


def label_regions(mesh):
    """A case's label faces (art/tools/case_labels.py): its material names the two atlases they draw with."""
    return {'regions': ['case_titles', 'case_numerals']} if '_Case' in mesh else {}


def blank_for(book):
    form = book.get('form') or ''
    if form == 'c':
        return BLANK['cb' if bc.case_kind(book) == 'box' else 'cr']
    return BLANK[bc.FORM_KEY.get(form, 'o')]


def write_json(obj, path, **kw):
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(obj, f, indent=1, **kw)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('yaml', nargs='+')
    ap.add_argument('--size', type=int, default=512, help='base colour layer size')
    ap.add_argument('--hero', type=int, default=1024, help='base colour layer size for hero books')
    ap.add_argument('--maps', type=int, default=256, help='normal / ORM / emissive layer size')
    ap.add_argument('--quality', type=int, default=QUALITY['base'])
    ap.add_argument('--room', action='append', default=[], metavar='ROOM=BASE:MAPS',
                    help='per-room layer sizes (default: ' + ', '.join(f'{r}={b}:{m}' for r, (b, m) in ROOM_SIZES.items()) + ')')
    a = ap.parse_args()
    room_sizes = dict(ROOM_SIZES)
    for spec in a.room:
        r, bm = spec.split('=')
        room_sizes[r] = tuple(int(x) for x in bm.split(':'))

    def sizes(room, hero):
        base, maps = room_sizes.get(room, (a.size, a.maps))
        return (a.hero if hero else base), maps
    books = []
    for pat in a.yaml:
        for p in sorted(glob.glob(pat, recursive=True)):
            b = bc.load_book(p)
            if b.get('kind', 'book') == 'book':
                books.append(b)
    lock = json.load(open(LOCK, encoding='utf-8')) if os.path.exists(LOCK) else {}
    lock = {k: v for k, v in lock.items() if '_covers_' in k}     # drop the old per-blank allocation
    os.makedirs(ASSETS, exist_ok=True)
    runtime, groups, glow = {}, {}, {}
    Image.new('RGB', (a.maps, a.maps)).save(os.path.join(ASSETS, NOGLOW), lossless=True)
    for b in books:
        mesh, blank = blank_for(b)
        hero = bool(bc.hero_size(b))
        room = b.get('room') or 'misc'
        mat = f'{mesh}_covers_{room}' + ('_hero' if hero else '')
        slots = lock.setdefault(mat, {})
        if b['id'] not in slots:
            slots[b['id']] = len(slots)                       # append only: indices never move
        groups.setdefault(mat, (mesh, blank, room, hero))
        k = slots[b['id']]
        base, maps = sizes(room, hero)
        for suffix in ('', '_unid'):
            stem = os.path.join(BOOKS, f"{b['id']}{suffix}")
            if not os.path.exists(stem + '_basecolor.png'):
                raise SystemExit(f'missing {stem}_basecolor.png: run book_covers.py first')
            out = os.path.join(ASSETS, f"cover_{b['id']}{suffix}")
            layer(stem + '_basecolor.png', out + '.webp', base, a.quality)
            layer(stem + '_normal.png', out + '_normal.avif', maps)
            layer(stem + '_orm.png', out + '_orm.avif', maps)
        emis = os.path.join(BOOKS, f"{b['id']}_emissive.png")
        out = os.path.join(ASSETS, f"cover_{b['id']}_emissive.webp")
        if os.path.exists(emis) and np.asarray(Image.open(emis)).max() > 8:
            if maps != a.maps:
                raise SystemExit(f'{b["id"]} glows: a room with its own map size cannot share {NOGLOW}')
            layer(emis, out, a.maps)
            glow[b['id']] = GLOW.get(b.get('stratum'), 2.0)
        elif os.path.exists(out):
            os.remove(out)
        runtime[b['id']] = {'mesh': mesh, 'material': mat, 'room': room, 'hero': hero,
                            'variant': 2 * k, 'unid_variant': 2 * k + 1, 'glows': b['id'] in glow}
    for old in os.listdir(ASSETS):                            # the per-blank arrays this replaces
        if old.endswith('_covers.bmat'):
            os.remove(os.path.join(ASSETS, old))
    budget = {}
    for mat, (mesh, blank, room, hero) in sorted(groups.items()):
        slots = lock[mat]
        ids = sorted(slots, key=slots.get)
        base, maps = sizes(room, hero)
        layers = {'base': [], 'normal': [], 'orm': [], 'emissive': [], 'tint': []}
        for bid in ids:
            for suffix in ('', '_unid'):
                name = f'cover_{bid}{suffix}'
                if not os.path.exists(os.path.join(ASSETS, name + '.webp')):    # a retired book keeps its slot
                    name = f'{mesh}_covers_blank' + ('' if (base, maps) == (a.size, a.maps) else f'_{base}')
                    stem = os.path.join(BOOKS, blank)
                    layer(stem + '_basecolor.png', os.path.join(ASSETS, name + '.webp'), base, a.quality)
                    layer(stem + '_normal.png', os.path.join(ASSETS, name + '_normal.avif'), maps)
                    layer(stem + '_orm.png', os.path.join(ASSETS, name + '_orm.avif'), maps)
                layers['base'].append(name + '.webp')
                layers['normal'].append(name + '_normal.avif')
                layers['orm'].append(name + '_orm.avif')
                lit = suffix == '' and bid in glow                  # the unidentified look never glows
                layers['emissive'].append(f'cover_{bid}_emissive.webp' if lit else NOGLOW)
                layers['tint'].append([1, 1, 1, glow[bid]] if lit else [0, 0, 0, 0])
        glows = any(t[3] for t in layers['tint'])
        bmat = {'bmat': 1, 'base_color': [1, 1, 1], 'base_maps': layers['base'],
                'normal_maps': layers['normal'], 'normal_scale': 1.0,
                'orm_maps': layers['orm'], 'roughness': 1.0, 'metallic': 1.0, 'occlusion_strength': 1.0,
                'emissive': [0, 0, 0], 'emissive_strength': 1.0,
                'uv_scale': [1, 1], 'wrap': 'clamp', 'source': 'art/tools/cover_arrays.py', 'room': room, **label_regions(mesh)}
        if glows:
            bmat.update(emissive_maps=layers['emissive'], emissive_variants=layers['tint'])
        write_json(bmat, os.path.join(ASSETS, f'{mat}.bmat'))
        n = len(layers['base'])
        mib = n * (base * base + (3 if glows else 2) * maps * maps) * MIB
        budget[room] = budget.get(room, 0) + mib
        print(f"{mat}.bmat: {n} layers ({len(ids)} books, {sum(1 for t in layers['tint'] if t[3])} glowing), "
              f'~{mib:.1f} MiB GPU')
    for room, mib in sorted(budget.items()):
        print(f'room {room:18s} ~{mib:6.1f} MiB of cover arrays')
    write_json(lock, LOCK, sort_keys=True)
    write_json({'_doc': "Book id -> blank mesh, cover material (its home room's arrays), room, hero, variant "
                        "(identified) and unid_variant (band rubbed off, until the stratum is identified). "
                        "A room's materials must be resident while any of its books is loaded. rooms: GPU MiB "
                        "of each room's cover arrays. Written by art/tools/cover_arrays.py.",
                'books': runtime, 'rooms': {r: round(m, 1) for r, m in sorted(budget.items())}},
               os.path.join(ASSETS, 'cover_variants.json'))


if __name__ == '__main__':
    main()
