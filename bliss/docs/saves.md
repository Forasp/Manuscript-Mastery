# Saves that survive (2026-11-28)

For a long web game (25–40 hours): save slots that are compressed, checksummed and written so that
no reload, crash or full disk can leave a player without a save. Export and import let a player
carry a save to another browser or machine. The API is `game/world_api.h` ▸ SAVES. The code is
`engine/core/save_file.*` (the file) and `shell/save_slots.inc` (the slots). The player shell's half
is `shell/game.html` ▸ the file store.

## How big a save is

`world_save_world` keeps `world_serialize`'s CHANGES to the world its scenes built, so a save grows
with play, not with the level. Measured on a large project's scene (41,362 objects, 5,142 items) in
Edge, and packed by the engine:

| The scene | `world_serialize` | as a save file |
|---|---|---|
| a fresh run | 694 KB | 253 KB (36%) |
| a quarter of the items moved | 799 KB | 309 KB (39%) |
| every item moved (a 40-hour worst case) | 1,140 KB | 489 KB (43%) |

Packing takes 2–4 ms and unpacking 1–2 ms natively. In Edge, a 1.6 MB save (past a 47k-object
scene's projection) packs and checks in about 20 ms and is SAVED (written to IndexedDB, read back,
swapped in) about 75 ms after the call; it reads back byte for byte after a reload
(`tests/e2e_saves.js` ▸ 8). The whole-world snapshot, for comparison, is
9.5 MB (`world_snapshot_take` is a debugging tool, not a save). Even several slots with their
backups are a few megabytes. The browser's storage is IndexedDB (the file store), which holds far
more than localStorage's 5 MB; the first save asks the browser to keep it under storage pressure
(`navigator.storage.persist`).

## The file

`engine/core/save_file.h` describes it:

- magic `BSV1`, a version, flags;
- the wall-clock time it was saved;
- the game's id (an import from another game is refused);
- the game's label for its load screen;
- the body, LZ-packed when that is smaller;
- a CRC-32 of every byte before it.

A file cut short, a flipped bit (each one is tested), a newer version or a file that is not a save
is refused with a reason (`save_file_error_text`), never half-read.

## A slot

A slot is three files in the file store: `saves/<slot>.bsv` (the save), `saves/<slot>.bak` (the
previous good save) and `saves/<slot>.tmp` (a save on its way in). Writing is WRITE, VERIFY, THEN
SWAP:

1. `world_save_write` / `world_save_world` packs the bytes, unpacks them again and compares, then
   writes the `.tmp`. Status: **1 saving**.
2. The shell writes it to IndexedDB and **reads it back**, byte for byte.
3. Only then the swap: `.bak` becomes the current `.bsv` (if that one is good), `.bsv` becomes the
   new save, and the `.tmp` is deleted. All of that is ONE IndexedDB transaction. When it lands:
   status **2 saved**.

| The page goes away… | What the next boot finds |
|---|---|
| before step 2 lands | the old `.bsv` and `.bak`, untouched (IndexedDB never applies half a transaction) |
| between steps 2 and 3 | a complete, checked `.tmp`: the boot finishes the swap and the new save loads (`world_save_recovered`) |
| during step 3 | either the whole swap or none of it |
| after | the new save |

A `.bsv` found damaged at load falls back to the `.bak` (`world_save_recovered`, and
`world_save_error` says the latest was damaged).

## When the store is full

The shell writes every flush as a handshake: `bliss_files_flush_begin` marks what is going out,
and `bliss_files_flush_done(ok, error)` reports what happened. A failed write leaves storage
exactly as it was. It is retried with a back-off (1 s, doubling to 30 s), and the slot's status
is **-1** with a sentence for the player, for example:

> Not enough browser storage to save: this save needs about 480 KB and 120 KB is free. Delete an old
> save, or allow this site more storage in the browser's settings.

A later success turns the status to 2 by itself. Before this, a failed file-store write was dropped
silently. Now every file (not only saves) is retried. `world_storage_estimate` /
`world_storage_persisted` show how much space the site has.

## Export and import

`world_save_export(slot, name)` downloads the slot's good save as `<name>.bsave`.
`world_save_import(slot)` opens the browser's file picker. Call it from a button press: browsers
show a picker only right after one. A good save of this game is written into the slot by the same
write-verify-swap; `world_save_import_status` / `_error` say what happened ("not a save file",
"damaged", "a different game", "a newer version").

## The player's UI scale

`world_ui_set_scale(0.5..3)` multiplies every UI canvas's scale: offsets, sizes, text, borders and
radii grow together, and hit-testing follows. It is the player's: the shell keeps it in the browser
(`bliss:ui:<page>`). It is never sim state and never part of a save (UI layout is solved per client
against its own viewport). `bliss_smoke --saves` checks that the tick hash and the save do not move
with it.

## Tests

- `bliss_tests` ▸ save file: round trips, every flipped bit and every cut refused, a newer version,
  another game.
- `bliss_smoke --saves` (ctest `saves`): the slots against a fake IndexedDB that fails, garbles a
  read-back and reloads at every point; damage; export / import; the UI scale; the size at a 40k-object
  scene. `BLISS_SAVE_SAMPLES=a.ser;b.ser` packs real `world_serialize` dumps.
- `tests/e2e_saves.js` (Edge, the real IndexedDB): save, backup, load; a reload before the flush,
  between the `.tmp` and the swap, and the instant after a save; a full store (`QuotaExceededError`)
  and its retry; a damaged save; export (a download) and import (the file chooser), a junk file
  refused; the autosave slot; the UI scale kept across a reload.
