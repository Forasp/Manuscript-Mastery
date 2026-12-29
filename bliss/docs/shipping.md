# Shipping a game to the web: the static bundle

A Bliss game ships to the web as a **static bundle**: a directory, and a zip of it, that plays
the project from any static or self-hosted web server with no server API behind it: a CDN, object
storage, or a plain file server. Open its `index.html` and it boots straight into the start scene.
`tools/export_static.js` makes it, and `tests/static_boot.js` checks it.

The dev server (`server/serve.py`) is not involved, and neither are any of its `/api` routes.

## What is in it

```
index.html          the player page (shell/game.html), titled and iconed for the game
static_fetch.js     answers the page's fetches from the packs (shell/static_fetch.js)
bliss.js            the engine's loader, and the shell scripts:
rhi_webgpu.js  rhi_lighting.js  bliss_net.js  bliss_audio.js  bliss_downloads.js
icon.svg|png        the page icon, when the project names one
sprites/            sprites, as plain files (the shells draw them through <img>)
data/dir-<hash>.json  every packed file: [pack, offset, length, gzipped, content type];
                    the packs by name and size; every room's spans (Room by room, below)
data/<hash>.pack    everything else: bliss.wasm, the game's data pack (game_data.bdp, when
                    its build has one), published/ (index, scenes, meshes, materials and
                    their maps, fonts), audio/
```

**Packs: few files.** Static hosts often cap or slow down large file counts, and
a game's publish is thousands of files (meshes, material maps, clips). So the bundle packs
everything the page fetches into a few packs of `--pack-mb` each (default 24 MB), and lists every
member in the directory, `data/dir-<hash>.json`. Loaded first, `static_fetch.js` answers the page's own `fetch()` of a
listed path from its pack. Anything not listed goes to the network unchanged.
- **Range or whole.** A member is read with an HTTP Range request. If the host ignores Range
  (it answers 200 with the whole pack), every pack is then fetched whole, once, and kept. The
  first request is made alone, so a host without Range never downloads a pack twice.
- **The first pack is the boot.** It holds `bliss.wasm`, the published index, the start scene
  and the fonts, and closes there. A host without Range boots after one pack; the rest is fetched
  as the game asks for it.

**Compression without trusting the host.** A member is stored gzipped when that saves 10% or more:
the wasm, scenes, meshes, JSON and fonts. The page decompresses it itself (`DecompressionStream`),
so nothing depends on the host's `Content-Encoding`, which varies by host and is not documented
for all. Images and audio are already compressed and are stored as they are. A pack is an opaque
file, so no host re-encodes it.

**Browser floor.** `DecompressionStream`: Edge and Chrome 80, Firefox 113, Safari 16.4.

**What it needs from the host:** nothing but files. Served over `http(s)://`, not opened as
`file://`, because browsers do not let a page `fetch()` from disk.


## Downloads: one pool of 64

Every network request the player page and the editor make goes through one pool of exactly 64 slots
(`shell/bliss_downloads.js`, the first script on the page). It replaces the page's `fetch()`, so every
caller is in it without asking: the wasm, the data pack, scenes, textures, meshes, sounds, fonts, and a
static bundle's pack reads (`static_fetch.js` wraps the pool, so a member answered from memory takes no
slot). A sprite's `<img>` takes its slot through `BlissDownloads.imageSrc(img, url, priority)`; anything
else that uses the network can hold one with `BlissDownloads.slot(url, priority)`, which resolves to its
`release()`.

