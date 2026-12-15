# Browser tests in CI

`.github/workflows/e2e.yml` runs the game's functional browser suites on GitHub-hosted runners: every night on
`main`, and by hand on any branch (Actions > E2E > Run workflow, or `gh workflow run e2e.yml --ref <branch>`). It
needs no secrets, and it is not a required check: a pull request does not start it or wait for it.

## Two renderers, and why

A runner has Microsoft Edge (preinstalled) and no GPU, so Edge draws with SwiftShader, a CPU renderer.

**WebGPU works there, slowly.** The game is WebGPU-first, and its real renderer runs on the runner without a
validation error: lamplight, posed hands, streamed covers. Two things to know:
- **It needs a headed browser on a virtual display** (`xvfb-run`, `BLISS_E2E_HEADED=1`). Headless Edge on Linux
  renders a WebGPU canvas and never composites it: the HUD shows, the 3D view is black in the page and in every
  screenshot. `tools/ci/webgpu_probe.js` checks this by colour (read back from the texture, from the canvas and
  from a screenshot).
- **A frame takes 1-5 s**, nearly all of it the advanced lighting model's scene pass (the simple model draws the
  same view in about 0.15 s). `tools/ci/frame_probe.js` has the split, pass by pass. The long suites draw
  hundreds to thousands of frames, so they would take hours.

So the work is split:
- **`webgpu`** (`tests/e2e_webgpu.js`) checks, in as few frames as it can, what only WebGPU draws.
  It keeps its picture small: the engine holds a material's prefetch for 4 s from its last ask, and the game asks
  once a frame, so on frames longer than that a held cover never streams in.
- **Every other suite** runs on the engine's WebGL2 renderer (`BLISS_E2E_QUERY=gpu=webgl2`, about 0.15-0.25 s a
  frame). They prove the game's behaviour: the same build, scene, simulation, HUD, saves and co-op. They do not
  prove how it looks to a player, because the public site plays on WebGPU only.

**What the WebGL2 renderer does not do:** it draws a skinned mesh in its bind pose, with anything attached to it at
the bind-pose socket (`bliss/docs/animation.md`), and it streams no materials. So the hands hang below the frame
and no held cover comes. `e2e_hands` skips those checks there (the framing at three window shapes, and FP-12) and
`e2e_boot` skips its cover checks; `e2e_webgpu` makes them on WebGPU.
Its picture is also duller, so `e2e_hud_menus` cannot always tell there that a dark panel opened over a dark one; it
logs a skip for those and leaves them to the local run.

## How it runs

- **Builds.** One job, with the runtime art in place as the deploy has it, builds the web game twice: the developer build the suites drive (`build/web`) and the public
  build (`-DMM_PUBLIC_BUILD=ON`, `build/web-public`) the static export boots. Each suite job unpacks them.
- **When.** A nightly run stops at once when `main` is still at a commit a full run passed on; a night after a red run
  tries again. One run at a time in the whole repository: a newer one cancels the older.
- **LFS.** One job pulls the runtime files (`project/**` without `project/assets/models/**`, about 1.1 GB) into the
  Actions cache, keyed on their `git lfs ls-files` pointers. Every suite job restores that cache and stops if it
  would download anything. A pull over 3 GiB stops the run. Files the commit no longer names are dropped before the
  cache is saved, and only the newest copy is kept on `main`, because GitHub's caches hold 10 GB in all.
- **Shared with the deploy.** `deploy-web.yml` computes the same key, so a release reads the copy on `main` and pulls
  only what differs. Both must compress alike to share, which is why the deploy installs `zstd`.
- **One job per suite**, in parallel. A failed suite is run once more; a pass then is reported FLAKY. Screenshots
  are uploaded per suite (`shots-<suite>`, 14 days). The run's summary has each job's result and time, and what a
  green run does not prove.
- **Waits.** `BLISS_E2E_SLOW=10` lengthens the few waits a suite sizes for a desktop GPU. It is 1 when unset.

## What runs where

Times vary with the runner by about half.

| Suite | In CI | The suite's time there |
|---|---|---|
| `e2e_webgpu`: boots on WebGPU, the 3D view lit in two rooms, the posed hands in frame, both rooms' covers, FP-12, no WebGPU error | WebGPU | 4-7 min |
| `e2e_boot` (its cover checks skipped) | WebGL2 | 3-6 min |
| `e2e_novel` | WebGL2 | ~5 min |
| `e2e_coop` | WebGL2 | ~4 min |
| `e2e_shelving` | WebGL2 | ~2.5 min |
| `e2e_hands` (framing and FP-12 skipped) | WebGL2 | ~8 min |
| `e2e_hud_menus` | WebGL2 | ~1 min |
| `e2e_ui_pointer` | WebGL2 | ~3 min |
| `e2e_title_settings` | WebGL2 | ~2.5 min |
| `e2e_reading_sheet` | WebGL2 | ~1.5 min |
| `e2e_save_transfer` | WebGL2 | ~2 min |
| `e2e_editor_rooms`: all 32 rooms, the save and reload, the graybox | WebGL2 | 28-44 min |
| the public build's static export, from a plain host with Range and without (`tools/ci/static_boot.sh`) | WebGL2 | ~1.5 min |

A whole run takes as long as editor-rooms: about 31-47 minutes.

**LFS bandwidth:** 0 MB for a run whose runtime art is already cached, else only the files that changed: a night after
new art lands on `main`, or a run on a branch with its own. The first run on `main` pulls the ~1.1 GB once. A run on a
branch with new art also keeps its own copy of the cache (~1.1 GB of the repository's Actions cache, not LFS).

**Kept local (a machine with a real GPU):**
- How the game looks and runs on WebGPU beyond the smoke test: `e2e_hands` in full (the framing at three window shapes,
  the one-shots and the stack as drawn), `e2e_boot`'s covers, the editor's rooms as WebGPU draws them, and anything
  that changes the renderer, the shaders, the lighting or the materials.
- `tools/diag/stair_probe.js`: its climb allows at most 6 cm of lift a frame, which assumes a desktop frame rate; on
  the runner a frame covers ~17 cm of the flight. (Its drops pass there.)
- GPU memory and peaks, frame and boot timing, soaks and walks: measurements, never on a CPU renderer.
