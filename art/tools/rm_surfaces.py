#!/usr/bin/env python3
"""THE REACTION MASS ROOM'S SURFACES FROM TRIPO STUDIO IMAGES (replacing rm_textures.py's script-drawn walls, floor, ceiling
and gunmetal). Each source is a flat, straight-on 1024 px texture image made in Tripo Studio's image generator from a written
description (art/textures/sources/rm/<surface>_<n>.png); this tool only makes it tile and derives the other two maps:

  - the low-frequency light Tripo bakes in (a bright middle, dark corners) is evened out, so a tile does not pulse when repeated
  - the right and bottom BAND px are cross-faded into the left and top, so the image wraps (the result is cropped to N - BAND,
    then resized back to N)
  - normal: from a height read off the luminance (dark seams and dirt sit low), the kit's convention (glTF +Y)
  - ORM: R 255 (no baked occlusion, the 12-07 ruling), G roughness and B metal, per surface from the luminance and saturation

Writes project/assets/KIT_MM_rm_<surface>[_<v>]_{base.jpg,normal.png,orm.png}: variant a keeps the old names (so every
piece that wears rm_<surface> today takes it), b and c are new.

  python art/tools/rm_surfaces.py SRC_DIR [surface ...]"""
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, 'project', 'assets')
N, NM = 1024, 512                    # base 1024; the normal and ORM at 512
BAND = 112
# surface -> (its map name, the sources in variant order a b c (the deck has one: its sources' diamonds and plate joints differ), flatten, normal strength, rough lo-hi, metal (paint, bare))
SURF = {
    'concrete': ('rm_concrete', ['concrete2_0'], 0.55, 2.5, (0.7, 0.95), (0.0, 0.0)),
    'deckplate': ('rm_deckplate', ['deckplate_1'], 0.8, 3.0, (0.3, 0.85), (0.65, 0.65)),
    'ribbed': ('rm_ribbed', ['ribbed_0'], 0.5, 3.5, (0.45, 0.9), (0.5, 0.5)),
    'gunmetal': ('rm_gunmetal', ['gunmetal_1', 'gunmetal_2', 'gunmetal_3'], 0.5, 2.0, (0.4, 0.85), (0.35, 0.95)),
    # (concrete and ribbed keep variant a only: the buttress wears them; the room's walls and ceiling no longer do)
    # (2026-12-23: worn, aged future tech in place of the concrete and the ribbed ceiling: stencilled alloy hull panels on the
    #  walls, a dark grille grid with lit panels overhead)
    # (later: both remade clean, with no lettering at all, tiled at panel scale (4 m); wear comes from the material's wear
    #  layer, in world space, not from the image)
    'wallpanel': ('rm_wallpanel', ['wallpanel_1'], 0.55, 2.5, (0.45, 0.9), (0.3, 0.9)),
    'ceilgrille': ('rm_ceilgrille', ['ceilgrille_1'], 0.5, 3.0, (0.4, 0.85), (0.45, 0.9)),
}
# surfaces whose Tripo image already tiles (its edges meet): no cross-fade at the edges, which would only lay faded half-seams
# and doubled rivet rows over each other near every tile edge; the image is used as Tripo made it, tile for tile
NOWRAP = {'wallpanel', 'ceilgrille'}


def blur(a, r):                                  # a wrapping Gaussian (the image tiles), in the Fourier domain
    fy = np.fft.fftfreq(a.shape[0])[:, None]; fx = np.fft.fftfreq(a.shape[1])[None, :]
    return np.real(np.fft.ifft2(np.fft.fft2(a) * np.exp(-2 * (np.pi * r) ** 2 * (fx * fx + fy * fy)))).astype(np.float32)


def even_light(rgb, k):
    lum = rgb.mean(-1)
    low = blur(lum, 96)
    gain = (lum.mean() / np.maximum(low, 1e-3)) ** k
    return np.clip(rgb * gain[..., None], 0, 1)


def wrap(a):
    n = a.shape[0] - BAND
    t = np.linspace(0, 1, BAND, dtype=np.float32)
    t = t * t * (3 - 2 * t)
    x = a[:, :n].copy()
    x[:, :BAND] = a[:, :BAND] * t[None, :, None] + a[:, n:] * (1 - t[None, :, None])
    y = x[:n].copy()
    y[:BAND] = x[:BAND] * t[:, None, None] + x[n:] * (1 - t[:, None, None])
    return y


def resize(a, n):
    return np.asarray(Image.fromarray((np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8)).resize((n, n), Image.LANCZOS), np.float32) / 255


def build(src_dir, surface):
    sys.path.insert(0, HERE)
    from texture_tool import normal_from_height
    name, srcs, flat, strength, rough, metal = SURF[surface]
    for v, s in zip('abc', srcs):
        rgb = np.asarray(Image.open(os.path.join(src_dir, s + '.png')).convert('RGB'), np.float32) / 255
        rgb = resize(even_light(rgb, flat) if surface in NOWRAP else wrap(even_light(rgb, flat)), N)
        lum = rgb.mean(-1)
        sat = rgb.max(-1) - rgb.min(-1)
        small = resize(rgb, NM)
        sl = small.mean(-1)
        hgt = blur(sl, 1.2)
        hgt = (hgt - hgt.mean()) / max(hgt.std(), 1e-3)
        nrm = normal_from_height(hgt * 0.06, strength)
        bare = np.clip((sl - 0.45) * 4, 0, 1) * np.clip(1 - (small.max(-1) - small.min(-1)) * 6, 0, 1)   # bright and grey: bare steel
        r = rough[1] - (rough[1] - rough[0]) * np.clip(1 - sl * 1.4, 0, 1) * 0.6 - bare * 0.25
        m = metal[0] + (metal[1] - metal[0]) * bare
        orm = np.stack([np.ones_like(sl), np.clip(r, 0.05, 1), np.clip(m, 0, 1)], -1)
        stem = 'KIT_MM_' + name + ('' if v == 'a' else '_' + v)
        Image.fromarray((rgb * 255 + 0.5).astype(np.uint8)).save(os.path.join(OUT, stem + '_base.jpg'), quality=88)
        for kind, a in (('normal', nrm), ('orm', orm)):
            Image.fromarray((np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8)).save(os.path.join(OUT, f'{stem}_{kind}.png'), optimize=True)
        print(surface, v, s, stem, f'lum {lum.mean():.2f} sat {sat.mean():.2f}')


if __name__ == '__main__':
    for s in sys.argv[2:] or SURF:
        build(sys.argv[1], s)
