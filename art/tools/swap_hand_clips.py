# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Put a rebuilt rig's clips and sockets into the hands the game ships, leaving their mesh, skin and textures as they are.

art/trials/fp_arms/fp_rig.py builds the skeleton, the sockets and every clip; the shipped SK_KeeperHands.glb has another mesh on the same
skeleton. This takes the animations and the SOCKET_ nodes of the first and everything else of the second.

    python art/tools/swap_hand_clips.py <rig.glb> <hands.glb> <out.glb>

It stops if the two skeletons differ: a joint missing, or one whose rest place is off by more than 0.01 mm or 0.01 degree.
"""
import json
import struct
import sys


def load(path):
    b = open(path, 'rb').read()
    n = struct.unpack('<I', b[12:16])[0]
    return json.loads(b[20:20 + n]), b[28 + n:]


def rest(n):
    return n.get('translation', [0, 0, 0]), n.get('rotation', [0, 0, 0, 1])


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def main(rig_path, hands_path, out_path):
    rg, rb = load(rig_path)
    hg, hb = load(hands_path)
    rn = {n.get('name'): i for i, n in enumerate(rg['nodes'])}
    hn = {n.get('name'): i for i, n in enumerate(hg['nodes'])}
    joints = [hg['nodes'][j]['name'] for j in hg['skins'][0]['joints']]
    for j in joints:
        if j not in rn:
            raise SystemExit(f'the rig has no joint {j}')
        (ta, qa), (tb, qb) = rest(rg['nodes'][rn[j]]), rest(hg['nodes'][hn[j]])
        if max(abs(a - b) for a, b in zip(ta, tb)) > 1e-5 or 1 - abs(dot(qa, qb)) / (dot(qa, qa) * dot(qb, qb)) ** 0.5 > 4e-9:
            raise SystemExit(f'{j} rests elsewhere in the rig: {ta} {qa}, not {tb} {qb}')
    rpar = {c: i for i, n in enumerate(rg['nodes']) for c in n.get('children', [])}
    # the sockets: placed as the rig has them; a new one is added to the same joint
    added = []
    for name, i in rn.items():
        if not (name or '').startswith('SOCKET_'):
            continue
        s = {k: v for k, v in rg['nodes'][i].items() if k in ('name', 'translation', 'rotation', 'scale', 'extras')}
        if name in hn:
            hg['nodes'][hn[name]] = {**{k: v for k, v in hg['nodes'][hn[name]].items() if k == 'children'}, **s}
        else:
            hg['nodes'].append(s)
            hn[name] = len(hg['nodes']) - 1
            hg['nodes'][hn[rg['nodes'][rpar[i]]['name']]].setdefault('children', []).append(hn[name])
            added.append(name)
    # the file again: the hands' own accessors that aren't an animation's, then the rig's animations
    old_anim = {s[k] for a in hg['animations'] for s in a['samplers'] for k in ('input', 'output')}
    views, accs, blob = [], [], bytearray()

    def take(g, b, i, memo):
        if i in memo:
            return memo[i]
        a = dict(g['accessors'][i])
        memo[i] = len(accs)
        accs.append(a)
        a['bufferView'] = view(g, b, a['bufferView'])
        return memo[i]

    seen = {}

    def view(g, b, i):
        if (id(g), i) in seen:
            return seen[(id(g), i)]
        v = dict(g['bufferViews'][i])
        blob.extend(b'\0' * (-len(blob) % 4))
        o = v.get('byteOffset', 0)
        data = b[o:o + v['byteLength']]
        v['byteOffset'], v['buffer'] = len(blob), 0
        blob.extend(data)
        views.append(v)
        seen[(id(g), i)] = len(views) - 1
        return len(views) - 1

    mine, theirs = {}, {}
    for m in hg['meshes']:
        for p in m['primitives']:
            p['attributes'] = {k: take(hg, hb, i, mine) for k, i in p['attributes'].items()}
            if 'indices' in p:
                p['indices'] = take(hg, hb, p['indices'], mine)
    for s in hg['skins']:
        s['inverseBindMatrices'] = take(hg, hb, s['inverseBindMatrices'], mine)
    for im in hg.get('images', []):
        im['bufferView'] = view(hg, hb, im['bufferView'])
    assert not (set(mine) & old_anim)
    was = {a['name'] for a in hg['animations']}
    hg['animations'] = []
    for a in sorted(rg['animations'], key=lambda a: a['name']):
        ch = [c for c in a['channels'] if rg['nodes'][c['target']['node']].get('name') in hn]
        keep = sorted({c['sampler'] for c in ch})
        hg['animations'].append({
            'name': a['name'],
            'samplers': [{**a['samplers'][k], 'input': take(rg, rb, a['samplers'][k]['input'], theirs),
                          'output': take(rg, rb, a['samplers'][k]['output'], theirs)} for k in keep],
            'channels': [{'sampler': keep.index(c['sampler']),
                          'target': {'node': hn[rg['nodes'][c['target']['node']]['name']], 'path': c['target']['path']}} for c in ch]})
    now = {a['name'] for a in hg['animations']}
    if was - now:
        raise SystemExit(f'clips the game has that the rig lacks: {sorted(was - now)}')
    blob.extend(b'\0' * (-len(blob) % 4))
    hg['accessors'], hg['bufferViews'], hg['buffers'] = accs, views, [{'byteLength': len(blob)}]
    js = json.dumps(hg, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    with open(out_path, 'wb') as f:
        f.write(struct.pack('<4sII', b'glTF', 2, 28 + len(js) + len(blob)) + struct.pack('<I4s', len(js), b'JSON') + js +
                struct.pack('<I4s', len(blob), b'BIN\0') + bytes(blob))
    print(f'{len(now)} clips ({", ".join(sorted(now - was)) or "none new"}), sockets added: {", ".join(added) or "none"}, {28 + len(js) + len(blob)} bytes')


if __name__ == '__main__':
    main(*sys.argv[1:4])
