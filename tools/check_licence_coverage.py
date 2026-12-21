#!/usr/bin/env python3
"""Check that every tracked file has a licence (no external tools needed).

    python3 -I tools/check_licence_coverage.py [repo-root] [--rev REV] [--list]

Reads REUSE.toml (the REUSE 3.3 [[annotations]] format: `*` matches within one folder, `**`
across folders; the last matching table wins; precedence "override" beats a file's own header,
"closest" lets the header win) and each text file's own "SPDX-License-Identifier" header.

Fails (exit 1) when:
  - a tracked file resolves to no licence;
  - a licence id is not one this repository uses, or has no text in LICENSES/<id>.txt;
  - a licence text in LICENSES/ is still a placeholder.
--list prints the licence of every file. Without --rev it checks `git ls-files`; with --rev it
checks that commit's tree (for the snapshot commit before a push).
"""
import os, re, subprocess, sys, tomllib

ALLOWED = {'CC-BY-NC-4.0', 'GPL-3.0-or-later', 'MIT', 'OFL-1.1',
           'LicenseRef-AllRightsReserved'}   # (one novel's own text: writing/books/reaction-mass/, see its NOTICE.md)
IGNORED = re.compile(r'^(LICENSE|LICENSES/.*|REUSE\.toml|\.gitignore|\.gitattributes|.*/\.gitignore|.*/\.gitattributes|.*/\.gitkeep)$')
HEADER = re.compile(rb'(?m)^[ \t]*(?:#|//|/\*|\*|<!--|--|;)[ \t]*SPDX-License-Identifier:[ \t]*([A-Za-z0-9.+-]+)')


def glob_rx(g):
    out, i = '', 0
    while i < len(g):
        if g.startswith('**', i):
            out += '.*'; i += 2
        elif g[i] == '*':
            out += '[^/]*'; i += 1
        elif g[i] == '?':
            out += '[^/]'; i += 1
        else:
            out += re.escape(g[i]); i += 1
    return re.compile('^' + out + '$')


def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument('root', nargs='?', default='.')
    ap.add_argument('--rev')
    ap.add_argument('--list', action='store_true')
    a_ = ap.parse_args()
    root, rev = a_.root, a_.rev
    git = lambda *a: subprocess.run(['git', '-C', root, *a], capture_output=True, check=True).stdout
    if rev:
        files = git('ls-tree', '-r', '-z', '--name-only', rev).decode('utf8').split('\0')
        read = lambda p: git('cat-file', 'blob', f'{rev}:{p}')
    else:
        files = git('ls-files', '-z').decode('utf8').split('\0')
        read = lambda p: open(os.path.join(root, p), 'rb').read()
    files = [f for f in files if f]
    toml = tomllib.loads(read('REUSE.toml').decode('utf8'))
    anns = [([glob_rx(g) for g in a['path']] if isinstance(a['path'], list) else [glob_rx(a['path'])],
             a.get('precedence', 'closest'), a.get('SPDX-License-Identifier')) for a in toml.get('annotations', [])]
    bad, counts, used = [], {}, set()
    for f in files:
        if IGNORED.match(f):
            continue
        ann = None
        for rxs, prec, lic in anns:
            if any(r.match(f) for r in rxs):
                ann = (prec, lic)
        head = read(f)[:1200] if not f.endswith(('.png', '.jpg', '.webp', '.avif', '.glb', '.blend', '.ogg', '.mp3', '.wav', '.gif', '.ttf', '.bmesh', '.bsb')) else b''
        if head.startswith(b'version https://git-lfs'):
            head = b''
        m = HEADER.search(head)
        hdr = m.group(1).decode() if m else None
        if ann and ann[0] == 'override':
            lic = ann[1]
        else:
            lic = hdr or (ann[1] if ann else None)
        if not lic:
            bad.append(f'{f}: no licence'); continue
        for part in re.split(r'\s+(?:AND|OR)\s+', lic):
            if part not in ALLOWED:
                bad.append(f'{f}: licence {part} is not one this repository uses')
            used.add(part)
        counts[lic] = counts.get(lic, 0) + 1
        if a_.list:
            print(f'{lic:20} {f}')
    for lic in sorted(used):
        p = f'LICENSES/{lic}.txt'
        if p not in files:
            bad.append(f'{p}: missing (used by {counts.get(lic, 0)} files)')
        elif b'TODO-LICENSE' + b'-TEXT' in read(p):   # split so the pre-push scan does not match this line
            bad.append(f'{p}: still a placeholder')
    for b in bad:
        print(b)
    print('; '.join(f'{k}: {v}' for k, v in sorted(counts.items())) + f'; {len(bad)} finding(s)')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
