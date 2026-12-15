# Browser tests in CI

`.github/workflows/e2e.yml` runs the game's functional browser suites on GitHub-hosted runners, on every
pull request and by hand (Actions > E2E > Run workflow). It needs no secrets.

## How it runs

- **No GPU.** An `ubuntu-latest` runner has Microsoft Edge (preinstalled) and no GPU; Edge renders with
  SwiftShader, a CPU renderer. WebGPU works there (a fallback adapter, "swiftshader"), but the game's house
  costs about 5 s a frame in WebGPU on it. The suites therefore drive the engine's **WebGL2 renderer**
  (`?gpu=webgl2`, about 0.23 s a frame), set for every page by `BLISS_E2E_QUERY=gpu=webgl2`.
  `tools/ci/webgpu_probe.js` still prints the WebGPU adapter in each job.
- **Builds.** One job builds the web game twice in the Emscripten container: the developer build the suites
  drive (`build/web`) and the public build (`-DMM_PUBLIC_BUILD=ON`, `build/web-public`) the static export
  boots. Each suite job unpacks them.
- **LFS.** Only the runtime files (`project/**` without `project/assets/models/**`, about 1.1 GB) are pulled,
  once, into an `actions/cache` keyed on their `git lfs ls-files` pointers; every suite job restores that cache
  and fetches nothing. A pull over 3 GiB stops the run. On `main` (each push, and every 6 days) the job only
  keeps the cache warm, so pull requests read it from there: a pull request that changes no runtime art pulls
  0 MB; one that does pulls only the changed files. (The first run on `main` after this lands pulls the
  ~1.1 GB once.)
- **One job per suite**, in parallel. A failed suite is run once more; a pass then is reported FLAKY.
  Screenshots are uploaded per suite (`shots-<suite>`, 14 days). The run's summary page has a line per
  suite: its verdict and its time.
- **Actions cache, not LFS bandwidth:** a pull request that changes runtime art saves its own copy of the
  cache (~1.1 GB of the repository's Actions cache); main's copy stays the one pull requests read.

## What runs where

| Suite | In CI | The suite on the runner (the job, with setup) |
|---|---|---|
| `tests/e2e_boot.js` | yes | ~4 min (5 min) |
| `tests/e2e_novel.js` | yes | ~5 min (5 min) |
| `tests/e2e_coop.js` | yes | ~3.5 min (4 min) |
| `tests/e2e_shelving.js` | yes | ~2.5 min (3.5 min) |
| `tests/e2e_editor_rooms.js`: all 32 rooms, the save and reload, the graybox | yes | 28-41 min: open 3-5 min, edit 11-16 min, see 13-19 min (24-35 s a room) |
| the static export of the public build, booted from a plain host with Range and without (`tools/ci/static_boot.sh`) | yes | ~1.5 min (3 min) |
| `tests/e2e_hands.js` | informational: runs, warns, does not fail the run | ~6 min a try (it is tried twice) |
| `tools/diag/stair_probe.js` | **local** | — |

The jobs run side by side: a whole run takes 31-44 minutes (the web builds 1.5 min, then editor-rooms, the
longest job; runners differ in speed by about half), far inside a job's 6-hour limit. LFS: the first run pulled 1,058 MB; every run after it
pulled 0 MB (an exact cache hit, ~1.1 GB restored from the Actions cache in about 10 s a job).

`BLISS_E2E_SLOW=10` lengthens the few waits a suite sizes for a desktop GPU (today: editor-rooms' inspector
wait and its room screenshots); it is 1 when unset, so local runs are unchanged.

`tools/ci/frame_probe.js` times the game's frames and screenshots at two render scales (title, then the
Vestibule): `node tools/ci/frame_probe.js [--query gpu=webgl2]`, for when a renderer or the runner changes.

**Kept local (a machine with a real GPU):**
- WebGPU's own rendering: CI checks the WebGL2 renderer, so whatever only WebGPU draws is checked locally.
- `e2e_hands`' framing checks and FP-12: on the runner the held books sit below the frame (the hands at the
  bottom edge with nothing seen in them, at every window shape, the same numbers every run), and the held
  cover never streams in. Until a run on a real GPU with `?gpu=webgl2` says whether the WebGL2 renderer does
  this too, the suite runs in CI for its other checks and screenshots and does not fail the run.
- `tools/diag/stair_probe.js`: its climb allows at most 6 cm of lift a frame, which assumes a desktop frame
  rate; at the runner's few frames a second each frame covers ~17 cm of the flight. (Its drops pass in CI.)
- GPU memory and peaks, frame timing, boot timing, soaks and walks: all measurements, never on a CPU renderer.
