"""A book opening and closing, made from existing takes (no spend).

The generated takes read as machinery. The opening was a ratchet, some twenty full-range clicks 40-50 ms apart; the
closing was one full-range snap with its quiet handling pulled up around it. These are built from close, soft takes that
have no clicks in them:

  open    the cover's cloth giving (sfx_cloth_quilt), a low soft creak of the spine (the old opening take with its clicks
          pressed flat and everything bright taken out), and a breath of pages (sfx_page_turn, sfx_page_turn_folio)
  close   a short breath of pages, then a padded thump (sfx_far_book_settle, sfx_place_wrong) with a rounded attack, and
          the cloth settling after it

Four of each, every one from other takes and at its own pitch, length and level. Writes 48 kHz mono WAVs into
audio/src/sfx/ as sfx_book_open__compN and sfx_book_close__compN. Run from the repo root:
    python audio/tools/make_book_foley.py
"""
import os
import subprocess
import sys
import wave

import numpy as np

SR = 48000
SRC = os.path.join("audio", "src", "sfx")


def take(name, af, pitch=1.0):
    """One take, filtered; pitch moves it as a tape would (length with it)."""
    f = "%s,asetrate=%d,aresample=%d" % (af, round(SR * pitch), SR) if pitch != 1.0 else af
    p = subprocess.run(["ffmpeg", "-v", "error", "-i", os.path.join(SRC, name + ".mp3"), "-ac", "1", "-af", "aresample=%d,%s" % (SR, f),
                        "-ar", str(SR), "-f", "f32le", "-"], capture_output=True, check=True)
    return np.frombuffer(p.stdout, np.float32).astype(np.float64)


def smooth(e, s):
    k = np.hanning(max(3, int(s * SR)) | 1)
    return np.convolve(e, k / k.sum(), "same")


def unclick(x, over=1.4, slow=0.09):
    """Presses anything that stands up out of its surroundings for a few ms back down to them."""
    fast, body = np.sqrt(smooth(x * x, 0.004)) + 1e-7, np.sqrt(smooth(x * x, slow)) + 1e-7
    return x * smooth(np.minimum(1.0, over * body / fast), 0.003)


def piece(x, a, b, rise, fall):
    """x from a to b seconds, shaped: a rounded rise, a long soft fall."""
    y = x[int(a * SR):int(b * SR)].copy()
    i, o = min(len(y), int(rise * SR)), min(len(y), int(fall * SR))
    y[:i] *= np.sin(np.linspace(0, np.pi / 2, i)) ** 2
    y[len(y) - o:] *= np.cos(np.linspace(0, np.pi / 2, o)) ** 2
    return y


def level(x, db):
    """The loudest 50 ms at db (RMS)."""
    w = int(0.05 * SR)
    if len(x) < w:
        return x
    c = np.concatenate([[0.0], np.cumsum(x * x)])
    return x * 10 ** (db / 20) / np.sqrt((c[w:] - c[:-w]).max() / w + 1e-12)


def mix(parts, seconds):
    out = np.zeros(int(seconds * SR))
    for at, x in parts:
        i = int(at * SR)
        n = min(len(x), len(out) - i)
        out[i:i + n] += x[:n]
    k = int(0.06 * SR)
    out[-k:] *= np.cos(np.linspace(0, np.pi / 2, k)) ** 2
    return out


def write(name, x):
    x = x * (0.5 / np.abs(x).max())
    with wave.open(os.path.join(SRC, name + ".wav"), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes((x * 32767).astype("<i2").tobytes())


# cloth (take, from, to, pitch), creak (take, from, to, pitch), pages (clip, from, to, pitch, at), length
OPEN = {
    1: (("1", 0.30, 0.78, 1.00), ("1", 0.45, 0.80, 0.62), ("sfx_page_turn__take3", 0.06, 0.42, 0.86, 0.24), 0.72),
    2: (("2", 0.10, 0.60, 0.94), ("2", 0.40, 0.72, 0.58), ("sfx_page_turn__take4", 0.06, 0.44, 0.82, 0.20), 0.70),
    3: (("1", 0.10, 0.62, 1.08), ("2", 0.80, 1.12, 0.66), ("sfx_page_turn_folio__take3", 0.14, 0.48, 0.96, 0.26), 0.76),
    4: (("2", 0.40, 0.88, 1.04), ("1", 0.70, 1.02, 0.55), ("sfx_page_turn__take3", 0.10, 0.44, 0.76, 0.28), 0.78),
}
# pages (clip, from, to, pitch), thump (clip, its onset, pitch, low-pass), cloth take, when the thump lands, length
CLOSE = {
    1: (("sfx_page_turn__take4", 0.08, 0.30, 0.84), ("sfx_far_book_settle__take1", 1.022, 0.92, 1100), "1", 0.15, 0.56),
    2: (("sfx_page_turn__take3", 0.08, 0.28, 0.80), ("sfx_place_wrong__take1", None, 0.84, 900), "2", 0.13, 0.52),
    3: (("sfx_page_turn__take4", 0.16, 0.38, 0.76), ("sfx_far_book_settle__take2", 1.076, 0.86, 1000), "2", 0.16, 0.58),
    4: (("sfx_page_turn__take3", 0.14, 0.34, 0.90), ("sfx_far_book_settle__take3", 1.058, 0.98, 1200), "1", 0.14, 0.54),
}


def onset(x):
    e = np.sqrt(smooth(x * x, 0.004))
    k = int(e.argmax())
    while k > 0 and e[k] > e.max() * 0.15:
        k -= 1
    return k / SR


def make():
    for n, (c, k, p, secs) in OPEN.items():
        cloth = piece(unclick(take("sfx_cloth_quilt__take" + c[0], "highpass=f=110,lowpass=f=2600", c[3])), c[1], c[2], 0.10, 0.22)
        creak = piece(unclick(take("sfx_book_open__take" + k[0], "highpass=f=150,lowpass=f=900,lowpass=f=900", k[3]), 1.0, 0.12), k[1], k[2], 0.12, 0.18)
        pages = piece(unclick(take(p[0], "highpass=f=250,lowpass=f=4200,lowpass=f=5200", p[3])), p[1], p[2], 0.12, 0.20)
        write("sfx_book_open__comp%d" % n, mix([(0.0, level(cloth, -20)), (0.06, level(creak, -27)), (p[4], level(pages, -21))], secs))
    for n, (p, t, c, at, secs) in CLOSE.items():
        pages = piece(unclick(take(p[0], "highpass=f=250,lowpass=f=3600,lowpass=f=4600", p[3])), p[1], p[2], 0.09, 0.10)
        raw = take(t[0], "highpass=f=70,lowpass=f=%d,lowpass=f=%d" % (t[3], t[3]), t[2])
        on = onset(raw) if t[1] is None else t[1] / t[2]
        thump = piece(raw, max(0.0, on - 0.006), min(len(raw) / SR, on + 0.30), 0.014, 0.22)
        cloth = piece(unclick(take("sfx_cloth_quilt__take" + c, "highpass=f=110,lowpass=f=1800")), 0.50, 0.84, 0.05, 0.26)
        write("sfx_book_close__comp%d" % n, mix([(0.0, level(pages, -28)), (at, level(thump, -18)), (at + 0.03, level(cloth, -31))], secs))


if __name__ == "__main__":
    make()
    sys.exit(0)
