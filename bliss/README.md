# Bliss Engine

A lightweight browser-based game engine, built by our family, for our family.
C++ → WebAssembly core, WebGPU rendering (WebGL2 fallback), deterministic
fixed-point simulation with lockstep multiplayer, a scene editor, a 2 GB hard
memory cap.

The engine knows no game. A game is a project (`projects/<name>/`, or its own
repository that carries Bliss as a submodule): its scenes, assets and
`project.json` are data, and its rules are C++ that registers itself with the
engine (`game/game_registry.h`, `game/player.h`, `game/world_api.h`). Nothing in
the engine, the shells or the editor names a game's nouns.

**Start here, in this order:**

1. **docs/bliss-engine-architecture.md** — the contract every subsystem is
   built against.
2. **docs/project-json.md** — what a project declares to the engine.
3. The per-subsystem references listed under "What is in the engine" below.

## Prerequisites

- CMake ≥ 3.20 and a C++20 compiler (g++/clang++) for native tests. On Windows,
  the clang++ that ships with Visual Studio (the "C++ Clang tools for Windows"
  component), from a VS developer shell: `cmake -S . -B build/native -G Ninja
  -DCMAKE_CXX_COMPILER=clang++`. MSVC's own `cl` is refused at configure time
  (GCC-style flags, `__int128`); the build adds `_USE_MATH_DEFINES` and links
  clang's compiler-rt builtins for fp32.32's 128-bit division by itself.
