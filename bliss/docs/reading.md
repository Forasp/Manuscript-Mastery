# The reading view

Reading should feel like reading a page of a book, not a HUD panel. The reading view shows a
page background: an open book, a scroll or a tablet. The text is laid out into it in a period
serif, in ink that multiplies the paper.

- **Held** (the default for art's cut-outs): the book is held up in front of the
  camera. The world goes on behind it, a little dimmed and blurred, and the book breathes. See
  Held, below.
- **Full screen:** contain or cover, for a background meant to fill the screen.

Engine: `shell/reading.inc`. Game API: `game/world_api.h` ▸ THE READING VIEW. Proved by
`bliss_smoke --reading` (ctest `reading`) and `tests/e2e_reading.js`.

## Opening, turning, closing (game code)

```cpp
world_reading_open("book", markup, page);   // false: no such layout
// once a frame while it is open:
switch (world_reading_drive()) {            // Left/Right/LB/RB turn, Up/Down scroll a scroll,
case -1: world_reading_close(); break;      // a click on the left/right half turns; -1 = Back pressed
default: break;
}
int bookmark = world_reading_page();        // keep it; world_reading_goto(bookmark) returns to it
```

- **The text:** rich-text markup (`engine/ui/rich_text.h`). A blank line starts a paragraph; `<i>`,
  `<b>`, `<p ...>`, `<pagebreak>`, named styles. It is laid out in the layout's type unless the
  markup says otherwise.
- **A book:** two pages a spread. `world_reading_page()` is the left page's index;
  `world_reading_turn(±1)` moves a spread. An odd page count leaves the last right page blank.
- **A page:** one page, turned by one.
- **A scroll:** one tall window between the rolled ends. Its text is one long page, cut to the
  height it runs. The wheel scrolls it, and so does `world_reading_turn` (most of a window) or
  Up/Down in the drive (three lines). `world_reading_page()` is its scroll in reference px.
- **While it is open,** no other UI canvas is laid out or drawn (`UiSystem::set_exclusive`). The
  HUD is hidden, untouched, and comes back as it was. Focus, hover and a press in it are dropped.
- **The pointer lock is the game's.** The view neither takes nor releases it. A game whose pages
  should take clicks calls `world_pointer_lock(false)` when it opens; under a lock the drive
  ignores clicks.
- **Walking while reading** is the game's call too. The view does not stop the sim or the
  keeper. But the drive turns pages on the nav directions (arrow keys, the D-pad and the left
  stick), so a game that lets the keeper walk with a held book reads its own page-turn keys
  instead of calling `world_reading_drive`, or calls it only for Back.
- **Presentation only:** nothing is sim state, hashed or sent. Each peer reads on its own screen.

## Layouts

A layout is data, so art's backgrounds drop in without code. There are two ways to write one.

### Art's sidecar (one source of truth per background)

`assets/sprites/<background>.reading.json`, beside `<background>.png`. It is the same file art's
`art/tools/reading_mock.py` reads:

```json
{"kind": "spread", "rects": [[0.08, 0.12, 0.46, 0.88], [0.54, 0.12, 0.92, 0.88]],
 "scroll": false, "ink": "#2A211B", "font": "garamond", "form": "octavo"}
```

- **`rects`:** text-safe areas, normalised to the image (0..1, top-left origin, y down), as
  `[x0, y0, x1, y1]`. A spread lists its left page first.
- **`kind`:** `spread` is a book; `page` and `tablet` are a page; `scroll`, or `"scroll": true`,
  is a scroll with its one tall rect.
- **The image size:** publish reads it from the PNG's header, so the background must be a PNG.
  The layout's name is the background's.
- **`ink` and `font`:** hints. `garamond` is EB Garamond, `fell` is IM Fell English; any other
  name is tried as a family, before Garamond and Georgia. A `"text"` block in the sidecar, in
  the form below, wins over both.
- **Placement:** a sidecar is held (see Held, below). `"fit": "cover"` or `"fit": "contain"` makes
  it full screen (see Fitting, below).
- **`form`** (held): the book form, which sizes it. See Held.
- **The type size,** when nothing gives one, follows the image's height:
  - held: 2.6% over the form's scale, so a small book holds fewer words, not smaller ones;
  - full screen: 2.2% for a page, 2.6% for a scroll.
- **A ruled page** (a ledger): `"rule_pitch"` and `"rule_first"`, fractions of the image's height,
  one number for every page or one per page (`[left, right]`). They give the rules' spacing and the
  y of one rule. See Ruled pages, below.
- **For the period faces to show,** the project ships them as project fonts (`docs/project-json.md`
  ▸ Fonts: EB Garamond and IM Fell English are in `art/fonts`). Without them the stack falls back
  to Garamond, Palatino or Georgia.

### The full form

A project's `assets/reading/<name>.json`, in image pixels, with the type spelled out:

```json
{
  "kind": "book",                         // "book" (two pages) | "page" (one) | "scroll"
  "image": "reading_spread_large",        // a sprite: assets/sprites/reading_spread_large.png
  "size": [2048, 1280],                   // the image's pixels: everything below is in them
  "pages": [[180, 150, 760, 980], [1110, 150, 760, 980]],   // text rects x, y, w, h (a book: left, right)
  "text": {
    "font": "\"IM Fell English\", Garamond, Georgia, serif",   // optional: the period serif by default
    "size": 26, "ink": "#2b1c0e", "line_height": 1.45,       // px, rgb(a) hex, x the size
    "align": "justify", "indent": 22, "para_space": 8, "margin": 0,
    "drop_cap": 3,                                            // lines (0 none)
    "multiply": true                                          // the ink multiplies the paper
  },
  "backdrop": "#0d0a08eb"                  // what is around the page (rgba hex)
}
```

- **Fitting:** the image is centred on the screen, and a rect in image pixels is a rect on the
  image wherever it lands; the type scales with it.
  - **Contain** (`fit` 0, the default for the full form and the built-ins) shows the whole image.
  - **Cover** (`fit` 1, the default for art's sidecars) fills the screen. It stops short wherever a
    text rect would come nearer the screen's edge than 4%, so the text is never cropped. The rest of
    the image is, and the backdrop shows past it.
  - Measured on art's round 1 (1792 × 1024) at 16:10, 21:9 and 4:3 (`tests/e2e_reading.js` with
    `READING_ART`).
  - The player's UI scale is divided out, so the page always fits.
  - Keep a book's two rects the same size; each paginates the text in its own box.
- **Ruled pages:** with a rule pitch, a page's line height is the pitch and its paragraphs take no
  extra space. Its first baseline is moved down onto the next rule, so every line sits on one.
  Hand-drawn rules drift: art's round-1 ledger (D_1) fits 31.2 px on the left page and 29.9 px on
  the right, within about 5 px. A background meant for ruled text reads best with even rules.
- **Publishing:** `tools/publish_project.js` carries every layout, in either form, in the published index
  (`index.reading`); a built page carries them as `BLISS_PROJECT.reading` (`tools/build_game.py`).
  The player shell defines them in the engine at boot. A layout with the name of a built-in
  replaces it.
- **In code:** `world_reading_define(ReadingLayoutDef)`, for a game or a test.

### Held

Art's round 2 (`art/concepts/reading-ui/round2/cut/`): one cut-out per book form, a PNG with alpha
round the book, its rects fractions of the cut-out. Placement is `fit` READING_FIT_HELD (2).

- **Where it goes:** the cut-out is drawn over the running world at `hold` × the form's scale of the
  screen's height (0.8 × 1 by default), its aspect kept. It is never wider than 96% of the screen.
  Its centre sits `hold_y` of the screen's height below the middle (0.04), a little low, as a book is
  held. The text rects are children of the image, so they go with it.
- **Sized by form:** a sidecar's `"form"` gives the scale, or else the background's name does
  (art ships the chosen forms as `reading_<form>.png`: `reading_octavo` is an octavo). A `"scale"` of its
  own wins.

  | form | duodecimo | octavo | quarto | folio | ledger | scroll | tablet |
  |---|---|---|---|---|---|---|---|
  | scale | 0.75 | 0.88 | 0.95 | 1.08 | 1.04 | 1.15 | 0.85 |
  | height at hold 0.8 | 60% | 70% | 76% | 86% | 83% | 92% | 68% |

- **The world behind:**
  - dimmed by the backdrop, 18% by default (`"dim"` in a sidecar, or `"backdrop"`);
  - blurred, as depth of field, by `blur` px at 1080 lines (2.5). The shell puts a CSS blur on the
    3D canvas while the view is open (`bliss_reading_fx`) and takes it off when it closes.
- **Breathing:** a slow bob (about 0.6% of the screen's height, every 4.6 s) and a slower sideways
  drift (0.4%, every 7.3 s), on display time. `sway` scales them (0 still). The player's reduced
  motion (`world_reduced_motion`, `docs/accessibility.md`) stills the book at its rest.
- **The hands' hook:** `world_reading_placement(ReadingPlacement&)` gives the book's rect this frame
  (UI px, top-left origin, swaying) and its two grips. The grips default to the left and right
  edges at 60% of the height (`"grips": [[x, y], [x, y]]`, fractions of the cut-out). The keeper's
  first-person hands (SK_KeeperHands) can pose to them. The book is UI, drawn over the 3D frame, so
  thumbs that should lie over the pages need a layer above it. That's for when the hands come.
- **In a sidecar:** `"hold"`, `"hold_y"`, `"scale"` or `"form"`, `"dim"`, `"blur"`, `"sway"` and
  `"grips"`, each optional. In code: the same fields of `ReadingLayoutDef`.
- **Measured** on art's seven round-2 cut-outs at 16:10, 21:9 and 4:3 (`tests/e2e_reading.js` with
  `READING_ART` set to them, with the sidecars' forms). It is also checked over the sample's running
  world: dimmed, blurred, breathing, stilled.

### Built in, until art's arrive

- **`book`:** a two-page spread (1600 × 1000) on `@parchment_spread`.
- **`scroll`:** a sheet between two wooden rollers (900 × 1400) on `@parchment_scroll`.

A sprite name starting with `@parchment` is painted by the shells procedurally: warm paper,
flecks and fibres, browned edges, the gutter's shadow, rollers. It is the same every time.

## Under it

- **The view is ordinary UI:** a canvas, a backdrop panel, the background (a UiImage), a UiRichText
  per page rect, and for a scroll a UiScroll window. `bliss_reading_node(k)` names them for a
  shell or a test.
- **UiRichText `blend`** (field 15, appended; `UIF_RICH_BLEND`): 1 draws the node's ink with
  `multiply`, so the paper's grain shows through the letters. It does not re-lay anything out.
- **`UiSystem::set_exclusive(canvas)`:** while set, `solve()` lays out only that canvas, so only
  it is drawn, hit-tested, scrolled and navigated.
- **Held:** the canvas's reference is the screen at the held scale. The image is anchored at the
  centre; its offsets carry the drop and the sway, set once a frame before the UI is laid out
  (`reading_frame`, on display time).
