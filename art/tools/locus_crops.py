#!/usr/bin/env python3
"""The Memory Theatre's painted images (Tripo Studio, free, 2026-12-08; art/concepts/locus_images/<id>_<n>.png): the
chosen variant of each cut to its painted face. Studio drew some as a board photographed on a plain ground: the board
is found as everything that differs from the ground (the corners' colour), then cut a little inside its edge so no
board edge or ground is left; the face is then cut to the target aspect about its centre and resized.

    python -I art/tools/locus_crops.py      ->  art/textures/props/locus_<id>.png (boards 1024 x 768, window 768 x 1024)
"""
import os

from PIL import Image, ImageChops

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, 'art', 'concepts', 'locus_images')
OUT = os.path.join(ROOT, 'art', 'textures', 'props')
CHOICE = {'lamp': 0, 'key': 0, 'ship': 0, 'bell': 1, 'thread': 0, 'gate': 1, 'hand': 0, 'window': 1}
INSET = {'ship': 0.11}                         # its board stood on a shadowed ground: cut further in
TRIM = {'ship': (0.0, 0.0, 0.03, 0.07)}         # (left, top, right, bottom) after the face: its board's bottom bevel
PAD = {'key'}                                  # a wide board: padded to the aspect with its own ground, not cut (the key's ends)


def face(im, inset=0.06):
    w, h = im.size
    corners = [im.getpixel(p) for p in ((2, 2), (w - 3, 2), (2, h - 3), (w - 3, h - 3))]
    bg = tuple(sorted(c[k] for c in corners)[1] for k in range(3))
    diff = ImageChops.difference(im, Image.new('RGB', im.size, bg)).convert('L').point(lambda v: 255 if v > 28 else 0)
    box = diff.getbbox() or (0, 0, w, h)
    bw, bh = box[2] - box[0], box[3] - box[1]
    if bw * bh > 0.97 * w * h:                    # the painting already fills the picture: a thin trim only
        box, bw, bh = (0, 0, w, h), w, h
    ix, iy = int(bw * inset), int(bh * inset)       # inside the board's edge and bevel
    return im.crop((box[0] + ix, box[1] + iy, box[2] - ix, box[3] - iy))


def to_aspect(im, aw, ah):
    w, h = im.size
    if w / h > aw / ah:
        nw = int(h * aw / ah)
        return im.crop(((w - nw) // 2, 0, (w - nw) // 2 + nw, h))
    nh = int(w * ah / aw)
    return im.crop((0, (h - nh) // 2, w, (h - nh) // 2 + nh))


def pad_to_aspect(im, aw, ah):
    w, h = im.size
    edge = [im.getpixel((x, y)) for x in range(0, w, max(1, w // 40)) for y in (1, h - 2)]
    col = tuple(sorted(c[k] for c in edge)[len(edge) // 2] for k in range(3))
    if w / h > aw / ah:
        nh = int(round(w * ah / aw))
        out = Image.new('RGB', (w, nh), col); out.paste(im, (0, (nh - h) // 2))
    else:
        nw = int(round(h * aw / ah))
        out = Image.new('RGB', (nw, h), col); out.paste(im, ((nw - w) // 2, 0))
    return out


def main():
    os.makedirs(OUT, exist_ok=True)
    for k, n in CHOICE.items():
        im = Image.open(os.path.join(SRC, f'{k}_{n}.png')).convert('RGB')
        f = face(im, INSET.get(k, 0.06))
        if k in TRIM:
            l, t, r, b = TRIM[k]
            fw, fh = f.size
            f = f.crop((int(fw * l), int(fh * t), fw - int(fw * r), fh - int(fh * b)))
        size = (768, 1024) if k == 'window' else (1024, 768)
        out = (pad_to_aspect if k in PAD else to_aspect)(f, *size).resize(size, Image.LANCZOS)
        out.save(os.path.join(OUT, f'locus_{k}.png'), optimize=True)
        print(k, im.size, '->', out.size)


if __name__ == '__main__':
    main()
