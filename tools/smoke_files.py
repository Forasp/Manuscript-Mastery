#!/usr/bin/env python3
# SPDX-License-Identifier: CC-BY-NC-4.0
"""Does the site serve every file of this web bundle? (called by tools/smoke_web.sh; docs/hosting.md)

  python3 -I tools/smoke_files.py <base url> <bundle dir> [--version-header VALUE] [--first-load]
                                  [--sizes-only] [--wait SECONDS] [--every SECONDS]

Every file in the bundle (whatever its name) is fetched whole and compared with the bundle's bytes.
After an upload Cloudflare can answer 500 with an empty body for a few fresh files for some minutes,
so the files that are not right are asked for again every --every seconds, and only they, until all
are right or --wait seconds have passed. Each failure is reported with its HTTP status and length.

The bytes matter as well as the length: where a deployment has not arrived yet, Cloudflare ignores
the version header without saying so, and the old version's file of the same name answers instead.

Cloudflare Web Analytics, when it is on for the zone, adds its one script to the pages on the way out
(not for "Accept: */*", which is sent here). That script, and nothing else, is left out of the compare.

  --version-header  the Cloudflare-Workers-Version-Overrides value to send with each request
  --first-load      everything but the packs, and the first-load packs
  --sizes-only      compare the status and length only (a bundle that was rebuilt since the deploy)
Exit 0 = every file right, 1 = not.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

CONTROL = {'_headers', '_redirects', '.assetsignore', '.bliss-export'}   # read by the host, never served
WORKERS = 8
BEACON = re.compile(rb'<script\b[^<>]*\bsrc="https://static\.cloudflareinsights\.com/beacon\.min\.js[^"]*"[^<>]*></script>\n?')


def bundle_files(bundle, first_load):
    files = {}
    for root, _, names in os.walk(bundle):
        for n in names:
            path = os.path.join(root, n)
            rel = os.path.relpath(path, bundle).replace(os.sep, '/')
            if rel not in CONTROL:
                files[rel] = path
    if first_load:
        # the directory counts the first-load packs (first_packs); the page lists every pack in order
        dirs = [p for rel, p in files.items() if re.fullmatch(r'data/dir(-[0-9a-f]+)?\.json', rel)]
        with open(files['play.html'], encoding='utf-8') as f:
            m = re.search(r'window\.BLISS_STATIC = (\{.*?\});', f.read())
        if len(dirs) != 1 or not m:
            raise SystemExit('FAIL --first-load: the bundle has no pack directory or no BLISS_STATIC')
        with open(dirs[0], encoding='utf-8') as f:
            first = set(json.loads(m.group(1))['packs'][:json.load(f).get('first_packs', 1)])
        files = {rel: p for rel, p in files.items() if not rel.endswith('.pack') or rel in first}
    return files


def digest(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return os.path.getsize(path), h.hexdigest()


def fetch(url, headers):
    """(status, length, sha256, note) of a GET, redirects followed."""
    req = urllib.request.Request(url, headers=headers)
    h, n = hashlib.sha256(), 0
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            if url.endswith('.html'):
                body = BEACON.sub(b'', r.read())
                return r.status, len(body), hashlib.sha256(body).hexdigest(), ''
            for block in iter(lambda: r.read(1 << 18), b''):
                h.update(block)
                n += len(block)
            return r.status, n, h.hexdigest(), ''
    except urllib.error.HTTPError as e:
        with e:
            try:
                n = len(e.read())
            except Exception:
                pass
        return e.code, n, '', ''
    except Exception as e:   # no answer, a broken connection, a short body
        return 0, n, '', f'{type(e).__name__}: {e}'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('base')
    ap.add_argument('bundle')
    ap.add_argument('--version-header', default='')
    ap.add_argument('--first-load', action='store_true')
    ap.add_argument('--sizes-only', action='store_true')
    ap.add_argument('--wait', type=float, default=900)
    ap.add_argument('--every', type=float, default=20)
    a = ap.parse_args()
    base = a.base.rstrip('/')
    headers = {'User-Agent': 'manuscript-mastery-smoke-check', 'Accept': '*/*', 'Accept-Encoding': 'identity',
               'Cache-Control': 'no-cache'}
    if a.version_header:
        headers['Cloudflare-Workers-Version-Overrides'] = a.version_header

    files = bundle_files(a.bundle, a.first_load)
    if not files:
        print(f'FAIL no files in {a.bundle}')
        return 1
    want = {rel: digest(p) for rel, p in files.items()}
    start = time.monotonic()
    end = start + a.wait

    def check(rel):
        """'' when right, else what is wrong."""
        if time.monotonic() > end:
            return 'not asked for: out of time'
        size, sha = want[rel]
        status, n, got, note = fetch(base + '/' + urllib.parse.quote(rel), headers)
        if status != 200 or n != size:
            return f'status {status or "none"}, {n} bytes; expected 200, {size} bytes' + (f' ({note})' if note else '')
        if not a.sizes_only and got != sha:
            return f'status 200, {n} bytes, but not this bundle\'s content (another version answered?)'
        return ''

    todo, shown = sorted(files), {}
    print(f'checking {len(todo)} files, {sum(s for s, _ in want.values()) / 2**20:.0f} MiB'
          + (' (first load only)' if a.first_load else ''), flush=True)
    while True:
        with concurrent.futures.ThreadPoolExecutor(WORKERS) as pool:
            results = dict(zip(todo, pool.map(check, todo)))
        wrong = {rel: why for rel, why in results.items() if why}
        at = time.monotonic() - start
        for rel in todo:
            if rel in shown and rel not in wrong:
                print(f'  {at:4.0f} s: {rel} is right now', flush=True)
        new = [rel for rel in wrong if shown.get(rel) != wrong[rel]]
        for rel in new[:20]:
            print(f'  {at:4.0f} s: {rel}: {wrong[rel]}', flush=True)
        if len(new) > 20:
            print(f'  {at:4.0f} s: and {len(new) - 20} more', flush=True)
        shown = wrong
        if not wrong:
            print(f'all {len(files)} files are right after {at:.0f} s')
            return 0
        if time.monotonic() + a.every > end:
            break
        todo = sorted(wrong)
        time.sleep(a.every)
    for rel, why in sorted(wrong.items())[:40]:
        print(f'FAIL {rel}: {why}')
    if any(rel.endswith('.pack') and 'status 5' in why for rel, why in wrong.items()):
        print('note: a pack that still answers 5xx on the next deploy too may be a bad copy the host keeps by its'
              ' content: project.json export.pack_salt gives the packs new bytes and names (bliss/docs/shipping.md)')
    print(f'FAIL {len(wrong)} of {len(files)} files not right after {time.monotonic() - start:.0f} s')
    return 1


if __name__ == '__main__':
    sys.exit(main())
