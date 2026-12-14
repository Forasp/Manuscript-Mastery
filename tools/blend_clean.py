#!/usr/bin/env python3
"""Clean .blend files before committing them (the repository is public).

    python tools/blend_clean.py art/blender/kit_rooms.blend [more.blend ...]   # clean, then prove unchanged
    python tools/blend_clean.py --check [files...]                               # check only (default: every tracked .blend)

What "clean" means: image and library paths are relative and inside this repository (paths into
other worktrees are remapped here), the render filename stamp is off, and no user folder, temp,
OneDrive or worktree string is left anywhere in the file, including stale bytes Blender keeps in
fixed-size text fields. Unused datablocks are kept. The object, mesh, vertex, material and image
counts must be the same before and after, or the file is reported as DIFF.

Blender: $BLENDER, or `blender` on PATH, or the default Windows install. Needs Python 3.14+
(compression.zstd). The Blender-side part is art/blender/scripts/blend_clean_bpy.py, run as a
separate Blender process (it is GPL like the other Blender scripts; this tool only launches it).
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

try:
    from compression import zstd
except ImportError:  # pragma: no cover
    sys.exit('blend_clean needs Python 3.14+ (compression.zstd)')

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BPY_SCRIPT = os.path.join(ROOT, 'art', 'blender', 'scripts', 'blend_clean_bpy.py')
ZSTD_MAGIC = b'(\xb5/\xfd'
# What must never be left in a published .blend (checked in the decompressed bytes).
LEAK = re.compile(rb'worktrees|\.claude|(?i:[a-z]:[\\/](?:users|projects)[\\/])|AppData|OneDrive')
# What to zero: absolute user/project paths, and stale fragments (after a NUL) holding a local folder.
ZERO = re.compile(rb'[A-Za-z]:[\\/](?:Users|Projects)[\\/][^\x00]*'
                  rb'|(?<=\x00)[^\x00]{0,300}(?:Users|AppData|OneDrive|Projects|worktrees|\.claude)[\\/][^\x00]*')


def blender():
    exe = os.environ.get('BLENDER') or shutil.which('blender')
    if not exe:
        for p in (r'C:\Program Files\Blender Foundation\Blender 5.2\blender.exe',):
            if os.path.exists(p):
                exe = p
    if not exe:
        sys.exit('Blender not found: set BLENDER to blender.exe')
    return exe


def run_bpy(path, mode):
    r = subprocess.run([blender(), '-b', '--factory-startup', path, '--python', BPY_SCRIPT, '--', mode, ROOT],
                       capture_output=True, text=True, encoding='utf-8', errors='replace')
    tag = 'COUNT ' if mode == 'count' else 'CLEAN '
    for line in r.stdout.splitlines():
        if line.startswith(tag):
            return line[len(tag):]
    raise RuntimeError(f'{path}: Blender gave no {tag.strip()} line (exit {r.returncode})\n{r.stderr[-800:]}')


def read(path):
    raw = open(path, 'rb').read()
    return (zstd.decompress(raw), True) if raw[:4] == ZSTD_MAGIC else (raw, False)


def zero_strings(path):
    data, packed = read(path)
    n = 0

    def blank(m):
        nonlocal n
        n += 1
        return b'\x00' * len(m.group(0))
    new = ZERO.sub(blank, data)
    if n:
        open(path, 'wb').write(zstd.compress(new, 3) if packed else new)
    return n


def leaks(path):
    data, _ = read(path)
    return len(LEAK.findall(data))


def tracked_blends():
    out = subprocess.run(['git', '-C', ROOT, 'ls-files', '-z', '*.blend'], capture_output=True, check=True).stdout
    return [os.path.join(ROOT, p) for p in out.decode().split('\0') if p]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('files', nargs='*')
    ap.add_argument('--check', action='store_true', help='only report leaks, change nothing')
    a = ap.parse_args()
    files = a.files or (tracked_blends() if a.check else [])
    if not files:
        ap.error('name the .blend files to clean (or use --check)')
    bad = 0
    for f in files:
        if open(f, 'rb').read(40).startswith(b'version https://git-lfs'):
            print(f'SKIP  {f}: an LFS pointer (git lfs pull first)')
            bad += 1
            continue
        if a.check:
            k = leaks(f)
            print(f'{"clean" if not k else "LEAK "} {f}' + (f' ({k} hits)' if k else ''))
            bad += bool(k)
            continue
        before = run_bpy(f, 'count')
        rep = run_bpy(f, 'clean')
        zeroed = zero_strings(f)
        after = run_bpy(f, 'count')
        k = leaks(f)
        same = before == after
        print(f'{"SAME" if same else "DIFF"}  {f}  zeroed {zeroed}, leaks left {k}  {rep}')
        bad += (not same) or bool(k)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
