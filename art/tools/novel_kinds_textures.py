"""Coats for Novel's other kinds (writing/novel.md § Changeling: calico cat, hare, Boston terrier,
red fox; the barn owl was cut 2026-11-28), for build_novel_kinds.py. Seamless, world-mapped like bedroom_calico.png. No
generations.

    python art/tools/novel_kinds_textures.py   -> art/textures/props/kind_<name>.png

hare_coat    agouti brown, ticked: each hair banded, so the coat reads grizzled
hare_belly   the pale under-fur
fox_coat     russet, darker along the back
fox_white    the bib, the muzzle and the tail's tip
fox_black    the stockings and the backs of the ears
(the terrier's black and white are bn.coat_material coats, in build_novel_kinds.kind_materials)
"""
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bedroom_textures import noise, rgb, OUT          # noqa: E402


def fur(rng, base, S=512, streak=160, amp=0.14, dark=None, dark_amt=0.0):
    a = np.ones((S, S, 3), np.float32) * np.array(rgb(base), np.float32)
    if dark:
        m = np.clip((noise(S, 2, rng, 3) - 0.45) * 3, 0, 1)[..., None] * dark_amt
        a = a * (1 - m) + np.array(rgb(dark), np.float32) * m
    f = noise(S, streak, rng, 1)[..., None]
    a *= (1 - amp / 2 + amp * f)
    return a


def ticked(rng, a, light, dark, density=0.06, S=512):
    """Banded hairs: scattered light and dark flecks a few pixels long."""
    for col, d in ((light, density), (dark, density * 0.8)):
        m = rng.random((S, S)) < d
        m = m | np.roll(m, 1, 0) | np.roll(m, 2, 0)
        a[m] = a[m] * 0.4 + np.array(rgb(col), np.float32) * 0.6
    return a


def speckle(rng, a, col, density, r=1, S=512):
    m = rng.random((S, S)) < density
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            if dx * dx + dy * dy <= r * r:
                mm_ = np.roll(np.roll(m, dy, 0), dx, 1)
                a[mm_] = np.array(rgb(col), np.float32)
    return a


def main():
    os.makedirs(OUT, exist_ok=True)
    rng = np.random.default_rng(1817)
    jobs = {
        'hare_coat': lambda: ticked(rng, fur(rng, '#8E6E4A', dark='#5E4630', dark_amt=0.35), '#D8C29A', '#2E2418'),
        'hare_belly': lambda: fur(rng, '#ECE4D4', amp=0.1),
        'fox_coat': lambda: fur(rng, '#C0602A', dark='#8A3E1C', dark_amt=0.4, amp=0.18),
        'fox_white': lambda: fur(rng, '#EFE8DC', amp=0.1),
        'fox_black': lambda: fur(rng, '#2A221E', amp=0.2),
    }
    for k, fn in jobs.items():
        a = fn()
        Image.fromarray(np.uint8(np.clip(a, 0, 255))).save(os.path.join(OUT, f'kind_{k}.png'))
        print(k)


if __name__ == '__main__':
    main()
