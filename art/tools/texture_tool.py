#!/usr/bin/env python3
"""Manuscript Mastery texture tool: generated painterly sources -> game maps.

Every material starts as one ElevenLabs-generated base-colour image in
art/textures/source/. This tool turns it into the set the Bliss material asset
reads (docs/art-pipeline.md):

    <name>_basecolor.png   tileable albedo (sRGB)
    <name>_normal.png      tangent-space normal, OpenGL/glTF convention (+Y up)
    <name>_orm.png         R = 1 (no baked AO since 2026-12-07), G = roughness, B = metalness
                           (glTF metallicRoughness packing; R is ignored there)

Commands
    seam     report how seamless each source already is (wrap-edge error vs
             interior error; ~1.0 means the wrap is invisible)
    build    make tileable + derive normal/ORM for every material in
             art/textures/materials.json
    sheet    write a contact sheet (each material tiled 2x2) for review

Only Pillow and numpy are needed (both already used by the Bliss importer).
"""
import argparse
import json
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # art/
TEX = os.path.join(ROOT, 'textures')


# ---------------------------------------------------------------- helpers --
def load_rgb(path):
    return np.asarray(Image.open(path).convert('RGB'), dtype=np.float32) / 255.0


def save_rgb(arr, path):
    Image.fromarray(np.clip(arr * 255.0 + 0.5, 0, 255).astype(np.uint8)).save(path, optimize=True)


def luminance(a):
    return a[..., 0] * 0.2126 + a[..., 1] * 0.7152 + a[..., 2] * 0.0722


def seam_ratio(a):
    """Wrap-edge discontinuity / typical neighbour difference, per axis.

    1.0 = the wrap is as smooth as any interior column pair (seamless).
    2+  = a visible seam when the texture repeats.
    """
    out = {}
    for axis, name in ((1, 'x'), (0, 'y')):
        d = np.abs(np.diff(a, axis=axis)).mean()
        first = np.take(a, 0, axis=axis)
        last = np.take(a, -1, axis=axis)
        wrap = np.abs(first - last).mean()
        out[name] = float(wrap / max(d, 1e-6))
    return out


def gaussian(a, radius):
    """Gaussian blur by FFT. The FFT treats the image as periodic, so the blur
    wraps across the tile edges and derived maps stay seamless for free."""
    if radius <= 0:
        return a
    h, w = a.shape[:2]
    fy = np.fft.fftfreq(h)[:, None]
    fx = np.fft.fftfreq(w)[None, :]
    kernel = np.exp(-2.0 * (np.pi ** 2) * (radius ** 2) * (fx ** 2 + fy ** 2))
    if a.ndim == 2:
        return np.real(np.fft.ifft2(np.fft.fft2(a) * kernel)).astype(np.float32)
    return np.stack([gaussian(a[..., c], radius) for c in range(a.shape[2])], axis=-1)


