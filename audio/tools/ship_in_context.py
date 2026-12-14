#!/usr/bin/env python3
"""THE SHIP ENCODES IN CONTEXT: a room's mix rendered from the masters and from the ship set.

    python audio/tools/ship_in_context.py reading-room OUTDIR

The room's four stems at the music bus's level, its restored bed, a walk of footsteps and the
shelving sounds, mixed as the game mixes them (event volumes, the default bus mix), 40 s. Writes
OUTDIR/<room>_masters.wav and OUTDIR/<room>_ship.wav (an A/B to listen to) and prints the band-level
difference of the two mixes and the residual (ship minus masters) under the mix.
"""
import json
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(__file__))
import ship_audio as S  # noqa: E402

MIX = {"music": 0.55, "ambience": 1.0, "sfx": 1.0}     # bliss_audio.js AUDIO.mix defaults


def load(dirpath, name, ch=2):
    p = os.path.join(dirpath, name + ".ogg")
    x = S.pcm(p, ch)
    return x


def place(buf, x, at, gain, loop=False):
    n = len(buf)
    if loop:
        reps = int(np.ceil((n - at) / len(x))) + 1
        x = np.tile(x, (reps, 1))
    seg = x[: max(0, n - at)]
    buf[at:at + len(seg)] += gain * seg


def render(dirpath, cues, room_id, secs=40):
    n = secs * S.SR
    out = np.zeros((n, 2), dtype=np.float64)
    room = cues["rooms"][room_id]
    for layer in room.get("layers", []):
        place(out, load(dirpath, layer["clip"]), 0, MIX["music"], loop=True)
    bed = room.get("beds", {}).get("autumn", {}).get("restored")
    if bed:
        place(out, load(dirpath, bed), 0, MIX["ambience"], loop=True)
    ev = cues["events"]
    steps = ev.get(room.get("footstep_event") or "footstep.stone", ev["footstep.stone"])["variants"]
    t = int(2.0 * S.SR)
    k = 0
    while t < n - S.SR:                                  # a walk: a step every 0.55 s, 6 s on, 4 s still
        if (t // S.SR) % 10 < 6:
            place(out, load(dirpath, steps[k % len(steps)], 1).repeat(2, axis=1), t,
                  MIX["sfx"] * ev["footstep.stone"].get("volume", 1000) / 1000)
            k += 1
        t += int(0.55 * S.SR)
    for i, e in enumerate(["item.grab", "shelve.right_row", "shelve.right_slot", "item.place_correct", "book.open",
                           "book.page_turn", "book.close", "lamp.kindle"]):
        d = ev.get(e)
        if not d or not d.get("variants"):
            continue
        place(out, load(dirpath, d["variants"][0], 1).repeat(2, axis=1), int((3.1 + 4.3 * i) * S.SR),
              MIX["sfx"] * d.get("volume", 1000) / 1000)
    return out.astype(np.float32)


def write_wav(path, x):
    import wave
    y = np.clip(x, -1, 1)
    with wave.open(path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(S.SR)
        w.writeframes((y * 32767).astype("<i2").tobytes())


def main():
    room_id, outdir = sys.argv[1], sys.argv[2]
    ship = sys.argv[3] if len(sys.argv) > 3 else S.OUT
    cues = json.load(open(S.CUES, encoding="utf-8"))
    a = render(S.MASTERS, cues, room_id)
    b = render(ship, cues, room_id)
    os.makedirs(outdir, exist_ok=True)
    write_wav(os.path.join(outdir, f"{room_id}_masters.wav"), a)
    write_wav(os.path.join(outdir, f"{room_id}_ship.wav"), b)
    mean, p95 = S.band_diff(a, b)
    res = 10 * np.log10((np.mean((a - b) ** 2) + 1e-20) / (np.mean(a ** 2) + 1e-20))
    peak = 20 * np.log10(np.abs(a).max() + 1e-9)
    print(f"{room_id}: mix band difference {mean:.2f} dB mean, {p95:.2f} dB p95; residual {res:.1f} dB under the mix; "
          f"mix peak {peak:.1f} dBFS")


if __name__ == "__main__":
    main()
