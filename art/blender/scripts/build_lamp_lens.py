# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The lamp-room lamp's lens and housing (Flett's Shelves, rooms.md 30: "the great lens turns"). Round 34's shots
showed the beam with no visible source: a tiny flame alone at 11 m. This is the lighthouse optic round that flame.

  SM_LampRoom_Lens   a first-order-style lens drum, 0.9 m tall and 0.9 m across: a belt of bull's-eye glass at the
                     flame's height and stepped prism rings above and below it, tilted in toward the flame; brass
                     astragal bars and rings; a domed brass lantern roof with a vent; a brass pan under it; and four
                     iron rods rising from the roof to a ceiling rose 0.95 m above the flame (the ceiling at 12 m).

Origin: the flame (the lamp's position, where the "<lamp> Beam" SpotLight sits). Place it at the lamp, yaw 0.
The engine draws no transparency, so the glass is a pale sea-green flat material with a faint glow of its own; the
beam's SpotLight sits inside it, so the lens must NOT cast shadows (MeshRenderer cast_shadows 0), or it would
swallow the beam. Tiled export (multi-material, the glass's glow kept) plus the baked fallback.

    import build_lamp_lens as ll; ll.main()
"""
import math
import os

import bmesh
import bpy
from mathutils import Vector

import mm_common as mm
import build_bigrooms as bb

NAME = 'SM_LampRoom_Lens'
R = 0.42                  # the drum's radius at the belt
N = 16                    # facets round
GLASS = 10                # material index after bb.materials()


def materials():
    g = mm.srgb_to_linear('#CFE8E2')
    return bb.materials() + [mm.flat_material('lens_glass', g, rough=0.08, emission=mm.srgb_to_linear('#FFF1D2'),
                                              strength=0.6)]


def ring(bm, r0, z0, r1, z1, mat, n=N):
    """A frustum band from (r0 at z0) to (r1 at z1), outward faces only."""
    v0 = [bm.verts.new((r0 * math.cos(2 * math.pi * k / n), r0 * math.sin(2 * math.pi * k / n), z0)) for k in range(n)]
    v1 = [bm.verts.new((r1 * math.cos(2 * math.pi * k / n), r1 * math.sin(2 * math.pi * k / n), z1)) for k in range(n)]
    for k in range(n):
        f = bm.faces.new((v0[k], v0[(k + 1) % n], v1[(k + 1) % n], v1[k]))
        f.material_index = mat


def disc(bm, r, z, mat, up=True, n=N):
    vs = [bm.verts.new((r * math.cos(2 * math.pi * k / n), r * math.sin(2 * math.pi * k / n), z)) for k in range(n)]
    f = bm.faces.new(vs if up else list(reversed(vs)))
    f.material_index = mat


def build(coll):
    bm = bmesh.new()
    BR, IR = bb.BRASS, bb.IRON
    # the glass: the bull's-eye belt (z -0.07..0.07), and five prism rings above and below, each tilted in toward
    # the flame and stepped back, so the drum reads as stacked glass
    ring(bm, R, -0.07, R, 0.07, GLASS)
    for s in (1, -1):
        z = 0.07
        for k in range(5):
            r0 = R - 0.012 * k
            r1 = r0 - 0.035
            z0, z1 = s * z, s * (z + 0.07)
            if s > 0:
                ring(bm, r0, z0, r1, z1, GLASS)
            else:
                ring(bm, r1, z1, r0, z0, GLASS)
            ring(bm, r1, z1, r1 + 0.012 if k < 4 else r1, z1, GLASS)          # the step to the next ring
            zb = z1 - s * 0.006                                              # a thin brass rim at each step, so the
            ring(bm, r1 + 0.004, min(zb, z1), r1 + 0.004, max(zb, z1), bb.BRASS)   # rings read as stacked prisms
            z += 0.07
    top, bot = 0.07 + 5 * 0.07, -(0.07 + 5 * 0.07)                          # 0.42 above and below the flame
    # brass: belt rims, top and bottom rings, eight astragal bars
    for zz in (-0.08, 0.07):
        ring(bm, R + 0.012, zz, R + 0.012, zz + 0.015, BR)
    for zz, rr in ((top, R - 0.06), (bot - 0.03, R - 0.06)):
        ring(bm, rr + 0.02, zz, rr + 0.02, zz + 0.03, BR)
        disc(bm, rr + 0.02, zz + 0.03, BR, up=True)
        disc(bm, rr + 0.02, zz, BR, up=False)
    for k in range(8):
        a = 2 * math.pi * (k + 0.5) / 8
        p0 = Vector(((R - 0.06) * math.cos(a), (R - 0.06) * math.sin(a), bot))
        pm = Vector(((R + 0.015) * math.cos(a), (R + 0.015) * math.sin(a), 0.0))
        p1 = Vector(((R - 0.06) * math.cos(a), (R - 0.06) * math.sin(a), top))
        mm.add_cylinder_between(bm, p0, pm, 0.008, 5, BR, caps=False)
        mm.add_cylinder_between(bm, pm, p1, 0.008, 5, BR, caps=False)
    # the pan under it, and the domed lantern roof with its vent
    ring(bm, R - 0.04, bot - 0.03, R + 0.06, bot - 0.10, BR)
    disc(bm, R + 0.06, bot - 0.10, BR, up=False)
    zr = top + 0.03
    prof = [(R + 0.02, 0.0), (R - 0.02, 0.08), (R - 0.12, 0.16), (R - 0.24, 0.22), (0.1, 0.25)]
    for (r0, h0), (r1, h1) in zip(prof, prof[1:]):
        ring(bm, r0, zr + h0, r1, zr + h1, BR)
    zv = zr + 0.25
    mm.add_cylinder_between(bm, (0, 0, zv), (0, 0, zv + 0.12), 0.07, 10, BR)               # the vent
    ring(bm, 0.12, zv + 0.12, 0.02, zv + 0.17, BR)                                         # its cap
    # four iron rods to a ceiling rose 0.95 m above the flame
    zc = 0.95
    for k in range(4):
        a = 2 * math.pi * k / 4 + math.pi / 4
        mm.add_cylinder_between(bm, (0.3 * math.cos(a), 0.3 * math.sin(a), zr + 0.06),
                                (0.12 * math.cos(a), 0.12 * math.sin(a), zc - 0.03), 0.012, 6, IR, caps=False)
    mm.add_cylinder_between(bm, (0, 0, zc - 0.04), (0, 0, zc), 0.2, 16, IR)                 # the rose
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(NAME, bm, coll, materials())
    mm.box_uv(ob)
    mm.socket('SOCKET_Flame', (0, 0, 0), coll, note='the lamp: its flame and its Beam sit here; the lens casts no shadow')
    return ob


def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('LampRoomLens')
    c = mm.collection(NAME, root)
    ob = build(c)
    out = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions]}
    mm.export_tiled([NAME])
    mm.bake_prop(ob, NAME, 512)
    mm.export_glb(c, NAME)
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_lamp_lens.blend'))
    return out
