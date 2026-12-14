#!/usr/bin/env python3
"""Smaller texture bytes for the static web build, so it loads faster, with no visible loss (the lead, 2026-11-28:
textures were 118 MB of a 262 MB static build). Every image the export ships is one of project/assets' maps; this re-encodes them in place
and points the .bmat files at the new names.

  covers   The book-cover arrays (art/tools/cover_arrays.py's *_covers_*.bmat): each layer re-encoded from art's
           lossless source (art/textures/books/<id>[_unid]_<map>.png) at the layer's current size: base colour as
           WebP q84 (it was JPEG q90: about half the bytes at the same PSNR); normal and ORM as AVIF in GBR.
           The book set and every variant index stay as they are (only the layers' extensions change).
  kit      The tiling kit's normal and ORM maps (KIT_*_{normal,orm}.png, written by the engine importer as
           lossless PNG): AVIF in GBR at full size; --base also turns its base colour JPEGs to WebP q88.
           Every .bmat naming one is repointed.

Normal and ORM maps are never lossy WebP or JPEG (engine-audit and lighting, 2026-11-28): their 4:2:0 chroma
subsampling bleeds the packed channels into each other (the ORM's metal is a cover's gilt title: lossy WebP put
it out by up to ~100 levels in 255). They are AVIF coded in planar RGB (GBR, CICP matrix 0: each channel on its
own; see avif()) at a fraction of lossless WebP's bytes (cover ORM: ~3 MiB against 26 MiB). The engine decodes
AVIF off the main thread (createImageBitmap; Edge/Chrome 121+, Firefox 93+, Safari 16+). Needs ffmpeg with
libaom (MM_FFMPEG, else PATH).
  materials  The surface values of art/textures/surface.json (lighting's material polish) written into every
           imported .bmat by its source material: sheen and clearcoat scalars, a flat material's own colour, metal
           and roughness, and the brass maps re-toned to the HUD's gilt (#CBA040) at roughness ~0.38, metal 1.
           Measured against the files each time, so running it again changes nothing.
  report   Bytes by family.

    python art/tools/compress_textures.py report [--assets DIR]
    python art/tools/compress_textures.py covers [--assets DIR]
    python art/tools/compress_textures.py kit [--assets DIR]

The cover arrays keep their sizes: a cover is read in the hand at about 0.45 m, where a 0.2 m board is ~460 px
tall on a 1080p screen (vertical FOV 50 deg), so 512 px layers are not more than shows.
"""
import argparse
import glob
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
REPO = os.path.dirname(ART)
ASSETS = os.path.join(REPO, 'project', 'assets')
BOOKS = os.path.join(ART, 'textures', 'books')
Q = {'base': 84, 'normal': 80, 'orm': 80, 'emissive': 85, 'kit': 85, 'kit_base': 88}
EXT = {'base': '.webp', 'normal': '.avif', 'orm': '.avif', 'emissive': '.webp'}
BLANKS = {'SM_Book_Octavo': 'blank_o', 'SM_Book_Quarto': 'blank_q', 'SM_Book_Folio': 'blank_f',
          'SM_Book_Scroll': 'blank_s', 'SM_Book_Tablet': 'blank_t', 'SM_Book_CaseBox': 'blank_cb',
          'SM_Book_CaseRound': 'blank_cr'}


def webp(im, quality):
    b = io.BytesIO()
    im.save(b, 'WEBP', quality=quality, method=6)
    return b.getvalue()


FFMPEG = os.environ.get('MM_FFMPEG') or shutil.which('ffmpeg') or os.path.expanduser(
    r'~\AppData\Local\Microsoft\WinGet\Packages\Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe\ffmpeg-9.0-full_build\bin\ffmpeg.exe')
CRF = 24        # libaom constant quality for the data maps (lower is finer)


def avif(im, quality=None):
    """A data map (normal, ORM) as AVIF coded in planar RGB (GBR: CICP matrix 0, full range, no ICC), so each
    channel is coded on its own (lighting, 2026-11-28): 4:4:4 alone still mixes R, G and B through YCbCr before
    quantising, and the roughness leaked into the metal. libaom through ffmpeg (Pillow can't set the matrix).
    Cover ORM, worst metal error: ~31 of 255 in YCbCr 4:4:4, mostly 0-1 here (16 at worst), at fewer bytes."""
    with tempfile.TemporaryDirectory() as td:
        src, dst = os.path.join(td, 'src.png'), os.path.join(td, 'out.avif')
        im.convert('RGB').save(src)
        subprocess.run([FFMPEG, '-y', '-loglevel', 'error', '-i', src, '-c:v', 'libaom-av1', '-still-picture', '1',
                        '-pix_fmt', 'gbrp', '-crf', str(CRF), '-cpu-used', '4', '-colorspace', 'rgb',
                        '-color_primaries', 'bt709', '-color_trc', 'iec61966-2-1', '-color_range', 'pc', dst], check=True)
        return open(dst, 'rb').read()