- **One waiting queue, first in, first out.** A priority (a number, higher sooner, 0 when none is given;
  `fetch(url, { blissPriority })`, or the third argument of `BlissDownloads.download(url, init, priority)`;
  a fetch's own `priority: 'high' | 'low'` counts as 1 / -1) only changes a request's place: it goes in
  before the first waiting request of a lower priority, after the equal ones. **Nothing in flight is ever
  pre-empted**, cancelled or paused for it: with all 64 busy, it waits for the next free slot.
- **A slot is held until the body has arrived**, not only the headers. A response with no body, an opaque
  one or an error status frees at its headers; a body nobody starts reading in 15 s frees its slot and is
  counted (`unread`), with a warning naming it.
- **A retry is a new request** and waits its turn, in no extra slot. A request whose signal aborts leaves
  the queue if it is waiting and frees its slot if it is in flight.
- `BlissDownloads.stats()`: `inFlight`, `peak`, `queued` and the in-flight requests by source at the peak.
  With `?dllog=1` (or `window.BLISS_DOWNLOAD_LOG = true` before the page loads), `entries()` lists every
  request with its queued, started and ended times, source, priority, status and bytes. A request that
  repeats an earlier one counts as a `retry` if that one failed, else as a `duplicate` (a caller asking
  again for a file it already has). `tests/e2e_boot.js` fails if the pool's peak passes 64, cross-checks it against the
  network's own count, and names every request the network saw outside the pool.

## Room by room

**Since 2026-11-28.** A bundle is laid out room by room, and the page fetches room by room
(`docs/lighting.md` ▸ Room-by-room streaming).

**The layout.** The export asks the engine, scene by scene, which room uses each mesh, material
(with its maps) and clip, and which rooms a Portal joins (`bliss_render_asset_regions`,
`bliss_render_region_links`, `bliss_render_region_will_wake`). Then:
- every file goes with the nearest room that uses it, counted in portals from the start scene's
  awake rooms; what is under no room counts as the start;
- among rooms equally far, or where a game joins its rooms by doors of its own and the scene has
  no Portal, rooms nearer in space to the start come first;
- the start scene's rooms come before other scenes' rooms, and files no scene names come last;
- the directory (`data/dir-<hash>.json`, version 3) lists every room's byte spans: `"rooms": { "<room>": [[pack, offset, length], ...] }`.

**The reads.**
- When a room becomes wanted, the page asks `BLISS_STATIC_API.prefetch(room, prio)`. That fetches
  the room's spans, one Range request each, and every member inside them is then read from memory.
- A drawn room's spans go at once. A room one portal away waits until the boot's and the drawn
  rooms' own reads are done.
- Fetched spans are kept under a budget (`export.cache_mb`, default 96 MB), least recently read
  dropped first.
- A host without Range is read in whole packs (▸ Whole packs, in turn).

**Measured.** A real game's 30-room level (262 MB bundle), in Edge from
`tools/static_server.js` throttled to 25 Mbps and 40 ms RTT (`tests/stream_measure.js`, CDP
network emulation):

| | everything at boot (322aa8c) | room by room |
|---|---|---|
| first playable frame | 134.8 s, 152.5 MB received | **14.3 s, 56.7 MB** |
| the start room complete (every mesh in, every material's images loaded) | 214.6 s | **21.1 s** |
| into the next room, after 5 s in the start room | 32.5 s to complete, 105 MB more | **8.0 s, 18.5 MB** |
| ...with the next room named for prefetch 10 s before | | **0.15 s, nothing more** |
| sent by the host in all, to the end of the run | 424.8 MB (images released and fetched again) | **61.3 MB** |

- **Received** counts what Edge's network layer reported (`Network.dataReceived`). It reads
  about a third over what the host sent, the same in both runs.
- **That level joins its rooms by doors of its own**, not Portals. So nothing is prefetched
  unless the game names the rooms behind its doors (`world_render_prefetch_region`); the "named
  for prefetch" row is what that gives.
- **The move into a room** was made by placing the player in the nearest sleeping room's box;
  the level has no Portal to use.
- Re-run with `node tests/stream_measure.js <bundle> --mbps 25 --rtt 40 [--hint]`.

## Boot (2026-11-28)

**What a player waits for:** from navigation start to the first playable frame. The page keeps its
own clock in `window.BLISS_BOOT` (`shell/game.html`), with one mark per step: `script`, `runtime`,
`init_start`/`init`, `engine_ready`, `files`, `index`, `config`, `scene_fetched` (plus
`scene_build_ms`, `scene_bytes`), `scene`, `assets`, `fonts`, `lighting`, `first_frame` (plus
`first_frame_cost`) and `game_ready`.

```sh
BLISS_CHROMIUM=<edge> node tests/boot_profile.js <bundle> [--runs 5] [--throttle 25,40] [--json out.json]
BLISS_CHROMIUM=<edge> node tests/boot_cpu_probe.js <bundle>   # CPU profile per boot step; build with --profiling-funcs for names
```

Each run is a cold boot in a fresh Edge, served by `tools/static_server.js` on 127.0.0.1. It prints
the median of each step.

**What changed in the boot:**
- **The start rooms load from the page's first moment.** The export names the start scene's awake
  rooms (`BLISS_STATIC.boot_rooms`). `static_fetch.js` reads their blocks as soon as the wasm's
  read has shown the host answers Range, so they load while the wasm compiles and the engine
  starts. Before, nothing was asked for until the scene had been built.
- **A room's block in pieces, meshes first.** Inside a room, the export orders meshes, scenes and
  materials first, then textures, then audio. The page reads the block in pieces of about 4 MB,
  cut at file boundaries, two at a time. A page read of a file whose piece is still queued starts
  that piece at once.
  - Reading every piece at once took all six connections Edge gives a host, and the start scene's
    own read queued behind them (8.5 s at 25 Mbps).
- **The render stream's exports compose the world once per change.** `bliss_render_asset_wants`,
  `bliss_render_region_wanted` and the export's queries each ran `update_world()` on every call. The
  audio prewarm called one per AudioSource, which cost 168 ms on the house. They now share one
  composition, keyed on the frame, the tick, the object count and the world's own compose count
  (`wants_compose`, `shell/render_stream.inc`).
- **gameReady on the frame the game claims its frames.** Before, a fixed 400 ms timer plus 200 ms
  polling ran after the first frame. Now the frame loop checks `bliss_frame_owned` every frame.

**Measured on a real game** (53,926 objects, 32 rooms, a 249 MB bundle; the shipping build;
Edge on this machine; medians of 3–5 cold runs):

| step | before, localhost | after, localhost | before, 25 Mbps / 40 ms | after, 25 Mbps / 40 ms |
|---|---|---|---|---|
| page + wasm (fetch and compile) | ~190 ms | ~190 ms | | |
| engine (`bliss_init`: the game's catalogue load ~450 ms of it) | 620–720 | 600–700 | 614 | 589 |
| start scene fetched | 40 | 40–80 | 398 | 830 |
| scene built | 83 | 83 | | |
| after the build (structure, audio prewarm) | 330 | **4** | | |
| first asset wave | 800–900 | 750–900 | 14,541 | **4,415** |
| **→ first playable frame** | **1,980** | **1,700–1,900** | **17,324** | **7,612** |
| game ready (`gameReady`) | 2,598 | **= the first frame** | | |

- "Before" on localhost is integration5 69aecf4 with the shipping build. "Before" at 25 Mbps is this
  branch's bundle with `boot_rooms` emptied: the network decides that column, and the CPU savings
  are under a second.
- On localhost the prefetch is a wash: 1.9 s with it, 1.7 s without, inside the runs' spread of
  1.5–2.6 s. The bytes arrive at once either way, and the extra reads run while the engine starts.
- At 25 Mbps the start rooms' 46 MB is what costs the time. Reading them from the first moment saves
  about 10 s.
- The rest of the start-up wait is game-side: the catalogue load in `bliss_init` (a linear-scan
  name table and the JSON reader), and `find_object`'s name scan in the first seconds after the
  first frame (about 180 ms).
- The game's embedded data goes out of the wasm into a data pack (see *The data pack*).

## The release build (2026-11-28)

What a bundle ships is the **shipping build**: Release plus `-DBLISS_SHIP=ON`. On top of what
Release already does (`BLISS_RELEASE`: asserts compiled out; `-sASSERTIONS=0`), it adds:

- **The release optimiser, `BLISS_SHIP_OPT`,** for the compile and the link (wasm-opt). The default
  is `-O3`; `-Oz` is the alternative.
- **Link-time optimisation** (`-flto`) across the engine and the game compiled into it.
- **Source maps, kept apart.** The compile carries line tables (`-gline-tables-only`) and the link
  makes `bliss.wasm.map` (`-gsource-map`). `tools/ship_finish.js` moves every map out of the
  build's served directory into `<build>/maps`. The shipped wasm carries no debug information. Keep
  the maps to read a player's crash report (DevTools ▸ Sources ▸ *Add source map*); never upload
  them.
- **The shell minified.** `tools/ship_finish.js` runs terser over `rhi_webgpu.js`,
  `rhi_lighting.js`, `bliss_audio.js`, `bliss_net.js`, `photon_adapter.js`, `static_fetch.js` and
  `game.html`'s inline scripts. Top-level names are kept because the files share globals; only
  locals are mangled. terser comes from `bliss/node_modules`, `NODE_PATH`, or the copy in emsdk.

```sh
emcmake cmake -S . -B build/web-ship -G Ninja -DCMAKE_BUILD_TYPE=Release -DBLISS_SHIP=ON && cmake --build build/web-ship -j
```

The dev server's build stays plain Release (`build/web`): readable shell JS, and quicker to build.

**Measured on a real game** (its commit 040f85d1 with this engine; 53,851 objects
in the house; Edge, this machine):

| | dev (Release) | **ship, -O3 + LTO** | ship, -Oz + LTO |
|---|---|---|---|
| wasm code section | 963 KB | 1,120 KB | 537 KB |
| bliss.wasm (11.4 MB of it is the game's embedded data) | 12,368 KB / 3,038 gz / 2,297 br | 12,526 / 3,076 / 2,320 | 11,942 / 2,906 / 2,212 |
| shell JS + game.html | 469 KB / 147 gz | 259 KB / 84 gz | 259 KB / 84 gz |
| everything the engine ships | 12,870 KB / 3,194 gz / 2,430 br | 12,819 / 3,167 / 2,401 | 12,235 / 2,997 / 2,292 |
| a tick of a scripted 900-tick session in the house (node; median of 3–4) | 3.9 ms | **3.0 ms** | 4.3 ms |
| first lit frame (localhost, median of 3) | 4.0 s | 4.2 s | 4.0 s |

**-O3 is the default because it gives the fastest tick:** about 25% under the dev build, while
-Oz runs about 45% slower than -O3 for 170 KB less gzipped. The code is no longer what makes the
wasm big. **The game's embedded data is 11.4 MB of its 12.5 MB** (2.2 MB brotli); that, not the
optimiser, is where a smaller download would come from. Boot is unchanged within noise on
localhost: it is the bundle's assets and the wasm's compile, not the code's speed.

**Determinism across builds.** `tests/build_determinism.js --a <dev bliss.js> --b <ship bliss.js>`
runs the same worlds through both builds headless and compares the state hash after every tick:

- every fixture project's scene;
- a 72-box pile under both physics models: falling with the advanced model, driven together with
  the simple one; it must move;
- with `--scenes`, `--project`, `--commands` and `--sim-hz`, a game's own published scene and a
  scripted session (the game's replay hash).

The engine's 16 worlds agree tick for tick, -O3 and -Oz alike. So do 900 ticks of a real game's house with
the player walking through three rooms (`eba1c5a0fdb26c9c` on all three builds). The native
golden hashes (`bliss_smoke`) are unchanged.

## The build ID

Co-op joins only a host of the same build (`shell/bliss_net.js` ▸ `BLISS_BUILD_ID`, checked at
the room code: `NET_ERR_VERSION`). The id is a hash of the **source** a build was made from, not
of its binary (`tools/build_id.py`). It covers the engine (`engine/`, `game/`, `shell/`'s C++ and
its JS and pages, `tools/scene_ops.js`) and the game compiled in: every file in the directories of
`BLISS_GAME_SOURCES`, and data generated into the build. Every web build writes it as
`bliss_build_id.txt` beside `bliss.js`, and the export puts it in the page. An engine without the
file falls back to a hash of its wasm.

It does not name the optimiser, LTO, minification or the maps, because the builds above simulate
alike. So **a shipping host and a dev joiner of the same source play together**, and the reverse:
`tests/e2e_release_coop.js` exports one project from each build, plays it both ways with 16 ticks
of identical hashes, and a page with another id is still refused. Change one line of code or data
and the id changes.

## The data pack (2026-11-28)

A game compiled into the engine reads data files as it registers (one game: its
catalogue, 57 JSON files, 11 MB). Embedded in the wasm as a C++ table, they were 11.4 MB of a
12.7 MB wasm. A **data pack** carries them beside the wasm instead, as `game_data.bdp`:
- **The file** (`tools/data_pack.py`, read by `engine/core/data_pack.cpp`): a save-file container
  (BSV1, CRC-32, labelled `bliss data pack`) holding a `BDP1` payload, an index of names and
  lengths then the bodies, each NUL-terminated. It is stored, not packed: the export gzips it,
  as it does the wasm. `--dir [PREFIX@]dir` adds a directory's files under their relative names,
  sorted, so the order and names are what an embedded table had.
- **The build:** a game names its pack in `BLISS_DATA_PACK` (CMake). The engine copies it beside
  `bliss.js`, says it expects one (`bliss_data_pack_expected`), links `shell/data_pack_pre.js`
  and puts the pack in the build ID (the data is source). A build without one has none of this.
- **The load:** `bliss.js` starts the pack's fetch as it runs (`shell/data_pack_pre.js`), so it
  downloads while the wasm compiles. When the runtime is up, the shell copies it into the heap
  (`bliss_data_pack_begin`, `bliss_data_pack_commit`) **before `bliss_init`**, and the game reads
  it with `world_data_file_count`, `_name`, `_text` and `world_data_file(name)` (`game/world_api.h`).
  A pack that is damaged, cut short or not a pack is refused with a reason
  (`bliss_data_pack_error`), and the boot goes on without it. A single-file page
  (`tools/build_game.py`) carries it inline (`BLISS_DATA_PACK_B64`). Node tools read the file
  (`tests/build_determinism.js`). Natively, `bliss_data_pack_load_file(path)`.
- **The export** ships it in the first pack, gzipped, a boot member like the wasm.
- **Gzipped at rest** (2026-12-14, `data_pack.py --gzip`): the whole file gzipped (level 9, mtime 0,
  deterministic). A host with a per-file cap or one that does not compress octet-stream gets a small
  file either way (Manuscript Mastery: 35.7 MB stored, 5.2 MB gzipped). The shells see the gzip
  magic (1F 8B) and unpack it with the browser's own `DecompressionStream`; node tools that boot the
  engine (`tools/scene_compiler.js` bootEngine: publish, the scene API, the sim runner,
  `tests/build_determinism.js`) gunzip it and hand it over before `bliss_init`, as a page does. A
  native harness (`bliss_data_pack_load_file`) reads only an unzipped pack.
- **Proved:** ctest `data_pack` (`tests/data_pack_test.cmake`, `shell/data_pack_test.inc`) writes a
  pack with the tool and checks every file comes back in order, byte for byte, by name, before
  and after `bliss_init`, and that bad packs are refused.

Measured on that game (the same commit, embedded vs pack):
- **wasm** 12.7 → 1.72 MB raw, 3.14 → 0.50 MB gzipped; the pack is 11.0 MB, 2.62 MB gzipped.
- **The download is the same:** the bundle's engine and data ship 3.68 MB either way. gzip already
  squeezed the embedded JSON. The win is a wasm a seventh the size to download, compile and cache,
  with the data fetched beside it.
- **Boot to tick 1** from the exported bundle in Edge, median: 1.88 → 1.84 s locally, 8.11 →
  8.23 s at 50 Mbps with 40 ms of latency (within the noise). The boot is the 46 MB of boot assets,
  not the wasm.
- **The replay hash is unchanged:** 900 ticks of the house at 30 Hz with the player walking three
  rooms, embedded vs pack and embedded vs shipping + pack, agree tick for tick
  (`8e825511bd88c834`). The same pack build given an empty pack differs at tick 1.

## Packs and the first load (2026-12-14)

Some static hosts ignore HTTP Range and answer with the whole file (Cloudflare's static assets do). There, reading
one small file downloads its whole pack, so what a first load costs depends on which files share a pack.

The export lays packs out in sections, and a pack never holds two:
1. **the boot files:** the wasm, the data pack, the index, the start scene, the fonts;
2. **the first load:** the files listed in project.json `export.first_load` and the sounds the export adds to them
   (below), in this order: `export.first_load_early` (a title's music); meshes and materials; base maps;
   `export.first_load_also`. Then, starting a new pack, the other maps and the other sounds. Within each kind, the order
   a real boot read them;
3. **each room:** the files of one room not in the first two, nearest the start first: its meshes, materials and base
   maps, then, starting a new pack, its other maps and its sounds;
4. **the rest:** what no scene names.

The directory says how many packs the first two take (`first_packs`).

**Why base maps go first (2026-12-16):** without its base map a thing draws as a plain pale shape; without its normal or
roughness map it only looks flatter. So a room can be shown once the packs up to its base maps are in.

### Whole packs, in turn

On a host without Range, `static_fetch.js` fetches at most 3 packs at a time (2 more for a pack outside the first load
that the page is reading a file of). Asked for all at once, they shared the line, and the first came no sooner than the
last. The next one is, in this order:
1. a pack outside the first load that the page is reading a file of;
2. the first load's packs, in the order they are laid out, whoever asks;
3. a pack read only for files fetched with `{ priority: 'low' }` (detail maps);
4. a drawn room's other packs, then a next room's;
5. what is left of the first load, once a room that is not a start room is drawn.

`BLISS_STATIC_STATS.packsAtOnce` is the most there were at a time. `node tests/static_packs_test.js` checks the order
(no browser, no build).

**The list is recorded, never edited.** Export the project, then:

```sh
BLISS_CHROMIUM=<edge> node bliss/tests/static_boot.js <the bundle> --no-range --ticks 90 --record-first-load <project>/export/first_load.json
```

Record it again when the start changes, or when one of these says so:
- **the export** prints how many listed files no longer exist, and warns over 10 %;
- **`static_boot.js`** names every file the boot read that is not in the list, with what they cost, and **fails over
  3** (`--max-unlisted N`). Run it on the renderer players get: a WebGL2 boot does not stream textures, reads far
  fewer files, and can pass with an old list.

**The first load ends when the first room is ready** (the renderer's start room: `popIn.boot.start_room_ms`, or its
timeout). Both the check and the recording count only what was read before that, by each read's time (static_fetch keeps when each member was asked for and came in); what comes after is streaming, a room
behind an open door coming in, and `static_boot.js` prints how many files streamed but never counts them against the
list. A faster boot reaches the start room sooner and streams the next room within the same ticks, so a count to the
tick alone would grow with every speed-up. A page with no such signal (no renderer) counts every read to the tick.

**Sounds the recording cannot have.** A sound with numbered takes (`name_01.ogg`, `name_02.ogg`) is usually played by a
random pick, and nobody walks or turns a page during a recorded boot. So the export adds to the list itself:
- **every take of a set**, when the list has one of them;
- **the files in `export.first_load_also`**, for what the first minute plays once someone plays. One take names its
  whole set. This one is written by hand, and a name the export does not have is a warning.

An old list breaks nothing: a file missing from it loads from its room's pack. Without Range that costs the whole
pack, so a few small files can add several packs to the first load.

**Reading-view art is not part of the first load.** The page fetches it one image at a time once both fetch queues
have been quiet for 2 s. A book opened before that asks for its own art at once. Until it
comes a plain sheet of paper stands in from the first frame, with the text on it, and the art replaces it.

## A page open across a release (2026-12-15)

A page stays open while its host is given a new release, and it goes on fetching packs as rooms are needed. Packs used
to be numbered (`data/3.pack`), so an open page could read the new release's bytes at the old offsets.

**Names are content.** A pack's name is a hash of its bytes. The directory lists the packs and their sizes, and is named
by its own hash; the page names them both. So a name holds these bytes or nothing. A pack that did not change between
two releases keeps its name, and an old page goes on reading it.

**What the page does** (`shell/static_fetch.js`):
- every answer is checked against the size the directory gives, which catches a host that answers a missing file with a
  page of its own;
- a pack that is missing or the wrong size is asked for again after 0.7 s and 2 s, since a release on its way out can
  answer either way for a moment;
- if it is still missing, the page asks for its own directory. Gone too: **the build is gone**, and the window gets one
  `bliss:build-gone` event. Still there: an ordinary failure, as is any other HTTP error, and the next read asks again.
- **a pack that is not ready** (empty, the wrong size, or an error) is asked for in the background after 1, 2, 4, 8, 15
  and 30 s, then once a minute, for about a quarter of an hour. A host can need minutes to have a fresh file everywhere:
  a deploy was seen to serve two packs empty for about eight. Meanwhile its members fail at once, so they hold up no
  other download, and the game plays on in what is loaded;
- when it comes, the window gets a `bliss:pack-back` event with the members that had failed, and the shell asks for them
  again: meshes, materials, their maps and sounds. No reload, no notice;
- a mesh or material that failed for another reason is asked for again while a room still wants it, after 30 s, then
  twice as long, five times.

**What the player sees.** One notice, over everything on the page. The pointer is let go, and the keys stay with the
notice. Nothing reloads by itself. What is already loaded plays on behind "Keep playing".
- **Save and reload** sends `PAGE_SAVE_ASKED` and waits until what the game wrote is on storage, then reloads. If the write
  fails, or the game does not answer that it saved, the notice says so and stays.
- Where nothing can be saved the button is "Reload" instead: a game with **no page hook**, and a joiner in a session
  (the world is the host's). A hook with nothing worth
  saving (a title screen) calls `world_page_nothing_to_save()`.
- The notice is for a mouse, a finger or the keyboard (Tab, Enter). A gamepad cannot press it.
- The words are the project's: `project.json` `"web": { "build_gone": { ... } }` (`docs/project-json.md`).
- `world_build_gone()` (`world_api.h`) says the same to the game, for a screen of its own.

**The save is safe from a room that did not load.** A scene's bytes are fetched whole before the world is touched, so a
failed fetch changes nothing.

**The salt.** A pack that answers wrongly after a deploy is usually a fresh file the host does not have everywhere yet: wait
first, it comes by itself, and the page waits for it too. Some hosts keep files by their content, and can hold a bad copy of one: that file then answers with an error
on every deploy, because the same bytes find the same copy. Set `export.pack_salt` to any new text to give every pack
other bytes (a few after the last member, which no member lists) and another name. Use it for that only: it makes every
returning player fetch every pack again. Sprites, scripts and pages are not salted.

**The same input gives the same names,** on one machine and toolchain. Between machines it depends on the tools that
compress: the export gzips with Node's own zlib, and a game's data pack with Python's, which differs between Python
builds. The packs that hold those files can then differ in name though they unpack to the same data.

**Limits.**
- A page already open on an export made before this keeps the old loader. At the next release it gets a failed load, not
  another build's bytes, and no notice.
- Sprites and scripts keep plain names, so an old page can draw a newer sprite, or miss one.

**Proved:** `tests/e2e_stale_bundle.js` (Edge) exports two releases, swaps them under an open page and checks all of it.

## Exporting

```sh
# the game's own web build, NOT the single-file one (the game's C++ is in its bliss.wasm):
# the shipping build (above); a dev build exports too
emcmake cmake -S . -B build/web-ship -DCMAKE_BUILD_TYPE=Release -DBLISS_SHIP=ON && cmake --build build/web-ship -j
BLISS_PROJECTS_DIR=<dir holding the project> \
node bliss/tools/export_static.js --project <name> --engine-dir build/web-ship/bliss \
     --out build/ship/<name> --zip build/ship/<name>.zip --report build/ship/<name>.report.json
```

- `--engine-dir` is a non-single-file web build, with the game compiled in: `bliss.js`,
  `bliss.wasm`, `game.html` and the shell scripts. Its `sprites/` is what the build serves (the
  library's and any `BLISS_EXTRA_SPRITE_DIRS`). Export from the game's own build: a shared dev
  build's `sprites/` also holds whatever other projects were published into it.
- The export **publishes** the project into the bundle (`tools/publish_project.js` with
  `writeBack: false`): every scene compiled, the meshes the index names, the project's
  materials and their maps, fonts and clips. It **never writes into the project**.
- The shared library's meshes come too. The dev server serves them from `/api/assets`; the
  bundle lists every mesh as local.
- `--out` is created fresh. A directory that holds anything other than an earlier export is
  refused, not emptied.
- `--layout files` writes plain files (no packs, no gzip), for a host with no file cap or to look
  inside. `--no-gzip` keeps packs but stores members as they are. `--pack-mb N` sizes the packs.
- **Nothing is uploaded.** Publishing to a store is a person's job.

**Project settings** (`project.json` `"export"`, all optional; `docs/project-json.md` ▸ Export):

```json
"export": { "title": "My Game", "icon": "export/icon.svg", "entry": "index.html",
            "signal_url": "http://192.0.2.10:8787/api/signal", "pack_mb": 24 }
```

| key | what |
|---|---|
| `title` | the page title and the loading curtain. Default: `title`, then the project name |
| `icon` | a `.png`, `.svg`, `.ico` or `.webp` inside the project (copied beside the page), or a `data:image/...` URI. Default: `icon`, else the shell's |
| `entry` | the page's file name. Default `index.html` |
| `signal_url` | where drop-in co-op signals (`shell/bliss_net.js`): the URL of a `server/signal_server.py` someone on the players' network runs (co-op is LAN only; docs/signaling.md has the server, room codes and how to run it). A static host has none, so without this, hosting and joining a session do not work from the bundle (`NET_ERR_NO_SERVER`); single-player is unaffected. The export also writes `BLISS_BUILD_ID` (the build's source hash: ▸ The build ID), so only the same source joins |
| `ice_servers` | STUN/TURN servers for co-op across networks (an array of RTCIceServer objects). None (the default) = players on one LAN |
| `pack_mb` | the pack size, as `--pack-mb` (which wins over it) |
| `pack_salt` | any text; empty by default. Changes every pack's name and bytes (▸ A page open across a release) |
| `first_load` | a project file listing what a first load reads (▸ Packs and the first load) |
| `first_load_early` | sounds that go before the first load's meshes, such as a title's music: `["audio/title.ogg"]`. Stems that start together must all be here. Needs `first_load` |
| `first_load_also` | files to pack with the first load that a recorded boot does not read, such as footsteps: `["audio/step_01.ogg"]`. One take of a sound brings its whole numbered set. Needs `first_load` |
| `cache_mb` | how many MB of fetched room blocks the page keeps (default 96) |

## The size report

The export prints a table, and with `--report` writes it as JSON. It shows, by kind (engine and
page, scenes, meshes, materials, textures, audio, fonts, sprites), the files, the bytes before
packing and the bytes shipped. It also gives the pack count, the total, the five largest files
and the zip's size. It checks nothing against any host's limits: what a host allows is the
host's, and the report gives the numbers to compare.

## Checking it boots from a plain host

```sh
BLISS_CHROMIUM=<edge> node bliss/tests/static_boot.js build/ship/<name> [--ticks 90] [--shot boot.png]
BLISS_CHROMIUM=<edge> node bliss/tests/static_boot.js build/ship/<name> --no-range
```

It serves the bundle with `tools/static_server.js`: files only, 127.0.0.1, Range on or off. It then
opens the page in Edge and waits until the game has ticked. It fails on any of these:
- a request for `/api/...`;
- an error status, or a failed request;
- a page error;
- no boot in time;
- a blank frame.

Run it both ways: hosts that serve Range and hosts that do not are both common. `tests/e2e_static_export.js`
does all of this in the sweep for the fixture project, and also unpacks the zip and boots the
unpacked copy. `node tools/static_server.js --root <bundle>` serves a bundle for a look by hand.

## The browser gate (2026-12-14)

A shipped game's front door. With project.json `"export": { "gate": {...} }` (or `true`), the export
writes `shell/gate.html` as the entry (`index.html`) and the game page as `gate.play` (default
`play.html`). The gate runs before the wasm, the data pack or any pack is fetched, and checks the
browser by FEATURE, never by its name: WebAssembly (a minimal module validates), `navigator.gpu`, an
adapter (`requestAdapter`, high-performance, at most 4 s, as `rhi_webgpu.js` waits), a device with
what the engine requires (`rhi_webgpu.js` init asks for no required features and the default limits;
the gate's `GPU_REQUIRED` says the same and must follow it), and a WebGPU canvas configured with the
preferred format. A pass goes on to the game page at once (the query and hash kept); a failure shows
the splash: "your browser doesn't support WebGPU", the reason, the supported browsers (desktop
Chrome, Edge, Opera and other Chromium browsers; newer Firefox and Safari if they pass the same
check) with download links, and "Check again". Nothing heavy is fetched for a browser that cannot
play; the display font (`gate.font`, a project path, copied as `gate/display.<ext>`) is fetched only
when the splash shows. `gate.theme` sets its colours (`background`, `panel`, `border`, `text`, `high`,
`accent`, `muted`, `ink`).

**After the gate.** The game page of a gated export knows its gate (`BLISS_GATE_PAGE`): if WebGPU
fails there after all, it goes back to the gate with `?why=...` (the splash, with the reason) rather
than offering its WebGL2 fallback. The same goes for a player who pressed **Try anyway**: if WebGPU fails they are told
so on the game page, with a way back, and never given WebGL2. `?gpu=webgl2` still asks for it on purpose
(`docs/lighting.md` ▸ What WebGL2 leaves out). A device LOST in
play (a driver reset) is not an unsupported browser: the player is offered a save and a reload (Robustness, below), and
the reload meets the gate again.

**Proved:** `tests/e2e_boot.js` (the game's) opens `gate.html` in Edge (it goes on to the game),
with `navigator.gpu` taken away and with no adapter (the splash, the reason, nothing heavy
fetched), and the game page without WebGPU (back to the gate). `tests/static_boot.js` follows the
gate's step to the game page and fails on its splash.

**Switching build/web between a data-pack head and an older one** (2026-12-14): `BLISS_DATA_PACK` is
a CMake cache value the game sets with FORCE; an older game's CMake never clears it, so its engine
still expects a pack (and the stale, gzipped one it cannot read). Going from a pack head to an older
head, configure `build/web` from clean or run `cmake -U BLISS_DATA_PACK build/web`.

## The public build (2026-12-14)

A build for a public site leaves out the exports that write game state from the page: component
fields (`bliss_comp_set`), game commands (`bliss_cmd_game`), the sim's pause (`bliss_set_sim_paused`),
local prediction (`bliss_set_predict_local`), building and unloading scenes (`bliss_scene_new`,
`bliss_scene_finish`, `bliss_scene_unload`) and selection (`bliss_select_single`). They are marked
`BLISS_DEV_EXPORT` in `shell/main.cpp`.

- **The build:** CMake `-DBLISS_PUBLIC=ON` (a game sets it from its own public-build option) makes a
  second runtime, `public/bliss.js` and `public/bliss.wasm`, from the same sources with `BLISS_PUBLIC`
  defined. The full `bliss.js` beside it is still built: the node tools (publish, the scene compiler)
  boot it and need those exports. `tools/check_public_exports.js` reads the public wasm's exports
  after each link and fails if any of them is there.
- **The export** ships `public/`'s runtime when the build has one (and checks it again); everything
  else is unchanged.
- **The page** asks `bliss_public_build()`: the public runtime offers no co-op, so the game page
  ignores `?host=` and `?join=`.
- Local prediction stays at its default (on) in the public runtime: a project that turns
  `predict_local` off gets it on there.

## Hosting it yourself

**The per-file cap** (2026-12-14). Some static hosts refuse a file past a size: Cloudflare's static
assets take files under 25 MiB (26,214,400 bytes). `tools/check_file_cap.js <dir>` lists every
served file at or past it (CMake's own files, objects, archives and kept-apart source maps are
passed over) and fails. `publish_project.js` runs it on what it published (and on the engine's
folder, when the published folder sits beside `bliss.wasm`), and `export_static.js` on its output,
whose default pack is 24 MB (it was 32, itself past the cap). A game with data files ships them in
a gzipped data pack (The data pack, above) rather than in the wasm.

1. Export and check, as above. A game can wrap both, for example in a script in its own repository.
2. Copy the bundle directory (or unpack the zip) to the web server, as it is. Any server that serves
   files works; Range support makes the first load lighter, and none is needed.
3. Serve it over https when the game uses co-op: an https page cannot reach an http signaling
   server (docs/signaling.md).
4. The engine does not use threads: no cross-origin isolation headers are needed.

## Measured (2026-11-28)

A real multi-room project, with the advanced lighting and physics models:
- **Its publish:** about 5,000 files and 280 MB raw.
- **Its bundle:** 35 files, 262 MB in 10 packs, and a 262 MB zip. The wasm goes from 10.6 to
  2.6 MB gzipped, the meshes from 30 to 24 MB and the scenes from 5.5 to 0.5 MB. Textures and
  audio are already compressed and stay at 113 and 121 MB.
- **Booted from `static_boot.js` in Edge:** it reaches tick 90 in about 8 s from a local host,
  with Range (2,300 ranged reads) and without (9 whole packs).
- **Most of what it fetched, it fetched at boot** (about 250 MB). Room by room, above, has
  replaced that.

## Robustness: when something goes wrong in a player's browser

**Since 2026-11-28.** `shell/bliss_diag.js` is loaded first by the player page (`shell/game.html`),
and the bundle and the single-file build carry it.

**The messages.** Whatever goes wrong, the player gets a styled message, never a blank canvas or
a frozen frame. Each message has the game's title, what happened, hints, and buttons including
**Copy details**.

| What | What the player sees |
|---|---|
| No WebGPU, or a blocked adapter, and the project draws with the **advanced** lighting model | "This game needs WebGPU", with hints (browser, hardware acceleration, driver, a work policy), **Continue with basic graphics** (WebGL2, the simple model) and **Try again**. `project.json` `"web": { "require_webgpu": false }` skips the question and falls back silently. A simple-model project always falls back silently. `?gpu=webgl2` counts as the player having chosen. |
| Neither WebGPU nor WebGL2 | "This game cannot draw in this browser", with the same hints. |
| The GPU device lost (a driver reset, the GPU process restarting, memory pressure) | "The graphics device was reset": anything since the last save is not saved yet, with **Save and reload** (when the game has a page hook) and **Reload without saving**. Nothing is saved unasked; what the game had already written is written out. Resources are not rebuilt in place. |
| The start of the game failed to download (the index, the start scene) | Each request is retried with backoff first (5 tries; a refused, dropped or overloaded request: no status, 408, 429, 5xx). Then "The game could not load", with **Retry**. Meshes, materials, images and clips already retry in their own queues; a file that still fails is named in a warning and the game plays on. |
| The engine stopped (out of memory, the engine's own download failed, an assertion) | "The game ran out of memory" (close other tabs and reload), or "The game stopped", from `Module.onAbort`. The engine failing to initialise says so too. |
| An uncaught error or rejected promise, in a **release** page | "The game stopped with an error", with **Reload** and **Keep playing**. A release page is a shipped one (an export, a built page) or one opened with `?diag=1`. A dev page only logs. |

**Copy details** puts a report on the clipboard, or shows it to select when the clipboard is
refused:
- the game, and the build: the project and engine commits and the export time;
- the time, the browser and its version, the screen;
- the renderer and the WebGPU adapter (vendor, architecture, device), the WebGL2 renderer;
- **Graphics**: the GPU in use (its model, and "built-in" for a laptop's integrated one), the tier and why
  the auto-detect picked it, the first-run benchmark's steps, the render scale, the cap and the display's
  step (▸ lighting.md, The auto-detect and the benchmark);
- the JS and engine heaps, the tick, the recent errors and the last 300 log lines.

**Report a bug** (`project.json` `"web": { "report": { "url", "template", "label" } }`): a button beside Copy details,
on every message and on `?details=1`, that opens a new tab at the tracker's new-issue address with its form's `details`
field filled from the query (GitHub's issue forms fill a field from the query parameter named after its `id`). The
player signs in there, says what happened and submits; nothing is sent from the page, no token, no server. A URL past
about 8 KB is refused, so the report in the link is cut to 6,000 characters encoded: the header lines and the errors
whole, then the log from its newest line back, and a line saying how many older lines were left out. At the same
moment the whole report goes on the clipboard. The title is "Bug: " and the message's title for an error, empty for
`?details=1`. If the new tab is blocked, the address shows in the message's text box. The scrubbing above is the only
gate: the link carries nothing Copy details doesn't. A game can open it with no message up: `BlissDiag.report()`.
Without a `report` block there is no button.

**On demand** (2026-12-17): `?details=1` on the page shows the report over the running game, with Keep
playing to close it (nothing is saved, the game goes on), so a player with a slow game can send the same
report as one with an error. On a built-in GPU it adds the line for a laptop with two GPUs (Windows'
Graphics settings). A game can open it too: `blissGraphics.details()`.

It is **scrubbed**: query strings and fragments are dropped from every URL (room codes), e-mail
addresses and long hex tokens are replaced, and lines are cut at 400 characters. It is never sent
anywhere; the player copies it.

**Theming.** `project.json` `"web": { "theme": { "background", "text", "accent", "backdrop",
"font" } }` sets the messages' colours and font (CSS custom properties `--bliss-msg-*`). An export
writes it into the page, so even a message shown before the index arrives is themed.

**The game's hooks** (`game/game_registry.h` ▸ the page): `game_register_page_hook(fn)`, called
between frames, on this peer only:
- **`PAGE_HIDDEN`**: the tab was hidden. A single-player game holds its sim
  (`world_set_sim_paused(true)` when `!world_net_active()`).
- **`PAGE_VISIBLE`**: the tab is shown again. Let go of the hold the hook took, not one a menu took.
- **`PAGE_SAVE_ASKED`**: the player pressed a save button on one of the shell's messages (the device lost; ▸ A page
  open across a release). Save with `world_save_*`, `world_serialize` + `world_file_write` or `world_persist_set`, and
  answer in the hook: `world_page_saved(ok, why)`, or `world_page_nothing_to_save()`. No answer counts as not saved,
  and that is what the player is told.

**Nothing asks the game to save when the page closes, reloads or loses its device.** A game is saved when the player
asks for it. What the game wrote before that still reaches storage.

`world_page_hidden()` reads the current state.

**Hidden tabs.**
- The browser stops animation frames on a hidden tab, so a single-player world does not tick.
- In a **session**, a timer keeps the engine ticking behind the tab, so the peers are not held
  up. The browser runs it about once a second, and each run may cover up to a second of ticks.
- When frames come back, the shell's 100 ms per-frame cap means the time away never returns as
  a burst of ticks.

**Tests.** `tests/e2e_web_robust.js` (Edge) checks each of the above:
- no WebGPU: the themed page; Continue boots on WebGL2;
- no WebGL2 either: the "cannot draw" page;
- a simulated device loss (`BlissWebGPU.simulateDeviceLoss()`): nothing is saved unasked; "Save and reload"
  saves and reloads, and a save that fails is said so;
- the visibility hook pauses and resumes;
- 3 s with no frames comes back as 1 tick;
- the index refused twice and retried;
- a scene that never loads: the error page, with details that name the build and carry no query
  string;
- a release page's uncaught error: the overlay and a clipboard report; a dev page: no overlay.
