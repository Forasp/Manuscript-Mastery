#!/usr/bin/env python3
"""The e2e fixture's assets, generated — so the engine carries no game's art.

    python tests/fixtures/make_assets.py

Writes into tests/fixtures/assets/:
  crate.glb, pillar.glb   two textured glTF models (a box, a tall box) for import tests
                          and, compiled by tools/mesh_compiler.py, the fixture project's
                          meshes (tests/fixtures/projects/sample/assets/*.bmesh)
  tone.wav                a one-second 440 Hz loop for the audio suites
  marker.png              a 64 px white disc, a tintable sprite
  tile.png                a solid teal square, a full-colour sprite
Deterministic: the same bytes every run.
"""
import io
import json
import math
import os
import struct
import subprocess
import sys
import wave

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "assets")
PROJ = os.path.join(HERE, "projects", "sample", "assets")
REPO = os.path.dirname(os.path.dirname(HERE))


def texture(c1, c2):
    im = Image.new("RGB", (64, 64), c1)
    d = ImageDraw.Draw(im)
    for i in range(0, 64, 16):
        d.rectangle([i, 0, i + 7, 63], fill=c2)
    d.rectangle([0, 0, 63, 63], outline=(30, 30, 30), width=3)
    b = io.BytesIO()
    im.save(b, "PNG")
    return b.getvalue()


def box_glb(hx, hy, hz, png):
    """A box with per-face normals and UVs; +Z is its front (glTF convention)."""
    faces = [((1, 0, 0), (0, 0, -1), (0, 1, 0)), ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
             ((0, 1, 0), (1, 0, 0), (0, 0, -1)), ((0, -1, 0), (1, 0, 0), (0, 0, 1)),
             ((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (-1, 0, 0), (0, 1, 0))]
    pos, nrm, uv, idx = [], [], [], []
    h = (hx, hy, hz)
    for n, u, v in faces:
        base = len(pos)
        for su, sv in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            p = [(n[k] + u[k] * su + v[k] * sv) * h[k] for k in range(3)]
            pos.append(p); nrm.append(list(n)); uv.append([(su + 1) / 2, 1 - (sv + 1) / 2])
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    blob = b"".join(struct.pack("<3f", *p) for p in pos)
    o_nrm = len(blob); blob += b"".join(struct.pack("<3f", *p) for p in nrm)
    o_uv = len(blob); blob += b"".join(struct.pack("<2f", *p) for p in uv)
    o_idx = len(blob); blob += struct.pack("<%dH" % len(idx), *idx)
    blob += b"\0" * (-len(blob) % 4)
    o_img = len(blob); blob += png
    blob += b"\0" * (-len(blob) % 4)
    nv = len(pos)
    gltf = {
        "asset": {"version": "2.0", "generator": "bliss fixtures"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                                    "indices": 3, "material": 0}]}],
        "materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}],
        "textures": [{"source": 0}],
        "images": [{"bufferView": 4, "mimeType": "image/png"}],
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": nv * 12},
            {"buffer": 0, "byteOffset": o_nrm, "byteLength": nv * 12},
            {"buffer": 0, "byteOffset": o_uv, "byteLength": nv * 8},
            {"buffer": 0, "byteOffset": o_idx, "byteLength": len(idx) * 2},
            {"buffer": 0, "byteOffset": o_img, "byteLength": len(png)},
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": nv, "type": "VEC3",
             "min": [-hx, -hy, -hz], "max": [hx, hy, hz]},
            {"bufferView": 1, "componentType": 5126, "count": nv, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": nv, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": len(idx), "type": "SCALAR"},
        ],
    }
    js = json.dumps(gltf, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    total = 12 + 8 + len(js) + 8 + len(blob)
    return (struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js
            + struct.pack("<II", len(blob), 0x004E4942) + blob)


def tone_wav(path):
    rate, n = 22050, 22050
    with wave.open(path, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate)
        w.writeframes(b"".join(struct.pack("<h", int(6000 * math.sin(2 * math.pi * 440 * i / rate)))
                               for i in range(n)))


def main():
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(PROJ, exist_ok=True)
    for name, dims, cols in (("crate", (1, 1, 1), ((176, 132, 76), (140, 100, 52))),
                             ("pillar", (0.5, 2, 0.5), ((190, 190, 200), (150, 150, 165)))):
        glb = os.path.join(OUT, name + ".glb")
        with open(glb, "wb") as f:
            f.write(box_glb(*dims, texture(*cols)))
        subprocess.check_call([sys.executable, os.path.join(REPO, "tools", "mesh_compiler.py"),
                               glb, os.path.join(PROJ, name + ".bmesh"), "--length", "2"])
    tone_wav(os.path.join(OUT, "tone.wav"))
    os.makedirs(os.path.join(PROJ, "audio"), exist_ok=True)
    tone_wav(os.path.join(PROJ, "audio", "tone.wav"))
    im = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
    ImageDraw.Draw(im).ellipse([4, 4, 59, 59], fill=(255, 255, 255, 255))
    im.save(os.path.join(OUT, "marker.png"))
    os.makedirs(os.path.join(PROJ, "sprites"), exist_ok=True)
    im.save(os.path.join(PROJ, "sprites", "marker.png"))
    # a solid full-colour tile: drawn in its own colour, so a test can sample the glass
    tile = Image.new("RGBA", (64, 64), (40, 160, 140, 255))
    tile.save(os.path.join(OUT, "tile.png"))
    tile.save(os.path.join(PROJ, "sprites", "tile.png"))
    print("fixture assets written:", sorted(os.listdir(OUT)), "->", PROJ)


if __name__ == "__main__":
    main()
