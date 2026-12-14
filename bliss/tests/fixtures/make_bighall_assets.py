#!/usr/bin/env python3
"""THE BIG ROOM fixture's assets, generated (2026-11-26, docs/lighting.md ▸ Big rooms).

    python tests/fixtures/make_bighall_assets.py

The big-room target (2026-11-26): rooms are 2,000 sq ft or more (~186 m²), several floors
with galleries and mezzanines. This is the perf scene the advanced model is measured against
in one: a 19 × 10 m hall (190 m²), 7.5 m high, a U-shaped gallery deck at 3.5 m on columns,
five tall windows in the south wall for the evening sun, eighteen bookcases (nine under the
gallery, nine on it) and three book blanks for 3,000 books in 16 cover variants.

Every model is a glTF KIT PIECE compiled by tools/mesh_compiler.py exactly as /api/import_mesh
compiles a drop (origin authored, size as authored), so the import path is exercised: the
books and the bookcase carry *_LOD1 nodes, which come out as <part>_LOD1.bmesh; the candle's
flame part is emissive-dominant, so it comes out not casting shadows.

Writes tests/fixtures/projects/bighall/assets/. Deterministic: the same bytes every run.
"""
import json
import math
import os
import struct
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(HERE, "projects", "bighall", "assets")
sys.path.insert(0, HERE)
from make_lighting_assets import box, cobbles, planks, png   # noqa: E402

W, D, H = 19.0, 10.0, 7.5          # the hall: x -9.5..9.5, z -5..5, y 0..7.5
DECK_Y, DECK_T = 3.5, 0.25         # the gallery's walking surface and its thickness
WIN_Y0, WIN_Y1, WIN_W = 3.6, 6.8, 1.4
WIN_X = [-7.2, -3.6, 0.0, 3.6, 7.2]