- [Emscripten](https://emscripten.org) (`emsdk install latest && emsdk activate latest`) for web builds
- Python 3 for the dev server and code generators, plus `pip install Pillow`
  (the editor's model importer compiles .glb textures through it)
- Node ≥ 18 + `npm install` for the e2e suite, and a Chromium-engine browser named by
  `BLISS_CHROMIUM` (on Windows, Microsoft Edge — found at its standard path if unset)

The dev server shells out to `node`, `python`, `emcc` and `cmake` for its
compile / publish / rebuild / build endpoints — start it from a shell where all
four are on PATH, or those endpoints fail at the point of use rather than at
startup. On Windows that means running `emsdk_env.bat` first.

## Build & run — native tests

```sh
cmake -B build/native -DCMAKE_BUILD_TYPE=Debug
cmake --build build/native -j
./build/native/bliss_tests     # unit tests (fpmath determinism, heaps, bus, ...)
./build/native/bliss_smoke     # headless engine run over test-only fixtures
```

## Build & run — web

```sh
source /path/to/emsdk/emsdk_env.sh
emcmake cmake -B build/web -DCMAKE_BUILD_TYPE=Release
cmake --build build/web -j
node tools/publish_project.js --project <name>   # after a web rebuild, never before
python3 server/serve.py --root build/web
# open http://localhost:8000  (binds 127.0.0.1: this machine only, the default)
# log in as admin / password, the documented default. Change it at first start
#   on any machine others can reach (Account panel); python3 server/serve.py
#   --reset-admin restores the default
# from another device on the LAN: --bind 0.0.0.0 (IPv4) or --bind :: (IPv4 and IPv6),
#   then open http://<this-machine>:8000
```

The server binds `127.0.0.1` unless told otherwise, so starting it never opens
a port to the network (and never raises a Windows Firewall prompt). Serving the
LAN is a choice you make with `--bind`.

The editor's File ▸ Build (and the e2e tests that exercise it) inline the whole
engine into one .html, which needs the single-file variant built once:

```sh
emcmake cmake -B build/web-single -DCMAKE_BUILD_TYPE=Release -DBLISS_SINGLE_FILE=ON
cmake --build build/web-single -j
```

Projects live in `projects/` unless told otherwise: `BLISS_PROJECTS_DIR` (or
`serve.py --projects-dir DIR`, repeatable) adds directories of projects, or a
single project folder such as a game repository's own, searched before
`projects/` (`BLISS_PROJECTS_DIR`).

## Tests

```sh
./build/native/bliss_tests                  # unit
./build/native/bliss_smoke                  # headless smoke
ctest --test-dir build/native               # both, plus the scale and no-dialog runs below
for t in tests/e2e_*.js; do node "$t"; done # browser end-to-end suites
```

`ctest` runs `unit`, `smoke`, `scene_capacity` (one scene under raised caps),
`no_dialogs` (`bliss_smoke --abort-test` must print and exit 3; ctest counts
that as a pass), `library_stress` and `library_stress_budget` (20,000 small
dynamic bodies in 32 rooms, 31 of them dormant: tick cost, join package,
budgets), `physics_scale` and `wake_scale` (dense resting stacks, and waking
them inside the tick). See docs/scale.md.

**Native executables never show a dialog.** Every engine executable includes
`engine/core/no_dialogs.h`: on Windows, an `abort()`, a failed CRT assert or a
crash prints its reason to stderr and exits with code 3, instead of waiting on a
"Debug Error!" or Windows Error Reporting box that nobody sees in a headless
run. A game's own native tests should include it too.

The e2e suites drive a real browser against a running dev server on port 8300.
The engine carries no game, so the suites bring their own: a fixture game
(`tests/fixtures/game`, compiled in only with `-DBLISS_TEST_FIXTURES=ON`) and a
fixture project (`tests/fixtures/projects/sample`, rebuilt by
`tests/fixtures/build_sample.js`), cloned per run into scratch projects they
delete themselves (`tests/lib/`). Serve a fixture build for them:

```sh
emcmake cmake -B build/web-fx -DBLISS_TEST_FIXTURES=ON && cmake --build build/web-fx -j
emcmake cmake -B build/web-single-fx -DBLISS_SINGLE_FILE=ON -DBLISS_TEST_FIXTURES=ON
cmake --build build/web-single-fx -j
python3 server/serve.py --root build/web-fx --single build/web-single-fx --port 8300
BLISS_SINGLE=build/web-single-fx node tests/e2e_designer.js
```

They drive the browser `BLISS_CHROMIUM` names, else the Chromium at
`/opt/pw-browsers/chromium`, else Microsoft Edge at its standard Windows path
(`tests/chromium_path.js`), and stop with an error rather than fall back to a
downloaded browser. Under Edge the shells render through WebGPU.

## When something is slow

The editor's **Performance** tab keeps the last 240 frames individually —
engine zones, JS phases and per-pass GPU time on one timeline, with JSON and
Chrome-trace export. Agents get the same document from `POST /api/capture` or
the `bliss_frame_capture` MCP tool. See `docs/instrumentation-plan.md`.

## Layout

```
engine/core     heaps (5 managed heaps, 2 GB cap), handles, engine loop, profiler,
                the data table (grows; payloads never move), lz (the join/snapshot
                packer), no_dialogs.h (native runs never wait on a dialog)
engine/fpmath   fp32.32 fixed-point, sin LUT (generated, checked in), PCG32
engine/events   sim + app event buses (deferred, deterministic)
engine/scene    objects (transform write barrier, sealed subtrees), components
                (awake-instance lists), serialization, raycasts, region.h (rooms
                that sleep)
engine/sim      collision (the simple model), rigid.* (the advanced model's
                fixed-point rigid bodies, joints, sleeping, the settle budget)
engine/ui       the UI system (canvases, text, buttons, inputs, scroll views,
                rich paginated text, menu navigation)
engine/input    devices, bindings, actions, contexts, axes
engine/net      lockstep (drop-in: late join, leave, resync)
game/           the game-facing layer: world_api, the registry, the player layer,
                the presentation components (sky, lights, atmosphere, particles, decals)
shell/          the WASM shim (main.cpp and its .inc parts: rooms, animation,
                attach, render lists, streaming), the player page, the editor,
                the renderers (WebGPU and WebGL2), the audio and net layers
server/         dev server, agent API (REST + MCP)
tests/          unit tests, smoke, e2e suites, fixtures
tools/          scene compiler, op executor, publish, build, mesh compiler
docs/           the architecture and subsystem references
```

## What is in the engine, and where it is written down

| Area | In short | Reference |
|---|---|---|
| Physics | Two models, chosen per project: **simple** (positional sphere/box separation, the default, pinned byte-identical) and **advanced** (fixed-point rigid bodies, joints, convex hulls, sleeping, a 100 m/s and 100 rad/s velocity cap, authored overlap pushed out at no more than 0.1 m/s when a resting body wakes) | docs/physics.md |
| Scale | Resting bodies cost nothing, dormant rooms cost nothing per object, awake budgets (`physics_bodies`, `physics_colliders`, `physics_pairs`), a settle budget (`physics_awake_budget`, 120), a growable string table | docs/scale.md |
| Regions and rooms | Rooms that sleep, portal doors, followers that come through doors, room reverb | docs/regions.md, docs/portals.md |
| Lighting | Two models: **simple** (one sun) and **advanced** (point and spot lights, shadows, fog, `.bmat` materials and atlases, spot `beam`), per-axis mesh scale (`MeshRenderer.scale_x/y/z`), texture streaming | docs/lighting.md |
| Atmosphere | Time of day and season keys, particles, decals | docs/atmosphere.md |
| Animation | Skinned meshes and the `Animator`; `Attach` to a joint or socket | docs/animation.md |
| Audio | Buses, ducking, positioned one-shots, loop points, start groups, room-gated voices, a bounded clip fetch queue | docs/audio.md |
| Multiplayer | Lockstep with drop-in sessions: late join, leave, resync, up to four peers; a joiner not yet admitted gets 30 s of grace to load | docs/networking.md |
| Input | Actions, contexts, pads, touch, menu navigation, mouse-look axes, pointer lock | docs/controls.md |
| Projects | Everything a game declares: actions, caps, heaps, camera, models, its own fonts (`"fonts"`, used by `UiText.font` and rich text) | docs/project-json.md |
| Shipping | `tools/export_static.js`: a project as a static web bundle (few packed files, gzip decoded in the page) for any static or self-hosted web server, with a size report; `tests/static_boot.js` boots it from a plain static server in Edge | docs/shipping.md |

## House rules (short version)

1. Every allocation goes through a named heap. Raw `malloc` is banned.
2. Sim code uses `fp`/`Vec3fp` only. If you typed `float` in the sim, stop.
3. Events over direct calls when systems don't need coupling.
4. If the golden-hash test fails, you broke determinism — fix the code, never
   the hash.
5. The engine holds what nearly any game would need, and nothing one game
   wants. A game's code, content and words live in the game.
