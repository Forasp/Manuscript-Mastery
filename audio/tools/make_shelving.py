"""Shelving sounds made from existing takes, no spend (the playtest, 2026-11-27:
the right-slot sound "doesn't sound like a book being placed on wood").

The generated place-correct takes are a single pitched knock (~360 Hz, the slide
33 dB under it), which reads as a "bonk", not a book. These are built instead
from close-mic takes that are a book on wood:

  slide   sfx_book_pickup: an old leather-bound book scuffing on a wooden floor.
          Its lift-off thump is cut; the scuff that follows, and the small bump it
          ends in, are the book sliding along the shelf and meeting the back.
  settle  sfx_book_close: the soft leather slap of a heavy book's boards, which is
          the book pressing against its neighbours.

  sfx_shelve_slot__compN  shelve.right_slot (shipped as sfx_place_correct): a full
                          slide and a solid, soft settle.
  sfx_shelve_row__compN   shelve.right_row: a short slide and a light, muffled touch.

Writes 48 kHz mono WAVs into audio/src/sfx/. Run from the repo root:
    python audio/tools/make_shelving.py
"""
import os
import subprocess
import wave

import numpy as np

SR = 48000
SRC = os.path.join("audio", "src", "sfx")

# (pickup take, scuff start s, end-bump onset s), measured on the 20 ms envelope
PICKUP = {1: (0.46, 0.96), 2: (0.46, 1.00), 3: (0.42, 0.935)}
CLOSE = {1: 0.525, 2: 0.555}            # slap onset
# variant -> (pickup take, close take)
PAIRS = {1: (1, 2), 2: (2, 1), 3: (3, 2)}


def decode(name, af):
    p = subprocess.run(["ffmpeg", "-v", "error", "-i", os.path.join(SRC, name), "-af", af,
                        "-ac", "1", "-ar", str(SR), "-f", "f32le", "-"], capture_output=True, check=True)
    return np.frombuffer(p.stdout, np.float32).copy()


def rms_db(x):
    return 20 * np.log10(np.sqrt(np.mean(x * x)) + 1e-12)


def ramp(n, up=True):
    r = np.linspace(0.0, 1.0, n, dtype=np.float32)
    return r if up else r[::-1] ** 2


def build(pk, ck, slide_s, slap_over_db, slap_lp, slap_len):
    a, bump = PICKUP[pk]
    a = max(a, bump - slide_s)
    pick = decode("sfx_book_pickup__take%d.mp3" % pk, "highpass=f=140,lowpass=f=6500")
    seg = pick[int(a * SR): int((bump + 0.14) * SR)].copy()
    fi = int(min(0.12, 0.4 * slide_s) * SR)                   # the slide starts from nothing
    seg[:fi] *= ramp(fi)
    seg[-int(0.06 * SR):] *= ramp(int(0.06 * SR), up=False)
    scuff = seg[: int((bump - a) * SR)]
    on = CLOSE[ck]
    close = decode("sfx_book_close__take%d.mp3" % ck, "highpass=f=70,lowpass=f=%d" % slap_lp)
    slap = close[int((on - 0.004) * SR): int((on + slap_len) * SR)].copy()
    slap[-int(0.08 * SR):] *= ramp(int(0.08 * SR), up=False)
    peak20 = max(rms_db(slap[i:i + 960]) for i in range(0, len(slap) - 960, 240))
    slap *= np.float32(10 ** ((rms_db(scuff) + slap_over_db - peak20) / 20))
    at = int((bump - a + 0.004) * SR)                         # the slap lands on the scuff's own end bump
    out = np.zeros(max(len(seg), at + len(slap)) + int(0.02 * SR), np.float32)
    out[:len(seg)] += seg
    out[at:at + len(slap)] += slap
    return out / np.abs(out).max() * np.float32(0.7)


def write(name, x):
    path = os.path.join(SRC, name)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes((np.clip(x, -1, 1) * 32767).astype("<i2").tobytes())
    print(path, "%.2f s" % (len(x) / SR))


if __name__ == "__main__":
    for v, (pk, ck) in PAIRS.items():
        write("sfx_shelve_slot__comp%d.wav" % v, build(pk, ck, slide_s=0.50, slap_over_db=18, slap_lp=6000, slap_len=0.26))
        write("sfx_shelve_row__comp%d.wav" % v, build(pk, ck, slide_s=0.28, slap_over_db=11, slap_lp=2200, slap_len=0.16))
