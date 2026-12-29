# Accessibility (2026-11-28)

Captions, reduced motion and readable text are the PLAYER'S and presentation only. The player shell
keeps them in the browser (`bliss:a11y:<page>`). They are never sim state, never hashed and never
sent, so two peers with different settings stay in lockstep (`bliss_smoke --accessibility` replays
a scene with every setting changed and gets the same hashes and the same save). The API is
`game/world_api.h` ▸ ACCESSIBILITY; the code is `shell/accessibility.inc`, `engine/ui/ui.*` ▸
READABLE TEXT, and `shell/game.html` ▸ drawCaptions / applyA11y.

## Captions

```cpp
int  world_caption(const char* text, int kind, int ms, int source);   // CAPTION_KEY / CAPTION_DETAIL / CAPTION_SPEECH
void world_caption_end(int id);          // a loop that stopped: fade it now
int  world_caption_next(int id, const char* text, int ms);   // a speaker's next words, in the place of the last
void world_captions_clear();
void world_captions_band(float y);       // the lower edge for now (0: the project's)
void world_captions_top(float y);        // the highest a stack may reach for now (0: the project's "top", or none)
int  world_captions_mode();  void world_captions_set_mode(int mode);  // 0 off, 1 key (default), 2 every sound
```

- **Kinds.** KEY events are shown by default; DETAIL ones (ambience, footsteps, far sounds) only
  when the player asks for every sound. SPEECH is a speaker's words: `world_caption_next` makes
  them. They show as KEY does and can be drawn in a style of their own (below).
- **On screen.** At most `max_lines` (default 3) show, oldest first. A caption already showing is
  refreshed, not repeated. Over the limit, the oldest DETAIL line goes first.
- **Timing.** Captions fade in over 150 ms and out over their last 400 ms, on display time.
  `ms` 0 means 3.5 s; text is up to 160 bytes.
- **Where it came from.** `source` (an object, or -1) is marked relative to the camera: "‹ " to the
  left (more than 35°), " ›" to the right, "(behind) " past 135°.
