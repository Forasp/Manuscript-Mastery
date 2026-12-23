#!/usr/bin/env python3
"""THE REACTION MASS ROOM'S WORN SURFACES, made here (numpy, tileable by construction: every noise is filtered in the
Fourier domain, so it wraps). The author's ruling on the first samples: "polished and perfect ... lack the worn grunge";
so wear is the point of each map, not a finish on it:

  rm_concrete   off-white concrete wall panels (2 x 1 m): recessed seams packed with grime, water and rust streaks run
                down from the seams and bolt holes, stains, cracks, a patched repair, chipped arrises
  rm_deckplate  dark steel deck plates (1 m): dirt in the joints, scuffs and scratches to bare steel, wet-looking patches
                (low roughness), rust round the bolts
  rm_deckplate_red  the same with a red inlay band, worn through to the steel where feet go
  rm_darkmetal  the case backs and boards: dark grimy steel, no pale chips
  rm_gunmetal   painted gunmetal: the paint chipped and scraped to bare steel, rust streaks, grime, dents
  rm_ribbed     the ceiling's ribbed steel panels: soot between the ribs, rust lines, grime

Writes art/textures/materials/<name>_{basecolor,normal,orm}.png (ORM.R white: no baked AO, the 12-07 ruling).
materials.json carries each with "generated": this file, so texture_tool.py build leaves them alone.

  python art/tools/rm_textures.py [name ...]"""
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, 'art', 'textures', 'materials')
N = 1024


def noise(scale, seed, aniso=(1.0, 1.0)):
    """Tileable noise, features about `scale` px across (aniso stretches x, y), mean 0, std 1."""
    rng = np.random.default_rng(seed)
    w = rng.standard_normal((N, N))
    fy = np.fft.fftfreq(N)[:, None] * aniso[1]
    fx = np.fft.fftfreq(N)[None, :] * aniso[0]
    f = np.sqrt(fx ** 2 + fy ** 2)
    g = np.exp(-(f * scale) ** 2 * 2.0)
    r = np.real(np.fft.ifft2(np.fft.fft2(w) * g))
    return (r - r.mean()) / (r.std() + 1e-9)


def fbm(scale, seed, octaves=5, aniso=(1.0, 1.0)):
    out, amp, tot = np.zeros((N, N)), 1.0, 0.0
    for o in range(octaves):
        out += noise(scale / 2 ** o, seed + o, aniso) * amp
        tot += amp
        amp *= 0.55
    return out / tot


def blur(a, r):
    fy = np.fft.fftfreq(N)[:, None]
    fx = np.fft.fftfreq(N)[None, :]
    g = np.exp(-(fx ** 2 + fy ** 2) * (2 * np.pi * r) ** 2 / 2)
    return np.real(np.fft.ifft2(np.fft.fft2(a) * g))


def smooth(a, lo, hi):
    t = np.clip((a - lo) / (hi - lo), 0, 1)
    return t * t * (3 - 2 * t)


def hexc(h):
    return np.array([int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)])


def mix(a, b, t):
    t = t[..., None] if np.ndim(t) == 2 else t
    return a * (1 - t) + b * t


def seams(period_x, period_y, width):
    """Distance in px to the nearest seam line of a grid (lines at multiples of the periods), wrapped."""
    y, x = np.mgrid[0:N, 0:N]
    dx = np.abs(((x + period_x / 2) % period_x) - period_x / 2) if period_x else np.full((N, N), 1e9)
    dy = np.abs(((y + period_y / 2) % period_y) - period_y / 2) if period_y else np.full((N, N), 1e9)
    return np.minimum(dx, dy)


def streaks(seed, density, length):
    """Streaks hanging down from random sources (rows grow downward): each a thin column fading over ~length px."""
    rng = np.random.default_rng(seed)
    out = np.zeros((N, N))
    for _ in range(density):
        x, y = rng.integers(0, N, 2)
        w = int(rng.integers(1, 6))
        L = int(rng.uniform(0.4, 1.6) * length)
        k = rng.uniform(0.35, 1.0)
        rows = (y + np.arange(L)) % N
        fade = k * (1 - np.arange(L) / L) ** 1.5
        for dx in range(-w, w + 1):
            c = (x + dx) % N
            out[rows, c] = np.maximum(out[rows, c], fade * (1 - abs(dx) / (w + 1)))
    wob = 0.6 + 0.4 * smooth(noise(12, seed + 9, (1.0, 0.1)), -1, 1)
    return np.clip(blur(out, 1.0) * wob, 0, 1)


