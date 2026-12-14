#!/usr/bin/env python3
"""Bookcase bays from the art kit: where every HomeSlot and every shelf collider goes.

The art stream's `art/kit_spec.json` is the single source of truth for the kit (art/blender/
scripts/build_bookcase.py builds the bays from it, and writes each row's facts as a
SOCKET_Row<n> empty with glTF extras {form, slot_pitch, slots, clear, depth, row}). The engine's
importer skips sockets and collision proxies (COL_*), so game core derives both from the same
spec, with the same arithmetic as build_bookcase.py (it asserts the rows add up to the carcass
the way that script does):

  rows      bottom to top: form, the shelf top, clear height, slot pitch, slot count
            (cubby rows: inner width / cubbies), and each slot's position
  colliders the boxes a body or a book meets: sides, back, plinth, shelf boards, cubby
            dividers, cornice (Simple physics needs them; Advanced will read COL_* itself)

FRAME. Positions are in the bay's ENGINE-LOCAL frame, in METRES: origin at the back-bottom
centre (the kit's authored origin, imported with origin "authored" and length 0), +Y up, the
FRONT toward -Z. Blender (x, y, z; front -Y) maps to engine (-x, z, y): glTF's Y-up turn, then
the importer's default front-to--Z turn. Slot 0 is the LEFT end of a row as seen from the
front. Scale the bay object by the world's units per metre (src/mm_units.h; 1 today).

  python tools/kit_layout.py [--spec art/kit_spec.json | --ref origin/claude/art-pipeline-e69adf] [--variant standard]
"""
import argparse
import json
import os
import subprocess
import sys


def load_spec(path=None, ref=None, root=None):
    root = root or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if ref:
        text = subprocess.run(['git', '-C', root, 'show', f'{ref}:art/kit_spec.json'], capture_output=True,
                              check=True).stdout.decode('utf-8')
        return json.loads(text)
    return json.load(open(path or os.path.join(root, 'art', 'kit_spec.json'), encoding='utf-8'))


def to_engine(b):
    """Blender (x, y, z; Z up, front -Y) -> engine (x, y, z; Y up, front -Z)."""
    return (-b[0], b[2], b[1])


def box(lo, hi, name):
    a, c = to_engine(lo), to_engine(hi)
    centre = tuple((a[k] + c[k]) / 2 for k in range(3))
    half = tuple(abs(a[k] - c[k]) / 2 for k in range(3))
    return {'name': name, 'centre': centre, 'half': half}


def book_stand(form, fs):
    """(height above the shelf top of the item's centre, distance of its centre behind the front)."""
    kind = fs.get('kind', 'codex')
    if kind == 'scroll':
        return fs['radius'], fs['length'] / 2 + 0.01         # lying front to back in a cubby
    return fs['height'] / 2, fs['width'] / 2 + 0.005        # standing, spine to the front


