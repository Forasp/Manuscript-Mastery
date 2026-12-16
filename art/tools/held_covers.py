#!/usr/bin/env python3
"""THE HELD BOOK'S SHARP COVER (FP-12, the playtest 2026-12-12, shots 16/17/19; the director's yes 2026-12-13): a book held at
hand distance shows its 512 px cover array layer magnified 3-5x. Each book gets its cover at 1024 px, identified and
unidentified, as its own single-image material OUTSIDE the room arrays; the game swaps the held book onto it (game
core) and the engine streams it by name from the published material index (fp-engine: no GPU cost until one is held).

    project/assets/cover_<id>_held.webp        the identified cover, 1024² (WebP q84, as the arrays)
    project/assets/cover_<id>_held_unid.webp   the unidentified (rubbed) cover
    project/assets/cover_<id>_held.bmat        base_map the 1024 cover; normal, ORM and glow: the book's own array
    project/assets/cover_<id>_held_unid.bmat   layers (cover_<id>[_unid]_{normal,orm}.avif, 256²), so only the base
                                               colour is new; the unidentified one never glows

The cover is laid over the blank's UVs exactly as one array layer is (book_covers.compose at 1024, the same unwrap),
so the held material draws on the book's own blank mesh with any variant index. Hero books (already 1024 in their
arrays) get theirs too, so every book has one name to swap to.

    python art/tools/held_covers.py "writing/books/**/*.yaml"      # after book_covers.py and cover_arrays.py
"""
import argparse
import glob
import json
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import book_covers as bc  # noqa: E402
import cover_arrays as ca  # noqa: E402

SIZE = 1024


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('yaml', nargs='+')
    ap.add_argument('--size', type=int, default=SIZE)
    ap.add_argument('--only', default='', help='comma-separated book ids (a spot check)')
    a = ap.parse_args()
    only = {s for s in a.only.split(',') if s}
    variants = json.load(open(os.path.join(ca.ASSETS, 'cover_variants.json'), encoding='utf-8'))['books']
    books = []
    for pat in a.yaml:
        for p in sorted(glob.glob(pat, recursive=True)):
            b = bc.load_book(p)
            if b.get('kind', 'book') == 'book' and (not only or b['id'] in only):
                books.append(b)
    tmp = tempfile.mkdtemp(prefix='held_covers_')
    total, n = 0, 0
    try:
        for b in books:
            v = variants.get(b['id'])
            if not v:
                print(f"{b['id']}: not in cover_variants.json (run cover_arrays.py first): skipped")
                continue
            room = json.load(open(os.path.join(ca.ASSETS, v['material'] + '.bmat'), encoding='utf-8'))
            for state, suffix, idx in (('identified', '', v['variant']), ('rubbed', '_unid', v['unid_variant'])):
                cv, emissive = bc.compose(b, a.size, state=state)
                stem = os.path.join(tmp, b['id'] + suffix)
                cv.save(stem, emissive if not suffix else False)
                name = f"cover_{b['id']}_held{suffix}"
                ca.layer(stem + '_basecolor.png', os.path.join(ca.ASSETS, name + '.webp'), a.size)
                bmat = {'bmat': 1, 'base_color': [1, 1, 1], 'base_map': name + '.webp',
                        'normal_map': room['normal_maps'][idx], 'normal_scale': room.get('normal_scale', 1.0),
                        'orm_map': room['orm_maps'][idx], 'roughness': 1.0, 'metallic': 1.0, 'occlusion_strength': 1.0,
                        'emissive': [0, 0, 0], 'emissive_strength': 1.0, 'uv_scale': [1, 1], 'wrap': 'clamp',
                        'source': 'art/tools/held_covers.py', 'held_of': b['id'], 'blank': v['mesh'], **ca.label_regions(v['mesh'])}
                tint = (room.get('emissive_variants') or [])[idx] if room.get('emissive_variants') else None
                if tint and tint[3] > 0:                       # its glow, as its array layer has it
                    bmat.update(emissive_map=room['emissive_maps'][idx], emissive=tint[:3], emissive_strength=tint[3])
                ca.write_json(bmat, os.path.join(ca.ASSETS, name + '.bmat'))
                total += os.path.getsize(os.path.join(ca.ASSETS, name + '.webp'))
                n += 1
            print('held', b['id'])
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    mib = a.size * a.size * ca.MIB
    print(f'{n} held covers, {total / 2 ** 20:.1f} MiB on disk; ~{mib:.1f} MiB GPU each while held (base colour, mips)')


if __name__ == '__main__':
    main()
