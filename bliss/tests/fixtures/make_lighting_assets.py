#!/usr/bin/env python3
"""The ADVANCED lighting model's fixture assets, generated (2026-11-25).

    python tests/fixtures/make_lighting_assets.py

Writes into tests/fixtures/projects/candlelit/assets/:
  crate.bmesh, pillar.bmesh   copied from the sample fixture (neutral boxes)
  lit_crate.glb -> lit_crate.bmesh + lit_crate.bmat + lit_crate_{normal,orm,emissive}.png
                  a box whose glTF material carries EVERY map the importer reads (base
                  colour, normal, metallic-roughness, occlusion, emissive), compiled by
                  tools/mesh_compiler.py exactly as /api/import_mesh compiles a drop —
                  so the import path is exercised, not hand-written around
  stone.bmat + stone_{normal,orm}.png       a cobbled floor (normal map + roughness)
  brass.bmat                                 a metal, no maps (factors only)
  rune.bmat + rune_emissive.png              a glowing sigil (emissive map, strength 6)
  flame.bmat, wax.bmat                       a candle's flame (emissive, no map) and its stick
  covers.bmat + cover_0..3.png              VARIANTS: four base maps, one per MeshRenderer.variant

and tests/fixtures/assets/kit_piece.glb: a kit-style export (origin at the base, a scaled
parent node, two materials, plus COL_ / _LOD1 / SOCKET_ nodes the importer must skip).
  probe.bmat + probe_normal.png              ONE raised dome: the normal map's orientation
                                             test (lit from +Y, its top half is the bright one)

Deterministic (no randomness that is not seeded): the same bytes every run. Small on
purpose (256 px): a fixture is for proving the pipeline, not for looking at.
"""
import io
import json
import math
import os
import random
import shutil
import struct
import subprocess
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(HERE, "projects", "candlelit", "assets")
SAMPLE = os.path.join(HERE, "projects", "sample", "assets")
sys.path.insert(0, HERE)
from make_assets import box_glb   # noqa: E402  (the same box the sample fixture uses)

N = 256


def png(im):
    b = io.BytesIO()
    im.save(b, "PNG")
    return b.getvalue()


def normal_from_height(h, strength):
    """A tangent-space normal map from a height field (list of rows, 0..1). glTF's
    convention: +X right, +Y UP the image (green rises toward the top row), +Z out."""
    im = Image.new("RGB", (N, N))
    px = im.load()
    for y in range(N):
        for x in range(N):
            dx = (h[y][(x + 1) % N] - h[y][(x - 1) % N]) * 0.5 * strength
            dy = (h[(y + 1) % N][x] - h[(y - 1) % N][x]) * 0.5 * strength   # rows run DOWN
            nx, ny, nz = -dx, dy, 1.0
            l = math.sqrt(nx * nx + ny * ny + nz * nz)
            px[x, y] = tuple(int(round((c / l * 0.5 + 0.5) * 255)) for c in (nx, ny, nz))
    return im


def cobbles():
    rnd = random.Random(7)
    cells = [(rnd.random() * N, rnd.random() * N) for _ in range(28)]
    h = [[0.0] * N for _ in range(N)]
    rough = Image.new("L", (N, N))
    rp = rough.load()
    for y in range(N):
        for x in range(N):
            d = sorted(min((x - cx) % N, (cx - x) % N) ** 2 + min((y - cy) % N, (cy - y) % N) ** 2
                       for cx, cy in cells)
            edge = math.sqrt(d[1]) - math.sqrt(d[0])           # distance to the seam
            h[y][x] = min(1.0, edge / 9.0)
            rp[x, y] = 200 + int(40 * (1 - h[y][x]))            # seams rougher
    return normal_from_height(h, 18.0), rough


