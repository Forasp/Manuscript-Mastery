#!/usr/bin/env python3
"""Themed bookcases, each a WHOLE MODEL with its own shelves (design ruling, 2026-12-04: "each shelf is going to have its own
placement for books, and that is intentional"): their rows and slots, from art's per-design sidecars.

Art exports SM_Bookcase_<Name>.glb (and SM_Bookcase_<Name>_Oversize.glb) with a sidecar
art/layouts/bookcases/<Name>.json: the case's width, height, depth, rail_height (null: no ladder rail), covers_oversize,
and one row per usable shelf or cubby run, in BLENDER axes from the case origin (the bottom centre of its back face,
front toward -Y, Z up), metres:

  row          its index, bottom to top
  kind         "shelf" or "cubby"
  form         o octavo, q quarto, f folio, t tablet, s scroll (the largest the row fits; null: too small for any,
               a decorative pigeonhole -- no slots)
  x0, width    the row's LEFT end as seen from the front, and its usable length (Blender x)
  y            the shelf board's FRONT edge (Blender y, negative)
  z, clear     the shelf top, and the clear height above it
  depth        usable depth, front edge to back
  slot_pitch, slots   art's nominal count (a guide: shelf rows are PACKED BY THICKNESS, as tools/author_slice.py's
               Bays.fill packs a kit row); cubbies, cubby_width (cubby rows)

design_layout() turns one sidecar into the layout dict tools/kit_layout.py's bay_layout() gives for a kit bay -- the
same keys Bays.fill and Bays.capacity read (rows: form, top, clear, slot_pitch, slots, slot_positions in the case's
ENGINE-LOCAL frame, +Y up, front -Z, slot 0 at the left end seen from the front) -- plus:

  mesh         the model to place (MeshRenderer.mesh)
  colliders    [] -- a design's colliders are its own COL_ boxes (the collider.from_mesh op), not a kit table
  carcass      (centre, half) of its bounding box, engine-local (what CARCASS holds for a kit bay)
  rail_height, covers_oversize, problems (what the checks below found; a design with problems is not placed)

A scroll cubby wider than one scroll holds several side by side, each lying front to back.

  python tools/design_layout.py [--dir art/layouts/bookcases | --ref origin/claude/art-pipeline-e69adf] [--name X]
"""
import argparse
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import kit_layout  # noqa: E402

SIDECARS = 'art/layouts/bookcases'

# THE ROW MINIMUMS (game core to art, 2026-12-04): clear height above the board, and usable depth from its front edge;
# each the book plus ~20 mm to lift it out, and its width plus the 5 mm spine set-back plus 15 mm
MIN_CLEAR = {'o': 0.25, 'q': 0.32, 'f': 0.44, 't': 0.22, 's': 0.08}
MIN_DEPTH = {'o': 0.17, 'q': 0.25, 'f': 0.31, 't': 0.16, 's': 0.38}
MIN_CUBBY_WIDTH = 0.07
REACH_NO_RAIL = 1.9          # a shelf top above this needs the case's ladder rail
REACH_ABOVE_RAIL = 0.15      # and with one, a shelf top no more than this over the rail (the kit's top row: 0.18 under it)
SCROLL_PITCH = 0.0775        # one scroll's room across a cubby (art/kit_spec.json book_forms.s.slot_pitch)
END_MARGIN = 0.005           # at each end of a shelf row


def load_sidecars(dir_=None, ref=None, root=ROOT):
    """{design name (the sidecar's file stem): sidecar dict}, from a directory or from a git ref's SIDECARS."""
    out = {}
    if ref:
        names = subprocess.run(['git', '-C', root, 'ls-tree', '--name-only', ref, SIDECARS + '/'], capture_output=True,
                               check=True).stdout.decode('utf-8').split()
        for p in names:
            if p.endswith('.json'):
                text = subprocess.run(['git', '-C', root, 'show', f'{ref}:{p}'], capture_output=True,
                                      check=True).stdout.decode('utf-8')
                out[os.path.basename(p)[:-5]] = json.loads(text)
        return out
    d = dir_ or os.path.join(root, SIDECARS)
    for n in sorted(os.listdir(d)):
        if n.endswith('.json'):
            out[n[:-5]] = json.load(open(os.path.join(d, n), encoding='utf-8'))
    return out


