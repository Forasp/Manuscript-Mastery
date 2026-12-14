#!/usr/bin/env python3
"""Pre-push scan: no personal data, local paths, agent folders or secrets in what is pushed.

Usage:  python -I prepush_scan.py <repo-root> [--deny FILE] [--rev REV] [--allow FILE]
                                   [--changed A..B | --pre-push]
  --changed A..B   scan only files added or changed between A and B (fast; for hooks)
  --pre-push       read git's pre-push lines from stdin and scan each pushed range
                   (a new branch is compared with origin/main)

Exit 0 = clean; 1 = findings; 2 = usage/IO error. Output masks every match.

What it checks, over exactly what would be pushed (`git ls-files` of the work tree, or
`git ls-tree -r REV` with --rev, so a snapshot commit can be scanned before `git push`):
  1. forbidden FILE NAMES (users.json, .env, keys, .claude/, …)
  2. TEXT content: personal deny-list + generic secret/IP/path patterns
  3. BINARY metadata: PNG tEXt/iTXt/zTXt, JPEG APP1/COM, WebP EXIF/XMP, MP3 ID3,
     GLB JSON chunk, .blend (zstd/gzip-decompressed) string table
  4. size guard: plain-git blobs > 50 MB (GitHub warns at 50, refuses at 100)

The PERSONAL deny-list (real name, email, user folder, hostnames, org, LAN IP) is read
from a file OUTSIDE the repo (default ~/.config/mm-prepush/deny.txt, one regex per line),
so the identifiers themselves never get committed. Allowed exceptions (e.g. the 1913
translator who shares a first name, a font designer's email) go in an allow file of
`path-glob<TAB>regex` lines, also outside the repo.
"""
import argparse, fnmatch, os, re, struct, subprocess, sys, zlib

GENERIC = [
    (r'\b(sk|tsk|ghp|gho|ghs|github_pat|xox[abp]|msy)_[A-Za-z0-9]{20,}', 'token-prefix'),
    (r'\bAKIA[0-9A-Z]{16}\b', 'aws-key'),
    (r'-----BEGIN [A-Z ]*PRIVATE KEY-----', 'private-key'),
    (r'(?i)(api[_-]?key|secret|token|passwd|password)\s*["\']?\s*[:=]\s*["\'][A-Za-z0-9_\-\.+/=]{16,}["\']', 'secret-literal'),
    (r'(?i)xi-api-key\s*[:=]', 'elevenlabs-header'),
    (r'\b192\.168\.(?!1\.20\b)\d{1,3}\.\d{1,3}\b|\b10\.\d{1,3}\.\d{1,3}\.\d{1,3}\b|\b172\.(1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3}\b', 'lan-ip'),
    (r'(?i)\b[a-z]:[\\/]+users[\\/]+[^\\/\s"\']+', 'windows-user-path'),
    (r'(?i)\b[a-z]:[\\/]+(projects|ops|ci)[\\/]', 'drive-abs-path'),
    (r'(?i)appdata[\\/]+local[\\/]+(temp|claude)', 'appdata-path'),
    (r'(?i)side-session-notes|\.claude[\\/]worktrees', 'agent-path'),
    (r'TODO-LICENSE-TEXT', 'licence-placeholder'),
]
BAD_NAMES = ['*users.json', '*users.json.*', '*.env', '.env*', '*.pem', '*.key', '*.p12', '*.pfx',
             '*id_rsa*', '*id_ed25519*', '*cookies*', '.claude/*', '*/.claude/*', '*credentials*',
             '*.blend1', '*settings.local.json']
TEXT_EXT = {'md', 'txt', 'json', 'yaml', 'yml', 'py', 'js', 'html', 'cpp', 'h', 'inc', 'sh', 'ps1',
            'csv', 'cmake', 'gitmodules', 'gitattributes', 'gitignore', 'svg', 'toml', 'ini', 'cfg'}


def mask(s):
    s = s.strip()
    return s[:3] + '*' * max(3, len(s) - 5) + s[-2:] if len(s) > 6 else s[:1] + '***'


def git(root, *a):
    return subprocess.run(['git', '-C', root, *a], capture_output=True, check=True).stdout


ZERO = '0' * 40