def cracks(seed, count, length):
    rng = np.random.default_rng(seed)
    m = np.zeros((N, N))
    for _ in range(count):
        x, y = rng.uniform(0, N, 2)
        a = a0 = rng.uniform(0, 2 * np.pi)
        for _s in range(length):
            a += rng.normal(0, 0.45) - (a - a0) * 0.08
            x, y = (x + np.cos(a) * 1.5) % N, (y + np.sin(a) * 1.5) % N
            m[int(y), int(x)] = 1
            if rng.random() < 0.01:                   # a branch
                a += rng.choice((-1, 1)) * 0.9
    return np.clip(blur(m, 0.7) * 3, 0, 1)


def scratches(seed, count, maxlen, bright=1.0):
    rng = np.random.default_rng(seed)
    m = np.zeros((N, N))
    for _ in range(count):
        x, y = rng.uniform(0, N, 2)
        a = rng.uniform(0, np.pi)
        L = rng.uniform(8, maxlen)
        for t in np.arange(0, L, 0.7):
            m[int((y + np.sin(a) * t) % N), int((x + np.cos(a) * t) % N)] = rng.uniform(0.5, 1.0) * bright
    return np.clip(blur(m, 0.5) * 2.2, 0, 1)


def save(name, base, hgt, rough, metal, strength):
    sys.path.insert(0, HERE)
    from texture_tool import normal_from_height     # the kit's own convention (glTF +Y)
    os.makedirs(OUT, exist_ok=True)
    nrm = normal_from_height(hgt, strength)
    orm = np.stack([np.ones((N, N)), np.clip(rough, 0.02, 1), np.clip(metal, 0, 1)], axis=-1)
    for kind, a in (('basecolor', base), ('normal', nrm), ('orm', orm)):
        Image.fromarray((np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8), 'RGB').save(os.path.join(OUT, f'{name}_{kind}.png'))
    print(f'{name}: written')


