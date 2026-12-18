#!/usr/bin/env python3
"""HOW LOUD EACH EFFECT IS: measured from the shipped clips, for build_audio_cues.py to hold each event to its group's limit
(levels.json) and for mm_tests, which runs where the clips are not.

    python audio/tools/loudness.py            # measures what is new or changed; writes loudness.json
    python audio/tools/loudness.py --check    # says what is not measured, or has changed since

A clip's number is its loudest 100 ms, K-weighted (BS.1770), in LUFS as the game plays it at the listener at full volume: a
mono clip sounds at full in both ears. Every sfx_/ui_/stg_ clip is measured, and any other clip an event plays (the Music Room's
gramophone tune and hum); music layers, room tones and the voice are levelled where they are made, not here.
Needs ffmpeg and numpy.
"""
import argparse
import json
import math
import os
import sys

import numpy as np

from process_audio import OUT_DIR, SR, decode

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "loudness.json")
KINDS = ("sfx_", "ui_", "stg_")
WINDOW_S = 0.1


def k_weight(x):
    """BS.1770's two filters, as their frequency response."""
    n = len(x) + SR
    z = np.exp(-2j * np.pi * np.fft.rfftfreq(n))

    def stage(f0, q, shelf_db=None):
        k = math.tan(math.pi * f0 / SR)
        a0 = 1 + k / q + k * k
        if shelf_db is None:
            b = (1.0, -2.0, 1.0)
        else:
            vh = 10 ** (shelf_db / 20)
            vb = vh ** 0.4996667741545416
            b = ((vh + vb * k / q + k * k) / a0, 2 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0)
        a = (1.0, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0)
        return (b[0] + b[1] * z + b[2] * z * z) / (a[0] + a[1] * z + a[2] * z * z)
    h = stage(1681.9744509555319, 0.7071752369554193, 3.99984385397) * stage(38.13547087602444, 0.5003270373238773)
    return np.fft.irfft(np.fft.rfft(x, n) * h, n)


def measure(path, channels):
    x = decode(path, channels).astype(np.float64)
    quiet = np.zeros(SR // 2)
    power = sum(k_weight(np.concatenate([quiet, x[:, c], quiet])) ** 2 for c in range(channels))
    if channels == 1:
        power = power * 2                                    # both ears
    total = np.concatenate([[0.0], np.cumsum(power)])
    w = int(WINDOW_S * SR)
    return round(-0.691 + 10 * math.log10(max((total[w:] - total[:-w]).max() / w, 1e-12)), 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    with open(os.path.join(HERE, "report.json"), encoding="utf-8") as f:
        report = {r["name"]: r["channels"] for r in json.load(f)}
    with open(os.path.join(HERE, "..", "..", "project", "data", "audio_cues.json"), encoding="utf-8") as f:
        played = {v for e in json.load(f).get("events", {}).values() for v in e.get("variants", [])}
    clips = {n: c for n, c in report.items() if n.startswith(KINDS) or n in played}
    had = {}
    if os.path.exists(OUT):
        with open(OUT, encoding="utf-8") as f:
            had = json.load(f)
    out, stale = {}, []
    for name in sorted(clips):
        path = os.path.join(OUT_DIR, name + ".ogg")
        size = os.path.getsize(path)
        if size < 200:
            sys.exit("%s is a Git LFS pointer: fetch the clips first" % path)
        if had.get(name, {}).get("bytes") == size:
            out[name] = had[name]
            continue
        stale.append(name)
        if not a.check:
            out[name] = {"bytes": size, "loud": measure(path, clips[name])}
    if a.check:
        print("\n".join(stale) or "%d clips: all measured" % len(clips))
        return 1 if stale or set(had) != set(clips) else 0
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("{\n" + ",\n".join(' "%s": %s' % (n, json.dumps(out[n])) for n in sorted(out)) + "\n}\n")
    print("%d measured, %d clips in all" % (len(stale), len(out)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
