#!/usr/bin/env python3
"""Is every committed .bmesh what its source glb compiles to today? (the lead, round 43: the game drew the 12-03 hands for
four days after the first-person arms swap, and SM_Orrery-1 lacked its house-dial forks since 460ca95a -- in both the glb
was updated and the mesh never recompiled).

Each kit piece (tools/import_kit.py sources(), the parts tools/kit_parts.json lists) is compiled again exactly as the dev
server's /api/import_mesh does it (bliss/tools/mesh_compiler.py, length 0, forward +z, origin authored, texsize 512)
into a scratch folder, and every part's .bmesh, its _LOD<n>.bmesh and the piece's .colliders.json are compared with the
committed files byte for byte. A mismatch is named, with what differs: GEOMETRY (vertices, indices or the skin: joints,
clips, sockets) or TEXTURE (only the embedded base picture). Parts the compile no longer makes but are still committed
or listed are named too (ORPHAN), and parts it makes that nothing committed holds (MISSING).

The texture maps beside a part (<part>_base.jpg ... renamed KIT_*) are not compared here: tools/import_kit.py shares them.

A piece that passed is remembered (build/bmesh-fresh-cache.json, by the sha1 of the glb, the compiler, tools/case_backs.py and the committed
files), so a run after it costs only the pieces that changed.

  python tools/check_bmesh_fresh.py [--only SM_A,SM_B] [--jobs 2] [--no-cache] [--json out.json]
exit 0 = every mesh fresh; 1 = stale meshes (listed); 2 = a compile failed
"""
import argparse
import concurrent.futures as cf
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import case_backs        # noqa: E402
import import_kit as K   # noqa: E402

COMPILER = os.path.join(ROOT, 'bliss', 'tools', 'mesh_compiler.py')
CACHE = os.path.join(ROOT, 'build', 'bmesh-fresh-cache.json')
ARGS = ['--length', '0.0', '--forward=+z', '--origin=authored', '--texsize', '512']   # as serve.py _import_mesh for import_kit
LOD = re.compile(r'_LOD\d+$')
BELOW_NORMAL = 0x00004000 if os.name == 'nt' else 0   # a gate may be running: the compiles yield to it


def sha1(p):
    h = hashlib.sha1()
    with open(p, 'rb') as f:
        for c in iter(lambda: f.read(1 << 20), b''):
            h.update(c)
    return h.hexdigest()


def split_bmesh(d):
    """(geometry bytes, texture bytes) of a .bmesh: header, vertices, indices and the skin trailer vs the embedded JPEG."""
    if len(d) < 20 or d[:4] != b'BMSH':
        return d, b''
    _, ver, nv, ni, nt = struct.unpack('<4sIIII', d[:20])
    o = 20 + nv * 32 + ni * 2 + (2 if ni % 2 else 0)
    return d[:o] + d[o + nt:], d[o:o + nt]


def describe(a, b):
    ga, ta = split_bmesh(a)
    gb, tb = split_bmesh(b)
    if ga != gb:
        ha = struct.unpack('<4sIIII', a[:20]) if a[:4] == b'BMSH' else None
        hb = struct.unpack('<4sIIII', b[:20]) if b[:4] == b'BMSH' else None
        if ha and hb:
            return (f'GEOMETRY (committed {ha[2]} verts / {ha[3] // 3} tris{" skinned" if ha[1] == 2 else ""}, '
                    f'the glb gives {hb[2]} / {hb[3] // 3}{" skinned" if hb[1] == 2 else ""})')
        return 'GEOMETRY'
    return 'TEXTURE (the embedded base picture only)' if ta != tb else 'BYTES'


def check_piece(name, glb, listed, compiler_sha):
    out = {'piece': name, 'stale': [], 'error': None}
    with tempfile.TemporaryDirectory(prefix='bmesh-fresh-') as td:
        src = os.path.join(td, 'model.glb')
        shutil.copyfile(glb, src)
        r = subprocess.run([sys.executable, COMPILER, src, os.path.join(td, name + '.bmesh')] + ARGS,
                           cwd=os.path.join(ROOT, 'bliss'), capture_output=True, text=True, timeout=600,
                           creationflags=BELOW_NORMAL)
        if r.returncode != 0:
            out['error'] = (r.stderr or r.stdout).strip()[-600:]
            return out
        case_backs.close_case(td, name)        # (as import_kit does to what the importer wrote)
        made = {f[:-6] for f in os.listdir(td) if f.endswith('.bmesh')}
        parts = {p for p in made if not LOD.search(p)}
        for p in sorted(made):
            cp = os.path.join(K.ASSETS, p + '.bmesh')
            if not os.path.exists(cp):
                out['stale'].append((p, 'MISSING (the glb makes this part; nothing is committed)'))
                continue
            a = open(cp, 'rb').read()
            b = open(os.path.join(td, p + '.bmesh'), 'rb').read()
            if a != b:
                out['stale'].append((p, describe(a, b)))
        for p in sorted(set(listed) - parts):
            out['stale'].append((p, 'ORPHAN (tools/kit_parts.json lists it; the glb no longer makes it)'))
        pat = re.compile(re.escape(name) + r'(-\d+)?(_LOD\d+)?$')
        for f in sorted(os.listdir(K.ASSETS)):
            if f.endswith('.bmesh') and pat.match(f[:-6]) and f[:-6] not in made and f[:-6] not in listed:
                out['stale'].append((f[:-6], 'ORPHAN (committed; the glb no longer makes it)'))
        cc, mc = os.path.join(K.ASSETS, name + '.colliders.json'), os.path.join(td, name + '.colliders.json')
        if os.path.exists(cc) != os.path.exists(mc) or (os.path.exists(mc) and open(cc, 'rb').read() != open(mc, 'rb').read()):
            out['stale'].append((name + '.colliders.json', 'COLLIDERS (the COL_ proxies differ from the glb\'s)'))
        files = sorted(made) + [p for p in listed if p not in made]
        out['key'] = hashlib.sha1('|'.join([sha1(glb), compiler_sha] + [
            sha1(os.path.join(K.ASSETS, p + '.bmesh')) if os.path.exists(os.path.join(K.ASSETS, p + '.bmesh')) else '-'
            for p in files] + [sha1(cc) if os.path.exists(cc) else '-']).encode()).hexdigest()
    return out


