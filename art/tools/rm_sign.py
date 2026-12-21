#!/usr/bin/env python3
"""The Reaction Mass room's sign over its door (the author on v0.1.23: "the door back to the other room is missing visually"):
the chapter plaques' dim amber glass (rm_plaques.py), etched THE WAY OUT over VESTIBULE. Hung over the alcove door on the
plaque part (SM_RM_Bookcase-3, UV 0-1 over its face), scaled up (tools/rooms_reaction_mass.py).

  python art/tools/rm_sign.py      -> project/assets/RM_Sign_Vestibule.png (512 x 108)"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rm_plaques as P  # noqa: E402


def main():
    im = P.plate(4242)
    txt = Image.new('L', (P.W, P.H), 0)
    d = ImageDraw.Draw(txt)
    d.text((P.W / 2, 30), 'THE WAY OUT', font=P.font(24, 700), fill=255, anchor='mm')
    d.text((P.W / 2, 72), 'VESTIBULE', font=P.font(40, 700), fill=255, anchor='mm')
    m = np.asarray(txt) / 255.0
    a = np.asarray(im).astype(float) / 255.0
    a = a * (1 - 0.82 * m[..., None]) + np.array([0.06, 0.04, 0.02]) * 0.82 * m[..., None]
    out = Image.fromarray((a.clip(0, 1) * 255).astype(np.uint8), 'RGB').filter(ImageFilter.GaussianBlur(0.4))
    path = os.path.join(P.ROOT, 'project', 'assets', 'RM_Sign_Vestibule.png')
    out.save(path)
    print(path)


if __name__ == '__main__':
    main()
