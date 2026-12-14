#!/usr/bin/env python3
"""Synthesise the Chapel's tuning fork (pass 8, the director's cheaper Part A: the fork is made, not generated).

    python audio/tools/make_fork.py
    python audio/tools/process_audio.py --only sfx_tuning_fork

Writes audio/src/sfx/sfx_tuning_fork__synth<N>.wav (mono, 44.1 kHz, 16-bit), two takes. A steel fork
struck once and left to sound on the altar: an A at 440 Hz that hangs in the air (about -30 dB after
6 s), its "clang" partial at about 6.25 times the fundamental dying in a few hundred ms, a faint second
harmonic from the altar's wood, and a soft strike. Seeded, so the takes are the same every run.

Needs numpy.
"""
import os
import wave

import numpy as np

SR = 44100
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "audio", "src", "sfx")
TAKES = [  # (seconds, fundamental Hz, clang ratio, decay tau s, seed)
    (6.0, 440.0, 6.27, 1.75, 1),
    (6.0, 440.0, 6.21, 1.95, 2),
]


def take(seconds, f0, clang, tau, seed):
    rng = np.random.default_rng(seed)
    t = np.arange(int(seconds * SR)) / SR
    attack = 1.0 - np.exp(-t / 0.002)
    fund = np.sin(2 * np.pi * f0 * t + rng.uniform(0, 2 * np.pi)) * np.exp(-t / tau)
    # a slow, very slight shimmer, as a fork moving a little in the hand
    fund *= 1.0 + 0.015 * np.sin(2 * np.pi * 0.7 * t)
    harm = 0.03 * np.sin(2 * np.pi * 2 * f0 * t) * np.exp(-t / (tau * 0.5))
    cl = 0.22 * np.sin(2 * np.pi * f0 * clang * t) * np.exp(-t / 0.12)
    # the strike: a few ms of bright noise
    n = rng.standard_normal(t.size) * np.exp(-t / 0.004)
    n = np.diff(n, prepend=0.0) * 0.15
    y = attack * (fund + harm + cl) + n
    fade = np.clip((seconds - t) / 0.3, 0.0, 1.0)
    y *= fade
    return y / np.max(np.abs(y)) * 0.89


def main():
    os.makedirs(OUT, exist_ok=True)
    for i, (sec, f0, clang, tau, seed) in enumerate(TAKES, 1):
        y = take(sec, f0, clang, tau, seed)
        path = os.path.join(OUT, "sfx_tuning_fork__synth%d.wav" % i)
        with wave.open(path, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(SR)
            w.writeframes((y * 32767).astype("<i2").tobytes())
        print("wrote", os.path.relpath(path, ROOT))


if __name__ == "__main__":
    main()