def cache_key(name, glb, listed, compiler_sha):
    """The key a passing piece was stored under, computed without compiling: the parts it made then are the listed ones."""
    cc = os.path.join(K.ASSETS, name + '.colliders.json')
    pat = re.compile(re.escape(name) + r'(-\d+)?(_LOD\d+)?$')
    made = sorted({f[:-6] for f in os.listdir(K.ASSETS) if f.endswith('.bmesh') and pat.match(f[:-6])} | set(listed))
    return hashlib.sha1('|'.join([sha1(glb), compiler_sha] + [
        sha1(os.path.join(K.ASSETS, p + '.bmesh')) if os.path.exists(os.path.join(K.ASSETS, p + '.bmesh')) else '-'
        for p in made] + [sha1(cc) if os.path.exists(cc) else '-']).encode()).hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--only', default='')
    ap.add_argument('--jobs', type=int, default=2)
    ap.add_argument('--no-cache', action='store_true')
    ap.add_argument('--json', default='')
    a = ap.parse_args()
    kit = json.load(open(K.OUT, encoding='utf-8'))
    kit.pop('_doc', None)
    src = K.sources()
    names = [n for n in a.only.split(',') if n] or sorted(src)
    compiler_sha = sha1(COMPILER) + sha1(case_backs.__file__)     # (the bookcases' rule is part of the compile)
    cache = {}
    if not a.no_cache and os.path.exists(CACHE):
        try:
            cache = json.load(open(CACHE, encoding='utf-8'))
        except ValueError:
            cache = {}
    todo, skipped = [], 0
    for n in names:
        if n not in src:
            print(f'{n}: no source glb')
            continue
        listed = (kit.get(n) or {}).get('parts', [])
        if not a.no_cache and cache.get(n) and cache[n] == cache_key(n, src[n], listed, compiler_sha):
            skipped += 1
            continue
        todo.append((n, src[n], listed))
    print(f'bmesh freshness: {len(names)} pieces, {skipped} unchanged since they last passed, {len(todo)} to compile '
          f'({a.jobs} at a time)', flush=True)
    results = []
    with cf.ThreadPoolExecutor(max_workers=max(1, a.jobs)) as ex:
        futs = {ex.submit(check_piece, n, g, l, compiler_sha): n for n, g, l in todo}
        for i, f in enumerate(cf.as_completed(futs), 1):
            r = f.result()
            results.append(r)
            if r['error'] or r['stale']:
                print(f'  [{i}/{len(todo)}] {r["piece"]}: ' + ('COMPILE FAILED' if r['error'] else
                      f'{len(r["stale"])} stale'), flush=True)
            elif i % 50 == 0:
                print(f'  [{i}/{len(todo)}] ...', flush=True)
            if not r['error'] and not r['stale']:
                cache[r['piece']] = cache_key(r['piece'], src[r['piece']], (kit.get(r['piece']) or {}).get('parts', []),
                                              compiler_sha)
    os.makedirs(os.path.dirname(CACHE), exist_ok=True)
    with open(CACHE, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(cache, f, indent=0, sort_keys=True)
    stale = sorted((r for r in results if r['stale']), key=lambda r: r['piece'])
    failed = sorted((r for r in results if r['error']), key=lambda r: r['piece'])
    if a.json:
        with open(a.json, 'w', encoding='utf-8', newline='\n') as f:
            json.dump({'stale': stale, 'failed': failed}, f, indent=1)
    print(f'bmesh freshness: {sum(len(r["stale"]) for r in stale)} stale files in {len(stale)} pieces; '
          f'{len(failed)} compiles failed')
    for r in stale:
        for p, why in r['stale']:
            print(f'  STALE {r["piece"]}: {p}: {why}')
    for r in failed:
        print(f'  FAILED {r["piece"]}: {r["error"]}')
    return 2 if failed else 1 if stale else 0


if __name__ == '__main__':
    sys.exit(main())
