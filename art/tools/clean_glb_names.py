# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 Forasp
"""Usage: python art/tools/clean_glb_names.py [glb ...]   (default: every project/assets/models/**/*.glb)

Takes Blender's duplicate suffixes off node and mesh names in a glb: SOCKET_Grip.013 -> SOCKET_Grip,
SM_Plush_Calico.002 -> SM_Plush_Calico. Blender names are global to a .blend, so a kit with forty
documents exports SOCKET_Grip.001 ... .039, and game core's tools/kit_sockets.py looks sockets up
by their exact name. A name is only cleaned when the clean name is free in that file. Idempotent;
mm_common.export_glb() runs it on every glb it writes."""
import glob
import json
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.join(HERE, '..', '..', 'project', 'assets', 'models')
SUFFIX = re.compile(r'\.\d{3}$')


def process(path):
    data = open(path, 'rb').read()
    jlen = struct.unpack('<I', data[12:16])[0]
    gltf = json.loads(data[20:20 + jlen])
    rest = data[20 + jlen:]
    changed = []
    for key in ('nodes', 'meshes'):
        items = gltf.get(key, [])
        taken = {x.get('name', '') for x in items}
        for x in items:
            n = x.get('name', '')
            if SUFFIX.search(n):
                clean = SUFFIX.sub('', n)
                if clean not in taken:
                    taken.discard(n)
                    taken.add(clean)
                    x['name'] = clean
                    changed.append(n)
    if not changed:
        return []
    js = json.dumps(gltf, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    out = struct.pack('<III', 0x46546C67, 2, 12 + 8 + len(js) + len(rest)) + struct.pack('<II', len(js), 0x4E4F534A) + js + rest
    open(path, 'wb').write(out)
    return changed


if __name__ == '__main__':
    paths = sys.argv[1:] or sorted(glob.glob(os.path.join(MODELS, '*.glb')) + glob.glob(os.path.join(MODELS, 'tiled', '*.glb')))
    n = 0
    for p in paths:
        if process(p):
            n += 1
    print(n, 'glbs cleaned')
