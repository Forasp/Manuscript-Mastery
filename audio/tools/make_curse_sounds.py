"""Two curse sounds made from existing takes, no spend (the sound-coverage audit, 2026-11-28).

  sfx_curse_scatter__compN  curse.scatter (CK_SCATTER, opened: the loose things near it are flung
                            away): a rush of pages (sfx_page_turn) and three or four books landing
                            at different distances (sfx_book_close's slaps, sfx_cat_book_thump's
                            thumps), each a little detuned so no two sound alike.
  sfx_lamps_darken__compN   curse.darken (CK_DARKEN, the room's lamps go dark for a while): three
                            lamps guttering out one after another (sfx_candle_light's flame, after
                            the match, backwards: it swells and is gone), each lower and softer.
                            (sfx_candle_snuff is a steady second-long snuffer: three of them blur.)

Writes 48 kHz mono WAVs into audio/src/sfx/. Run from the repo root:
    python audio/tools/make_curse_sounds.py
"""
import os
import subprocess
import wave

import numpy as np

SR = 48000
SRC = os.path.join("audio", "src", "sfx")


def decode(name, af="anull"):
    p = subprocess.run(["ffmpeg", "-v", "error", "-i", os.path.join(SRC, name), "-af", af,
                        "-ac", "1", "-ar", str(SR), "-f", "f32le", "-"], capture_output=True, check=True)
    return np.frombuffer(p.stdout, np.float32).copy()


def cut(name, t0, t1, pitch=1.0, af="highpass=f=60", fade_out=0.05):
    """A piece of a take, detuned by pitch (a resample: lower is slower, as a bigger thing)."""
    chain = af + (",asetrate=%d,aresample=%d" % (int(SR * pitch), SR) if pitch != 1.0 else "")
    x = decode(name, chain)
    a, b = int(t0 / pitch * SR), int(t1 / pitch * SR)
    y = x[a:b].copy()
    n = min(len(y), int(0.004 * SR))
    y[:n] *= np.linspace(0, 1, n, dtype=np.float32)
    m = min(len(y), int(fade_out * SR))
    y[-m:] *= np.linspace(1, 0, m, dtype=np.float32) ** 2
    return y / (np.abs(y).max() + 1e-9)


def lay(parts, tail=0.1):
    end = max(int(t * SR) + len(x) for t, x, g in parts) + int(tail * SR)
    out = np.zeros(end, np.float32)
    for t, x, g in parts:
        i = int(t * SR)
        out[i:i + len(x)] += x * np.float32(10 ** (g / 20))
    return out / np.abs(out).max() * np.float32(0.7)


def write(name, x):
    path = os.path.join(SRC, name)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes((np.clip(x, -1, 1) * 32767).astype("<i2").tobytes())
    print(path, "%.2f s" % (len(x) / SR))


# the landings: (take, onset s, length s)
SLAP = {1: ("sfx_book_close__take1.mp3", 0.52), 2: ("sfx_book_close__take2.mp3", 0.553)}
THUMP = {1: ("sfx_cat_book_thump__take2.mp3", 0.485), 2: ("sfx_cat_book_thump__take2.mp3", 0.585)}
PAGES = {1: ("sfx_page_turn__take1.mp3", 0.04, 0.55), 2: ("sfx_page_turn__take4.mp3", 0.16, 0.70),
         3: ("sfx_page_turn__take3.mp3", 0.16, 0.62)}


def landing(kind, k, pitch):
    name, on = (SLAP if kind == "slap" else THUMP)[k]
    return cut(name, on - 0.004, on + (0.22 if kind == "slap" else 0.09), pitch=pitch)


def scatter(v):
    # (time s, kind, which take, pitch, gain dB): the nearest lands first and loudest
    plans = {
        1: [(0.10, "slap", 1, 1.00, -2), (0.24, "thump", 2, 1.08, -6), (0.37, "slap", 2, 0.93, -7), (0.55, "thump", 1, 1.15, -12)],
        2: [(0.08, "thump", 2, 0.95, -3), (0.20, "slap", 2, 1.05, -4), (0.41, "slap", 1, 1.12, -9), (0.62, "thump", 1, 0.90, -13)],
        3: [(0.12, "slap", 2, 0.97, -2), (0.30, "slap", 1, 1.10, -7), (0.47, "thump", 2, 1.02, -10)],
    }
    pname, a, b = PAGES[v]
    parts = [(0.0, cut(pname, a, b, af="highpass=f=300", fade_out=0.25), -4)]
    parts += [(t, landing(kind, k, p), g) for t, kind, k, p, g in plans[v]]
    return lay(parts, tail=0.15)


def gutter(k, pitch):
    """One flame going out: the flame of sfx_candle_light (after its match strike) played backwards,
    so it swells and is gone at once, the way a flame is pulled out by a draught."""
    on = 0.18 if k == 1 else 0.13
    x = cut("sfx_candle_light__take%d.mp3" % k, on, on + 0.5, pitch=pitch, af="highpass=f=80", fade_out=0.25)[::-1].copy()
    n = int(0.003 * SR)
    x[-n:] *= np.linspace(1, 0, n, dtype=np.float32)
    return x


def darken(v):
    # three lamps going out one after another, each further off: (time, take, pitch, gain)
    plans = {1: [(0.0, 1, 1.00, 0), (0.34, 2, 0.94, -4), (0.70, 1, 0.88, -8)],
             2: [(0.0, 2, 1.03, 0), (0.29, 1, 0.95, -3), (0.63, 2, 0.89, -7)]}
    return lay([(t, gutter(k, p), g) for t, k, p, g in plans[v]], tail=0.12)


if __name__ == "__main__":
    for v in (1, 2, 3):
        write("sfx_curse_scatter__comp%d.wav" % v, scatter(v))
    for v in (1, 2):
        write("sfx_lamps_darken__comp%d.wav" % v, darken(v))
