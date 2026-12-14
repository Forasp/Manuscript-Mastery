#!/usr/bin/env python3
"""COLOUR-VISION CHECK of a palette (2026-11-28, docs/accessibility.md).

    python tools/colour_vision_check.py brass=#D4B26A ember=#EE8A4E pewter=#CFC8B6 \\
        "candle gold=#E3C48A" violet=#BE9CEB --bg #0A0A0E --alpha 1 --alpha 0.38

For every pair of colours, how far apart they look (CIEDE2000, dE00) to typical colour vision and
to the three dichromacies (protanopia, deuteranopia, tritanopia: Machado, Oliveira & Fernandes 2009,
severity 1.0, applied in linear sRGB), each colour drawn at the given alpha over the background
(the HUD draws borders at 0.38). And each colour's contrast ratio against the background (WCAG).

    dE00 < 5    the pair reads as the SAME colour: never let colour alone tell them apart
    dE00 < 10   hard to tell apart at a glance in small marks: pair it with a non-colour cue
    contrast < 3:1 against the background: a mark (a border, an icon) is hard to see at all

Standard library only. Exit 0; the report is the output (--json for a machine-readable one).
"""
import json
import math
import sys

# Machado et al. 2009, severity 1.0 (linear RGB)
CVD = {
    'protanopia':   [[0.152286, 1.052583, -0.204868], [0.114503, 0.786281, 0.099216], [-0.003882, -0.048116, 1.051998]],
    'deuteranopia': [[0.367322, 0.860646, -0.227968], [0.280085, 0.672501, 0.047413], [-0.011820, 0.042940, 0.968881]],
    'tritanopia':   [[1.255528, -0.076749, -0.178779], [-0.078411, 0.930809, 0.147602], [0.004733, 0.691367, 0.303900]],
}


def hex_rgb(h):
    h = h.strip().lstrip('#')
    return [int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]


def to_lin(c):
    return [x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4 for x in c]


def to_srgb(c):
    out = []
    for x in c:
        x = min(1.0, max(0.0, x))
        out.append(12.92 * x if x <= 0.0031308 else 1.055 * x ** (1 / 2.4) - 0.055)
    return out


def simulate(rgb, kind):
    if kind == 'typical':
        return rgb
    m = CVD[kind]
    lin = to_lin(rgb)
    return to_srgb([sum(m[r][k] * lin[k] for k in range(3)) for r in range(3)])


def over(rgb, bg, a):
    return [rgb[k] * a + bg[k] * (1 - a) for k in range(3)]


def lab(rgb):
    r, g, b = to_lin(rgb)
    x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883
    f = lambda t: t ** (1 / 3) if t > 216 / 24389 else (24389 / 27 * t + 16) / 116
    fx, fy, fz = f(x), f(y), f(z)
    return 116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)


def de2000(l1, l2):
    L1, a1, b1 = l1
    L2, a2, b2 = l2
    C1, C2 = math.hypot(a1, b1), math.hypot(a2, b2)
    Cb = (C1 + C2) / 2
    G = 0.5 * (1 - math.sqrt(Cb ** 7 / (Cb ** 7 + 25 ** 7)))
    a1p, a2p = (1 + G) * a1, (1 + G) * a2
    C1p, C2p = math.hypot(a1p, b1), math.hypot(a2p, b2)
    h1p = math.degrees(math.atan2(b1, a1p)) % 360
    h2p = math.degrees(math.atan2(b2, a2p)) % 360
    dLp, dCp = L2 - L1, C2p - C1p
    dh = h2p - h1p
    if C1p * C2p == 0:
        dh = 0
    elif dh > 180:
        dh -= 360
    elif dh < -180:
        dh += 360
    dHp = 2 * math.sqrt(C1p * C2p) * math.sin(math.radians(dh / 2))
    Lbp, Cbp = (L1 + L2) / 2, (C1p + C2p) / 2
    if C1p * C2p == 0:
        hbp = h1p + h2p
    elif abs(h1p - h2p) > 180:
        hbp = (h1p + h2p + 360) / 2 if h1p + h2p < 360 else (h1p + h2p - 360) / 2
    else:
        hbp = (h1p + h2p) / 2
    T = (1 - 0.17 * math.cos(math.radians(hbp - 30)) + 0.24 * math.cos(math.radians(2 * hbp))
         + 0.32 * math.cos(math.radians(3 * hbp + 6)) - 0.20 * math.cos(math.radians(4 * hbp - 63)))
    dth = 30 * math.exp(-(((hbp - 275) / 25) ** 2))
    Rc = 2 * math.sqrt(Cbp ** 7 / (Cbp ** 7 + 25 ** 7))
    Sl = 1 + 0.015 * (Lbp - 50) ** 2 / math.sqrt(20 + (Lbp - 50) ** 2)
    Sc, Sh = 1 + 0.045 * Cbp, 1 + 0.015 * Cbp * T
    Rt = -math.sin(math.radians(2 * dth)) * Rc
    return math.sqrt((dLp / Sl) ** 2 + (dCp / Sc) ** 2 + (dHp / Sh) ** 2 + Rt * (dCp / Sc) * (dHp / Sh))


