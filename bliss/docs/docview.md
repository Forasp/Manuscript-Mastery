# The document view

A document in the world should read as a document, not as a HUD panel. The document view shows a
background: an open spread, a sheet, a long strip, a screen. The text is laid out into it,
in ink that multiplies the paper.

What kinds of document a game has, how large each is in the hand and what it is set in are the project's own
(Forms and fonts, below). The engine knows three kinds of page: a spread, a single and a scroll.

- **Held** (the default for a background with a sidecar): the document is held up in front of the
  camera. The world goes on behind it, a little dimmed and blurred, and the document breathes. See
  Held, below.
- **Full screen:** contain or cover, for a background meant to fill the screen.

Engine: `shell/docview.inc`. Game API: `game/world_api.h` ▸ THE DOCUMENT VIEW. Proved by
`bliss_smoke --docview` (ctest `docview`; section 7 for turning pages, the end hook, the mark and
`keep_next`) and `tests/e2e_docview.js`.

## Opening, turning, closing (game code)

```cpp
world_docview_open("spread", markup, page);   // false: no such layout
// once a frame while it is open:
switch (world_docview_drive()) {            // Left/Right/LB/RB turn, Up/Down scroll a scroll,
case -1: world_docview_close(); break;      // a click on the left/right half turns; -1 = Back pressed
default: break;
}
int bookmark = world_docview_page();        // keep it; world_docview_goto(bookmark) returns to it
```

- **The text:** rich-text markup (`engine/ui/rich_text.h`). A blank line starts a paragraph; `<i>`,
  `<b>`, `<p ...>`, `<pagebreak>`, named styles. It is laid out in the layout's type unless the
  markup says otherwise.
- **A spread:** two facing pages. `world_docview_page()` is the left page's index;
  `world_docview_turn(±1)` moves a spread. An odd page count leaves the last right page blank.
- **A single:** one page, turned by one.
- **A long text:** it is laid out into as many pages as it needs, broken between lines, never
  inside a word. A text that fits one spread (or one page) is shown as before: one view, no mark.
- **A scroll:** one tall window. Its text is one long page, cut to the
  height it runs. The wheel scrolls it, and so does `world_docview_turn` (most of a window) or
  Up/Down in the drive (three lines). `world_docview_page()` is its scroll in reference px.
- **While it is open,** no other UI canvas is laid out or drawn (`UiSystem::set_exclusive`). The
  HUD is hidden, untouched, and comes back as it was. Focus, hover and a press in it are dropped.
  The exception is one canvas the game sets beside it (`world_ui_beside_exclusive`, e.g. a key bar): drawn over it, never hit,
  navigated or focused, and it ends when the exclusive canvas changes.
- **The pointer lock is the game's.** The view neither takes nor releases it. A game whose pages
  should take clicks calls `world_pointer_lock(false)` when it opens; under a lock the drive
  ignores clicks.
- **Walking while reading** is the game's call too. The view does not stop the sim or the
  player. But the drive turns pages on the nav directions (arrow keys, the D-pad and the left
  stick), so a game that lets the player walk with a held document reads its own page-turn keys
  instead of calling `world_docview_drive`, or calls it only for Back.
- **Presentation only:** nothing is sim state, hashed or sent. Each peer reads on its own screen.

## Turning pages, and past the last one

```cpp
if (!world_docview_turn(dir)) { /* nothing more that way */ }   // 1 when it turned
world_docview_on_end([](int dir, void*) {                         // or a hook, which the drive calls too
    // dir +1: past the last page; -1: before the first. Open another text, or close:
    world_docview_open("spread", next_markup, 0);                 // the next, at its start
    world_docview_open("spread", prev_markup, INT_MAX);           // or the one before, at its end
}, nullptr);
world_docview_page_mark("page %d of %d");                         // the mark's words ("" none)
```

- **`world_docview_turn(dir)`** returns 1 when the view turned and 0 when there is nothing more that
  way: the first or last spread (or page), a scroll at its top or bottom, or no view open.
- **The end hook** (`world_docview_on_end(fn, user)`): a turn asked past the first or last page calls
  it with the direction, before the turn returns 0. The drive's turns (arrows, the D-pad, a click
  on a page's half) go through it too. The hook may open another text in place or close the view. A
  drive whose hook did either stops there and returns 1 when a view is open, else 0. One hook at a
  time; `nullptr` takes it away.