def encode(im, kind, quality):
    return avif(im, quality) if EXT[kind] == '.avif' else webp(im, quality)


def family(f):
    if f.startswith('cover_') or '_covers_blank' in f:
        return 'covers'
    if f.startswith('KIT_'):
        return 'kit ' + ('normal/orm' if re.search(r'_(normal|orm)(_[0-9a-f]{8})?\.', f) else 'other')
    if f.startswith('bind_'):
        return 'spine atlases'
    return 'other'


def report(assets):
    tot = {}
    for f in os.listdir(assets):
        if re.search(r'\.(png|jpe?g|webp|avif)$', f, re.I):
            k = family(f)
            n, s = tot.get(k, (0, 0))
            tot[k] = (n + 1, s + os.path.getsize(os.path.join(assets, f)))
    for k, (n, s) in sorted(tot.items(), key=lambda kv: -kv[1][1]):
        print(f'{k:16s} {n:5d} files {s / 2**20:7.1f} MiB')
    print(f"{'all':16s} {sum(n for n, _ in tot.values()):5d} files {sum(s for _, s in tot.values()) / 2**20:7.1f} MiB")
    return tot


def cover_source(name, kind):
    """art/textures/books/<id>[_unid]_<map>.png for a layer name (cover_<id>[_unid][_map].ext), or a blank's."""
    stem = re.sub(r'(_normal|_orm|_emissive)?\.(jpg|webp|png|avif)$', '', name)
    m = re.match(r'(SM_Book_[A-Za-z]+)_covers_blank', stem)
    if m:
        src = BLANKS[m.group(1)]
    elif stem.startswith('cover_'):
        src = stem[len('cover_'):]
    else:
        return None
    p = os.path.join(BOOKS, f'{src}_{"basecolor" if kind == "base" else kind}.png')
    return p if os.path.exists(p) else None


def covers(assets):
    done, before, after, missing = {}, 0, 0, []
    for bp in sorted(glob.glob(os.path.join(assets, '*_covers_*.bmat'))):
        m = json.load(open(bp, encoding='utf-8'))
        changed = False
        for key, kind in (('base_maps', 'base'), ('normal_maps', 'normal'), ('orm_maps', 'orm'), ('emissive_maps', 'emissive')):
            names = m.get(key) or []
            for i, name in enumerate(names):
                new = re.sub(r'\.(jpg|png|webp|avif)$', EXT[kind], name)
                if name not in done:
                    path = os.path.join(assets, name)
                    if not os.path.exists(path):
                        if os.path.exists(os.path.join(assets, new)):
                            done[name] = new
                        else:
                            missing.append(name)
                            continue
                    else:
                        with Image.open(path) as cur:
                            size = cur.size
                            cur_rgb = cur.convert('RGB')
                        src = cover_source(name, kind)
                        if kind == 'emissive' or src is None:     # the shared black layer, glow layers: from the file
                            im = cur_rgb
                            data = encode(im, kind, Q[kind]) if not name.endswith('noglow_emissive.webp') else open(path, 'rb').read()
                        else:
                            im = Image.open(src).convert('RGB').resize(size, Image.LANCZOS)
                            data = encode(im, kind, Q[kind])
                        old = os.path.getsize(path)
                        if kind in ('base', 'emissive') and new == name and len(data) >= old:   # already as small
                            data = open(path, 'rb').read()
                        before += old
                        after += len(data)
                        open(os.path.join(assets, new), 'wb').write(data)
                        if new != name:
                            os.remove(path)
                        done[name] = new
                if done.get(name, name) != name:
                    names[i] = done[name]
                    changed = True
        if changed:
            with open(bp, 'w', encoding='utf-8', newline='\n') as f:
                json.dump(m, f, indent=1)
    print(f'covers: {len(done)} layers, {before / 2**20:.1f} -> {after / 2**20:.1f} MiB; missing {missing[:5]}')
    return before, after


def kit(assets, base=False):
    ren, before, after = {}, 0, 0
    for f in sorted(os.listdir(assets)):
        m = re.search(r'_(normal|orm)(_[0-9a-f]{8})?\.png$', f)
        b = base and re.search(r'_base(_[0-9a-f]{8})?\.jpg$', f)
        if f.startswith('KIT_') and (m or b):
            p = os.path.join(assets, f)
            with Image.open(p) as im:
                data = avif(im.convert('RGB'), Q['kit']) if m else webp(im.convert('RGB'), Q['kit_base'])
            new = f.rsplit('.', 1)[0] + ('.avif' if m else '.webp')
            before += os.path.getsize(p)
            after += len(data)
            open(os.path.join(assets, new), 'wb').write(data)
            os.remove(p)
            ren[f] = new
    n = 0
    for bp in glob.glob(os.path.join(assets, '*.bmat')):
        raw = open(bp, 'rb').read().decode('utf-8')
        out = raw
        for old, new in ren.items():
            out = out.replace('"' + old + '"', '"' + new + '"')
        if out != raw:
            open(bp, 'wb').write(out.encode('utf-8'))
            n += 1
    print(f'kit: {len(ren)} maps, {before / 2**20:.1f} -> {after / 2**20:.1f} MiB; {n} .bmat repointed')
    return before, after


