#!/usr/bin/env python3
"""Write a game's DATA PACK (2026-11-28; engine/core/data_pack.h, docs/shipping.md ▸ The data pack).

    python tools/data_pack.py --out <file.bdp> --dir [PREFIX@]<dir> [--dir ...] [--ext .json] [--game <id>] [--gzip]

Every file under each --dir (recursively; only --ext extensions, all files when none is given),
directories in the order given and files within each sorted by their path relative to it, is
named PREFIX + that relative path (forward slashes). A game that compiled its data in used the
same order and names, so it reads the pack exactly as it read its embedded table.

The file is a save_file container (magic BSV1, version 1, the body STORED: a static export gzips
it, a dev server serves it locally; CRC-32 of the whole) labelled "bliss data pack", around a
BDP1 payload (an index of names and lengths, then each body followed by a 0 byte). It is
rewritten only when it changed, so an unchanged configure rebuilds nothing.

--gzip (2026-12-14, a host's per-file cap: Cloudflare's static assets take files under 25 MiB, and
MM's 35.7 MB pack is over it) writes the whole file gzipped (level 9, no name, mtime 0: the same
input, the same bytes). The shells see the gzip magic (1F 8B) and unpack it with the browser's own
DecompressionStream before handing the pack to the engine; node tools gunzip it. A native harness
(bliss_data_pack_load_file) reads only an unzipped pack.
"""
import gzip
import os
import struct
import sys
import zlib


def main(argv):
    out, dirs, exts, game, gz = None, [], [], '', False
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == '--out': out = argv[i + 1]; i += 2; continue
        if a == '--dir': dirs.append(argv[i + 1]); i += 2; continue
        if a == '--ext': exts.append(argv[i + 1].lower()); i += 2; continue
        if a == '--game': game = argv[i + 1]; i += 2; continue
        if a == '--gzip': gz = True; i += 1; continue
        print(f'data_pack: unknown argument {a}'); return 2
    if not out:
        print(__doc__); return 2
    files = []
    for spec in dirs:
        prefix, _, d = spec.rpartition('@')
        if not os.path.isdir(d):
            continue
        found = []
        for root, _, names in os.walk(d):
            for n in names:
                if not exts or os.path.splitext(n)[1].lower() in exts:
                    found.append(os.path.join(root, n))
        found.sort(key=lambda p: os.path.relpath(p, d).replace('\\', '/'))
        for p in found:
            files.append((prefix + os.path.relpath(p, d).replace('\\', '/'), open(p, 'rb').read()))
    # the BDP1 payload
    idx = bytearray(b'BDP1' + struct.pack('<I', len(files)))
    bodies = bytearray()
    for name, data in files:
        nb = name.encode('utf-8')[:0xFFFF]
        idx += struct.pack('<H', len(nb)) + nb + struct.pack('<I', len(data))
        bodies += data + b'\0'
    payload = bytes(idx + bodies)
    # the save_file container, the body stored
    g = game.encode('utf-8')[:255]
    label = b'bliss data pack'
    head = (b'BSV1' + struct.pack('<HHQII', 1, 0, 0, len(payload), len(payload)) +
            struct.pack('<H', len(g)) + g + struct.pack('<H', len(label)) + label)
    body = head + payload
    blob = body + struct.pack('<I', zlib.crc32(body) & 0xFFFFFFFF)
    if gz:
        blob = gzip.compress(blob, compresslevel=9, mtime=0)
    os.makedirs(os.path.dirname(os.path.abspath(out)) or '.', exist_ok=True)
    if not os.path.exists(out) or open(out, 'rb').read() != blob:
        with open(out, 'wb') as fh:
            fh.write(blob)
    print(f'data_pack: {len(files)} files, {len(payload) / 1048576:.2f} MB'
          + (f' ({len(blob) / 1048576:.2f} MB gzipped)' if gz else '') + f' -> {out}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
