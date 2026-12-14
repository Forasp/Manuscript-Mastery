#!/usr/bin/env python3
"""Generate the placeholder sound pack.

These are DELIBERATELY rough. The point is to prove the pipeline end to end —
importer, AudioSource/AudioListener components, the mixer, the buses, and a
game triggering a sound — while real audio does not exist yet. Swapping in a
real pack later is dropping .wav files with the same names into assets/audio/;
nothing in the engine, the editor or the game knows these were synthesised.

Standard library only (`wave` + `math`), so it runs anywhere Python does and
adds no dependency to the build.

Usage:  python tools/gen_placeholder_audio.py [--out assets/audio]
"""
import argparse
import math
import os
import random
import struct
import wave

RATE = 22050          # plenty for placeholders; keeps the files small


def _write(path, samples):
    """16-bit mono PCM. Clamped, because a clipped placeholder still has to be
    listenable rather than a burst of noise."""
    with wave.open(path, "w") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        frames = bytearray()
        for s in samples:
            v = int(max(-1.0, min(1.0, s)) * 32767)
            frames += struct.pack("<h", v)
        w.writeframes(bytes(frames))
    return os.path.getsize(path)


def _env(i, n, attack=0.01, release=0.6):
    """Attack/decay envelope in 0..1 over n samples."""
    a = max(1, int(n * attack))
    if i < a:
        return i / a
    t = (i - a) / max(1, n - a)
    return max(0.0, 1.0 - t) ** (1.0 / max(1e-3, release))


def laser(dur=0.22):
    """Descending square-ish blip — a weapon that is obviously a placeholder."""
    n = int(RATE * dur)
    out = []
    for i in range(n):
        t = i / RATE
        f = 1400 - 900 * (i / n)
        v = 1.0 if math.sin(2 * math.pi * f * t) > 0 else -1.0
        out.append(v * 0.28 * _env(i, n, 0.005, 0.5))
    return out


def explosion(dur=0.7):
    """Filtered noise with a low thump under it."""
    rnd = random.Random(7)            # fixed seed: regenerating gives the same file
    n = int(RATE * dur)
    out, lp = [], 0.0
    for i in range(n):
        white = rnd.uniform(-1, 1)
        lp += (white - lp) * 0.12     # one-pole low pass
        thump = math.sin(2 * math.pi * 55 * (i / RATE)) * 0.5
        out.append((lp * 0.8 + thump) * 0.5 * _env(i, n, 0.002, 0.35))
    return out


def ui_click(dur=0.06):
    n = int(RATE * dur)
    return [math.sin(2 * math.pi * 880 * (i / RATE)) * 0.22 * _env(i, n, 0.002, 1.4)
            for i in range(n)]


def ui_confirm(dur=0.18):
    """Two-tone rise — the 'yes, that worked' sound."""
    n = int(RATE * dur)
    out = []
    for i in range(n):
        f = 660 if i < n // 2 else 990
        out.append(math.sin(2 * math.pi * f * (i / RATE)) * 0.2 * _env(i, n, 0.005, 1.0))
    return out


def thrust(dur=1.0):
    """Loopable rumble: seamless because it is whole cycles of a low tone plus
    steady noise, with no envelope at the ends."""
    rnd = random.Random(11)
    n = int(RATE * dur)
    out, lp = [], 0.0
    for i in range(n):
        lp += (rnd.uniform(-1, 1) - lp) * 0.05
        tone = math.sin(2 * math.pi * 70 * (i / RATE))
        out.append((lp * 0.6 + tone * 0.4) * 0.18)
    return out


CLIPS = {
    "laser": laser,
    "explosion": explosion,
    "ui_click": ui_click,
    "ui_confirm": ui_confirm,
    "thrust": thrust,
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join("assets", "audio"))
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    for name, fn in CLIPS.items():
        p = os.path.join(args.out, name + ".wav")
        print(f"  {p}  {_write(p, fn())} B")
    print(f"{len(CLIPS)} placeholder clips → {args.out}")


if __name__ == "__main__":
    main()
