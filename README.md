# Manuscript Mastery

A first-person puzzle and restoration game set in a ruined occult library. You
are a new keeper of a vast house of books. You shelve them where they belong,
read what they teach, work out their curses and combinations, and put the
library right, room by room. The game is built on its own C++/WebGPU engine,
Bliss, which lives in `bliss/`.

## Status

The game is in early development. It is playable at
https://manuscriptmastery.app in a browser with WebGPU. Most of the writing
(books, lore, interface text) and art in this repository is placeholder,
standing in while the game's systems are built, and will be replaced.

**If the game runs slowly or you want to report a bug:** open the game with
`?details=1` at the end of its address (https://manuscriptmastery.app/?details=1).
A report comes up over the game; press **Report on GitHub** to open a new issue
with the report already filled in (you sign in to GitHub and say what happened),
or press **Copy details** and paste it into an issue yourself. Its **Graphics** line names the graphics card the browser gave the game,
the graphics setting it picked and why. It holds nothing personal, and **Keep
playing** closes it. On a laptop with two graphics cards the browser may use the
slower, built-in one: in Windows, Settings > System > Display > Graphics, choose
your browser, set it to High performance, and restart the browser.

**Anonymous play counts.** The web game sends a few anonymous counts (books
shelved and read, rooms unlocked, hints, endings, how a game began, the game
version and a rough play-time bucket) so we can see how it is played. No IDs,
no cookies, no stored IP addresses, nothing about your device. Exactly what is
sent: [docs/metrics.md](docs/metrics.md).

## Repository layout

| Path | What |
|---|---|
| `src/` | Game C++. Every `*.cpp` self-registers with the engine; `src/logic/` holds the rules compiled into both the game and the native tests |
| `project/` | The Bliss project: `project.json`, `scenes/`, `assets/`, `data/` |
| `tools/` | Setup, authoring and pipeline scripts (PowerShell, Python, Node) |
| `tests/` | Native and browser tests (see `tests/README.md`) |
| `art/` | Blender sources and texture sources (Git LFS) |
| `audio/` | Music and sound sources (Git LFS) |
| `writing/` | Books, facts, texts and their validators (see `writing/README.md`) |
| `bliss/` | The Bliss engine (part of this repository, not a submodule) |
| `docs/` | Architecture and test documentation (`docs/game-core.md`, `docs/test-map.md`) |

## Getting the code

Art and audio are stored with Git LFS (about 7 GB in all). Install LFS before
cloning:

```sh
git lfs install
git clone https://github.com/Forasp/Manuscript-Mastery.git
cd Manuscript-Mastery
git config core.hooksPath bliss/.githooks
```

The last line enables the engine's pre-commit hook (it refuses credential
files and regenerated documentation screenshots).

## Building

Windows is the primary development platform. In PowerShell, from the repository
root:

```powershell
. .\tools\dev-env.ps1          # emsdk and the MSVC/clang toolchain on PATH
cd bliss; npm install; cd ..   # the dev server and browser tests need Node
```

Web build (the game compiled into the engine):

```powershell
emcmake cmake -S . -B build/web -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/web -j
```

Native build (the unit and headless play-through tests):

```powershell
cmake -S . -B build/native -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build/native -j
```

RelWithDebInfo keeps `assert()` live; the tests refuse to run in a build with
`NDEBUG`. The game's systems and data-file formats are described in
[docs/game-core.md](docs/game-core.md); engine documentation starts at
`bliss/docs/HANDOFF.md`.

## Running the dev server

```powershell
. .\tools\link-project.ps1     # lets the dev server see project/ (dot-sourced)
python bliss\server\serve.py --root bliss\build\web --projects-dir project --port 8313 --bind 127.0.0.1
```

Always bind to `127.0.0.1`. The server resolves `project/` through
`BLISS_PROJECTS_DIR`, mounted as one project named by its `"name"`,
`ManuscriptMastery`.

## Tests

`tests/README.md` lists every suite. In short: `mm_tests` (rules and every
shipped data file), `mm_world` and `mm_slice` (the game played headless),
and the `tests/e2e_*.js` browser suites (Microsoft Edge, set `BLISS_CHROMIUM`).
`tools/release-gate.ps1` runs them all; `python tools/tests_for_diff.py` says
which ones a given change needs (`docs/test-map.md`).

## Licensing

| Part | License |
|---|---|
| Code, art, audio, writing and data | CC BY-NC 4.0 (noncommercial use, with attribution) |
| Blender scripts in `art/blender/scripts` (and those in `art/trials/` with a GPL header) | GPL-3.0-or-later |
| Four shared helper scripts (marked in their headers) | MIT |
| Fonts | SIL OFL 1.1 |
| The text of *Reaction Mass* in `writing/books/reaction-mass` (a novel by Timothy Powell), and its character images, `project/assets/RM_Portrait_*.jpg` | All rights reserved, not CC BY-NC |

See `LICENSE`, `REUSE.toml`, `THIRD_PARTY_NOTICES.md` and `CREDITS.md` for the
full terms, per-path assignments, third-party components and credits.