SURFACE = os.path.join(ART, 'textures', 'surface.json')


def _lin(c):
    c = np.asarray(c, np.float64) / 255.0
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def _srgb(x):
    x = np.clip(x, 0, 1)
    return np.where(x <= 0.0031308, x * 12.92, 1.055 * x ** (1 / 2.4) - 0.055) * 255.0


def _save_like(path, arr):
    """Write `arr` (uint8 RGB) back to `path` in its own encoding."""
    im = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8))
    ext = path.rsplit('.', 1)[1].lower()
    if ext == 'avif':
        data = avif(im)
    elif ext == 'webp':
        data = webp(im, Q['kit_base'])
    else:
        b = io.BytesIO()
        im.save(b, 'JPEG' if ext in ('jpg', 'jpeg') else 'PNG', **({'quality': 88} if ext in ('jpg', 'jpeg') else {}))
        data = b.getvalue()
    open(path, 'wb').write(data)


def materials(assets):
    table = {k: v for k, v in json.load(open(SURFACE, encoding='utf-8')).items() if not k.startswith('_')}
    done_maps, n, toned = set(), 0, []
    by_asset = json.load(open(SURFACE, encoding='utf-8')).get('_by_asset', {})
    for bp in sorted(glob.glob(os.path.join(assets, '*.bmat'))):
        m = json.load(open(bp, encoding='utf-8'))
        src = (m.get('source') or '').split(':')[-1].strip()
        asset = re.sub(r'-\d+$', '', os.path.splitext(os.path.basename(bp))[0])
        v = dict(table.get(src) or {}, **by_asset.get(asset, {}).get(src, {}))
        if not v:
            continue
        new = dict(m)
        for k in ('sheen', 'sheen_tint', 'clearcoat', 'clearcoat_roughness', 'metallic', 'roughness', 'emissive_strength',
                  'emissive_sky', 'opacity'):
            if k in v:
                new[k] = v[k]
        if 'base_srgb' in v:
            h = v['base_srgb']
            new['base_color'] = [round(float(c), 4) for c in _lin([int(h[i:i + 2], 16) for i in (1, 3, 5)])]
        if 'tone_srgb' in v:
            new['metallic'], new['roughness'] = 1.0, 1.0          # the maps carry them
            for key, kind in (('base_map', 'base'), ('orm_map', 'orm')):
                f = m.get(key)
                if not f or f in done_maps or not os.path.exists(os.path.join(assets, f)):
                    continue
                path = os.path.join(assets, f)
                with Image.open(path) as im:
                    a = np.asarray(im.convert('RGB'), np.float64)
                if kind == 'base':                                 # scale in linear light to the target mean
                    h = v['tone_srgb']
                    lin = _lin(a)
                    k_ = _lin([int(h[i:i + 2], 16) for i in (1, 3, 5)]) / np.maximum(lin.mean((0, 1)), 1e-6)
                    if np.abs(k_ - 1).max() > 0.08:                  # past re-encode drift only
                        _save_like(path, _srgb(lin * k_))
                        toned.append(f)
                else:                                              # roughness mean, metal filled
                    g = a[..., 1] / 255.0
                    s_ = v['roughness_mean'] / max(g.mean(), 1e-6)
                    if abs(s_ - 1) > 0.05 or a[..., 2].mean() < 255 * v['metal'] - 4:
                        a[..., 1] = np.clip(g * s_, 0, 1) * 255
                        a[..., 2] = 255 * v['metal']
                        _save_like(path, a)
                        toned.append(f)
                done_maps.add(f)
        if new != m:
            with open(bp, 'w', encoding='utf-8', newline='\n') as fh:
                fh.write(json.dumps(new, indent=2) + '\n')
            n += 1
    print(f'materials: {n} .bmat updated; maps re-toned: {toned}')
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('cmd', choices=('report', 'covers', 'kit', 'materials'))
    ap.add_argument('--assets', default=ASSETS)
    ap.add_argument('--base', action='store_true', help='kit: the base colour JPEGs to WebP too')
    a = ap.parse_args()
    if a.cmd == 'kit':
        return kit(a.assets, a.base) and 0
    {'report': report, 'covers': covers, 'materials': materials}[a.cmd](a.assets)


if __name__ == '__main__':
    sys.exit(main())