- **The text changed in place:** `world_docview_set_text(markup)` replaces the open view's text and
  keeps everything else: the layout, the page (or the new text's last, if it is shorter), the place,
  the sway and the blur. Nothing closes or opens again, and the end hook does not fire. It returns false when no
  view is open.
- **Opening at the end:** `world_docview_open` with a page past the last opens at the last spread.
- **The page mark:** a line of small type (0.72 × the text's size) centred under the text rects, in
  the layout's ink at 80%, multiplied as the text is. It shows only while the text runs to more than one
  view: "1 / 3" by default, the spread (or page) now and the spreads in all. `world_docview_page_mark(fmt)`
  gives the game's words: two `%d` at most, `""` for none, a stray `%` shown as itself. It holds for
  the open view and every one after it. A scroll has none.
- **Headings kept with their text:** the rich-text paragraph key `keep_next` (`<p keep_next>`, or in
  a named style). A paragraph with it starts the next page rather than end this one without two
  lines of the text that follows. A run of them (a title, then a byline) moves as one, each counted
  as a line. A run taller than a whole page breaks where it falls.
- **Keys:** the engine adds none. `world_docview_drive` turns on the nav directions; a game that
  lets the player walk while reading turns on its own actions (see above) and calls
  `world_docview_turn`.

## Layouts

A layout is data, so backgrounds drop in without code. There are two ways to write one.

### A background's sidecar (one source of truth per background)

`assets/sprites/<background>.docview.json`, beside `<background>.png`:

```json
{"kind": "spread", "rects": [[0.08, 0.12, 0.46, 0.88], [0.54, 0.12, 0.92, 0.88]],
 "scroll": false, "ink": "#2A211B", "font": "body", "form": "pocket"}
```

- **`rects`:** text-safe areas, normalised to the image (0..1, top-left origin, y down), as
  `[x0, y0, x1, y1]`. A spread lists its left page first.
- **`kind`:** `spread` is two facing pages; `scroll`, or `"scroll": true`, is a scroll with its one tall rect; any
  other name is a single page.
- **The image size:** publish reads it from the PNG's header, so the background must be a PNG.
  The layout's name is the background's.
- **`ink` and `font`:** hints. `font` is a name in the project's own table (Forms and fonts, below); any other
  name is tried as a family, before Georgia. A `"text"` block in the sidecar, in
  the form below, wins over both.
- **Placement:** a sidecar is held (see Held, below). `"fit": "cover"` or `"fit": "contain"` makes
  it full screen (see Fitting, below).
- **`form`** (held): one of the project's forms, which sizes it. See Forms and fonts.
- **The type size,** when nothing gives one, follows the image's height:
  - held: 2.6% over the form's scale, so a small form holds fewer words, not smaller ones;
  - full screen: 2.2% for a page, 2.6% for a scroll.
- **A ruled page:** `"rule_pitch"` and `"rule_first"`, fractions of the image's height,
  one number for every page or one per page (`[left, right]`). They give the rules' spacing and the
  y of one rule. See Ruled pages, below.
- **For a face of its own to show,** the project ships it as a project font (`docs/project-json.md`
  ▸ Fonts). Without it the list falls back to what the machine has.

### The full form

A project's `assets/docview/<name>.json`, in image pixels, with the type spelled out:

```json
{
  "kind": "spread",                       // "spread" (two pages) | "single" (one) | "scroll"
  "image": "page_spread_large",           // a sprite: assets/sprites/page_spread_large.png
  "size": [2048, 1280],                   // the image's pixels: everything below is in them
  "pages": [[180, 150, 760, 980], [1110, 150, 760, 980]],   // text rects x, y, w, h (a spread: left, right)
  "text": {
    "font": "Garamond, Georgia, serif",   // optional: a plain serif by default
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
  - **Cover** (`fit` 1, a sidecar may ask for it) fills the screen. It stops short wherever a
    text rect would come nearer the screen's edge than 4%, so the text is never cropped. The rest of
    the image is, and the backdrop shows past it.
  - Measured on full-screen backgrounds (1792 × 1024) at 16:10, 21:9 and 4:3 (`tests/e2e_docview.js` with
    `DOCVIEW_ART`).
  - The player's UI scale is divided out, so the page always fits.
  - A spread's two pages share one text box: the narrower width and the shorter height of its two rects, each at
    its own rect's top left. Each page's node paginates the whole text, so two boxes of different sizes would
    break it differently: lines would be skipped or repeated at a spread, and a page's end never shown. A ruled
    spread's two boxes hold the same number of rules. Proved by `bliss_smoke --docview` section 8, which pages through
    a long text and checks that every word is shown once, in order.
- **Ruled pages:** with a rule pitch, a page's line height is the pitch and its paragraphs take no
  extra space. Its first baseline is moved down onto the next rule, so every line sits on one.
  Hand-drawn rules drift: one measured ruled spread fits 31.2 px on the left page and 29.9 px on
  the right, within about 5 px. A background meant for ruled text reads best with even rules.
- **Publishing:** `tools/publish_project.js` carries every layout, in either form, in the published index
  (`index.docview.layouts`); a built page carries them as `BLISS_PROJECT.docview` (`tools/build_game.py`).
  The player shell defines them in the engine at boot. A layout with the name of a built-in
  replaces it.
- **In code:** `world_docview_define(DocviewLayoutDef)`, for a game or a test.

### Held

One cut-out per form: a PNG with alpha round the document, its rects fractions of the cut-out. Placement is `fit` DOCVIEW_FIT_HELD (2).

- **Where it goes:** the cut-out is drawn over the running world at `hold` × the form's scale of the
  screen's height (0.8 × 1 by default), its aspect kept. It is never wider than 96% of the screen.
  Its centre sits `hold_y` of the screen's height below the middle (0.04), a little low, as a document is
  held. The text rects are children of the image, so they go with it.
  `world_docview_lift(frac)` raises it by frac of the screen's height (0..0.2, never past the top of the screen); 0 again
  when the view closes (an open over an open keeps it).
- **Sized by form:** the project's `forms` table gives the scale. A `"scale"` in the sidecar wins.
- **The world behind:**
  - dimmed by the backdrop, 18% by default (`"dim"` in a sidecar, or `"backdrop"`);
  - blurred, as depth of field, by `blur` px at 1080 lines (2.5). The shell puts a CSS blur on the
    3D canvas while the view is open (`bliss_docview_fx`) and takes it off when it closes.
- **Breathing:** a slow bob (about 0.6% of the screen's height, every 4.6 s) and a slower sideways
  drift (0.4%, every 7.3 s), on display time. `sway` scales them (0 still). The player's reduced
  motion (`world_reduced_motion`, `docs/accessibility.md`) stills it at its rest.
- **The hands' hook:** `world_docview_placement(DocviewPlacement&)` gives the document's rect this frame
  (UI px, top-left origin, swaying) and its two grips. The grips default to the left and right
  edges at 60% of the height (`"grips": [[x, y], [x, y]]`, fractions of the cut-out). A game's
  first-person hands can pose to them. The document is UI, drawn over the 3D frame, so
  thumbs that should lie over the pages need a layer above it.
- **In a sidecar:** `"hold"`, `"hold_y"`, `"scale"` or `"form"`, `"dim"`, `"blur"`, `"sway"` and
  `"grips"`, each optional. In code: the same fields of `DocviewLayoutDef`.
- **Measured** on seven cut-outs of one project at 16:10, 21:9 and 4:3 (`tests/e2e_docview.js` with
  `DOCVIEW_ART` set to them, and `DOCVIEW_CFG` to its project.json for the forms). It is also checked over the sample's running
  world: dimmed, blurred, breathing, stilled.

## Forms and fonts

The project names its own kinds of document and its own faces, in `project.json`:

```json
"docview": {
  "forms": { "pocket": 0.8, "large": 1.1 },
  "fonts": { "body": "\"My Serif\", Georgia, serif" }
}
```

- **`forms`:** a name and its scale, × `hold`. A sidecar says which it is with `"form"`, or by the last part of its
  background's name: `page_pocket.png` is a `pocket`. A name that is not in the table is scale 1.
- **`fonts`:** a name and its font family list, for a sidecar's `"font"`.

Both are read without regard to case. The engine has no forms or faces of its own.

### Built in, until a project's own arrive

- **`spread`:** two facing pages (1600 × 1000) on `@paper_spread`.
- **`single`** and **`scroll`:** one sheet (900 × 1400) on `@paper_single`; the scroll's text runs on in its window.

A sprite name starting with `@paper` is painted by the shells procedurally: warm paper,
flecks and fibres, browned edges, a spread's gutter shadow. It is the same every time.

## Under it

- **The view is ordinary UI:** a canvas, a backdrop panel, the background (a UiImage), a UiRichText
  per page rect, the page mark (a UiRichText, hidden while there is one view), and for a scroll a
  UiScroll window. `bliss_docview_node(k)` names them for a shell or a test (6 is the mark).
- **UiRichText `blend`** (field 15, appended; `UIF_RICH_BLEND`): 1 draws the node's ink with
  `multiply`, so the paper's grain shows through the letters. It does not re-lay anything out.
- **`UiSystem::set_exclusive(canvas)`:** while set, `solve()` lays out only that canvas, so only
  it is drawn, hit-tested, scrolled and navigated.
- **Held:** the canvas's reference is the screen at the held scale. The image is anchored at the
  centre; its offsets carry the drop and the sway, set once a frame before the UI is laid out
  (`docview_frame`, on display time).
