# Tests

Build first (see the top-level `README.md`): `build/native` for the native suites, `build/web` for the browser ones.
Every `tests/e2e_*.js` runs in Edge; the table lists the main suites, and `docs/test-map.md` says which a change needs.

| File | What it proves | Run |
|---|---|---|
| `test_logic.cpp` → `build/native/mm_tests` | the game's rules and every shipped data file, without a scene | `build/native/mm_tests` |
| `test_world.cpp` → `build/native/mm_world` | the graybox scene played headless through game commands, save round-trip | `build/native/mm_world` (and `MM_SIM_HZ=10`) |
| `test_slice.cpp` → `build/native/mm_slice` | the slice scene (rooms 1-8) played headless: every door, puzzle, curse, room to 100 %, save and replay | `build/native/mm_slice` (and `MM_SIM_HZ=10`); `MM_SLICE_GAINS_ONLY=1`: the "+1" beside the counters and the aimed slot's colour, a minute |
| `test_floor_places.py` | no scene build moves a loose book whose spot is still free; how many moved since main, and in which rooms (quote it in a scene PR) | `python tests/test_floor_places.py` |
| `e2e_boot.js` | **the published game boots clean in Microsoft Edge**: first, writing's data is in the web build (`build/web/generated/writing_data` and embedded), else it stops and says so; then no console error, no failed request, no texture array missing layers, at most 64 requests in flight at once; the HUD comes up, the Vestibule's covers load, the keeper goes through the Reading Room's doors (a portal) and that room's covers load | `node tests/e2e_boot.js` (needs `cmake --build build/web`, `BLISS_CHROMIUM` = Edge, `NODE_PATH` = a bliss `node_modules` with playwright; it publishes with the engine's `tools/publish_project.js` and starts its own dev server; `--base <url> --no-publish` to use a running one) |
| `e2e_lit_finite.js` | **every pixel of the lit image is a number**: in all 32 rooms, four looks from the room's marker, the image before bloom and tone mapping has no NaN, no infinity and nothing brighter than `--max` (one such pixel shows as a white disc with a black pixel in it). `--explain` names the shader term that went bad, its material, its lamp and its place; `--sweep "Vestibule"` looks in 72 more directions; `--lighting <file>` runs another `rhi_lighting.js` on the same build. WebGPU only | `node tests/e2e_lit_finite.js` (same setup and options as `e2e_boot.js`) |
| `e2e_slot_colours.js` | **the aimed slot's colours, read off the screen**: with a book in hand, the marker's fill is green at its own place, yellow on its shelf and red on another, by day and by night, and never near white | `node tests/e2e_slot_colours.js` (same setup and options as `e2e_boot.js`; `--query gpu=webgl2` for WebGL2) |
| `e2e_coop_worker.js` | **co-op through the site Worker** (`docs/multiplayer.md`): the exported bundle and `deploy/web/api.js` served together by local workerd on one 127.0.0.1 origin; a host's room code from the Worker (its ICE servers in the answer, a local address), a second Edge player joining by the code in lower case, 16 ticks hash-identical, the Worker holding the room, a goodbye, the host leaving and the Worker forgetting the room; every signaling request to the Worker | `node tests/e2e_coop_worker.js [--bundle build/web-export/bundle]` (workerd from `npm install --no-save cf@<pinned>` in `deploy/web`, or `BLISS_WORKERD`) |
| `e2e_coop.js` | **drop-in co-op in the slice**: two Edge peers (`?host=` / `?join=`), the joiner a fair copy (the same entity on both), the host through the Reading Room's doors while the copy stays (both rooms awake on both pages), the copy following from its own page (the Vestibule sleeps), the joiner's HUD and covers in the Reading Room, the copy folded back when the joiner leaves; tick hashes identical at every step, no errors on either page | `node tests/e2e_coop.js` (same setup and options as `e2e_boot.js`) |
| `e2e_narration.js` | **the narration in the browser** (`docs/narration.md`): no clip fetched before its line is due; the letter's line sounds with its captions in time and the music under it; held by the journal, ended by its key; its rows in Settings. Its rules are in `mm_tests`, and in the house with `MM_SLICE_VOICE_ONLY=1` (`mm_slice`) | `node tests/e2e_narration.js` (same setup and options as `e2e_boot.js`) |
| `lib/e2e_game.js` | what the browser tests share: Edge only, the writing check, the engine's publish, a dev server, a watched page, the game through its exports (bodies move by `OP_GOTO`, never `set_pos`) | — |

Browsers: **Edge only** (`BLISS_CHROMIUM`); the suites do not use a downloaded Chromium or Chrome.

**In CI:** `.github/workflows/e2e.yml` runs the functional browser suites every night and on demand. GitHub's runners have
no GPU: `e2e_webgpu.js` checks the WebGPU renderer there in few frames, the other suites run on the engine's WebGL2
renderer. `docs/ci-e2e.md` says which suites run there, what that does not prove, and what stays local.
`BLISS_CHROMIUM_ARGS` (more browser flags), `BLISS_E2E_QUERY` (more query for every page), `BLISS_E2E_HEADED` (Linux: a
headed browser, under Xvfb) and `BLISS_E2E_SLOW` (a factor on desktop-sized waits) are how CI sets them; all are unset
locally.

## The release gate

`tools/release-gate.ps1` (after `. .\tools\dev-env.ps1`) runs every check a release must pass and
exits non-zero on any failure:
- **Native:** it builds `build/native`, then runs `bliss_tests`, `bliss_smoke`, `mm_tests`,
  `mm_world` and `mm_slice`, the last two at `-SimHz` (30).
- **Web:** the `build/web` build at `-Config` (Release).
- **E2E:** every `tests/e2e_*.js`, in Edge.
- **Export:** the static export (`bliss/tools/export_static.js`), booted by
  `bliss/tests/static_boot.js` with HTTP Range and without. Its size report is kept beside the log;
  no host's limits are checked.

It writes `build/release-gate/<run>/report.md` with every step's log beside it.
- `-SkipBuild` uses the builds as they are.
- `-Only native,web,e2e,export` picks steps.

**Flakes:** a failed browser suite is run once more, alone, at the end. If it passes then, it is
reported as FLAKY, not as a failure.

**Time limits:** each step stops at `-StepMinutes` (30). `mm_slice` plays the whole game (60-70 min
at 30 Hz), so it stops at `-SliceMinutes` (120). A step that writes nothing for `-IdleMinutes` (20)
is stuck and is stopped. The report says which limit stopped it.

**Processes:** each step's process tree is recorded while it runs, and whatever of it outlives the
step is stopped by PID (checked against its creation time). Nothing is ever stopped by name.
Servers bind 127.0.0.1. Edge only.