def contrast(a, b):
    la = sum(w * c for w, c in zip((0.2126, 0.7152, 0.0722), to_lin(a)))
    lb = sum(w * c for w, c in zip((0.2126, 0.7152, 0.0722), to_lin(b)))
    hi, lo = max(la, lb), min(la, lb)
    return (hi + 0.05) / (lo + 0.05)


def main(argv):
    colours, bg, alphas, as_json = [], hex_rgb('#000000'), [], False
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == '--bg':
            bg = hex_rgb(argv[i + 1]); i += 2; continue
        if a == '--alpha':
            alphas.append(float(argv[i + 1])); i += 2; continue
        if a == '--json':
            as_json = True; i += 1; continue
        name, _, h = a.rpartition('=')
        colours.append((name or h, hex_rgb(h)))
        i += 1
    if len(colours) < 2:
        print(__doc__)
        return 2
    alphas = alphas or [1.0]
    kinds = ['typical', 'protanopia', 'deuteranopia', 'tritanopia']
    report = {'pairs': [], 'contrast': []}
    for al in alphas:
        for n, c in colours:
            for k in kinds:
                report['contrast'].append({'colour': n, 'alpha': al, 'vision': k,
                                           'ratio': round(contrast(simulate(over(c, bg, al), k), simulate(bg, k)), 2)})
        for x in range(len(colours)):
            for y in range(x + 1, len(colours)):
                row = {'a': colours[x][0], 'b': colours[y][0], 'alpha': al}
                for k in kinds:
                    ca = simulate(over(colours[x][1], bg, al), k)
                    cb = simulate(over(colours[y][1], bg, al), k)
                    row[k] = round(de2000(lab(ca), lab(cb)), 1)
                row['worst'] = min(row[k] for k in kinds)
                row['verdict'] = 'SAME' if row['worst'] < 5 else 'needs a cue' if row['worst'] < 10 else 'ok'
                report['pairs'].append(row)
    if as_json:
        print(json.dumps(report, indent=1))
        return 0
    for al in alphas:
        print(f'\nPAIRS at alpha {al} over the background (dE00; < 5 the same, < 10 needs a non-colour cue):')
        print(f"  {'pair':32} {'typical':>8} {'protan':>8} {'deutan':>8} {'tritan':>8}  verdict")
        for r in report['pairs']:
            if r['alpha'] != al:
                continue
            print(f"  {r['a'] + ' / ' + r['b']:32} {r['typical']:8} {r['protanopia']:8} {r['deuteranopia']:8} {r['tritanopia']:8}  {r['verdict']}")
        print(f'  CONTRAST against the background at alpha {al} (WCAG; a mark wants 3:1):')
        for n, _ in colours:
            vals = [c for c in report['contrast'] if c['colour'] == n and c['alpha'] == al]
            print(f"    {n:14} " + '  '.join(f"{v['vision'][:6]} {v['ratio']:5}:1" for v in vals))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
