"""Small tiling textures for the keeper's bedroom and for Novel (no generations):

    python art/tools/bedroom_textures.py

-> art/textures/props/bedroom_<name>.png, each one repeat (the material's
   mm_tile_m says how many metres it spans):

  patchwork   the patchwork bedspread: faded squares, stitched seams
  honeycomb   the white honeycomb bedspread: a cream waffle weave
  chintz      the faded chintz curtains: sprigs on cream
  linen       plain linen curtains: a slub weave
  bluevelvet  the heavy blue curtains: velvet pile, a nap stripe
  turkey      the small Turkey rug: a whole rug (not tiling), medallion and border
  ragrug      the rag rug: braided rings of mixed rags (whole, round)
  willow      blue-willow glaze for the jug and basin (tiling band)
  blanket_blue / blanket_grey   wool blankets with a stripe near the edge
  calico      Novel's coat: orange and black patches on white (seamless); the
              same layout serves the plush and the living cat, so the toy and
              the cat it wakes into are visibly one creature
"""
import math
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.join(REPO, 'art', 'textures', 'props')


def rgb(h):
    h = h.lstrip('#')
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def noise(size, scale, rng, octaves=3):
    """Tileable value noise in 0..1 (sum of wrapped, upsampled random grids)."""
    out = np.zeros((size, size), np.float32)
    amp, tot = 1.0, 0.0
    for o in range(octaves):
        n = max(2, int(scale * 2 ** o))
        g = rng.random((n, n)).astype(np.float32)
        g = np.pad(g, ((0, 1), (0, 1)), mode='wrap')
        im = Image.fromarray((g * 255).astype(np.uint8)).resize((size + size // n, size + size // n), Image.BICUBIC)
        a = np.asarray(im).astype(np.float32)[:size, :size] / 255.0
        out += a * amp; tot += amp; amp *= 0.5
    return out / tot


def weave(img, rng, strength=10, period=4):
    a = np.asarray(img).astype(np.float32)
    h, w = a.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w]
    pat = (np.sin(xx * math.tau / period) * np.sin(yy * math.tau / period)) * strength * 0.5
    a += pat[..., None] + rng.normal(0, 3, a.shape[:2])[..., None]
    return Image.fromarray(np.uint8(np.clip(a, 0, 255)))


def patchwork(rng, S=1024, n=8):
    cols = ['#9C5B4A', '#C9A66B', '#5E7A8C', '#7D8A5A', '#B98B7A', '#E2D3B4', '#6B4E6E', '#A9744F', '#3F5A6B', '#D8B98E']
    img = Image.new('RGB', (S, S)); d = ImageDraw.Draw(img)
    c = S // n
    for i in range(n):
        for j in range(n):
            base = rgb(cols[rng.integers(len(cols))])
            d.rectangle((i * c, j * c, i * c + c - 1, j * c + c - 1), fill=base)
            k = rng.integers(4)
            dark = tuple(int(v * 0.8) for v in base)
            if k == 0:                                      # a small print: dots
                for _ in range(40):
                    x, y = i * c + rng.integers(c), j * c + rng.integers(c)
                    d.ellipse((x - 3, y - 3, x + 3, y + 3), fill=dark)
            elif k == 1:                                    # stripes
                for s in range(0, c, 12):
                    d.line((i * c + s, j * c, i * c + s, j * c + c), fill=dark, width=4)
            elif k == 2:                                    # a half-square triangle
                d.polygon([(i * c, j * c), (i * c + c, j * c), (i * c, j * c + c)], fill=tuple(int(v * 1.08) % 256 for v in base))
    for k in range(n + 1):                                  # stitched seams
        for t in range(0, S, 14):
            d.line((k * c, t, k * c, t + 7), fill=(240, 230, 210), width=2)
            d.line((t, k * c, t + 7, k * c), fill=(240, 230, 210), width=2)
    img = weave(img, rng, 8, 4)
    fade = noise(S, 3, rng)[..., None]
    a = np.asarray(img).astype(np.float32)
    a = a * (0.82 + 0.18 * fade) + 30 * (1 - fade)          # faded with washing
    return Image.fromarray(np.uint8(np.clip(a, 0, 255)))


def honeycomb(rng, S=512):
    a = np.zeros((S, S), np.float32)
    yy, xx = np.mgrid[0:S, 0:S]
    p = 32
    a = (np.abs(np.sin(xx * math.pi / p)) * np.abs(np.sin(yy * math.pi / p)))
    base = np.array(rgb('#EDE6D3'), np.float32)
    img = base[None, None, :] * (0.86 + 0.14 * a[..., None])
    return weave(Image.fromarray(np.uint8(img)), rng, 4, 3)


def chintz(rng, S=512):
    img = Image.new('RGB', (S, S), rgb('#E6D9BC')); d = ImageDraw.Draw(img)
    for _ in range(26):
        x, y = rng.integers(S), rng.integers(S)
        for dx in (-S, 0, S):
            for dy in (-S, 0, S):
                cx, cy = x + dx, y + dy
                for k in range(5):
                    a = k * math.tau / 5
                    px, py = cx + 14 * math.cos(a), cy + 14 * math.sin(a)
                    d.ellipse((px - 10, py - 10, px + 10, py + 10), fill=rgb('#C98A86'))
                d.ellipse((cx - 6, cy - 6, cx + 6, cy + 6), fill=rgb('#D9B45A'))
                for s in (-1, 1):
                    d.ellipse((cx + s * 26 - 8, cy + 18, cx + s * 26 + 8, cy + 26), fill=rgb('#8FA27A'))
    img = img.filter(ImageFilter.GaussianBlur(1.2))
    a = np.asarray(img).astype(np.float32)
    a = a * 0.72 + np.array(rgb('#E6D9BC'), np.float32) * 0.28                       # faded
    return weave(Image.fromarray(np.uint8(a)), rng, 6, 3)


def linen(rng, S=512):
    a = np.ones((S, S, 3), np.float32) * np.array(rgb('#D9CFB8'), np.float32)
    slub = noise(S, 40, rng, 2)
    a *= (0.92 + 0.12 * slub)[..., None]
    return weave(Image.fromarray(np.uint8(np.clip(a, 0, 255))), rng, 10, 3)


def bluevelvet(rng, S=512):
    n = noise(S, 6, rng)
    a = np.array(rgb('#26375A'), np.float32)[None, None, :] * (0.75 + 0.4 * n[..., None])
    return Image.fromarray(np.uint8(np.clip(a, 0, 255)))


def blanket(rng, colour, stripe, S=512):
    a = np.ones((S, S, 3), np.float32) * np.array(rgb(colour), np.float32)
    a *= (0.9 + 0.15 * noise(S, 30, rng, 2))[..., None]
    img = Image.fromarray(np.uint8(np.clip(a, 0, 255))); d = ImageDraw.Draw(img)
    for y in (int(S * 0.08), int(S * 0.12)):
        d.rectangle((0, y, S, y + 10), fill=rgb(stripe))
    return weave(img, rng, 12, 5)


def turkey(rng, W=768, H=512):
    img = Image.new('RGB', (W, H), rgb('#7A2A22')); d = ImageDraw.Draw(img)
    d.rectangle((0, 0, W - 1, H - 1), outline=rgb('#2B2A44'), width=48)
    d.rectangle((48, 48, W - 49, H - 49), outline=rgb('#C9A15A'), width=10)
    for k in range(0, W, 40):                                                       # border boteh
        for y in (24, H - 24):
            d.ellipse((k + 8, y - 10, k + 28, y + 10), fill=rgb('#C9A15A'))
    cx, cy = W // 2, H // 2
    for r, col in ((150, '#2B2A44'), (110, '#C9A15A'), (80, '#3E5A50'), (40, '#E8DCC0')):
        d.polygon([(cx - r * 1.4, cy), (cx, cy - r), (cx + r * 1.4, cy), (cx, cy + r)], fill=rgb(col))
    for sx in (-1, 1):
        for sy in (-1, 1):
            x, y = cx + sx * (W * 0.32), cy + sy * (H * 0.26)
            d.polygon([(x - 40, y), (x, y - 28), (x + 40, y), (x, y + 28)], fill=rgb('#2B2A44'))
    img = weave(img, rng, 14, 3)
    return img.filter(ImageFilter.GaussianBlur(0.8))


def ragrug(rng, S=768):
    img = Image.new('RGB', (S, S), (0, 0, 0)); d = ImageDraw.Draw(img)
    cols = ['#8B5A44', '#5D7385', '#C2A46E', '#6E7A52', '#A86B6B', '#4F4A5E', '#D2C2A0', '#7C5C7A']   # the hall's eight places
    r = S // 2
    k = 0
    while r > 8:
        d.ellipse((S // 2 - r, S // 2 - r, S // 2 + r, S // 2 + r), fill=rgb(cols[k % len(cols)]))
        r -= 22; k += 1
    a = np.asarray(img).astype(np.float32)
    yy, xx = np.mgrid[0:S, 0:S]
    ang = np.arctan2(yy - S / 2, xx - S / 2)
    a *= (0.85 + 0.15 * np.sin(ang * 90))[..., None]                                  # the braid
    return Image.fromarray(np.uint8(np.clip(a, 0, 255)))


def willow(rng, S=512):
    img = Image.new('RGB', (S, S), rgb('#F2F0EA')); d = ImageDraw.Draw(img)
    blue = rgb('#2F4F8F')
    d.rectangle((0, 0, S, 40), fill=blue); d.rectangle((0, S - 40, S, S), fill=blue)
    for x in range(0, S, 32):
        d.polygon([(x, 40), (x + 16, 60), (x + 32, 40)], fill=blue)
    for _ in range(10):                                                              # willow fronds and a bridge
        x = rng.integers(S)
        for t in range(12):
            d.line((x + t * 2, 120 + t * 8, x + t * 2 + 10, 150 + t * 8), fill=blue, width=3)
    d.arc((S * 0.3, S * 0.55, S * 0.7, S * 0.85), 180, 360, fill=blue, width=6)
    return img.filter(ImageFilter.GaussianBlur(0.7))


def calico(rng, S=1024):
    """White coat with large orange and black patches (calico: three colours).
    Seamless; dark patches are clumped so they read as a cat's, not dapples."""
    n1 = noise(S, 3, rng, 3)
    n2 = noise(S, 3, rng, 3)
    white = np.array(rgb('#F1E9DC'), np.float32)
    orange = np.array(rgb('#C9772F'), np.float32)
    black = np.array(rgb('#2A2420'), np.float32)
    a = np.ones((S, S, 3), np.float32) * white
    m_or = np.clip((n1 - 0.56) * 14, 0, 1)[..., None]
    m_bk = np.clip((n2 - 0.6) * 14, 0, 1)[..., None]
    a = a * (1 - m_or) + orange * m_or
    a = a * (1 - m_bk) + black * m_bk
    fur = noise(S, 160, rng, 1)[..., None]
    a *= (0.9 + 0.14 * fur)
    return Image.fromarray(np.uint8(np.clip(a, 0, 255)))


def harbour(rng, W=700, H=504):
    """A small harbour in watercolour: wash sky, a headland, a light, two boats,
    the wet edges of each wash."""
    img = Image.new('RGB', (W, H), rgb('#EFE7D6'))
    def wash(poly, col, alpha=150, blur=3):
        m = Image.new('L', (W, H), 0); ImageDraw.Draw(m).polygon(poly, fill=alpha)
        m = m.filter(ImageFilter.GaussianBlur(blur))
        img.paste(Image.new('RGB', (W, H), rgb(col)), (0, 0), m)
    wash([(0, 0), (W, 0), (W, H * 0.5), (0, H * 0.55)], '#A9BCC8', 120, 8)
    wash([(0, H * 0.25), (W * 0.4, H * 0.3), (W * 0.2, H * 0.4), (0, H * 0.42)], '#D9C9B0', 90, 12)
    wash([(0, H * 0.55), (W, H * 0.5), (W, H), (0, H)], '#5F8096', 170, 4)
    wash([(W * 0.55, H * 0.52), (W * 0.8, H * 0.38), (W, H * 0.36), (W, H * 0.55)], '#6F7552', 200, 2)     # headland
    wash([(W * 0.86, H * 0.38), (W * 0.9, H * 0.38), (W * 0.895, H * 0.2), (W * 0.865, H * 0.2)], '#F2EEE6', 230, 1)   # the light
    wash([(W * 0.855, H * 0.2), (W * 0.9, H * 0.2), (W * 0.878, H * 0.15)], '#8A3A2E', 230, 1)
    for bx, s in ((W * 0.22, 1.0), (W * 0.42, 0.7)):
        wash([(bx - 60 * s, H * 0.66), (bx + 60 * s, H * 0.66), (bx + 45 * s, H * 0.7), (bx - 45 * s, H * 0.7)], '#3B2E26', 220, 1)
        wash([(bx, H * 0.66), (bx, H * 0.48), (bx + 40 * s, H * 0.64)], '#E9DFC9', 220, 1)
    d = ImageDraw.Draw(img)
    for k in range(9):
        y = H * 0.6 + k * 18
        d.line((rng.integers(W), y, rng.integers(W), y + 2), fill=rgb('#DCE6EA'), width=2)
    return weave(img, rng, 4, 3)


def owl(rng, W=480, H=630):
    """A print of an owl: an engraved, cross-hatched owl on a branch, cream paper."""
    img = Image.new('RGB', (W, H), rgb('#EEE6D2')); d = ImageDraw.Draw(img)
    ink = rgb('#2B2620')
    cx, cy = W / 2, H * 0.45
    d.ellipse((cx - 120, cy - 150, cx + 120, cy + 170), outline=ink, width=4)            # body
    d.ellipse((cx - 100, cy - 230, cx + 100, cy - 60), outline=ink, width=4)             # head
    for sx in (-1, 1):
        d.ellipse((cx + sx * 45 - 32, cy - 175, cx + sx * 45 + 32, cy - 111), outline=ink, width=5)   # eyes
        d.ellipse((cx + sx * 45 - 10, cy - 153, cx + sx * 45 + 10, cy - 133), fill=ink)
        d.polygon([(cx + sx * 70, cy - 220), (cx + sx * 95, cy - 265), (cx + sx * 100, cy - 205)], fill=ink)   # ear tufts
    d.polygon([(cx - 10, cy - 120), (cx + 10, cy - 120), (cx, cy - 95)], fill=ink)
    for k in range(-110, 120, 9):                                                         # hatching
        d.line((cx + k, cy - 40, cx + k + 30, cy + 160), fill=ink, width=1)
    for k in range(6):
        y = cy + k * 22
        d.arc((cx - 60, y - 10, cx + 60, y + 14), 20, 160, fill=ink, width=2)
    d.line((40, cy + 175, W - 40, cy + 185), fill=ink, width=10)                          # the branch
    for sx in (-1, 1):
        for t in range(3):
            d.line((cx + sx * 30 + t * 8, cy + 165, cx + sx * 30 + t * 8, cy + 185), fill=ink, width=4)
    d.rectangle((24, 24, W - 24, H - 24), outline=ink, width=2)
    return weave(img, rng, 4, 3)


def doorplate(W=880, H=280):
    """KEEPER, and under it the name the house has blotted (C-07)."""
    import sys
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import book_covers as bc
    img = Image.new('RGB', (W, H), rgb('#B08D3E')); d = ImageDraw.Draw(img)
    d.rectangle((10, 10, W - 11, H - 11), outline=rgb('#6E5622'), width=6)
    f = bc.font('roman', 120)
    tw = d.textlength('KEEPER', font=f)
    d.text(((W - tw) / 2, 22), 'KEEPER', font=f, fill=rgb('#3A2C12'))
    d.rounded_rectangle((W * 0.22, H * 0.62, W * 0.78, H * 0.86), radius=18, fill=rgb('#2A2016'))   # the blot
    return img


def ribbon(rng, W=1024, H=96):
    """Novel's faded ribbon: old rose silk, NOVEL embroidered in green thread at
    the middle of its length (u = 0.5 sits at the front of the neck)."""
    import sys
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import book_covers as bc
    a = np.ones((H, W, 3), np.float32) * np.array(rgb('#C9A3A0'), np.float32)
    a *= (0.9 + 0.12 * noise(W, 20, rng, 2)[:H, :W, None])
    img = Image.fromarray(np.uint8(np.clip(a, 0, 255))); d = ImageDraw.Draw(img)
    for y in (6, H - 7):
        d.line((0, y, W, y), fill=rgb('#B08A86'), width=2)
    f = bc.font('hand_green', 62)
    t = 'NOVEL'
    tw = d.textlength(t, font=f)
    x0 = (W - tw) / 2
    for dx, dy in ((0, 0), (1, 0), (0, 1)):                              # satin-stitch weight
        d.text((x0 + dx, 10 + dy), t, font=f, fill=rgb('#2F6A3A'))
    return img



# ---- writing's furnishings list (rooms.md § 32, the-furnishings-list): quilts, curtains, rugs ----
def quilt_whole(rng, colour, S=512, p=48):
    """A whole-cloth quilt: one colour, a diamond quilting grid pressed into it."""
    yy, xx = np.mgrid[0:S, 0:S]
    u, v = (xx + yy) % p, (xx - yy) % p
    groove = np.minimum(np.minimum(u, p - u), np.minimum(v, p - v))
    a = np.array(rgb(colour), np.float32)[None, None, :] * (0.8 + 0.2 * np.clip(groove / 4.0, 0, 1))[..., None]
    a *= (0.93 + 0.1 * noise(S, 24, rng, 2))[..., None]
    return weave(Image.fromarray(np.uint8(np.clip(a, 0, 255))), rng, 6, 3)


def tartan(rng, S=512):
    """The Selvar tartan (an island sett): moss and sea-blue over dark, a thin madder and straw overcheck."""
    sett = [('#25303A', 36), ('#4E6B4A', 22), ('#25303A', 8), ('#3E5E7A', 26), ('#8E3A22', 4), ('#3E5E7A', 26),
            ('#25303A', 8), ('#4E6B4A', 22), ('#D2BE80', 3)]
    band = []
    for col, n in sett:
        band += [rgb(col)] * n
    band = np.array(band, np.float32)
    idx = (np.arange(S) * len(band) // S) % len(band)
    warp = band[idx][None, :, :].repeat(S, 0)
    weft = band[idx][:, None, :].repeat(S, 1)
    yy, xx = np.mgrid[0:S, 0:S]
    twill = ((xx + yy) // 2) % 2 == 0                                                  # 2/2 twill: warp over, then weft
    a = np.where(twill[..., None], warp, weft)
    return weave(Image.fromarray(np.uint8(a)), rng, 8, 2)


def velvet(rng, colour, S=512):
    n = noise(S, 6, rng)
    a = np.array(rgb(colour), np.float32)[None, None, :] * (0.75 + 0.4 * n[..., None])
    return Image.fromarray(np.uint8(np.clip(a, 0, 255)))


def rug_indigo(rng, W=768, H=512):
    """An indigo rag-and-wool rug: deep blue field, pale stepped border, three stars."""
    img = Image.new('RGB', (W, H), rgb('#24345A')); d = ImageDraw.Draw(img)
    d.rectangle((0, 0, W - 1, H - 1), outline=rgb('#D8CFB8'), width=36)
    d.rectangle((36, 36, W - 37, H - 37), outline=rgb('#3E5E8A'), width=14)
    for k in range(0, W, 36):
        for y in (18, H - 18):
            d.polygon([(k + 18, y - 9), (k + 27, y), (k + 18, y + 9), (k + 9, y)], fill=rgb('#24345A'))
    for i, cx in enumerate((W * 0.28, W * 0.5, W * 0.72)):
        cy = H / 2
        for r, col in ((70, '#D8CFB8'), (44, '#3E5E8A'), (18, '#D8CFB8')):
            pts = []
            for k in range(16):
                a = k * math.tau / 16
                rr = r if k % 2 == 0 else r * 0.55
                pts.append((cx + rr * math.cos(a), cy + rr * math.sin(a)))
            d.polygon(pts, fill=rgb(col))
    img = weave(img, rng, 14, 3)
    return img.filter(ImageFilter.GaussianBlur(0.8))


def rush(rng, W=768, H=512):
    """Plain rush matting: plaited bands of dried rush, straw to green-gold, no pattern."""
    yy, xx = np.mgrid[0:H, 0:W]
    plait = np.abs(np.sin((xx + 0.5 * (yy % 24)) * math.pi / 12)) * np.abs(np.sin(yy * math.pi / 24))
    base = np.array(rgb('#8F7F50'), np.float32)
    tint = (noise(max(W, H), 10, rng, 3)[:H, :W] - 0.5)[..., None] * np.array([18, 22, 4], np.float32)
    a = base[None, None, :] * (0.78 + 0.25 * plait[..., None]) + tint
    img = Image.fromarray(np.uint8(np.clip(a, 0, 255)))
    d = ImageDraw.Draw(img)
    d.rectangle((0, 0, W - 1, H - 1), outline=rgb('#8A7744'), width=14)                # the bound edge
    return img


def collar_tag(W=256, H=128):
    """The collar's small brass tag, stamped NOVEL (the wake line names the cat from it)."""
    img = Image.new('RGB', (W, H), rgb('#B08A3E')); d = ImageDraw.Draw(img)
    d.rounded_rectangle((4, 4, W - 5, H - 5), radius=40, outline=rgb('#8A6A2C'), width=6)
    try:
        from PIL import ImageFont
        f = ImageFont.truetype(os.path.join(REPO, 'art', 'fonts', 'imfellenglishsc', 'IMFeENsc28P.ttf'), 60)
    except Exception:
        f = None
    txt = 'NOVEL'
    if f is not None:
        w = d.textlength(txt, font=f)
        d.text(((W - w) / 2 + 2, H / 2 - 36 + 2), txt, font=f, fill=rgb('#D9BC74'))       # the stamp's raised lip
        d.text(((W - w) / 2, H / 2 - 36), txt, font=f, fill=rgb('#4A3814'))
    return img

def main():
    os.makedirs(OUT, exist_ok=True)
    rng = np.random.default_rng(32)
    jobs = {'ribbon': ribbon,'picture_harbour': harbour, 'picture_owl': owl, 'doorplate': lambda r: doorplate(),'patchwork': patchwork, 'honeycomb': honeycomb, 'chintz': chintz, 'linen': linen, 'bluevelvet': bluevelvet,
            'turkey': turkey, 'ragrug': ragrug, 'willow': willow, 'calico': calico,
            'blanket_blue': lambda r: blanket(r, '#3E5A86', '#E3D9C2'),
            'blanket_grey': lambda r: blanket(r, '#7E7C78', '#3A3836'),
            # appended (the shared rng keeps every earlier texture identical)
            'quilt_indigo': lambda r: quilt_whole(r, '#2A3D66'), 'quilt_tartan': tartan,
            'quilt_linen': lambda r: quilt_whole(r, '#D9CFB8'),
            'velvet_moss': lambda r: velvet(r, '#4E5E36'), 'velvet_rust': lambda r: velvet(r, '#8A4426'),
            'velvet_storm': lambda r: velvet(r, '#5C6670'),
            'rug_indigo': rug_indigo, 'rug_rush': rush, 'collartag': lambda r: collar_tag()}
    for k, fn in jobs.items():
        im = fn(rng)
        p = os.path.join(OUT, f'bedroom_{k}.png')
        im.save(p)
        print(k, im.size)


if __name__ == '__main__':
    main()