def changed_files(root, ranges):
    out = set()
    for a, b_ in ranges:
        if a == ZERO:   # a new branch: compare with where it left main
            a = git(root, 'merge-base', b_, 'origin/main').decode().strip()
        out |= set(git(root, 'diff', '--name-only', '-z', '--diff-filter=ACMR', a, b_).decode('utf8').split('\0'))
    return sorted(p for p in out if p)


def files(root, rev):
    if rev:
        out = git(root, 'ls-tree', '-r', '-z', '--name-only', rev)
    else:
        out = git(root, 'ls-files', '-z')
    return [p for p in out.decode('utf8').split('\0') if p]


def read(root, rev, p):
    if rev:  # blob as committed; LFS files are pointers here, so fetch smudged copy if present
        data = git(root, 'cat-file', 'blob', f'{rev}:{p}')
        if data.startswith(b'version https://git-lfs'):
            full = os.path.join(root, p)
            return open(full, 'rb').read() if os.path.isfile(full) else b''
        return data
    full = os.path.join(root, p)
    return open(full, 'rb').read() if os.path.isfile(full) else b''


def meta_strings(ext, b):
    """Return the metadata bytes worth searching for a binary, or None to skip."""
    out = []
    if ext == 'png' and b[:8] == b'\x89PNG\r\n\x1a\n':
        i = 8
        while i + 8 <= len(b):
            n, t = struct.unpack('>I4s', b[i:i + 8]); d = b[i + 8:i + 8 + n]; i += 12 + n
            if t == b'zTXt':
                try: d = zlib.decompress(d.split(b'\0', 1)[1][1:])
                except Exception: pass
            if t in (b'tEXt', b'iTXt', b'zTXt', b'eXIf'): out.append(d)
            if t == b'IDAT': break
    elif ext in ('jpg', 'jpeg') and b[:2] == b'\xff\xd8':
        i = 2
        while i + 4 <= len(b) and b[i] == 0xff and b[i + 1] not in (0xda, 0xd9):
            n = struct.unpack('>H', b[i + 2:i + 4])[0]
            if b[i + 1] in (0xe1, 0xfe, 0xed): out.append(b[i + 4:i + 2 + n])
            i += 2 + n
    elif ext == 'webp' and b[8:12] == b'WEBP':
        i = 12
        while i + 8 <= len(b):
            t, n = b[i:i + 4], struct.unpack('<I', b[i + 4:i + 8])[0]
            if t in (b'EXIF', b'XMP '): out.append(b[i + 8:i + 8 + n])
            i += 8 + n + (n & 1)
    elif ext == 'mp3' and b[:3] == b'ID3':
        sz = (b[6] << 21) | (b[7] << 14) | (b[8] << 7) | b[9]; out.append(b[10:10 + sz])
    elif ext == 'glb' and b[:4] == b'glTF':
        n = struct.unpack('<I', b[12:16])[0]; out.append(b[20:20 + n])
    elif ext == 'blend':
        if b[:4] == b'(\xb5/\xfd':
            try:
                from compression import zstd  # Python 3.14+
                b = zstd.decompress(b)
            except Exception:
                return [b'<zstd-unreadable>']
        elif b[:2] == b'\x1f\x8b':
            b = zlib.decompress(b, 31)
        out.append(b)
    elif ext in ('ogg', 'wav'):
        out.append(b[:65536])
    else:
        return None
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('root')
    ap.add_argument('--rev')
    ap.add_argument('--deny', default=os.path.expanduser('~/.config/mm-prepush/deny.txt'))
    ap.add_argument('--allow', default=os.path.expanduser('~/.config/mm-prepush/allow.tsv'))
    ap.add_argument('--changed')
    ap.add_argument('--pre-push', action='store_true')
    ap.add_argument('--dir', action='store_true',
                    help='scan every file under root as a plain directory (no git), such as a built web bundle')
    a = ap.parse_args()
    pats = [(re.compile(p.encode()), k) for p, k in GENERIC]
    bin_personal = []   # case-sensitive copies for binary data (case-insensitive short words match noise)
    if os.path.isfile(a.deny):
        for line in open(a.deny, encoding='utf8'):
            line = line.strip()
            if line and not line.startswith('#'):
                pats.append((re.compile(line.encode(), re.I), 'personal'))
                bin_personal.append((re.compile(line.encode()), 'personal'))
    else:
        print(f'WARNING: no personal deny-list at {a.deny}; generic patterns only', file=sys.stderr)
    allow = []
    if os.path.isfile(a.allow):
        for line in open(a.allow, encoding='utf8'):
            if '\t' in line:
                g, r = line.rstrip('\n').split('\t', 1); allow.append((g, re.compile(r.encode(), re.I)))

    only = None
    if a.dir:
        only = sorted(os.path.relpath(os.path.join(d, f), a.root).replace(os.sep, '/')
                      for d, _, fs in os.walk(a.root) for f in fs)
    elif a.changed:
        x, y = a.changed.split('..', 1)
        only = changed_files(a.root, [(x, y)])
    elif a.pre_push:
        rng = []
        for line in sys.stdin.read().splitlines():
            parts = line.split()
            if len(parts) == 4 and parts[1] != ZERO:   # (a deleted branch pushes nothing)
                rng.append((parts[3], parts[1]))
        only = changed_files(a.root, rng)
    if only is not None:
        a.rev = None
        print(f'scanning {len(only)} {"" if a.dir else "changed "}file(s)')
    hits = 0
    for p in (only if only is not None else files(a.root, a.rev)):
        if p == 'tools/prepush_scan.py':
            continue   # its own patterns would match themselves
        low = p.lower()
        for g in BAD_NAMES:
            if fnmatch.fnmatch(low, g) or fnmatch.fnmatch(os.path.basename(low), g):
                print(f'NAME   {p}  (matches {g})'); hits += 1; break
        ext = low.rsplit('.', 1)[-1] if '.' in low else ''
        try:
            b = read(a.root, a.rev, p)
        except Exception as e:
            print(f'ERROR  {p}: {e}'); hits += 1; continue
        if b.startswith(b'version https://git-lfs'):
            print(f'WARN   {p}: LFS pointer only (run git lfs pull to scan metadata)'); continue
        if ext in TEXT_EXT or (b[:8000].find(b'\0') < 0 and ext not in ('png', 'jpg', 'webp', 'mp3', 'glb', 'blend', 'ogg', 'wav')):
            blobs, where = [b], 'TEXT'
            if ext not in ('bsb', 'bscene', 'bmesh') and len(b) > 50_000_000:
                print(f'SIZE   {p}: {len(b)/1e6:.0f} MB in plain git'); hits += 1
        else:
            blobs, where = meta_strings(ext, b), 'META'
            if blobs is None:
                if a.dir:
                    continue   # an opaque built file (a pack, the wasm): its members were scanned
                               # in the source tree, and a short name matches compressed bytes
                blobs, where = [b[:262144]], 'RAW'
        use = pats if where == 'TEXT' else [x for x in pats if x[1] != 'personal'] + bin_personal
        for blob in blobs:
            for rx, kind in use:
                for m in rx.finditer(blob):
                    s = m.group(0)
                    if any(fnmatch.fnmatch(p, g) and r.search(s) for g, r in allow):
                        continue
                    line = blob.count(b'\n', 0, m.start()) + 1 if where == 'TEXT' else 0
                    print(f'{where:6} {p}:{line}  [{kind}] {mask(s.decode("utf8", "replace"))}')
                    hits += 1
                    break  # one hit per pattern per blob is enough
    # .blend files: the canonical clean check (tools/blend_clean.py), local working tree only.
    # LFS pointers (a checkout without LFS, such as CI) cannot be checked and are skipped.
    bc = os.path.join(a.root, 'tools', 'blend_clean.py')
    if not a.rev and os.path.isfile(bc):
        blends = [os.path.join(a.root, p) for p in (only if only is not None else files(a.root, None))
                  if p.lower().endswith('.blend') and os.path.isfile(os.path.join(a.root, p))]
        real = [f for f in blends if not open(f, 'rb').read(40).startswith(b'version https://git-lfs')]
        if real:
            r = subprocess.run([sys.executable, '-I', bc, '--check', *real], capture_output=True, text=True)
            for line in r.stdout.splitlines():
                if line.startswith('LEAK'):
                    print('BLEND  ' + line[5:].strip() + '  (run: python tools/blend_clean.py <file>)'); hits += 1
        if len(real) < len(blends):
            print(f'WARN   {len(blends) - len(real)} .blend file(s) are LFS pointers: not checked')
    print(f'\n{hits} finding(s)')
    return 1 if hits else 0


if __name__ == '__main__':
    sys.exit(main())