- **The band.** It is drawn centred, on ink plates (#0A0A0E at 0.82) with cream text (#F2EAD8),
  in a band ABOVE the bottom edge: its lower edge sits at `project.json` ▸ `"captions": { "y":
  0.72 }` of the height, so the bottom stays clear. Text is 20 px × the UI scale, up to a UI scale of 1.5
  (past it the text stays at 1.5×), and never under the minimum text size. Lines wrap at 70% of the width. Captions are drawn over every UI node.
  `world_captions_band(y)` moves the lower edge while a full-screen menu is up; 0 gives the project's back.

### The look, per kind

A project can style speech and sound captions apart. "speech" is SPEECH; "sound" is KEY and DETAIL.
Every key is optional, and a kind with none of them is drawn exactly as above.

```json
"captions": {
  "y": 0.72,
  "speech": { "font": "Georgia, serif", "italic": true, "size": 32, "line_height": 1.28, "color": "#F2EAD8",
              "plate": "rgba(10,10,14,0.78)", "radius": 14, "padding": [14, 34, 16, 34], "max_w": 980,
              "border": "#D4B26A", "border_width": 1, "border_opacity": 0.38, "bottom": 176 },
  "sound":  { "size": 21, "weight": 400, "padding": [5, 16, 6, 16], "gap": 8, "bottom": 120 }
}
```

| key | what | default |
|---|---|---|
| `plate`, `plate_opacity` | the plate's colour (any CSS colour; its own alpha counts) and an opacity over it | #0A0A0E at 0.82; 1 |
| `radius` | the plate's corners | 0.3 x size |
| `padding` | inside the plate: a number, or `[top, right, bottom, left]` | 0.27 x size above and below, 0.45 x size at the sides |
| `border`, `border_width`, `border_opacity` | a line round the plate | none |
| `font`, `weight`, `italic` | the family (a CSS font list), weight, italic or upright | "Segoe UI", 500, upright |
| `size` | text px | 20 screen px x the UI scale |
| `line_height` | a line's height, x size | 1.25 |
| `max_w` | a plate's widest; the text wraps inside it | 70% of the width |
| `gap` | between two plates of the kind | 0.3 x size |
| `min_px` | the smallest the text may be, in screen px | none |
| `color` | the text | #F2EAD8 |
| `bottom` | the lower edge of the kind's last plate, above the bottom of the screen | the band, `y` |

- Every length (size, radius, padding, border width, max_w, gap, bottom) is px at 1080p: it scales
  with the canvas height and grows with the player's UI scale. The text is never under `min_px`,
  the player's minimum text size, the game's presentation floor (below) or 12 px.
- A kind with a `bottom` stacks on its own, oldest on top, newest at the bottom. Kinds without one
  share the band.
- The engine keeps the rest: the mode, repeats, fading, the direction marks and the player's minimum.
  While a full-screen menu holds the band (`world_captions_band`), every kind stacks there as before.
- A font named here must already be loaded by the page; the shell loads none.
- `blissCaptions.style(obj)` swaps the project's style at run time, for tools and tests. `null`
  gives the project's back. `blissCaptions.look(kind)` returns the look a kind is drawn in.

### A height budget, for short screens

`"captions": { "max_height": 0.18 }` caps how tall a stack of captions may be, as a share of the
screen's height (0.05 to 0.6). There is none by default, and with none captions draw exactly as above.
With a budget:

- On a short screen (under 600 CSS px high), lines wrap at 90% of the width instead of 70%. A kind's
  own `max_w` widens to 90% too.
- A stack still taller than the budget is drawn smaller: its text, padding, corners and gaps shrink
  together, a step at a time, until it fits.
- The text never goes under `min_px`, the player's minimum text size, the presentation floor or 12 px.
  The minimum wins over the budget, so a stack at its floor may stay taller than the budget.
- The shrink is worked out once per set of captions and screen size, not every frame.
  `blissCaptions.fit()` returns the last frame's `{ k, wide, h, budget }`: the shrink, the wrap
  width, and the tallest stack and the budget in canvas px.

### The free band: clear of a top overlay

A game's top overlay (a clock, counters, objectives) grows with the UI scale too, and at a large scale on a
short screen a two-line caption and a sound line no longer fit between it and the bottom prompt. Name where
the overlay ends and a stack never climbs above it:

- `"captions": { "top": 250 }`: the overlay's lowest point, px at 1080p, grown with the full UI scale as
  the overlay is; or
- `world_captions_top(y)`: a fraction of the height, for a game that knows where its overlay ends this
  frame. It wins over the project's; 0 gives the project's back.

A stack taller than the band from there down to its lower edge shrinks exactly as under a height budget
(above; both together: the smaller of the two), to the same floors: the player's minimum still wins.
With neither, nothing changes.

## Reduced motion

`world_reduced_motion()` / `world_set_reduced_motion(on)`. It defaults to the player's OS setting
(`prefers-reduced-motion`) until they choose; their choice wins after that.

On, the engine calms its own motion:
- **Lights:** a light's flicker swings a quarter as deep and under half as fast.
- **Particles:** they move at half speed with 40% of the turbulence.
- **Bursts:** a burst is let out evenly over a third of a second instead of in one frame.

What only the game moves it must leave out when this is true: **head-bob, camera shake,
screen-edge pulses, flashing, a camera that lurches on a hit.**

## Readable text

```cpp
float world_ui_min_text_px();   void world_ui_set_min_text_px(float px);   // 0..48, 0 = none
float world_ui_min_text_floor(); void world_ui_set_min_text_floor(float px); // the game's, not saved; 0..48
int   world_ui_text_contrast(); void world_ui_set_text_contrast(int mode); // 0 authored, 1 4.5:1, 2 7:1
```

- **The minimum.** It is a floor on the drawn size of every label, button label and text field, in
  CSS px, grown by the player's UI scale (`world_ui_set_scale`). A 9 px label with a 13 px minimum
  draws at 13 px, and at 19.5 px with the UI scale at 1.5. A project sets the starting minimum
  with `"accessibility": { "min_text_px": 13 }`.
- **The game's floor.** `world_ui_set_min_text_floor(px)` (and `world_ui_min_text_floor()`) is a
  presentation floor the game sets, e.g. 15 px while the screen is under 900 px tall. It is in CSS px
  on screen, not grown by the UI scale. It is never saved, never shown as a setting, and never
  changes the player's minimum. Text is drawn at the larger of the two floors; captions keep to it too.
- **Contrast.**
  - At 1 (enhanced) every label reaches WCAG AA (4.5:1) against what it is drawn on; at 2 (high)
    it reaches AAA (7:1).
  - What it is drawn on is its own plate or the nearest UI ancestor's opaque plate.
  - A label with none gets one: ink under light text, cream under dark. Its colour then moves
    toward white or black until the ratio holds.
  - Rich text (UiRichText) keeps its authored styles: author its sizes at or above the minimum.

## The colour-vision check

`tools/colour_vision_check.py` checks a palette. For every pair it gives CIEDE2000 under typical
vision and protanopia, deuteranopia and tritanopia (Machado 2009, severity 1), at the alpha drawn
over the background. For every colour it gives WCAG contrast against the background.

A worked example: a game's five HUD accents (one game's real palette, measured 2026-11-29):

