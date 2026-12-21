# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Form x, the Reaction Mass room's volumes, from a Tripo book model (2026-12-21).

    blender -b --factory-startup -P art/blender/scripts/fit_tripo_rm_book.py -- <src.glb> <Style> <mm:cm,mm:cm,...>   (thickness mm : height cm)

One Tripo book per style (Plated, Strapped, Cased), fitted to a 90 mm x 0.35 m volume and baked once, onto the kit's own codex blank (build_books.build_codex: boards, a rounded spine, the text
block) in the shared codex UV layout (kit_spec uv_layouts.codex: back, spine, front, fore-edge, head, tail). So a
chapter's cover (front board) and spine strip drop onto any volume as book_covers.py's do onto the kit's books.
One 1024 px basecolor / normal / ORM set per style, no AO.

Each size in use (thickness in mm, height in cm: a chapter's volumes are sized to fill its rows, plan 3) is the same blank
rebuilt at that size with the same UVs: its boards and spine round stay their true size, its depth 0.733 x its height
(so the front board, and a chapter's cover on it, keeps its shape), the spine's texture stretches with it. A spine plate
of its own, fixed size whatever the book (part -1, UV 0-1: "REACTION MASS" and the volume's number, per volume), sits
on the spine. SM_Vol_X_<Style>_<cm>_<mm>.glb (the thickness last, as game core reads it): as the kit's blanks, origin at the base centre, spine toward -Y,
thickness along X; one box collider. The Tripo books' spines face -Y already (checked
square-on from all sides), so nothing is turned."""
import os
import sys

import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm               # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
sys.argv = [sys.argv[0], '--', argv[0], 'RM']          # fit_tripo_bookcase reads src from its own argv
import fit_tripo_bookcase as F        # noqa: E402
import build_books as BB              # noqa: E402

STYLE = argv[1]
SIZES = [tuple(int(v) for v in s.split(':')) for s in argv[2].split(',')]
T0, H0 = 90, 35                       # the baked size: 90 mm thick, 0.35 m tall
DEPTH = 0.733                         # depth / height (form x's 0.22 / 0.30)
PLATE = (0.034, 0.075)                # the spine plate: 34 x 75 mm, its top 30 mm under the head
F.SIZE = 1024                         # over the importer's 512 texsize, so the base colour is a shared map (base_map), not the mesh's own
F.CAGE = 0.02                         # bake rays start 2 cm out from the blank (a book, not a bookcase; the fore-edge sits in)


def blank(name, t_mm, h_cm, coll):
    fs = dict(mm.spec()['book_forms']['x'], thickness=t_mm / 1000, height=h_cm / 100, width=round(DEPTH * h_cm / 100, 4))
    ob = BB.build_codex('x', fs, coll, bpy.data.materials.new('_ShellSlot'))
    ob.name = ob.data.name = name
    for o in list(coll.objects):
        if o.name.startswith('COL_'):
            o.name = f'COL_{name[3:]}'
    return ob, fs


def plate(ob, fs):
    """Part -1: a flat plate just proud of the spine's crown, fixed size (narrower only on a book too thin for it)."""
    import bmesh
    me = ob.data
    m = bpy.data.materials.get('rm_vol_plate') or mm.flat_material('rm_vol_plate', mm.srgb_to_linear('#9A9A96'), rough=0.45)
    me.materials.append(m); slot = len(me.materials) - 1
    w = min(PLATE[0], fs['thickness'] - 0.012); h = PLATE[1]
    y = -fs['width'] / 2 - fs['spine_round'] - 0.0015
    z1 = fs['height'] - 0.03; z0 = z1 - h
    bm = bmesh.new(); bm.from_mesh(me)
    uv = bm.loops.layers.uv.active
    vs = [bm.verts.new(c) for c in ((-w / 2, y, z0), (w / 2, y, z0), (w / 2, y, z1), (-w / 2, y, z1))]
    f = bm.faces.new(vs); f.material_index = slot
    f.normal_update()
    if f.normal.y > 0:
        f.normal_flip()
    for lp in f.loops:
        x, _, z = lp.vert.co
        lp[uv].uv = ((x + w / 2) / w, (z - z0) / h)
    bm.to_mesh(me); bm.free()


def fill_fore_edge(img_name):
    """The Tripo books are closed cases: the bake finds nothing at the blank's inset fore-edge (it faces the case's back
    and is never seen shelved). Fill that region with the head's mean colour rather than leave it black."""
    import numpy as np
    im = bpy.data.images.get(img_name)
    if im is None:
        return
    W, Hh = im.size
    px = np.array(im.pixels[:], dtype=np.float32).reshape(Hh, W, 4)
    R = mm.spec()['uv_layouts']['codex']['regions']

    def box(reg):                      # image-space region (origin top-left) -> pixel rows/cols (origin bottom-left)
        x0, y0, x1, y1 = reg
        return slice(int((1 - y1) * Hh), int((1 - y0) * Hh)), slice(int(x0 * W), int(x1 * W))
    head = px[box(R['head'])]
    px[box(R['fore_edge'])] = head.reshape(-1, 4).mean(0)
    im.pixels[:] = px.ravel()
    im.update()
    if im.filepath_raw:
        im.save()


def main():
    mm.reset_scene()
    src = F.import_src()
    work = mm.collection('work')
    base, fs = blank(f'SM_Vol_X_{STYLE}', T0, H0, work)
    H, D, T = fs['height'], fs['width'], fs['thickness']
    lo, hi, _ = F.bounds(src)
    # the Tripo book onto the blank's box: its spine face on the blank's spine (-Y, the round's 5 mm out), base at z = 0
    r = fs['spine_round']
    src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))))
    src.data.transform(Matrix.Diagonal((T / (hi.x - lo.x), (D + r) / (hi.y - lo.y), H / (hi.z - lo.z), 1.0)))
    src.data.transform(Matrix.Translation((0, -r / 2, 0)))
    src.data.update()
    F.bake_from(src, base, f'SM_Vol_X_{STYLE}', keep_uv=True)
    mat = base.data.materials[0]
    fill_fore_edge(f'SM_Vol_X_{STYLE}_basecolor')
    # the style's master (the baked size, its maps embedded): import_kit stores its maps once, as KIT_<material>_*;
    # every size below is exported WITHOUT images (~10 KB, not ~1 MB) and tools/rm_volume_maps.py points its material
    # at the master's maps after import
    mcoll = mm.collection(f'SM_Vol_X_{STYLE}')
    for o in list(work.objects):
        work.objects.unlink(o); mcoll.objects.link(o)
    plate(base, fs)
    mm.export_glb(mcoll, f'SM_Vol_X_{STYLE}')
    bpy.data.objects.remove(src, do_unlink=True)
    out = []
    for t, h in SIZES:
        name = f'SM_Vol_X_{STYLE}_{h}_{t}'          # the thickness last: game core reads a volume's mm from its suffix
        coll = mm.collection(name)
        ob, fs = blank(name, t, h, coll)
        ob.data.materials.clear()
        ob.data.materials.append(mat)
        plate(ob, fs)
        mm.export_glb(coll, name, image_format='NONE')
        out.append((name, mm.tri_count(ob)))
        for o in list(coll.objects):
            bpy.data.objects.remove(o, do_unlink=True)
        bpy.data.collections.remove(coll)
    print('RM_VOL', STYLE, len(out), out[0], out[-1], flush=True)


main()