def bx(x0, y0, z0, x1, y1, z1):
    """a box by its corners"""
    return box((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2, (x1 - x0) / 2, (y1 - y0) / 2, (z1 - z0) / 2)


def cylinder(cx, y0, cz, r, h, n=8, uv_rect=(0, 0, 1, 1)):
    """an n-sided upright cylinder with caps"""
    pos, nrm, uv, idx = [], [], [], []
    u0, v0, u1, v1 = uv_rect
    for i in range(n):
        a0, a1 = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        b = len(pos)
        for a, y in ((a0, y0), (a1, y0), (a1, y0 + h), (a0, y0 + h)):
            pos.append([cx + r * math.cos(a), y, cz + r * math.sin(a)])
            nrm.append([math.cos(a), 0, math.sin(a)])
        uv += [[u0 + (u1 - u0) * i / n, v1], [u0 + (u1 - u0) * (i + 1) / n, v1],
               [u0 + (u1 - u0) * (i + 1) / n, v0], [u0 + (u1 - u0) * i / n, v0]]
        idx += [b, b + 2, b + 1, b, b + 3, b + 2]
    for y, ny in ((y0, -1), (y0 + h, 1)):
        c = len(pos)
        pos.append([cx, y, cz]); nrm.append([0, ny, 0]); uv.append([(u0 + u1) / 2, (v0 + v1) / 2])
        for i in range(n):
            a = 2 * math.pi * i / n
            pos.append([cx + r * math.cos(a), y, cz + r * math.sin(a)]); nrm.append([0, ny, 0])
            uv.append([(u0 + u1) / 2, (v0 + v1) / 2])
        for i in range(n):
            j, k = c + 1 + i, c + 1 + (i + 1) % n
            idx += [c, j, k] if ny > 0 else [c, k, j]
    return pos, nrm, uv, idx


def uvmap(g, rect):
    """squeeze a primitive's 0..1 UVs into a rectangle of the texture (an atlas region)"""
    u0, v0, u1, v1 = rect
    return g[0], g[1], [[u0 + (u1 - u0) * u, v0 + (v1 - v0) * v] for u, v in g[2]], g[3]


def merge(*gs):
    pos, nrm, uv, idx = [], [], [], []
    for p, n, u, i in gs:
        b = len(pos)
        pos += p; nrm += n; uv += u; idx += [b + k for k in i]
    return pos, nrm, uv, idx


def glb(nodes, materials):
    """nodes: [(name, [(geometry, material index), …])] at the root, identity transforms."""
    blob = bytearray()
    views, accs, meshes = [], [], []

    def put(data):
        off = len(blob); blob.extend(data); blob.extend(b"\0" * (-len(data) % 4))
        views.append({"buffer": 0, "byteOffset": off, "byteLength": len(data)})
        return len(views) - 1

    for name, prims in nodes:
        mp = []
        for (p, n, u, i), mat in prims:
            a = len(accs)
            accs.append({"bufferView": put(b"".join(struct.pack("<3f", *x) for x in p)), "componentType": 5126,
                         "count": len(p), "type": "VEC3", "min": [min(x[k] for x in p) for k in range(3)],
                         "max": [max(x[k] for x in p) for k in range(3)]})
            accs.append({"bufferView": put(b"".join(struct.pack("<3f", *x) for x in n)), "componentType": 5126,
                         "count": len(n), "type": "VEC3"})
            accs.append({"bufferView": put(b"".join(struct.pack("<2f", *x) for x in u)), "componentType": 5126,
                         "count": len(u), "type": "VEC2"})
            accs.append({"bufferView": put(struct.pack("<%dH" % len(i), *i)), "componentType": 5123,
                         "count": len(i), "type": "SCALAR"})
            mp.append({"attributes": {"POSITION": a, "NORMAL": a + 1, "TEXCOORD_0": a + 2}, "indices": a + 3,
                       "material": mat})
        meshes.append({"name": name, "primitives": mp})
    gltf = {"asset": {"version": "2.0", "generator": "bliss fixtures (bighall)"},
            "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}],
            "nodes": [{"name": name, "mesh": k} for k, (name, _) in enumerate(nodes)],
            "meshes": meshes, "materials": materials,
            "buffers": [{"byteLength": len(blob)}], "bufferViews": views, "accessors": accs}
    js = json.dumps(gltf, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    total = 12 + 8 + len(js) + 8 + len(blob)
    return (struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js
            + struct.pack("<II", len(blob), 0x004E4942) + bytes(blob))


def mat(name, rgb, rough, metal=0.0, emissive=None, strength=1.0):
    m = {"name": name, "pbrMetallicRoughness": {"baseColorFactor": [*(c ** 2.2 for c in rgb), 1.0],
                                                "metallicFactor": metal, "roughnessFactor": rough}}
    if emissive:
        m["emissiveFactor"] = [c ** 2.2 for c in emissive]
        m["extensions"] = {"KHR_materials_emissive_strength": {"emissiveStrength": strength}}
    return m


# ---- the pieces ------------------------------------------------------------------------------
def hall_shell():
    """walls (stone), floor (oak), ceiling (plaster); the south wall has five tall windows"""
    t = 0.3
    walls = [bx(-W / 2 - t, 0, -D / 2 - t, W / 2 + t, H, -D / 2),               # north
             bx(-W / 2 - t, 0, -D / 2, -W / 2, H, D / 2),                        # west
             bx(W / 2, 0, -D / 2, W / 2 + t, H, D / 2),                          # east
             bx(-W / 2 - t, 0, D / 2, W / 2 + t, WIN_Y0, D / 2 + t),             # south, under the windows
             bx(-W / 2 - t, WIN_Y1, D / 2, W / 2 + t, H, D / 2 + t)]             # …and over them
    edges = [-W / 2 - t] + [x for c in WIN_X for x in (c - WIN_W / 2, c + WIN_W / 2)] + [W / 2 + t]
    for k in range(0, len(edges), 2):                                            # the piers between them
        walls.append(bx(edges[k], WIN_Y0, D / 2, edges[k + 1], WIN_Y1, D / 2 + t))
    floor = bx(-W / 2 - t, -0.3, -D / 2 - t, W / 2 + t, 0, D / 2 + t)
    ceiling = bx(-W / 2 - t, H, -D / 2 - t, W / 2 + t, H + 0.3, D / 2 + t)
    return [("SM_HallShell", [(merge(*walls), 0), (floor, 1), (ceiling, 2)])], [
        mat("Stone", (0.62, 0.58, 0.54), 1.0), mat("Oak", (0.5, 0.36, 0.24), 0.7), mat("Plaster", (0.82, 0.78, 0.7), 0.95)]


def gallery():
    """the U-shaped deck at 3.5 m on columns, with a railing along its inner edge"""
    y1, y0 = DECK_Y, DECK_Y - DECK_T
    zi, xi = -D / 2 + 2.5, W / 2 - 2.5          # its inner edges
    deck = [bx(-W / 2, y0, -D / 2, W / 2, y1, zi), bx(-W / 2, y0, zi, -xi, y1, D / 2), bx(xi, y0, zi, W / 2, y1, D / 2)]
    cols, rail = [], []
    for x in (-xi, -xi / 2, 0, xi / 2, xi):
        cols.append(bx(x - 0.15, 0, zi - 0.15, x + 0.15, y0, zi + 0.15))
    for z in (zi + 3.75, D / 2 - 0.3):
        for x in (-xi, xi):
            cols.append(bx(x - 0.15, 0, z - 0.15, x + 0.15, y0, z + 0.15))
    for k in range(25):                                    # posts along the north run
        x = -xi + 2 * xi * k / 24
        rail.append(bx(x - 0.025, y1, zi - 0.025, x + 0.025, y1 + 1.0, zi + 0.025))
    for x in (-xi, xi):
        for k in range(1, 11):
            z = zi + (D / 2 - zi) * k / 10
            rail.append(bx(x - 0.025, y1, z - 0.025, x + 0.025, y1 + 1.0, z + 0.025))
    rail += [bx(-xi, y1 + 0.95, zi - 0.04, xi, y1 + 1.03, zi + 0.04),
             bx(-xi - 0.04, y1 + 0.95, zi, -xi + 0.04, y1 + 1.03, D / 2),
             bx(xi - 0.04, y1 + 0.95, zi, xi + 0.04, y1 + 1.03, D / 2)]
    return [("SM_Gallery", [(merge(*deck, *cols), 0), (merge(*rail), 1)])], [
        mat("Oak", (0.5, 0.36, 0.24), 0.7), mat("Brass", (0.86, 0.68, 0.38), 0.3, 1.0)]


SHELVES = [0.06, 0.52, 0.98, 1.44, 1.9]           # the tops of the five boards books stand on


def bookcase():
    """2 m wide, 2.4 m tall, 0.4 m deep; open toward -Z; origin at the base of its back"""
    w, h, d, t = 2.0, 2.4, 0.4, 0.04
    parts = [bx(-w / 2, 0, -d, -w / 2 + t, h, 0), bx(w / 2 - t, 0, -d, w / 2, h, 0),     # sides
             bx(-w / 2, 0, -t, w / 2, h, 0),                                             # back
             bx(-w / 2, h - t, -d, w / 2, h, 0)]                                         # top
    for y in SHELVES:
        parts.append(bx(-w / 2 + t, y - t, -d, w / 2 - t, y, -t))
    lod1 = merge(bx(-w / 2, 0, -d, w / 2, h, 0))
    return [("SM_Bookcase", [(merge(*parts), 0)]), ("SM_Bookcase_LOD1", [(lod1, 0)])], [
        mat("Walnut", (0.32, 0.2, 0.13), 0.6)]


# the cover atlas: the spine across most of the image, paper in its bottom strip
SPINE, PAPER = (0.0, 0.0, 1.0, 0.86), (0.0, 0.9, 1.0, 1.0)


def book(name, thick, tall, deep):
    """a book standing on its tail, spine toward -Z, origin under the middle of its spine.
    LOD0 (~70 triangles): two boards, the page block set in, a rounded spine. LOD1: a box."""
    c = 0.003                                         # board thickness
    boards = [uvmap(bx(-thick / 2, 0, -deep, -thick / 2 + c, tall, 0), SPINE),
              uvmap(bx(thick / 2 - c, 0, -deep, thick / 2, tall, 0), SPINE)]
    pages = uvmap(bx(-thick / 2 + c, 0.004, -deep + 0.004, thick / 2 - c, tall - 0.004, -0.004), PAPER)
    # the spine: half a cylinder along Y at the front
    spine_p, spine_n, spine_u, spine_i = [], [], [], []
    n = 6
    for i in range(n):
        a0, a1 = math.pi * i / n, math.pi * (i + 1) / n
        b = len(spine_p)
        for a, y in ((a0, 0), (a1, 0), (a1, tall), (a0, tall)):
            spine_p.append([-thick / 2 * math.cos(a), y, -deep - thick / 2 * 0.5 * math.sin(a)])
            spine_n.append([-math.cos(a), 0, -math.sin(a)])
        u0, u1 = SPINE[0] + (SPINE[2] - SPINE[0]) * i / n, SPINE[0] + (SPINE[2] - SPINE[0]) * (i + 1) / n
        spine_u += [[u0, SPINE[3]], [u1, SPINE[3]], [u1, SPINE[1]], [u0, SPINE[1]]]
        spine_i += [b, b + 2, b + 1, b, b + 3, b + 2]
    lod0 = merge(*boards, pages, (spine_p, spine_n, spine_u, spine_i))
    lod1 = uvmap(bx(-thick / 2, 0, -deep - thick / 4, thick / 2, tall, 0), SPINE)
    return [(name, [(lod0, 0)]), (name + "_LOD1", [(lod1, 0)])], [mat("Cover", (1, 1, 1), 0.75)]


def candle():
    """a wax stick (0.2 m) in a brass dish, and its flame — emissive-dominant: casts no shadow"""
    stick = cylinder(0, 0.02, 0, 0.02, 0.2, 8)
    dish = cylinder(0, 0, 0, 0.06, 0.02, 10)
    flame = cylinder(0, 0.235, 0, 0.008, 0.035, 6)
    return [("SM_Candle", [(stick, 0), (dish, 1), (flame, 2)])], [
        mat("Wax", (0.93, 0.88, 0.76), 0.55), mat("Brass", (0.86, 0.68, 0.38), 0.3, 1.0),
        mat("Flame", (1, 0.8, 0.5), 1.0, 0.0, (1, 0.72, 0.38), 9.0)]


def table():
    """a reading table, 1.8 × 0.8, 0.75 high; origin on the floor at its centre"""
    top = bx(-0.9, 0.71, -0.4, 0.9, 0.75, 0.4)
    legs = [bx(x - 0.04, 0, z - 0.04, x + 0.04, 0.71, z + 0.04) for x in (-0.82, 0.82) for z in (-0.32, 0.32)]
    return [("SM_ReadingTable", [(merge(top, *legs), 0)])], [mat("Walnut", (0.32, 0.2, 0.13), 0.6)]


def lamp():
    """a hanging lamp: a brass ring on a chain, the light at its centre"""
    chain = bx(-0.01, 0.0, -0.01, 0.01, 1.2, 0.01)
    ring = cylinder(0, -0.1, 0, 0.35, 0.1, 12)
    return [("SM_Lamp", [(merge(chain, ring), 0)])], [mat("Brass", (0.86, 0.68, 0.38), 0.3, 1.0)]


def cover(k):
    """variant k: a spine colour, gilt bands and a title block; the bottom strip is paper"""
    hues = [(118, 32, 30), (32, 58, 108), (38, 86, 48), (108, 78, 30), (70, 30, 80), (20, 20, 24),
            (140, 110, 70), (90, 40, 20), (30, 90, 90), (150, 60, 40), (60, 60, 70), (100, 20, 50),
            (40, 40, 100), (120, 120, 100), (70, 50, 30), (20, 60, 40)]
    im = Image.new("RGB", (128, 128), hues[k % 16])
    d = ImageDraw.Draw(im)
    gold = (220, 186, 104)
    for j in range(1 + k % 3):
        y = 10 + j * 8
        d.rectangle([0, y, 127, y + 3], fill=gold)
        d.rectangle([0, 104 - j * 8, 127, 107 - j * 8], fill=gold)
    d.rectangle([20, 42 + (k % 4) * 3, 107, 62 + (k % 4) * 3], fill=tuple(min(255, c + 70) for c in hues[k % 16]))
    d.rectangle([0, 116, 127, 127], fill=(236, 226, 200))       # PAPER (v 0.9..1)
    return im


def bmat(name, **kw):
    d = {"bmat": 1, "base_color": [1, 1, 1], "base_map": "", "normal_map": "", "normal_scale": 1.0,
         "orm_map": "", "roughness": 0.85, "metallic": 0.0, "occlusion_strength": 0.0,
         "emissive": [0, 0, 0], "emissive_strength": 1.0, "emissive_map": "", "uv_scale": [1, 1]}
    d.update(kw)
    with open(os.path.join(OUT, name + ".bmat"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(d, f, indent=2)
        f.write("\n")


def compile_piece(stem, nodes, materials):
    with tempfile.TemporaryDirectory() as td:
        src = os.path.join(td, stem + ".glb")
        with open(src, "wb") as f:
            f.write(glb(nodes, materials))
        r = subprocess.run([sys.executable, os.path.join(REPO, "tools", "mesh_compiler.py"), src,
                            os.path.join(OUT, stem + ".bmesh"), "--origin", "authored", "--length", "0",
                            "--forward=-z", "--mapsize", "256"], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stdout + r.stderr)
        for line in r.stdout.splitlines():
            if 'cast_shadows off' in line or 'level' in line:
                print('  ' + line.split(os.sep)[-1])


def patch_bmat(name, **kw):
    p = os.path.join(OUT, name + ".bmat")
    d = json.load(open(p, encoding="utf-8"))
    d.update(kw)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        json.dump(d, f, indent=2)
        f.write("\n")


def main():
    os.makedirs(OUT, exist_ok=True)
    for f in os.listdir(OUT):
        os.remove(os.path.join(OUT, f))
    pieces = {"SM_HallShell": hall_shell(), "SM_Gallery": gallery(), "SM_Bookcase": bookcase(),
              "SM_Book_Octavo": book("SM_Book_Octavo", 0.032, 0.24, 0.17),
              "SM_Book_Quarto": book("SM_Book_Quarto", 0.05, 0.28, 0.21),
              "SM_Book_Folio": book("SM_Book_Folio", 0.07, 0.36, 0.26),
              "SM_Candle": candle(), "SM_ReadingTable": table(), "SM_Lamp": lamp()}
    for stem, (nodes, mats) in pieces.items():
        print(stem)
        compile_piece(stem, nodes, mats)
    # surface detail where it reads: cobbled stone walls, planked oak floor
    nrm, rough = cobbles()
    nrm.save(os.path.join(OUT, "stone_normal.png"))
    Image.merge("RGB", (Image.new("L", rough.size, 255), rough, Image.new("L", rough.size, 0))).save(
        os.path.join(OUT, "stone_orm.png"))
    patch_bmat("SM_HallShell", normal_map="stone_normal.png", normal_scale=1.0, orm_map="stone_orm.png",
               uv_scale=[3, 3])
    planks()[1].save(os.path.join(OUT, "oak_normal.png"))        # (base, NORMAL, mr, occ, em)
    patch_bmat("SM_HallShell-1", normal_map="oak_normal.png", uv_scale=[8, 8])
    # THE COVERS: one material for every book blank, sixteen variants (MeshRenderer.variant)
    for k in range(16):
        cover(k).save(os.path.join(OUT, f"hall_cover_{k}.png"))
    bmat("hall_covers", base_maps=[f"hall_cover_{k}.png" for k in range(16)], roughness=0.75, wrap="clamp")
    n = len([f for f in os.listdir(OUT)])
    print(f"bighall fixture assets -> {OUT} ({n} files)")


if __name__ == "__main__":
    main()
