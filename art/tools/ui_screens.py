"""The screens around play, in the director's HUD style (docs/ui/library-hud: Cinzel and Cormorant Garamond, the brass
accent, dark panels): the title lockup and its divider (assets game core places), and mock-ups of the title and
main menu, the loading screen, the room-transition card and the endings and the Turning (docs/ui/title-and-menus.md
gives the numbers; game core builds them in engine UI nodes: no blur, so the panels are a little more opaque).

    python art/tools/ui_screens.py            # writes art/ui/*.png and art/renders/ui/*.png
"""
import math
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
FONTS = os.path.join(ART, 'fonts')
UI = os.path.join(ART, 'ui')
MOCK = os.path.join(ART, 'renders', 'ui')
CINZEL = os.path.join(FONTS, 'cinzel', 'Cinzel[wght].ttf')
CORM = os.path.join(FONTS, 'cormorant', 'Cormorant[wght].ttf')
KALAM = os.path.join(FONTS, 'kalam', 'Kalam-Regular.ttf')
PENCIL = os.path.join(FONTS, 'architectsdaughter', 'ArchitectsDaughter-Regular.ttf')
CARD = os.path.join(FONTS, 'courierprime', 'CourierPrime-Regular.ttf')

BRASS = (212, 178, 106)            # the Lodestone brass, the HUD's default accent
TEXT_HI = (243, 236, 218)
TEXT = (239, 232, 214)
TEXT_LO = (217, 209, 190)
INK_ON_ACCENT = (21, 19, 15)
PANEL = (10, 10, 14, 214)          # rgba(10,10,14,.84): the HUD's .58 + blur, made opaque enough to read without blur
GREEN = (46, 110, 70)
PENCIL_GREY = (88, 86, 84)


def font(path, size, weight=None):
    f = ImageFont.truetype(path, size)
    if weight:
        try:
            f.set_variation_by_axes([weight])
        except Exception:
            pass
    return f


def spaced(d, xy, text, f, fill, spacing=0, anchor='la'):
    """Letter-spaced text; returns the width."""
    w = sum(d.textlength(c, font=f) for c in text) + spacing * (len(text) - 1)
    x, y = xy
    if anchor[0] == 'm':
        x -= w / 2
    elif anchor[0] == 'r':
        x -= w
    for c in text:
        d.text((x, y), c, font=f, fill=fill, anchor='l' + anchor[1])
        x += d.textlength(c, font=f) + spacing
    return w


def italic(img, shear=0.2):
    """Cormorant Garamond's italic is not bundled here: the mock-ups shear the roman (the game uses the real italic)."""
    w, h = img.size
    return img.transform((w + int(h * shear), h), Image.AFFINE, (1, shear, -h * shear, 0, 1, 0), Image.BICUBIC)


def divider(w=520, h=24, col=BRASS):
    """The ornament rule: two brass hairlines thinning outward, a small lozenge and two dots at the centre."""
    im = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    cy = h // 2
    for x in range(w):
        t = abs(x - w / 2) / (w / 2)
        if abs(x - w / 2) < 22:
            continue
        a = int(255 * (1 - t) ** 1.2)
        d.point((x, cy), fill=col + (a,))
    d.polygon([(w / 2, cy - 7), (w / 2 + 7, cy), (w / 2, cy + 7), (w / 2 - 7, cy)], outline=col + (255,), fill=col + (90,))
    for dx in (-15, 15):
        d.ellipse((w / 2 + dx - 2, cy - 2, w / 2 + dx + 2, cy + 2), fill=col + (255,))
    return im