def dome():
    h = [[0.0] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            r = math.hypot(x - N / 2, y - N / 2) / (N * 0.4)
            h[y][x] = math.sqrt(max(0.0, 1 - r * r))
    return normal_from_height(h, 60.0)


def planks():
    """lit_crate: planks (base), grooves between them (normal), iron bands (metal),
    grime in the grooves (occlusion), a glowing seam (emissive)."""
    base = Image.new("RGB", (N, N))
    bp = base.load()
    h = [[0.0] * N for _ in range(N)]
    mr = Image.new("RGB", (N, N))
    mp = mr.load()
    occ = Image.new("RGB", (N, N))
    op = occ.load()
    em = Image.new("RGB", (N, N))
    ep = em.load()
    for y in range(N):
        for x in range(N):
            plank = (y // 64) % 2
            groove = min(y % 64, 64 - y % 64) < 3
            band = 26 < x < 44 or N - 44 < x < N - 26
            grain = 0.5 + 0.5 * math.sin(x * 0.21 + math.sin(y * 0.07) * 3)
            wood = (int(120 + 30 * grain + 15 * plank), int(80 + 20 * grain), int(45 + 10 * grain))
            bp[x, y] = (70, 72, 78) if band else wood
            h[y][x] = 0.0 if groove else (0.6 if band else 0.5)
            # glTF metallicRoughness: G roughness, B metal
            mp[x, y] = (0, 90 if band else 210, 255 if band else 0)
            op[x, y] = (110 if groove else 255,) * 3
            ep[x, y] = (40, 230, 200) if (groove and 100 < x < 156) else (0, 0, 0)
    return base, normal_from_height(h, 30.0), mr, occ, em


def lit_crate_glb():
    base, nrm, mr, occ, em = planks()
    glb = bytearray(box_glb(1, 1, 1, png(base)))
    # graft four more images + textures onto the sample box's material
    magic, ver, total = struct.unpack_from("<III", glb, 0)
    jlen = struct.unpack_from("<I", glb, 12)[0]
    gltf = json.loads(bytes(glb[20:20 + jlen]))
    blen = struct.unpack_from("<I", glb, 20 + jlen)[0]
    blob = bytearray(glb[28 + jlen: 28 + jlen + blen])
    for im in (nrm, mr, occ, em):
        data = png(im)
        off = len(blob)
        blob += data + b"\0" * (-len(data) % 4)
        gltf["bufferViews"].append({"buffer": 0, "byteOffset": off, "byteLength": len(data)})
        gltf["images"].append({"bufferView": len(gltf["bufferViews"]) - 1, "mimeType": "image/png"})
        gltf["textures"].append({"source": len(gltf["images"]) - 1})
    gltf["buffers"][0]["byteLength"] = len(blob)
    gltf["materials"][0] = {
        "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicRoughnessTexture": {"index": 2},
                                 "metallicFactor": 1.0, "roughnessFactor": 1.0},
        "normalTexture": {"index": 1, "scale": 1.0},
        "occlusionTexture": {"index": 3, "strength": 1.0},
        "emissiveTexture": {"index": 4}, "emissiveFactor": [1.0, 1.0, 1.0],
        "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 4.0}},
    }
    gltf["extensionsUsed"] = ["KHR_materials_emissive_strength"]
    js = json.dumps(gltf, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    total = 12 + 8 + len(js) + 8 + len(blob)
    return (struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js
            + struct.pack("<II", len(blob), 0x004E4942) + bytes(blob))


def box(cx, cy, cz, hx, hy, hz):
    """pos, nrm, uv, idx of a box (per-face normals, 0..1 UVs per face)."""
    faces = [((1, 0, 0), (0, 0, -1), (0, 1, 0)), ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
             ((0, 1, 0), (1, 0, 0), (0, 0, -1)), ((0, -1, 0), (1, 0, 0), (0, 0, 1)),
             ((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (-1, 0, 0), (0, 1, 0))]
    pos, nrm, uv, idx = [], [], [], []
    h, c = (hx, hy, hz), (cx, cy, cz)
    for n, u, v in faces:
        b = len(pos)
        for su, sv in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            pos.append([c[k] + (n[k] + u[k] * su + v[k] * sv) * h[k] for k in range(3)])
            nrm.append(list(n)); uv.append([(su + 1) / 2, 1 - (sv + 1) / 2])
        idx += [b, b + 1, b + 2, b, b + 2, b + 3]
    return pos, nrm, uv, idx


def kit_glb():
    """A KIT PIECE the way the art pipeline exports one (docs/art-pipeline.md in the game):
    the origin at the BASE, a parent node with a transform, two materials on one mesh (a
    painted body and brass feet), plus the nodes the importer must NOT draw — a COL_ proxy,
    an _LOD1 and a SOCKET_ empty. The body's texture uses a CLAMP sampler."""
    blob = bytearray()
    views, accs = [], []

    def put(data, target=None):
        off = len(blob); blob.extend(data); blob.extend(b"\0" * (-len(data) % 4))
        views.append({"buffer": 0, "byteOffset": off, "byteLength": len(data)})
        return len(views) - 1

    def prim(p, n, u, i, mat):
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
        d = {"attributes": {"POSITION": a, "NORMAL": a + 1, "TEXCOORD_0": a + 2}, "indices": a + 3}
        if mat is not None:
            d["material"] = mat
        return d

    body = box(0, 0.5, 0, 0.4, 0.4, 0.3)          # authored ABOVE its origin: y 0.1 .. 0.9
    feet = box(0, 0.05, 0, 0.45, 0.05, 0.35)      # y 0 .. 0.1
    lod = box(0, 0.5, 0, 0.45, 0.5, 0.35)
    col = box(0, 0.5, 0, 0.45, 0.5, 0.35)
    tex = Image.new("RGB", (64, 64), (150, 60, 50))
    ImageDraw.Draw(tex).rectangle([8, 8, 55, 55], outline=(230, 200, 120), width=4)
    img_view = put(png(tex))
    flame = box(0, 2.05, 0, 0.05, 0.1, 0.05)      # a flame over the top: emissive-dominant
    glass = box(0, 1.2, 0.33, 0.2, 0.2, 0.02)     # a pane on the front: alpha BLEND
    meshes = [{"name": "SM_Kit", "primitives": [prim(*body, 0), prim(*feet, 1), prim(*flame, 2), prim(*glass, 3)]},
              {"name": "SM_Kit_LOD1", "primitives": [prim(*lod, 0)]},
              {"name": "COL_Kit", "primitives": [prim(col[0], col[1], col[2], col[3], None)]}]
    gltf = {
        "asset": {"version": "2.0", "generator": "bliss fixtures"},
        "scene": 0, "scenes": [{"nodes": [0, 3, 4, 5]}],
        "nodes": [{"name": "Kit", "translation": [0, 0.0, 0], "children": [1]},
                  {"name": "Kit_Scale", "scale": [2, 2, 2], "children": [2]},
                  {"name": "SM_Kit", "mesh": 0},
                  {"name": "SM_Kit_LOD1", "mesh": 1},
                  {"name": "COL_Kit", "mesh": 2, "extras": {"collider": "box"}},
                  {"name": "SOCKET_Top", "translation": [0, 2, 0], "extras": {"mount": "anything"}}],
        "meshes": meshes,
        "materials": [{"name": "Painted", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                                                   "metallicFactor": 0.0, "roughnessFactor": 0.8}},
                      {"name": "Brass", "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.55, 0.2, 1],
                                                                 "metallicFactor": 1.0, "roughnessFactor": 0.3}},
                      {"name": "Flame", "emissiveFactor": [1, 0.5, 0.1],
                       "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 8}},
                       "pbrMetallicRoughness": {"baseColorFactor": [1, 0.6, 0.2, 1], "metallicFactor": 0}},
                      {"name": "Pane", "alphaMode": "BLEND",
                       "pbrMetallicRoughness": {"baseColorFactor": [0.6, 0.7, 0.7, 0.3], "metallicFactor": 0, "roughnessFactor": 0.05}}],
        "samplers": [{"wrapS": 33071, "wrapT": 33071}],
        "textures": [{"source": 0, "sampler": 0}],
        "images": [{"bufferView": img_view, "mimeType": "image/png"}],
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": views, "accessors": accs,
    }
    js = json.dumps(gltf, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    total = 12 + 8 + len(js) + 8 + len(blob)
    return (struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js
            + struct.pack("<II", len(blob), 0x004E4942) + bytes(blob))


def cover(k):
    """Variant k of a book cover: a colour and a mark, so each variant reads apart."""
    cols = [(120, 30, 30), (30, 60, 110), (40, 90, 50), (110, 80, 30)]
    im = Image.new("RGB", (128, 128), cols[k % 4])
    d = ImageDraw.Draw(im)
    d.rectangle([10, 10, 117, 117], outline=(220, 190, 110), width=5)
    for j in range(k + 1):
        d.ellipse([24 + j * 22, 52, 40 + j * 22, 68], fill=(230, 200, 120))
    return im


def cover_orm(k):
    """R occlusion 1, G roughness, B metal: cover 1's frame is gilt (metal, smooth)."""
    im = Image.new("RGB", (128, 128), (255, 190, 0))
    if k == 1:
        ImageDraw.Draw(im).rectangle([10, 10, 117, 117], outline=(255, 60, 255), width=5)
    return im


def cover_glow(k):
    """The emissive layer: a band across covers 2 and 3, dark elsewhere."""
    im = Image.new("RGB", (128, 128), (0, 0, 0))
    if k >= 2:
        ImageDraw.Draw(im).rectangle([0, 88, 127, 100], fill=(255, 255, 255))
    return im


def bmat(name, **kw):
    d = {"bmat": 1, "base_color": [1, 1, 1], "base_map": "", "normal_map": "", "normal_scale": 1.0,
         "orm_map": "", "roughness": 0.85, "metallic": 0.0, "occlusion_strength": 0.0,
         "emissive": [0, 0, 0], "emissive_strength": 1.0, "emissive_map": "", "uv_scale": [1, 1]}
    d.update(kw)
    with open(os.path.join(OUT, name + ".bmat"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(d, f, indent=2)
        f.write("\n")


def main():
    os.makedirs(OUT, exist_ok=True)
    for m in ("crate.bmesh", "pillar.bmesh"):
        shutil.copyfile(os.path.join(SAMPLE, m), os.path.join(OUT, m))
    src = os.path.join(HERE, "assets", "lit_crate.glb")
    with open(src, "wb") as f:
        f.write(lit_crate_glb())
    subprocess.check_call([sys.executable, os.path.join(REPO, "tools", "mesh_compiler.py"), src,
                           os.path.join(OUT, "lit_crate.bmesh"), "--length", "2", "--mapsize", "256"])
    nrm, rough = cobbles()
    nrm.save(os.path.join(OUT, "stone_normal.png"))
    Image.merge("RGB", (Image.new("L", (N, N), 255), rough, Image.new("L", (N, N), 0))).save(
        os.path.join(OUT, "stone_orm.png"))
    bmat("stone", base_color=[0.62, 0.58, 0.54], normal_map="stone_normal.png", normal_scale=1.2,
         orm_map="stone_orm.png", roughness=1.0, uv_scale=[6, 6])
    bmat("brass", base_color=[0.86, 0.68, 0.38], roughness=0.32, metallic=1.0)
    rune = Image.new("RGB", (N, N), (0, 0, 0))
    d = ImageDraw.Draw(rune)
    d.ellipse([48, 48, 208, 208], outline=(255, 170, 60), width=10)
    d.line([128, 60, 128, 196], fill=(255, 170, 60), width=10)
    d.line([70, 160, 186, 96], fill=(255, 170, 60), width=10)
    rune.save(os.path.join(OUT, "rune_emissive.png"))
    bmat("rune", base_color=[0.25, 0.22, 0.2], emissive=[1, 0.75, 0.4], emissive_strength=6.0,
         emissive_map="rune_emissive.png", roughness=0.7)
    bmat("flame", base_color=[1, 0.8, 0.5], emissive=[1, 0.72, 0.38], emissive_strength=9.0, roughness=1.0)
    bmat("wax", base_color=[0.93, 0.88, 0.76], roughness=0.55)
    dome().save(os.path.join(OUT, "probe_normal.png"))
    bmat("probe", base_color=[0.8, 0.8, 0.8], normal_map="probe_normal.png", roughness=0.9)
    # VARIANTS: one material, four covers; MeshRenderer.variant picks one per object
    for k in range(4):
        cover(k).save(os.path.join(OUT, f"cover_{k}.png"))
    # per variant: a gilt frame on cover 1 (its ORM's metal channel), glowing bands on covers 2
    # and 3 (their emissive layers), coloured per variant by emissive_variants
    for k in range(4):
        cover_orm(k).save(os.path.join(OUT, f"cover_{k}_orm.png"))
        cover_glow(k).save(os.path.join(OUT, f"cover_{k}_emissive.png"))
    bmat("covers", base_maps=[f"cover_{k}.png" for k in range(4)], roughness=0.7, wrap="clamp",
         orm_maps=[f"cover_{k}_orm.png" for k in range(4)], metallic=1.0,
         emissive_maps=[f"cover_{k}_emissive.png" for k in range(4)],
         emissive_variants=[[0, 0, 0, 0], [0, 0, 0, 0], [1, 0.72, 0.3, 6], [0.45, 0.7, 1, 6]])
    # the kit piece's source (imported by e2e_lighting through /api/import_mesh, not here)
    with open(os.path.join(HERE, "assets", "kit_piece.glb"), "wb") as f:
        f.write(kit_glb())
    print("candlelit fixture assets ->", OUT)


if __name__ == "__main__":
    main()
