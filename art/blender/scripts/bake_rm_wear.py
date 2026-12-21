# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""A Reaction Mass piece's wear version as a re-texture of its plain mesh (2026-12-21).

    blender -b --factory-startup -P art/blender/scripts/bake_rm_wear.py -- <wear src.glb> <plain.glb> <name> case|frame|rib|door|pedestal

Tripo's near-pristine texture pass keeps the model's geometry (the heavily worn look is painted: paint_rm_worn.py), so a wear version needs no mesh of its
own: the pass is baked from its Tripo model, placed exactly as the plain fit placed the plain one (fit_tripo_rm_case.py /
fit_tripo_rm_piece.py), onto the plain piece's own low mesh and UVs (its baked part only; a buttress's lowest segment,
the four sharing UVs). Writes art/textures/baked/<name>_basecolor / _orm (and _normal, unused: the plain one's is
shared). tools/rm_materials.py turns them into <name>.bmat, which a placement names in its MeshRenderer.material on the
plain mesh."""
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm               # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
SRC, PLAIN, NAME, KIND = argv[:4]
sys.argv = [sys.argv[0], '--', SRC, 'RM']
import fit_tripo_bookcase as F        # noqa: E402

FRAME_H = 3.0                         # as fit_tripo_rm_piece.py


def place(src):
    F.orient(src)
    if KIND == 'case':
        F.fit(src, mm.spec()['bookcase']['variants']['rm_hollow']['depth'])
        return
    lo, hi, _ = F.bounds(src)
    if KIND == 'frame':
        src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, hi.y, lo.z))))
        src.data.transform(Matrix.Scale(FRAME_H / (hi.z - lo.z), 4))
    elif KIND == 'rib':
        src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, hi.y, lo.z))))
        src.data.transform(Matrix.Diagonal((0.3 / (hi.x - lo.x), 0.36 / (hi.y - lo.y), 1.5 / (hi.z - lo.z), 1.0)))
    elif KIND == 'door':
        src.data.transform(Matrix.Translation(-Vector((lo.x, (lo.y + hi.y) / 2, lo.z))))
        src.data.transform(Matrix.Diagonal((1.19 / (hi.x - lo.x), 0.08 / (hi.y - lo.y), 2.39 / (hi.z - lo.z), 1.0)))
    elif KIND == 'pedestal':
        src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))))
        src.data.transform(Matrix.Scale(1.12 / (hi.z - lo.z), 4))
    src.data.update()


def low_of():
    """The plain piece's baked part alone, at the origin, its UVs as exported."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=PLAIN)
    low = next(o for o in bpy.data.objects if o not in before and o.type == 'MESH'
               and any(m and '_Baked' in m.name for m in o.data.materials))
    bpy.context.view_layer.update()
    low.data.transform(low.matrix_world); low.matrix_world = Matrix()
    keep = {i for i, m in enumerate(low.data.materials) if m and '_Baked' in m.name}
    bm = bmesh.new(); bm.from_mesh(low.data)
    kill = [f for f in bm.faces if f.material_index not in keep or (KIND == 'rib' and f.calc_center_median().z > 1.5)]
    bmesh.ops.delete(bm, geom=kill, context='FACES')
    bm.to_mesh(low.data); bm.free()
    low.name = NAME
    return low


def main():
    mm.reset_scene()
    src = F.import_src()
    place(src)
    low = low_of()
    F.bake_from(src, low, NAME, keep_uv=True)
    print('RM_WEAR', NAME, mm.tri_count(low), flush=True)


if __name__ == '__main__':
    main()
