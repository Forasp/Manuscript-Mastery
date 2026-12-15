# The reading view

Books, letters, scrolls and tablets are read in the engine's document view (`bliss/docs/docview.md`), held in front of the
camera. What kinds of document there are is the game's own data.

- **Forms** (`project/project.json` `docview.forms`), each a scale on the view's 0.8 of the screen's height:

  | form | duodecimo | octavo | quarto | folio | ledger | scroll | tablet |
  |---|---|---|---|---|---|---|---|
  | scale | 0.75 | 0.88 | 0.95 | 1.08 | 1.04 | 1.15 | 0.85 |
  | height | 60% | 70% | 76% | 86% | 83% | 92% | 68% |

- **Fonts** (`docview.fonts`): `garamond` (EB Garamond) and `fell` (IM Fell English), for a sidecar's `"font"`. The faces
  themselves are project fonts (`art/fonts`).
- **Art:** one cut-out per form, `project/assets/sprites/reading_<form>.png`, with `reading_<form>.docview.json` beside it
  (the text's place on the page). The form is the last part of the name. `reading_sheet` and `reading_sheet_back` are a
  loose sheet's two sides, with a scale of their own. `art/tools/reading_rects.py` and `reading_sheet.py` write the
  sidecars; `reading_mock.py` shows a text on one.
- **Which thing uses which layout:** `reading_layout_of` (`src/mm_player.cpp`).
  - A loose document (a mesh named `SM_Doc_*`, or any item of kind `document`) reads on `reading_sheet`, its second
    pages on `reading_sheet_back`.
  - Five documents that are bound keep a book's layout; that function lists them.
  - A book's form comes from its mesh's name. `reading_octavo` is the fallback.
- **Drop caps** are set by the text, in `src/mm_hud.cpp`, not by the sidecars. A text with `drop_cap: false` opens
  without one, a document has none unless it asks, and a title never takes one.
- **Checks:** `tests/e2e_hands.js`, `tests/e2e_reading_sheet.js` and `tests/e2e_boot.js` (a letter opened on a cold load).