# ------------------------------------------------------------------ the maps --
def concrete(name='rm_concrete'):
    # 2 m tile: panels 1 m tall x 2 m wide (seams every 512 px vertically, at the tile's edge horizontally)
    d = seams(N, N // 2, 0)
    groove = 1 - smooth(d, 2, 6)                      # the recessed seam
    near = 1 - smooth(d, 4, 40)                       # grime spreading from it
    rng = np.random.default_rng(3)
    y, x = np.mgrid[0:N, 0:N]
    panel = (y // (N // 2)) % 2
    tone = np.where(panel == 0, rng.uniform(-0.05, 0.05), rng.uniform(-0.05, 0.05))
    f = fbm(160, 11)
    base = hexc('#B9B4A9') * (1 + 0.10 * f[..., None] + tone[..., None])
    blot = smooth(fbm(220, 21), 0.2, 1.4)             # broad stains
    base = mix(base, base * hexc('#7A7265') / hexc('#B9B4A9'), blot * 0.7)
    dirt = smooth(fbm(70, 22), 0.6, 1.6)
    base = mix(base, hexc('#4E473F'), dirt * 0.45)
    pores = smooth(noise(1.5, 31), 1.6, 2.6)          # pitting
    base = mix(base, base * 0.6, pores * 0.5)
    # water and rust streaks running down from the seams and from bolt holes
    st = streaks(41, 120, 140)
    rust = streaks(42, 40, 180)
    base = mix(base, base * hexc('#6E6257') / hexc('#B9B4A9'), st * 0.6)
    base = mix(base, hexc('#7A4A2A'), rust * 0.45)
    # a patched repair: a lighter, smoother rectangle with a dark outline
    px, py, pw, ph = 600, 140, 230, 170
    inside = ((x - px) % N < pw) & ((y - py) % N < ph)
    edge = inside & ~(((x - px - 4) % N < pw - 8) & ((y - py - 4) % N < ph - 8))
    soft = blur(inside.astype(float), 3)
    base = mix(base, base * 1.06 + 0.02, soft)
    cr = cracks(51, 14, 140)
    base = mix(base, base * 0.35, cr * 0.85)
    chips = smooth(noise(3, 61), 2.4, 3.2) * near     # arrises chipped along the seams
    base = mix(base, base * 0.7, chips * 0.6)
    base = mix(base, hexc('#2A2622'), groove * 0.85 + near * 0.35 * smooth(noise(20, 71), -0.5, 1.0))
    hgt = -groove * 1.0 - cr * 0.6 - pores * 0.15 + f * 0.25 - chips * 0.3 + inside * 0.05
    rough = 0.86 + 0.08 * fbm(60, 81) - st * 0.25 - rust * 0.1
    save(name, base, hgt, rough, np.zeros((N, N)), 4.0)


def deckplate(name='rm_deckplate', red=False):
    # 2 m tile: plates 1 m square (seams every 512 px), a bolt in each corner
    d = seams(N // 2, N // 2, 0)
    groove = 1 - smooth(d, 1.5, 4.5)
    dirt = 1 - smooth(d, 3, 28)
    y, x = np.mgrid[0:N, 0:N]
    f = fbm(120, 101)
    base = hexc('#3A3B3C') * (1 + 0.18 * f[..., None])
    rng = np.random.default_rng(5)
    for i in range(2):                                # each plate its own tone
        for j in range(2):
            m = ((x // 512) == i) & ((y // 512) == j)
            base = np.where(m[..., None], base * rng.uniform(0.85, 1.12), base)
    wear = smooth(fbm(140, 111), 0.1, 1.2)            # worn paths: lighter, polished
    base = mix(base, hexc('#5A5856'), wear * 0.5)
    sc = scratches(121, 500, 35, 0.7) * (0.3 + 0.7 * wear)
    base = mix(base, hexc('#7C7D7C'), sc * 0.6)
    grime = smooth(fbm(90, 131), 0.3, 1.5)
    base = mix(base, hexc('#1E1B18'), grime * 0.55)
    # bolts, with rust bleeding round them
    bolt = np.zeros((N, N))
    for cx in (24, 488, 536, 1000):
        for cy in (24, 488, 536, 1000):
            r = np.sqrt(((x - cx + N / 2) % N - N / 2) ** 2 + ((y - cy + N / 2) % N - N / 2) ** 2)
            bolt = np.maximum(bolt, 1 - smooth(r, 7, 9))
    rustb = blur(bolt, 10) * 3 * (0.6 + 0.4 * smooth(noise(6, 141), -1, 1))
    base = mix(base, hexc('#6B3B1F'), np.clip(rustb, 0, 1) * 0.7)
    base = mix(base, hexc('#555758'), bolt)
    metal = 0.75 - grime * 0.4 + sc * 0.2
    if red:                                           # a red inlay band across the plates, worn through where walked
        band = (np.abs(((y + N / 4) % (N // 2)) - N / 4) < 38) & (np.abs(((y + N / 4) % (N // 2)) - N / 4) > 0)
        band = (np.abs(y - 256) < 38)
        worn = smooth(fbm(40, 151) + wear * 1.2, 0.3, 1.0)
        redc = mix(np.broadcast_to(hexc('#7E1A15'), (N, N, 3)), np.broadcast_to(hexc('#4A1310'), (N, N, 3)),
                   smooth(fbm(30, 161), -1, 1) * 0.6)
        paint = band & (worn < 0.75)
        base = np.where(paint[..., None], mix(redc, base, sc * 0.8 + grime * 0.5), base)
        metal = np.where(paint, 0.05, metal)
    base = mix(base, hexc('#14110E'), dirt * 0.8)     # the joints packed with dirt
    wet = smooth(fbm(180, 171), 0.4, 1.0)             # wet-looking patches
    rough = 0.55 - 0.35 * wet - 0.12 * wear + sc * 0.15 + dirt * 0.35
    hgt = -groove * 1.0 + bolt * 0.6 + f * 0.12 - sc * 0.2 + dirt * 0.1
    save(name, base, hgt, rough, metal, 3.5)


def gunmetal(name='rm_gunmetal'):
    # 1 m tile: painted plate, the paint chipped and scraped to bare steel, rust streaks, grime
    f = fbm(110, 201)
    paint = hexc('#3E4246') * (1 + 0.12 * f[..., None])
    bare = hexc('#8E9092') * (1 + 0.15 * fbm(20, 211)[..., None])
    chip = smooth(fbm(70, 221) + 0.6 * noise(6, 222), 1.05, 1.25)     # big chips
    sc = scratches(231, 350, 35, 0.8)
    m = np.clip(chip + sc * 0.9, 0, 1)
    base = mix(paint, bare, m)
    rust = streaks(241, 45, 160)
    base = mix(base, hexc('#6A3A1E'), rust * 0.55)
    grime = smooth(fbm(150, 251), 0.2, 1.4)
    base = mix(base, hexc('#1A1816'), grime * 0.6)
    dents = blur(np.random.default_rng(261).standard_normal((N, N)) > 3.6, 18) * 40
    hgt = f * 0.15 - chip * 0.35 - sc * 0.15 - np.clip(dents, 0, 1) * 0.6
    rough = 0.62 - m * 0.22 + grime * 0.25 + rust * 0.15
    metal = 0.35 + m * 0.6 - rust * 0.3 - grime * 0.2
    save(name, base, hgt, rough, metal, 4.0)


def darkmetal(name='rm_darkmetal'):
    # 1 m tile: the case backs and boards: dark grimy steel, a few scrapes, soot and rust, no pale paint chips (the
    # lead's note on sheet 2: gunmetal's white chips read as stone or camouflage on the backs)
    f = fbm(120, 401)
    base = hexc('#2A2C2E') * (1 + 0.15 * f[..., None])
    grime = smooth(fbm(90, 411), -0.2, 1.3)
    base = mix(base, hexc('#121110'), grime * 0.6)
    rust = streaks(421, 35, 140)
    base = mix(base, hexc('#4A2A18'), rust * 0.45)
    sc = scratches(431, 160, 30, 0.6)
    base = mix(base, hexc('#5C5F62'), sc * 0.5)
    hgt = f * 0.12 - sc * 0.15
    rough = 0.7 + grime * 0.2 - sc * 0.25
    metal = 0.65 - grime * 0.35 - rust * 0.3 + sc * 0.2
    save(name, base, hgt, rough, metal, 3.0)


def ribbed(name='rm_ribbed'):
    # 2 m tile: ribs every 0.25 m (128 px) along x, a cross seam every metre
    y, x = np.mgrid[0:N, 0:N]
    ph = (x % 128) / 128.0
    rib = np.clip(np.sin(ph * np.pi) * 1.4 - 0.3, 0, 1)
    seam = 1 - smooth(seams(0, N // 2, 0), 1.5, 5)
    f = fbm(130, 301)
    base = hexc('#4B4C4D') * (1 + 0.12 * f[..., None])
    soot = (1 - rib) * (0.35 + 0.65 * smooth(fbm(160, 311), -0.3, 1.2))   # soot in the troughs
    base = mix(base, hexc('#16140F'), soot * 0.75)
    rust = streaks(321, 60, 160) * (1 - rib * 0.5)
    base = mix(base, hexc('#5C341C'), rust * 0.5)
    sc = scratches(331, 200, 30, 0.7)
    base = mix(base, hexc('#7E8080'), sc * rib * 0.6)
    base = mix(base, hexc('#151310'), seam * 0.8)
    hgt = rib * 1.0 - seam * 0.6 + f * 0.1
    rough = 0.72 + soot * 0.2 - sc * 0.2
    metal = 0.55 - soot * 0.4
    save(name, base, hgt, rough, metal, 5.0)


MAPS = {'rm_concrete': concrete, 'rm_deckplate': deckplate, 'rm_deckplate_red': lambda: deckplate('rm_deckplate_red', True),
        'rm_gunmetal': gunmetal, 'rm_darkmetal': darkmetal, 'rm_ribbed': ribbed}

if __name__ == '__main__':
    for n in (sys.argv[1:] or MAPS):
        MAPS[n]()