def check(sc):
    """What is wrong with a sidecar for the slot builder: a list of short strings (empty: fine)."""
    bad = []
    W, H, D = sc.get('width'), sc.get('height'), sc.get('depth')
    if not (W and H and D):
        return [f"no width/height/depth ({W}, {H}, {D})"]
    rows = sorted(sc.get('rows') or [], key=lambda r: r['z'])
    if not rows:
        bad.append('no rows')
    for r in rows:
        f = r.get('form')
        tag = f"row {r.get('row')}"
        if f is None:
            continue                                          # a decorative pigeonhole: no slots, nothing to check
        if f not in MIN_CLEAR:
            bad.append(f'{tag}: unknown form {f!r}')
            continue
        if r['clear'] < MIN_CLEAR[f] - 1e-4:
            bad.append(f"{tag} ({f}): clear {r['clear']:.3f} < {MIN_CLEAR[f]}")
        if r['depth'] < MIN_DEPTH[f] - 1e-4:
            bad.append(f"{tag} ({f}): depth {r['depth']:.3f} < {MIN_DEPTH[f]}")
        if r.get('kind') == 'cubby' and r.get('cubby_width', 0) < MIN_CUBBY_WIDTH - 1e-4:
            bad.append(f"{tag}: cubby {r.get('cubby_width')} m wide < {MIN_CUBBY_WIDTH}")
        if r['x0'] < -W / 2 - 0.01 or r['x0'] + r['width'] > W / 2 + 0.01:
            bad.append(f"{tag}: runs {r['x0']:.3f}..{r['x0'] + r['width']:.3f}, outside the case's +-{W / 2:.3f}")
        if r['z'] + r['clear'] > H + 0.01 or r['z'] < -0.01:
            bad.append(f"{tag}: {r['z']:.3f}..{r['z'] + r['clear']:.3f} m, outside the case's 0..{H:.3f}")
        if r['y'] < -D - 0.01 or r['y'] + r['depth'] > 0.01:
            bad.append(f"{tag}: front {r['y']:.3f}, {r['depth']:.3f} deep: outside the case's -{D:.3f}..0")
        if r['z'] > REACH_NO_RAIL and sc.get('rail_height') is None:
            bad.append(f"{tag}: its shelf at {r['z']:.2f} m is past reach and the case has no rail")
        elif sc.get('rail_height') is not None and r['z'] > sc['rail_height'] + REACH_ABOVE_RAIL:
            bad.append(f"{tag}: its shelf at {r['z']:.2f} m is more than {REACH_ABOVE_RAIL} m over the rail ({sc['rail_height']})")
    for a, b in zip(rows, rows[1:]):                      # one row's clear space is not inside the next's board
        if a.get('form') and b.get('form') and a['z'] + a['clear'] > b['z'] + 1e-3 and \
                min(a['x0'] + a['width'], b['x0'] + b['width']) > max(a['x0'], b['x0']):
            bad.append(f"rows {a['row']} and {b['row']}: {a['z'] + a['clear']:.3f} over the next shelf at {b['z']:.3f}")
    return bad


def per_cubby(r):
    """How many scrolls a cubby holds side by side."""
    return max(1, int((r['cubby_width'] - 0.01) // SCROLL_PITCH))


def design_layout(sc, spec=None):
    """A sidecar as a kit_layout.bay_layout()-shaped layout (see the module doc)."""
    spec = spec or kit_layout.load_spec()
    forms = spec['book_forms']
    W, H, D = sc['width'], sc['height'], sc['depth']
    lo, hi = kit_layout.to_engine((-W / 2, -D, 0.0)), kit_layout.to_engine((W / 2, 0.0, H))
    carcass = (tuple(round((lo[k] + hi[k]) / 2, 4) for k in range(3)), tuple(round(abs(lo[k] - hi[k]) / 2, 4) for k in range(3)))
    out = {'variant': sc['name'], 'mesh': sc['name'], 'depth': D, 'width': W, 'height': H, 'rows': [], 'colliders': [],
           'carcass': carcass, 'rail_height': sc.get('rail_height'), 'covers_oversize': bool(sc.get('covers_oversize')),
           'problems': check(sc)}
    for r in sorted(sc.get('rows') or [], key=lambda r: (r['z'], r['x0'])):
        f = r.get('form')
        if f is None:
            continue
        up, back = kit_layout.book_stand(f, forms[f])
        top = r['z']
        cy = r['y'] + back                                # its centre, behind the board's front edge (Blender y)
        pos = []
        if r.get('kind') == 'cubby':
            n, cw = r['cubbies'], r['cubby_width']
            m = per_cubby(r)
            for c in range(n):
                for j in range(m):
                    bx = r['x0'] + c * cw + (j + 0.5) * cw / m
                    pos.append(kit_layout.to_engine((bx, cy, top + up)))
            pitch = cw / m
        else:
            pitch = forms[f]['slot_pitch']
            usable = r['width'] - 2 * END_MARGIN
            n = max(0, int(usable // pitch))
            x_left = r['x0'] + END_MARGIN + (usable - n * pitch) / 2
            for k in range(n):
                pos.append(kit_layout.to_engine((x_left + (k + 0.5) * pitch, cy, top + up)))
        out['rows'].append({'row': r['row'], 'form': f, 'top': round(top, 6), 'clear': r['clear'], 'depth': r['depth'],
                            'slot_pitch': round(pitch, 4), 'slots': len(pos),
                            'slot_positions': [tuple(round(v, 5) for v in p) for p in pos]})
    return out


def capacity(lay):
    """Nominal slots by form, and octavo/quarto shelf length (m): what a room's re-lay sums."""
    by, run = {}, {}
    for r in lay['rows']:
        by[r['form']] = by.get(r['form'], 0) + r['slots']
        if r['form'] != 's':
            run[r['form']] = round(run.get(r['form'], 0.0) + r['slots'] * r['slot_pitch'], 3)
    return by, run


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dir', default=None)
    ap.add_argument('--ref', default=None)
    ap.add_argument('--name', default=None)
    a = ap.parse_args()
    scs = load_sidecars(a.dir, a.ref)
    spec = kit_layout.load_spec()
    n_bad = n = 0
    for name, sc in scs.items():
        if a.name and a.name not in name:
            continue
        n += 1
        lay = design_layout(sc, spec)
        by, _run = capacity(lay)
        total = sum(by.values())
        forms = ' '.join(f'{f}{by[f]}' for f in 'oqfts' if f in by)
        print(f"{name:34s} {sc['width']:.2f} m wide: {total:4d} slots ({forms}), {total / sc['width']:.0f}/m, "
              f"rail {sc.get('rail_height')}, back {'finished' if sc.get('back_finished') else '?' if 'back_finished' not in sc else 'plain'}")
        for p in lay['problems']:
            print(f'    PROBLEM {p}')
        n_bad += bool(lay['problems'])
    print(f'{n} designs, {n_bad} with problems')
    return 1 if n_bad else 0


if __name__ == '__main__':
    sys.exit(main())