def title_lockup(scale=1.0):
    """MANUSCRIPT over MASTERY in Cinzel, brass with a faint engraved shade, the divider between; transparent."""
    W, H = int(1400 * scale), int(420 * scale)
    im = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    f1 = font(CINZEL, int(118 * scale), 600)
    f2 = font(CINZEL, int(78 * scale), 500)
    mask = Image.new('L', (W, H), 0)
    md = ImageDraw.Draw(mask)
    spaced(md, (W / 2, 40 * scale), 'MANUSCRIPT', f1, 255, spacing=int(14 * scale), anchor='mt')
    spaced(md, (W / 2, 250 * scale), 'MASTERY', f2, 255, spacing=int(42 * scale), anchor='mt')
    # brass: lighter at the letters' tops, a little darker at their feet; a soft dark shadow under them for any backdrop
    yy = np.linspace(0, 1, H)[:, None]
    grad = np.array(BRASS, np.float32)[None, None, :] * (1.18 - 0.36 * ((yy * 3) % 1))[..., None]
    shadow = mask.filter(ImageFilter.GaussianBlur(10 * scale))
    out = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    out.paste(Image.new('RGBA', (W, H), (6, 6, 9, 200)), (0, int(4 * scale)), shadow)
    col = Image.fromarray(np.broadcast_to(np.clip(grad, 0, 255).astype(np.uint8), (H, W, 3)).copy())
    out.paste(col.convert('RGBA'), (0, 0), mask)
    dv = divider(int(560 * scale), int(26 * scale))
    out.alpha_composite(dv, (int(W / 2 - dv.size[0] / 2), int(200 * scale)))
    return out


def backdrop(path, size=(1920, 1080)):
    if path and os.path.exists(path):
        bg = Image.open(path).convert('RGB').resize(size, Image.LANCZOS)
    else:
        bg = Image.new('RGB', size, (20, 18, 16))
    return bg.convert('RGBA')


def scrim_left(im, width=0.58, alpha=0.85):
    """A dark scrim from the left edge (the menu's side), fading by `width` of the screen."""
    W, H = im.size
    x = np.linspace(0, 1, W)[None, :]
    a = np.clip(1 - x / width, 0, 1) ** 1.4 * alpha
    a = np.broadcast_to(a, (H, W))
    sc = Image.fromarray((np.dstack([np.full((H, W, 3), (6, 6, 9)), a[..., None] * 255])).astype(np.uint8), 'RGBA')
    return Image.alpha_composite(im, sc)


def vignette(im, k=0.55):
    W, H = im.size
    yy, xx = np.mgrid[0:H, 0:W]
    r = np.hypot((xx - W / 2) / (W / 2), (yy - H / 2) / (H / 2))
    a = np.clip((r - 0.55) / 0.9, 0, 1) * k
    sc = Image.fromarray((np.dstack([np.zeros((H, W, 3)), a[..., None] * 255])).astype(np.uint8), 'RGBA')
    return Image.alpha_composite(im, sc)


def panel(d, box, r=14, fill=PANEL, border=BRASS + (97,)):
    d.rounded_rectangle(box, radius=r, fill=fill, outline=border, width=1)