def bay_layout(spec, variant):
    bc = spec['bookcase']
    v = bc['variants'][variant]
    D, iw, sh, pl, bt, st = v['depth'], bc['inner_width'], bc['shelf_thickness'], bc['plinth_height'], \
        bc['back_thickness'], bc['side_thickness']
    hx, ix, Hc = bc['bay_width'] / 2, iw / 2, bc['carcass_height']
    out = {'variant': variant, 'depth': D, 'width': bc['bay_width'], 'height': bc['total_height'], 'rows': [], 'colliders': []}
    cols = out['colliders']
    for sx in (-1, 1):
        lo, hi = ((hx - st, -D, 0), (hx, 0, Hc)) if sx > 0 else ((-hx, -D, 0), (-hx + st, 0, Hc))
        cols.append(box(lo, hi, 'side_r' if sx > 0 else 'side_l'))
    cols.append(box((-ix, -bt, pl), (ix, 0, Hc), 'back'))
    cols.append(box((-ix, -D, 0), (ix, 0, pl), 'plinth'))
    z = pl
    rows = v['rows'] + [None]
    for i, row in enumerate(rows):
        cols.append(box((-ix, -D - 0.006, z), (ix, -bt, z + sh), f'shelf{i}'))
        if row is None:
            break
        top = z + sh
        form = row['form']
        fs = spec['book_forms'][form]
        if row.get('cubbies'):
            n = row['cubbies']
            pitch = iw / n
            for c in range(1, n):
                x = -ix + c * pitch
                cols.append(box((x - 0.006, -D, top), (x + 0.006, -bt, top + row['clear']), f'cubby{i}_{c}'))
            slots = n
        else:
            pitch = fs['slot_pitch']
            slots = int(iw // pitch)
        up, back = book_stand(form, fs)
        slot_pos = []
        for k in range(slots):
            bx = -ix + (k + 0.5) * pitch                       # Blender x: from the left end, seen from the front
            slot_pos.append(to_engine((bx, -D + back, top + up)))
        out['rows'].append({'row': i, 'form': form, 'top': round(top, 6), 'clear': row['clear'], 'depth': round(D - bt, 4),
                            'slot_pitch': round(pitch, 4), 'slots': slots, 'slot_positions': slot_pos})
        z = top + row['clear']
    if abs(z + sh - Hc) > 1e-6:
        raise ValueError(f'{variant}: rows sum to {z + sh}, carcass is {Hc}')
    cols.append(box((-hx - 0.025, -D - 0.030, Hc), (hx + 0.025, 0, bc['total_height']), 'cornice'))
    return out


def units_per_metre_default():
    """The world scale, read from its one switch (src/mm_units.h); --units / MM_UNITS overrides it."""
    import re as _re
    if os.environ.get('MM_UNITS'):
        return int(os.environ['MM_UNITS'])
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    text = open(os.path.join(here, 'src', 'mm_units.h'), encoding='utf-8').read()
    return int(_re.search(r'#define MM_UNITS_PER_METRE (\d+)', text).group(1))


MESH = {'standard': 'SM_Bookcase_Standard', 'oversize': 'SM_Bookcase_Oversize'}
BOOK_BLANK = {'': 'SM_Book_Octavo', 'o': 'SM_Book_Octavo', 'q': 'SM_Book_Quarto', 'c': 'SM_Book_Quarto',
              'f': 'SM_Book_Folio', 's': 'SM_Book_Scroll', 't': 'SM_Book_Tablet'}


def bookcase_ops(layout, name, pos, yaw_quat, room, bay_for_row, units_per_metre=None,
                 slot_name=None, run_name=None, ref=None):
    """Op-protocol ops for one kit bay: the bay (mesh, scaled to world units), its colliders, and a
    HomeSlot on every slot of every row.

    bay_for_row(row) -> the Keeper's Order bay its rows hold ("0", "I", ..., "oversize") or None
    to leave a row without slots. slot_name(row, k) and run_name(row) name the slots and runs (a
    room's puzzles refer to them); the defaults are "<name> r<row>.<k+1>" and "<name>:r<row>".
    Rule: shelf:<room>/<bay>/<form> — the row is cut for one form. Run order is left to right."""
    ref = ref or '$' + ''.join(ch if ch.isalnum() else '_' for ch in name).lower()
    s = units_per_metre or units_per_metre_default()
    ops = [{'op': 'object.create', 'name': name, 'pos': list(pos), 'rot': list(yaw_quat), 'scale': s, 'as': ref,
            'components': {'MeshRenderer': {'mesh': MESH[layout['variant']]}}}]
    for c in layout['colliders']:
        ops.append({'op': 'object.create', 'parent': ref, 'name': f"{name} {c['name']}", 'pos': list(c['centre']),
                    'components': {'Collider': {'shape': 1, 'half_x': c['half'][0], 'half_y': c['half'][1],
                                                'half_z': c['half'][2]}}})
    for r in layout['rows']:
        bay = bay_for_row(r['row'])
        if bay is None:
            continue
        form = r['form'] if r['form'] != 'o' else 'o'
        run = run_name(r['row']) if run_name else f"{name}:r{r['row']}"
        for k, p in enumerate(r['slot_positions']):
            nm = slot_name(r['row'], k) if slot_name else f"{name} r{r['row']}.{k + 1}"
            ops.append({'op': 'object.create', 'parent': ref, 'name': nm, 'pos': [round(v, 5) for v in p],
                        'components': {'MMSlot': {'rule': f'shelf:{room}/{bay}/{form}', 'run': run, 'order': k,
                                                  # world units, not scaled by the bay: half the pitch
                                                  'radius': round(r['slot_pitch'] * s * 0.5, 3)}}})
    return ops


def book_ops(book_id, title, form, pos, units_per_metre=None, variant=None, has_variant_field=False, item_radius=None):
    """A book as one of the five shared blanks, its cover chosen by MeshRenderer.variant (the
    lighting branch's material variants: one material, a texture array of covers) — not one
    model per book. `variant` is the cover index art's compositor gives this book id."""
    mr = {'mesh': BOOK_BLANK.get(form, 'SM_Book_Octavo')}
    if has_variant_field and variant is not None:
        mr['variant'] = variant
    s = units_per_metre or units_per_metre_default()
    item_radius = item_radius if item_radius is not None else 0.1 * s
    return {'op': 'object.create', 'name': title, 'pos': list(pos), 'scale': s,
            'components': {'MeshRenderer': mr, 'MMItem': {'item_id': book_id, 'radius': item_radius, 'half_h': 0}}}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--spec', default=None)
    ap.add_argument('--ref', default=None)
    ap.add_argument('--variant', default=None)
    a = ap.parse_args()
    spec = load_spec(a.spec, a.ref)
    for variant in [a.variant] if a.variant else spec['bookcase']['variants']:
        lay = bay_layout(spec, variant)
        print(f"{variant}: {len(lay['rows'])} rows, {sum(r['slots'] for r in lay['rows'])} slots, {len(lay['colliders'])} colliders")
        for r in lay['rows']:
            p0, pn = r['slot_positions'][0], r['slot_positions'][-1]
            print(f"  row {r['row']} {r['form']}: {r['slots']} x {r['slot_pitch']} m, top {r['top']:.3f}, "
                  f"slot 0 at ({p0[0]:.3f}, {p0[1]:.3f}, {p0[2]:.3f}), last at ({pn[0]:.3f}, {pn[1]:.3f}, {pn[2]:.3f})")
    return 0


if __name__ == '__main__':
    sys.exit(main())
