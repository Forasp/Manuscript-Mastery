#!/usr/bin/env python3
"""Make a font's plain digits its LINING figures, so a canvas that cannot ask for an OpenType feature still draws them.

  python art/tools/lining_digits.py <in.ttf> <out.ttf>

Cormorant's default digits are old-style: its 0 reads as an o and its 1 as an I, so a menu's "100 %" read "ioo %". The
lining figures are in the font, behind its `lnum` feature, and a 2D canvas has no way to turn a feature on. This points the
characters 0 to 9 at those glyphs and changes nothing else (the outlines, widths, kerning and the weight axis are the
font's own). Only the standard library is used. The fonts are under the SIL Open Font License; Cormorant reserves no name.
"""
import struct
import sys


def u16(b, o):
    return struct.unpack_from('>H', b, o)[0]


def u32(b, o):
    return struct.unpack_from('>I', b, o)[0]


def coverage(b, o):
    if u16(b, o) == 1:
        return [u16(b, o + 4 + 2 * i) for i in range(u16(b, o + 2))]
    out = []
    for i in range(u16(b, o + 2)):
        s, e = u16(b, o + 4 + 6 * i), u16(b, o + 6 + 6 * i)
        out += range(s, e + 1)
    return out


def feature_map(gsub, tag):
    """glyph -> glyph, from every single substitution the feature names."""
    fl, ll, out = u16(gsub, 6), u16(gsub, 8), {}
    for i in range(u16(gsub, fl)):
        if gsub[fl + 2 + 6 * i:fl + 6 + 6 * i] != tag:
            continue
        f = fl + u16(gsub, fl + 6 + 6 * i)
        for k in range(u16(gsub, f + 2)):
            lk = ll + u16(gsub, ll + 2 + 2 * u16(gsub, f + 4 + 2 * k))
            for s in range(u16(gsub, lk + 4)):
                st, kind = lk + u16(gsub, lk + 6 + 2 * s), u16(gsub, lk)
                if kind == 7:
                    kind, st = u16(gsub, st + 2), st + u32(gsub, st + 4)
                if kind != 1:
                    continue
                cov = coverage(gsub, st + u16(gsub, st + 2))
                if u16(gsub, st) == 1:
                    d = u16(gsub, st + 4)
                    out.update({g: (g + d) & 0xFFFF for g in cov})
                else:
                    out.update({g: u16(gsub, st + 6 + 2 * n) for n, g in enumerate(cov)})
    return out


def read_format4(b, o):
    n, m = u16(b, o + 6) // 2, {}
    end, start, delta, rng = o + 14, o + 16 + 2 * n, o + 16 + 4 * n, o + 16 + 6 * n
    for i in range(n):
        e, s, d, r = u16(b, end + 2 * i), u16(b, start + 2 * i), u16(b, delta + 2 * i), u16(b, rng + 2 * i)
        for c in range(s, e + 1):
            if c == 0xFFFF:
                continue
            g = (c + d) & 0xFFFF if r == 0 else u16(b, rng + 2 * i + r + 2 * (c - s))
            if r and g:
                g = (g + d) & 0xFFFF
            if g:
                m[c] = g
    return m


def write_format4(m):
    segs = []
    for c in sorted(m):
        if segs and c == segs[-1][1] + 1 and m[c] - c == segs[-1][2]:
            segs[-1][1] = c
        else:
            segs.append([c, c, m[c] - c])
    segs.append([0xFFFF, 0xFFFF, 1])
    n = len(segs)
    p = 1
    while p * 2 <= n:
        p *= 2
    log = p.bit_length() - 1
    body = struct.pack('>4H', 2 * n, 2 * p, log, 2 * n - 2 * p)
    body += b''.join(struct.pack('>H', s[1]) for s in segs) + b'\0\0'
    body += b''.join(struct.pack('>H', s[0]) for s in segs)
    body += b''.join(struct.pack('>H', s[2] & 0xFFFF) for s in segs) + b'\0\0' * n
    return struct.pack('>3H', 4, 6 + len(body), 0) + body


def main(src, dst):
    b = open(src, 'rb').read()
    tables = {}
    for i in range(u16(b, 4)):
        o = 12 + 16 * i
        tables[b[o:o + 4]] = b[u32(b, o + 8):u32(b, o + 8) + u32(b, o + 12)]
    lnum, cmap = feature_map(tables[b'GSUB'], b'lnum'), tables[b'cmap']
    best = None
    for i in range(u16(cmap, 2)):
        o = u32(cmap, 8 + 8 * i)
        if u16(cmap, o) == 4:
            best = read_format4(cmap, o)
    if not best:
        sys.exit('no format 4 character map')
    for c in range(0x30, 0x3A):
        if best[c] not in lnum:
            sys.exit('the font has no lining figure for ' + chr(c))
        best[c] = lnum[best[c]]
    sub = write_format4(best)
    tables[b'cmap'] = struct.pack('>2H', 0, 2) + struct.pack('>2HI', 0, 3, 20) + struct.pack('>2HI', 3, 1, 20) + sub
    head = bytearray(tables[b'head'])
    head[8:12] = b'\0\0\0\0'
    tables[b'head'] = bytes(head)
    n = len(tables)
    p = 1
    while p * 2 <= n:
        p *= 2
    out = b[:4] + struct.pack('>4H', n, p * 16, p.bit_length() - 1, n * 16 - p * 16)
    at, data = 12 + 16 * n, b''
    total = lambda d: sum(struct.unpack('>%dI' % (len(d) // 4), d)) & 0xFFFFFFFF
    for tag in sorted(tables):
        t = tables[tag]
        pad = t + b'\0' * (-len(t) % 4)
        out += tag + struct.pack('>3I', total(pad), at + len(data), len(t))
        if tag == b'head':
            head_at = at + len(data)
        data += pad
    font = bytearray(out + data)
    struct.pack_into('>I', font, head_at + 8, (0xB1B0AFBA - total(bytes(font))) & 0xFFFFFFFF)
    open(dst, 'wb').write(font)
    print('%s: %d characters, the digits are its lining figures' % (dst, len(best)))


if __name__ == '__main__':
    main(*sys.argv[1:3])