def make_tileable(a, band=0.18):
    """Cross-fade the image with its half-offset copy.

    The offset copy wraps perfectly at the borders (its seam sits in the
    middle); the original is clean in the middle. A smooth mask keeps the
    offset copy near the borders and the original in the centre, so the
    result wraps with no seam. `band` is the blend width as a fraction of
    the tile. Painterly sources hide the cross-fade well; photographic ones
    would ghost.
    """
    h, w = a.shape[:2]
    shifted = np.roll(np.roll(a, h // 2, axis=0), w // 2, axis=1)

    def ramp(n):
        t = np.abs(np.linspace(-1.0, 1.0, n))          # 1 at edges, 0 at centre
        lo = 1.0 - 2.0 * band
        m = np.clip((t - lo) / max(1.0 - lo, 1e-6), 0, 1)
        return m * m * (3 - 2 * m)                     # smoothstep

    mx, my = ramp(w), ramp(h)
    mask = np.maximum(mx[None, :], my[:, None])[..., None]
    return shifted * mask + a * (1.0 - mask)


def height_from_albedo(a, detail_radius, broad_radius):
    """Painterly albedo -> plausible height.

    Painted textures put light on raised edges and dark in crevices, so
    luminance is a decent height proxy once the large-scale colour drift is
    removed (high-pass) and the brush noise is softened (low-pass).
    """
    lum = luminance(a)
    fine = gaussian(lum, detail_radius)
    broad = gaussian(lum, broad_radius)
    hgt = fine - broad
    hgt = (hgt - hgt.min()) / max(hgt.max() - hgt.min(), 1e-6)
    return hgt


def normal_from_height(hgt, strength):
    dx = (np.roll(hgt, -1, axis=1) - np.roll(hgt, 1, axis=1)) * 0.5
    dy = (np.roll(hgt, -1, axis=0) - np.roll(hgt, 1, axis=0)) * 0.5
    nx = -dx * strength
    ny = dy * strength          # image rows grow downward; glTF wants +Y up
    nz = np.ones_like(hgt)
    n = np.stack([nx, ny, nz], axis=-1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return n * 0.5 + 0.5


def occlusion_from_height(hgt, radius, amount):
    cav = gaussian(hgt, radius) - hgt                   # >0 in crevices
    cav = np.clip(cav / max(cav.max(), 1e-6), 0, 1)
    return 1.0 - cav * amount


def roughness_map(a, hgt, lo, hi, invert_lum):
    """Material roughness range [lo, hi], modulated by the painting.

    invert_lum: brighter = smoother (worn, polished highlights, e.g. brass,
    leather rub marks). Otherwise crevices (low height) read rougher (dust).
    """
    lum = luminance(a)
    lum = (lum - lum.min()) / max(lum.max() - lum.min(), 1e-6)
    t = (1.0 - lum) if invert_lum else (1.0 - hgt)
    t = gaussian(t, 1.5)
    return lo + (hi - lo) * t


def derived_source(m):
    """Materials made from another source with no new generation.
    '@chequer:<material>': black-and-white marble squares, n x n per tile,
    painted from that material's built base colour (so it keeps the brush)."""
    kind, base = m['source'][1:].split(':')
    if kind not in ('chequer', 'tone', 'desat'):
        raise ValueError(m['source'])
    b = load_rgb(os.path.join(TEX, 'materials', base + '_basecolor.png'))
    if kind == 'desat':
        # '@desat:<material>': that material's base colour with its chroma scaled by `saturation` (and its value by
        # `value`, default 1): the same grain, quieter (lighting, 2026-11-28: Flett's sea-chest read orange under lamps)
        y = luminance(b)[..., None]
        out = (y + (b - y) * m.get('saturation', 0.8)) * m.get('value', 1.0)
        return np.clip(out, 0, 1).astype(np.float32)
    lum = luminance(b)
    lum = (lum - lum.mean()) / max(lum.std(), 1e-6)
    h, w = lum.shape
    if kind == 'tone':
        # '@tone:<material>': that material's built base colour re-toned to `tone` (hex), its own light and dark kept at
        # `contrast` (std, 0..1 of value) so the brush, grain or joints survive (the epilogue wing's limewash and deal)
        t = np.array([int(m['tone'][i:i + 2], 16) / 255 for i in (1, 3, 5)], np.float32)
        out = t[None, None, :] * (1 + lum[..., None] * m.get('contrast', 0.08))
        return np.clip(out, 0, 1).astype(np.float32)
    n = m.get('squares', 2)
    yy, xx = np.mgrid[0:h, 0:w]
    cell = (((yy * n) // h + (xx * n) // w) % 2).astype(np.float32)
    dark = np.array([0.16, 0.15, 0.14]) + lum[..., None] * 0.035
    light = np.array([0.86, 0.83, 0.77]) + lum[..., None] * 0.05
    out = dark * cell[..., None] + light * (1 - cell[..., None])
    # veining: soft diagonal streaks from the source's own low frequencies
    vein = np.clip(gaussian(lum, 6) * 0.06, -0.08, 0.08)[..., None]
    out = out + vein * (1 - cell[..., None]) - vein * cell[..., None] * 0.5
    gx = np.minimum((xx * n) % w, w - (xx * n) % w) < max(2, w // 256)
    gy = np.minimum((yy * n) % h, h - (yy * n) % h) < max(2, h // 256)
    out[gx | gy] *= 0.55                                   # grout lines
    return np.clip(out, 0, 1).astype(np.float32)


# --------------------------------------------------------------- commands --
def load_materials():
    with open(os.path.join(TEX, 'materials.json'), encoding='utf-8') as f:
        return json.load(f)


def cmd_seam(args):
    files = args.files or sorted(
        os.path.join(TEX, 'source', f) for f in os.listdir(os.path.join(TEX, 'source'))
        if f.lower().endswith('.png'))
    rows = []
    for p in files:
        r = seam_ratio(load_rgb(p))
        rows.append((os.path.basename(p), r['x'], r['y']))
        print(f"{os.path.basename(p):32s} wrap-x {r['x']:5.2f}  wrap-y {r['y']:5.2f}")
    return rows


def cmd_build(args):
    mats = load_materials()
    out_dir = os.path.join(TEX, 'materials')
    os.makedirs(out_dir, exist_ok=True)
    report = {}
    for name, m in mats['materials'].items():
        if args.only and name not in args.only:
            continue
        if m.get('generated'):                         # made by its own script (e.g. art/tools/rm_textures.py), not from a source
            continue
        if m['source'].startswith('@'):
            src = derived_source(m)
            m = dict(m, make_tileable=False)
        else:
            src = load_rgb(os.path.join(TEX, 'source', m['source']))
        before = seam_ratio(src)
        if m.get('make_tileable', True):
            base = make_tileable(src, m.get('blend_band', 0.18))
        else:
            base = src
        after = seam_ratio(base)
        if m.get('tone_to'):
            # the mean re-toned in linear light to a set colour (lighting, 2026-11-28: the room's brass and the HUD's
            # gilt #CBA040 read as one metal; art/textures/surface.json)
            h = m['tone_to']
            lin = np.where(base <= 0.04045, base / 12.92, ((base + 0.055) / 1.055) ** 2.4)
            t = np.array([int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)])
            t = np.where(t <= 0.04045, t / 12.92, ((t + 0.055) / 1.055) ** 2.4)
            lin = np.clip(lin * (t / np.maximum(lin.reshape(-1, 3).mean(0), 1e-6)), 0, 1)
            base = np.where(lin <= 0.0031308, lin * 12.92, 1.055 * lin ** (1 / 2.4) - 0.055).astype(np.float32)
        size = m.get('size', mats['defaults']['size'])
        if base.shape[0] != size:
            base = np.asarray(Image.fromarray((base * 255).astype(np.uint8)).resize(
                (size, size), Image.LANCZOS), dtype=np.float32) / 255.0
        hgt = height_from_albedo(base, m.get('detail_radius', 1.2), m.get('broad_radius', 24))
        nrm = normal_from_height(hgt, m.get('normal_strength', 6.0))
        # no AO (design ruling, 2026-12-07: no baked lighting): ORM.R is white; ao_radius / ao_amount are ignored
        ao = np.ones_like(hgt)
        rlo, rhi = m['roughness']
        rough = roughness_map(base, hgt, rlo, rhi, m.get('rough_from_lum', False))
        metal = np.full_like(hgt, float(m.get('metal', 0.0)))
        if m.get('metal_mask_from_sat'):
            # verdigris/tarnish (low-saturation or greenish) is not bare metal
            mx_, mn_ = base.max(axis=-1), base.min(axis=-1)
            sat = (mx_ - mn_) / np.maximum(mx_, 1e-6)
            green = np.clip((base[..., 1] - base[..., 0]) * 6.0, 0, 1)
            metal = np.clip(metal * np.clip(sat * 2.5, 0, 1) * (1 - green), 0, 1)
        orm = np.stack([ao, rough, metal], axis=-1)
        stem = os.path.join(out_dir, name)
        save_rgb(base, stem + '_basecolor.png')
        save_rgb(nrm, stem + '_normal.png')
        save_rgb(orm, stem + '_orm.png')
        if m.get('emissive_from') == 'ember':
            # glowing cracks: saturated orange-red pixels become emission
            r, g, b = base[..., 0], base[..., 1], base[..., 2]
            mask = np.clip((r - 0.45) * 4, 0, 1) * np.clip((r - g - 0.2) * 4, 0, 1) * np.clip((0.35 - b) * 4, 0, 1)
            save_rgb(base * gaussian(mask, 0.8)[..., None], stem + '_emissive.png')
        report[name] = {'source': m['source'],
                        'seam_before': before, 'seam_after': seam_ratio(base),
                        'size': size}
        print(f"{name:14s} seam {before['x']:.2f}/{before['y']:.2f} -> "
              f"{after['x']:.2f}/{after['y']:.2f}  -> {os.path.relpath(stem, ROOT)}_*.png")
    with open(os.path.join(out_dir, 'build_report.json'), 'w', encoding='utf-8') as f:
        json.dump(report, f, indent=2)


def _font(size):
    for p in (os.path.join(ROOT, 'fonts', 'ebgaramond', 'EBGaramond[wght].ttf'),):
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def cmd_sheet(args):
    """Each tile shows the texture repeated 2x2 at half size, so seams show."""
    if args.source:
        files = sorted(os.path.join(TEX, 'source', f)
                       for f in os.listdir(os.path.join(TEX, 'source')) if f.endswith('.png'))
        labels = [os.path.basename(f)[:-4] for f in files]
    else:
        mats = load_materials()['materials']
        files, labels = [], []
        for name in mats:
            for kind in args.kinds.split(','):
                files.append(os.path.join(TEX, 'materials', f'{name}_{kind}.png'))
                labels.append(f'{name} {kind}')
    cell = args.cell
    cols = args.cols
    rows = (len(files) + cols - 1) // cols
    sheet = Image.new('RGB', (cols * cell, rows * (cell + 28)), (24, 20, 18))
    draw = ImageDraw.Draw(sheet)
    font = _font(18)
    for i, (f, lab) in enumerate(zip(files, labels)):
        im = Image.open(f).convert('RGB').resize((cell // 2, cell // 2), Image.LANCZOS)
        tile = Image.new('RGB', (cell, cell))
        for ty in range(2):
            for tx in range(2):
                tile.paste(im, (tx * cell // 2, ty * cell // 2))
        x, y = (i % cols) * cell, (i // cols) * (cell + 28)
        sheet.paste(tile, (x, y + 28))
        draw.text((x + 6, y + 4), lab, fill=(230, 214, 180), font=font)
    sheet.save(args.out)
    print('wrote', args.out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    s = sub.add_parser('seam'); s.add_argument('files', nargs='*')
    b = sub.add_parser('build'); b.add_argument('--only', nargs='*')
    c = sub.add_parser('sheet')
    c.add_argument('--out', required=True)
    c.add_argument('--source', action='store_true', help='sheet the raw sources instead')
    c.add_argument('--kinds', default='basecolor')
    c.add_argument('--cell', type=int, default=384)
    c.add_argument('--cols', type=int, default=4)
    args = ap.parse_args()
    {'seam': cmd_seam, 'build': cmd_build, 'sheet': cmd_sheet}[args.cmd](args)


if __name__ == '__main__':
    sys.exit(main())