| accent | colour | marks |
|---|---|---|
| brass | #D4B26A | ordinary rooms |
| ember | #EE8A4E | wing A |
| pewter | #CFC8B6 | wing B |
| candle gold | #E3C48A | wing C |
| violet | #BE9CEB | wing D, and a STATUS EFFECT |

They are drawn on ink (#0A0A0E): borders at 0.38 alpha, the dial and fills at 1.

| pair | at 1.0: typical / protan / deutan / tritan | at 0.38 (borders) | verdict |
|---|---|---|---|
| brass / candle gold | 5.5 / 5.8 / 5.3 / **4.9** | **3.2 / 3.3 / 3.1 / 2.6** | the SAME colour, even to typical vision |
| brass / ember | 19.3 / 8.1 / **4.8** / 13.2 | 12.7 / **3.5 / 2.8** / 10.2 | the same to protan and deutan |
| ember / candle gold | 20.5 / 13.4 / 10.0 / 16.7 | 13.2 / **6.4 / 5.9** / 11.9 | needs a cue (protan, deutan) |
| pewter / candle gold | 12.3 / 11.9 / 12.0 / 11.9 | **7.7 / 7.6 / 7.8 / 7.5** | needs a cue (everyone, in borders) |
| pewter / violet | 34.4 / 31.6 / 30.9 / 11.2 | 19.3 / 16.8 / 16.2 / **5.6** | needs a cue (tritan) |
| brass / violet | 48.6 / 46.6 / 45.6 / 15.5 | 28.4 / 27.3 / 26.7 / **9.2** | needs a cue (tritan): ordinary vs the status effect |
| candle gold / violet | 45.9 / 44.1 / 43.6 / 15.6 | 26.2 / 25.1 / 24.9 / **8.8** | needs a cue (tritan) |
| brass / pewter | 15.6 / 15.9 / 15.1 / 14.2 | 10.0 / 10.2 / 10.0 / **8.9** | borderline (tritan, borders) |
| ember / pewter, ember / violet | | | fine |

dE00 below 5 reads as the same colour; below 10 is hard to tell apart in small marks.

**Contrast:** every accent at the 0.38 border alpha is **1.9–2.6:1** against the ink, under the
3:1 a mark needs (WCAG 1.4.11), for everyone. 3:1 needs about 0.50 (brass), 0.60 (ember),
0.44 (pewter), 0.45 (candle gold) and 0.52 (violet).

**What that game should do:**
1. Never let the accent alone say which wing the player is in or that a status effect holds. The
   wing's NAME is in the HUD (keep it). The status effect needs its own non-colour mark: an icon,
   a word, a border pattern. Use something still rather than a pulse under reduced
   motion.
2. Separate brass and candle gold, or accept that ordinary rooms and wing C look the same.
3. Draw the accent borders at 0.6 alpha or more.

## Tests

- `bliss_smoke --accessibility` (ctest `accessibility`): captions, reduced motion (flicker swing
  0.79 → 0.19; a 200-particle burst over 20 frames at half speed), contrast (2.33:1 → 4.66 / 7.17;
  bare labels plated), minimum text with the UI scale, and none of it sim state.
- `tests/e2e_accessibility.js` (Edge):
  - captions drawn in the project's band with the bottom clear;
  - detail captions only in "every sound";
  - a style per kind read and drawn at each kind's own height, and with none every kind drawn as before;
  - reduced motion from `prefers-reduced-motion` until the player chooses;
  - high contrast plating the title at 15:1, and the minimum text size;
  - every setting kept across reloads.
