#!/usr/bin/env python3
"""GLASS FROM THE IMPORTER (2026-11-28, docs/lighting.md ▸ Glass).

A one-triangle glTF per case, compiled by tools/mesh_compiler.py:
  1. alphaMode BLEND, base-colour alpha 0.2      -> "opacity": 0.2, no shadow
  2. KHR_materials_transmission 0.9 (opaque mode) -> "opacity": 0.1
  3. an ordinary opaque material                  -> no "opacity" key (the default, 1)

  python tests/importer_opacity.py
"""
import json
import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def glb(path, material, used_ext=None):
    pos = struct.pack('<9f', 0, 0, 0, 1, 0, 0, 0, 1, 0)
    nrm = struct.pack('<9f', 0, 0, 1, 0, 0, 1, 0, 0, 1)
    uv = struct.pack('<6f', 0, 0, 1, 0, 0, 1)
    idx = struct.pack('<3H', 0, 1, 2) + b'\0\0'
    binb = pos + nrm + uv + idx
    g = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": "Pane"}],
         "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0}]}],
         "materials": [material], "buffers": [{"byteLength": len(binb)}],
         "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 36},
                         {"buffer": 0, "byteOffset": 72, "byteLength": 24}, {"buffer": 0, "byteOffset": 96, "byteLength": 6}],
         "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
                       {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
                       {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC2"},
                       {"bufferView": 3, "componentType": 5123, "count": 3, "type": "SCALAR"}]}
    if used_ext:
        g["extensionsUsed"] = used_ext
    j = json.dumps(g).encode()
    j += b' ' * ((4 - len(j) % 4) % 4)
    total = 12 + 8 + len(j) + 8 + len(binb)
    with open(path, 'wb') as f:
        f.write(struct.pack('<III', 0x46546C67, 2, total) + struct.pack('<II', len(j), 0x4E4F534A) + j +
                struct.pack('<II', len(binb), 0x004E4942) + binb)


def compile_one(tmp, name, material, used_ext=None):
    src = os.path.join(tmp, name + '.glb')
    glb(src, material, used_ext)
    out = os.path.join(tmp, 'out', name + '.bmesh')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'mesh_compiler.py'), '--length', '0', '--origin', 'authored', src, out],
                   check=True, capture_output=True)
    with open(out[:-6] + '.bmat', encoding='utf-8') as f:
        return json.load(f)


def main():
    fails = 0
    with tempfile.TemporaryDirectory() as tmp:
        a = compile_one(tmp, 'Blend', {"name": "pane", "alphaMode": "BLEND",
                                       "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 0.2], "roughnessFactor": 0.1}})
        b = compile_one(tmp, 'Transmit', {"name": "lens", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1]},
                                          "extensions": {"KHR_materials_transmission": {"transmissionFactor": 0.9}}},
                        ["KHR_materials_transmission"])
        c = compile_one(tmp, 'Opaque', {"name": "wood", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1]}})
        for ok, msg in ((a.get('opacity') == 0.2 and a.get('cast_shadows') is False, f'alpha BLEND 0.2 -> opacity {a.get("opacity")}, cast_shadows {a.get("cast_shadows")}'),
                        (b.get('opacity') == 0.1, f'transmission 0.9 -> opacity {b.get("opacity")}'),
                        ('opacity' not in c, f'an opaque material -> {"no opacity key" if "opacity" not in c else c.get("opacity")}')):
            print(('  ok — ' if ok else '  FAIL — ') + msg)
            fails += 0 if ok else 1
    print('importer_opacity: all passed' if not fails else f'importer_opacity: {fails} FAILED')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