def menu_item(d, x, y, label, key=None, state='idle', w=420, h=56, sub=None):
    """A menu row: idle (text only), hover (accent 22% fill, accent border), active (solid accent, dark text), locked."""
    if state == 'hover':
        d.rounded_rectangle((x, y, x + w, y + h), radius=h // 2, fill=BRASS + (56,), outline=BRASS + (255,), width=1)
    elif state == 'active':
        d.rounded_rectangle((x, y, x + w, y + h), radius=h // 2, fill=BRASS + (255,))
    f = font(CINZEL, 26, 500)
    col = INK_ON_ACCENT if state == 'active' else (TEXT_LO + (110,) if state == 'locked' else TEXT_HI)
    spaced(d, (x + 28, y + h / 2), label.upper(), f, col, spacing=3, anchor='lm')
    if sub:
        fs = font(CORM, 22, 500)
        d.text((x + w - 24, y + h / 2), sub, font=fs, fill=(INK_ON_ACCENT if state == 'active' else TEXT_LO) + ((255,) if state != 'locked' else (110,)), anchor='rm')


def title_screen(bg_path, out):
    im = vignette(scrim_left(backdrop(bg_path)))
    ov = Image.new('RGBA', im.size, (0, 0, 0, 0))            # UI drawn on its own layer, then composited (alpha blends)
    d = ImageDraw.Draw(ov)
    lock = title_lockup(0.72)
    im.alpha_composite(lock, (64, 70))
    x, y = 120, 430
    # writing/panel-texts.yaml title_menu: NG+ opens once any ending is tried (design ruling, 2026-11-28; rows.new_game_plus_after_ending)
    rows = [('Continue', 'hover', 'Day 14 · Autumn'), ('New Game', 'active', None), ('New Game Plus', 'locked', 'after an ending is tried'),
            ('Join co-op', 'idle', None), ('Settings', 'idle', None), ('Credits', 'idle', None), ('Quit', 'idle', None)]
    for k, (label, st, sub_) in enumerate(rows):
        menu_item(d, x, y + k * 70, label, state=st, sub=sub_, w=640)
    # New Game opens the difficulty card to its right
    px, py = x + 680, y + 70 - 10
    panel(d, (px, py, px + 660, py + 330))
    spaced(d, (px + 32, py + 28), 'DIFFICULTY', font(CINZEL, 20, 600), BRASS, spacing=4)
    opts = [('Easy', 'A hint whenever you are stuck on a puzzle.', 'idle'),                # panel-texts title_menu.difficulty
            ('Normal', 'A hint on a puzzle once you have read the book that holds it.', 'hover'),
            ('Hard', 'No hints at all.', 'idle')]
    for k, (name, desc, st) in enumerate(opts):
        yy = py + 76 + k * 80
        if st == 'hover':
            d.rounded_rectangle((px + 18, yy - 8, px + 642, yy + 62), radius=10, fill=BRASS + (56,), outline=BRASS + (255,), width=1)
        spaced(d, (px + 36, yy), name.upper(), font(CINZEL, 24, 500), TEXT_HI, spacing=3)
        d.text((px + 36, yy + 32), desc, font=font(CORM, 22, 500), fill=TEXT_LO)
    # the corner: build number only (the bottom edge stays clear of anything else)
    d.text((1880, 1046), 'v0.1 · build', font=font(CORM, 18, 500), fill=TEXT_LO + (140,), anchor='rs')
    im = Image.alpha_composite(im, ov)
    im.convert('RGB').save(out, quality=92)


def plaque(name, line, sub=None, w=880):
    """The room-transition plaque: the room's name in Cinzel between the ornament rules, its line in Cormorant italic."""
    H = 230 if sub else 190
    im = Image.new('RGBA', (w, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    panel(d, (0, 0, w - 1, H - 1), r=18)
    dv = divider(int(w * 0.62), 22)
    im.alpha_composite(dv, (int(w / 2 - dv.size[0] / 2), 24))
    spaced(d, (w / 2, 92), name.upper(), font(CINZEL, 46, 500), TEXT_HI, spacing=6, anchor='mm')
    t = Image.new('RGBA', (w, 50), (0, 0, 0, 0))
    ImageDraw.Draw(t).text((w / 2, 25), line, font=font(CORM, 30, 500), fill=BRASS + (255,), anchor='mm')
    t = italic(t, 0.18)
    im.alpha_composite(t.crop((0, 0, w, 50)), (0, 124))
    if sub:
        d.text((w / 2, 190), sub, font=font(CORM, 24, 500), fill=TEXT_LO, anchor='mm')
    dv2 = divider(int(w * 0.3), 16)
    im.alpha_composite(dv2, (int(w / 2 - dv2.size[0] / 2), H - 24))
    return im


def ink_dots(d, cx, cy, k):
    """The loading mark: three ink dots filling in turn (no wheel, no spinner: the wheel is never shown)."""
    for i in range(3):
        x = cx + (i - 1) * 22
        if i <= k:
            d.ellipse((x - 5, cy - 5, x + 5, cy + 5), fill=TEXT_HI + (230,))
        else:
            d.ellipse((x - 5, cy - 5, x + 5, cy + 5), outline=TEXT_LO + (140,), width=1)


def loading_screen(bg_path, out):
    im = backdrop(bg_path)
    dark = Image.new('RGBA', im.size, (6, 6, 9, 205))
    im = Image.alpha_composite(im.filter(ImageFilter.GaussianBlur(3)), dark)       # a still of the room behind, dimmed (pre-blurred image: no runtime blur)
    p = plaque('The Reading Room', 'Stratum 0 · Attested', '12 of 228 restored')
    im.alpha_composite(p, (int(960 - p.size[0] / 2), 360))
    d = ImageDraw.Draw(im)
    ink_dots(d, 960, 680, 1)
    q = Image.new('RGBA', (1400, 60), (0, 0, 0, 0))
    ImageDraw.Draw(q).text((700, 30), 'THE KEY TO THE ORDER OPENS THE ORDER.', font=font(CORM, 30, 500), fill=TEXT + (220,), anchor='mm')
    im.alpha_composite(italic(q, 0.18).crop((0, 0, 1400, 60)), (260, 760))
    d.text((960, 810), 'a brass plate in the Vestibule (writing/look-texts.yaml)', font=font(CORM, 22, 500), fill=TEXT_LO + (170,), anchor='mm')
    im.convert('RGB').save(out, quality=92)


def room_card(bg_path, out):
    """In play: the plaque fades in over the room as you step through a door, holds 2.5 s, fades."""
    im = vignette(backdrop(bg_path), 0.35)
    p = plaque('The Lead Stack', 'Stratum IV · the Unending Survey')
    im.alpha_composite(p, (int(960 - p.size[0] / 2), 250))
    im.convert('RGB').save(out, quality=92)


def page(size=(1600, 1000), seed=3):
    rng = np.random.default_rng(seed)
    W, H = size
    base = np.array((232, 222, 196), np.float32)
    n = rng.random((H // 8 + 1, W // 8 + 1))
    n = np.asarray(Image.fromarray((n * 255).astype(np.uint8)).resize((W, H), Image.BICUBIC), np.float32) / 255
    img = base[None, None, :] * (0.93 + 0.1 * n[..., None])
    yy, xx = np.mgrid[0:H, 0:W]
    edge = np.clip(1 - np.minimum.reduce([xx, W - xx, yy, H - yy]) / 140, 0, 1)
    img *= (1 - 0.28 * edge[..., None])
    return Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).convert('RGBA')


def hand_text(im, xy, text, fpath, size, col, angle=0):
    f = font(fpath, size)
    tmp = Image.new('RGBA', (1400, size * 2), (0, 0, 0, 0))
    ImageDraw.Draw(tmp).text((10, size // 2), text, font=f, fill=col + (235,))
    tmp = tmp.rotate(angle, resample=Image.BICUBIC, expand=True)
    im.alpha_composite(tmp, xy)


def scribble(im, x, y, width, col, rng):
    """A line of the player's own writing, unreadable on purpose (the player's words are their own): a pen running
    along the rule in small loops and gaps, in the player's ordinary hand (not the green notes' face)."""
    d = ImageDraw.Draw(im)
    t = 0.0
    while t < width:
        word = rng.uniform(40, 130)
        seg = [(x + t + s, y + 6 * math.sin(s / rng.uniform(3.0, 5.0)) - 7 * abs(math.sin(s / 11.0)) * rng.uniform(0.4, 1.0))
               for s in np.arange(0, word, 2.0)]
        d.line(seg, fill=col + (215,), width=2, joint='curve')
        t += word + rng.uniform(14, 26)


def ending_boards(bg_path, out_dir):
    """Stills for the endings and the Turning (docs/ui/title-and-menus.md § The endings and the Turning)."""
    os.makedirs(out_dir, exist_ok=True)
    W, H = 1920, 1080
    # The green hand is the player's by inference only (the design ruling; writing's endings check A6, A10, A14): no board
    # puts a green note's line in the player's mouth, draws the player's page in the green notes' face, or has the
    # pencil copy the green. Every quoted line is writing's own (panel-texts.yaml endings; the-last-green-card).
    # 1. Write back: the ledger of returns, open on its stand, your page laid in it in your own hand; at the last
    #    shelf, a cut to the page, and Flett's last pencil beside it (found only now)
    pg = page((W, H))
    d = ImageDraw.Draw(pg)
    for k in range(14):
        d.line((260, 200 + k * 52, 1660, 200 + k * 52), fill=(170, 190, 205, 90), width=1)
    d.text((300, 132), 'Returned  ·  To  ·  By', font=font(CARD, 30), fill=(60, 56, 54))   # the ledger's ruled heading
    d.text((300, 196), "[ your last page to Flett: the player's own words, in the player's own hand ]",
           font=font(CORM, 28, 500), fill=(120, 112, 100))
    rng = np.random.default_rng(11)
    for k, w in enumerate((1180, 1240, 1060, 1210, 620)):                # the page as lines of the player's writing
        scribble(pg, 300, 302 + k * 52, w, GREEN, rng)
    hand_text(pg, (1000, 640), 'It came. Your hand. ‘Spine first.’', PENCIL, 40, PENCIL_GREY, -1)
    d.text((1660, 1010), '1 · Write back: your page in the ledger of returns; at the last shelf, the last pencil beside it',
           font=font(CORM, 26, 500), fill=(60, 55, 50), anchor='rs')
    pg.convert('RGB').save(os.path.join(out_dir, 'ending_write_back.jpg'), quality=90)
    # 2. Hold the wheel: the Returns (bare pale boards, the chair facing the slot, the tray beside it), one held
    #    moment: the colour drained but for the inks, the light doubled, tea in the clean cup on the tray, and the
    #    pencil appearing beside the last green card on the ledge
    returns = os.path.join(UI, 'returns_slot.jpg')
    im = backdrop(returns if os.path.exists(returns) else bg_path).filter(ImageFilter.GaussianBlur(1.0))
    arr = np.asarray(im, np.float32)
    grey = arr[..., :3].mean(-1, keepdims=True)
    arr[..., :3] = arr[..., :3] * 0.35 + grey * 0.65                    # the held moment: colour drains but for the inks
    im = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), 'RGBA')
    shifted = im.copy(); shifted.putalpha(70)
    im.alpha_composite(shifted, (14, 0))                                 # a second set of shadows: two turns on one page
    steam = Image.new('RGBA', im.size, (0, 0, 0, 0))                     # the clean cup, poured: steam, held still
    sd = ImageDraw.Draw(steam)
    for k in range(3):
        pts = [(818 + 6 * k + 9 * math.sin(t / 7 + k), 818 - t * 2.2) for t in range(0, 60)]
        sd.line(pts, fill=(250, 250, 246, 70), width=5)
    im.alpha_composite(steam.filter(ImageFilter.GaussianBlur(3)))
    card = page((900, 573), seed=5)                                       # the buff index card (11 x 7 cm), in close-up
    cd = ImageDraw.Draw(card)
    cd.rectangle((0, 0, 899, 572), outline=(150, 135, 105, 255), width=2)
    for k, line in enumerate(('The chair faces the slot, a little to one side.', 'Teapot and cups on the tray, by the chair.',
                              'This card on the ledge.', 'Sit a while. Then pull the door to', 'behind you. Someone will be along.')):
        hand_text(card, (26, 40 + k * 50), line, KALAM, 21, GREEN, 0)    # small, on the left; the card's right side bare
    hand_text(card, (560, 120), 'Oh. There', PENCIL, 34, PENCIL_GREY, -3)   # the pencil, in the bare space
    hand_text(card, (580, 176), 'you are.', PENCIL, 34, PENCIL_GREY, -3)
    card = card.resize((675, 430), Image.LANCZOS)                       # the inset, clear of the slot and the chair
    im.alpha_composite(card.rotate(1.5, resample=Image.BICUBIC, expand=True), (70, 70))
    ImageDraw.Draw(im).text((1880, 1046), '2 · Hold the wheel: the Returns, one held moment; footsteps, tea in the clean cup, '
                            'the pencil beside the last green card', font=font(CORM, 26, 500), fill=TEXT + (230,), anchor='rs')
    im.convert('RGB').save(os.path.join(out_dir, 'ending_hold_the_wheel.jpg'), quality=90)
    # 3. Turn together (hidden): the two hands side by side, each its own: the green's line, and beside it Flett's
    #    pencil in its own words (the last beat, at the last shelf of the wing). The pencil answers; it never copies
    pg = page((W, H), seed=8)
    d = ImageDraw.Draw(pg)
    for k in range(14):
        d.line((260, 200 + k * 52, 1660, 200 + k * 52), fill=(170, 190, 205, 90), width=1)
    hand_text(pg, (300, 300), 'Spine first. Always spine first.', KALAM, 44, GREEN, 1)
    hand_text(pg, (1010, 420), 'So this is where you’re from.', PENCIL, 40, PENCIL_GREY, -1)
    d.text((1660, 1010), '3 · Turn together: the two hands side by side, each its own; at the last shelf, the pencil',
           font=font(CORM, 26, 500), fill=(60, 55, 50), anchor='rs')
    pg.convert('RGB').save(os.path.join(out_dir, 'ending_turn_together.jpg'), quality=90)
    # 4. The Turning: every book leaves its shelf, the rooms go dark one by one, ink lifts off every margin but the green
    im = backdrop(bg_path)
    arr = np.asarray(im, np.float32)
    yy = np.linspace(0, 1, H)[:, None, None]
    arr[..., :3] *= 0.25 + 0.75 * (1 - yy) ** 2                         # the dark rises from the floor
    im = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), 'RGBA')
    d = ImageDraw.Draw(im)
    rng = np.random.default_rng(4)
    for _ in range(420):                                                 # motes of lifted ink drifting up (not the green)
        x, y, r = rng.uniform(0, W), rng.uniform(0, H), rng.uniform(1, 3.5)
        d.ellipse((x - r, y - r, x + r, y + r), fill=(30, 26, 30, int(rng.uniform(60, 160))))
    for _ in range(40):                                                  # the green stays: a few points of it held still
        x, y = rng.uniform(300, 1600), rng.uniform(250, 800)
        d.ellipse((x - 2, y - 2, x + 2, y + 2), fill=GREEN + (220,))
    d.text((1880, 1046), '4 · The Turning: books leave their shelves, the house goes dark, every margin wiped but the green', font=font(CORM, 26, 500), fill=TEXT + (230,), anchor='rs')
    im.convert('RGB').save(os.path.join(out_dir, 'the_turning.jpg'), quality=90)
    # 5. The hand-over: the Vestibule again, the house's own card on the letter rack
    pg = Image.new('RGBA', (W, H), (14, 12, 11, 255))
    card = Image.new('RGBA', (900, 520), (244, 238, 222, 255))
    cd = ImageDraw.Draw(card)
    for k in range(8):
        cd.line((40, 150 + k * 44, 860, 150 + k * 44), fill=(160, 185, 205, 150), width=1)
    cd.line((40, 110, 860, 110), fill=(194, 90, 78, 200), width=2)
    cd.text((60, 60), 'THE KEEPER', font=font(CARD, 40), fill=(40, 36, 34))       # no stop: letter-of-appointment `turned`
    cd.text((60, 160), 'The house is yours.', font=font(CARD, 36), fill=(40, 36, 34))
    cd.text((60, 248), 'Begin where you are.', font=font(CARD, 36), fill=(40, 36, 34))
    card = card.rotate(-2.5, resample=Image.BICUBIC, expand=True)
    pg.alpha_composite(card, (500, 250))
    ImageDraw.Draw(pg).text((1880, 1046), '5 · After the Turning: the Vestibule, the house\'s own card on the rack, the first green note on the desk', font=font(CORM, 26, 500), fill=TEXT + (230,), anchor='rs')
    pg.convert('RGB').save(os.path.join(out_dir, 'after_the_turning.jpg'), quality=90)


def main(bg=None):
    os.makedirs(UI, exist_ok=True)
    os.makedirs(MOCK, exist_ok=True)
    title_lockup(1.0).save(os.path.join(UI, 'title_lockup.png'))
    divider().save(os.path.join(UI, 'divider.png'))
    plaque('The Reading Room', 'Stratum 0 · Attested').save(os.path.join(UI, 'plaque_example.png'))
    title_screen(bg, os.path.join(MOCK, 'title_menu.jpg'))
    loading_screen(bg, os.path.join(MOCK, 'loading.jpg'))
    room_card(bg, os.path.join(MOCK, 'room_card.jpg'))
    ending_boards(bg, os.path.join(MOCK, 'endings'))


if __name__ == '__main__':
    import sys
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(UI, 'keyart_reading_room.jpg'))
