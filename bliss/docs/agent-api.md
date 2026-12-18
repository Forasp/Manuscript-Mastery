# Bliss Engine — agent interface (implemented)

Two doors — REST and MCP — into **one authoring protocol**. An agent builds
scenes the same way the editor does: by applying **ops**, not by writing XML.

## The protocol

`tools/scene_ops.js` is the contract: one JSON op vocabulary and one
executor. The REST server, the MCP server, the headless session
(`tools/scene_api.js`) and the browser editor all run *that file* against
the same engine exports, so there is no private authoring path. Read its
header for the authoritative vocabulary; it is reproduced live by
`GET /api/agent` (generated from the source, so it cannot go stale).

```
scene.new {name}            scene.set {name?, speed?}      scene.finish {}
object.create {parent?, name?, pos?, rot?, scale?, active?, components?, as?}
object.set {id, ...}        object.destroy {id}            object.reparent {id, parent, index?}
object.instantiate {src, parent?, as?}          ← the prefab primitive (deep copy)
component.attach {id, type, fields?}            component.detach {id, type}
component.set {id, type, fields}
ui.add {parent?, type, fields?, text?, event?, image?, as?}
                    type: canvas|panel|text|button|input|scroll|rich
ui.set {id, fields?, text?, event?, image?}     ui.remove {id}
query.schema {}   query.tree {}   query.object {id}   query.find {name}
debug.profiler {on}                 profiler + frame-capture ring on/off
debug.capture  {frames?, run?, dt?} read the frame-capture ring back
collider.from_mesh {id, colliders?, mesh?, replace?}
                    one child Collider object per collision proxy of the
                    object's mesh (a convex proxy also gets its ConvexHull)
region.fit {id, pad?}               fit a Region's box to every Collider at or
                    under the object, grown by pad metres (0.25); attaches the
                    Region if missing
```

`collider.from_mesh` is a macro: it expands in place into the primitive ops it
means (`object.destroy` for the proxies it made before, `object.create` for
each new one), so undo and history need nothing new. Its data is the mesh's
`<mesh>.colliders.json`, which `tools/mesh_compiler.py` writes on import
(`docs/physics.md` ▸ Collision proxies from art files). It adds no RigidBody:
whether the object is furniture or part of the room is the designer's call.

`debug.*` observes and changes nothing, exactly like `query.*` — no inverse,
no undo entry, and in a live editor no chrome rebuild. See
**Frame capture** below.

Two rules make a batch self-sufficient:

* **Symbolic refs** — any op may carry `as: "$hero"`. Any later `id` /
  `parent` / `src`, and any ENTITY-kind field value, may then be `"$hero"`.
  One batch builds a hierarchy and wires references inside itself.
* **Typed fields** — component fields are addressed **by name** and take
  natural values: numbers in **engine units** (`12.5`, never milli), plain
  strings for string fields, an id or `$ref` for entity fields. The
  schema's `def/min/max/step` *are* milli; what you send is not.

Objects have no kinds: what an object *is* follows from what it carries
(`MeshRenderer` = drawn, `Collider` = solid, `Camera` = viewpoint...).
End a batch with `scene.finish` so world transforms and baselines compose.

Saving writes **both** artifacts into `projects/<project>/scenes/`: the
editable `<scene>.bscene` (format 3) and the compiled `<scene>.bsb` the
runtime loads — exactly the files a human then opens in the editor.

## REST (dev server, `server/serve.py`)

`GET /api/agent` self-describes (ops, endpoints, worked example, component
list). Everything below except `/api/ping` and `/api/agent` needs a logged-in
account — a session cookie from `POST /api/login {"user","pass"}`, or an API
token in an `Authorization: Bearer` header. See **Worked example** below for
both, and for what changed when accounts arrived.

Two roles, fixed in code: `admin` and `user`. A `user` can do everything to
**their own** projects; an `admin` can additionally rebuild the engine, write
the shared asset library and `game/scripts/`, and manage accounts. A route that
takes `?project=` asks two questions — "are you logged in?" and "is this
yours?" — and answers `404` rather than `403` for someone else's project.

| endpoint | does |
| --- | --- |
| `GET /api/ping` | liveness — **and health**: `{"ok", "bliss", "node", "node_path"}`. Read `node`. Every endpoint below that compiles, publishes, authors, simulates or renders shells out to node, so a server with `"node": false` answers this route perfectly and 500s all of them. (It should not exist: `serve.py` refuses to start that way unless someone passed `--allow-no-node`.) |
| `GET /api/agent` | generated description of this whole surface |
| `GET /api/schema` | component schema from the engine (types, fields, `kind`, `def/min/max/step` in milli) + the flat UI field surface; cached in-process, invalidated by `/api/rebuild` |
| `POST /api/author` | **the authoring endpoint** — apply an op batch to a project scene and save |
| `GET /api/tree?project=&scene=` | the scene hierarchy as JSON (`query.tree`) |
| `GET /api/projects` · `GET /api/scenes?project=` | list projects / scene files |
| `GET`/`PUT` `/api/scenes/<file>?project=` | raw file read/write (the editor's own save path) |
| `POST /api/compile` | `{"project","scene":"x.bscene"}` → `x.bsb` |
| `POST /api/simulate` | deterministic headless run → state hash + summary |
| `POST /api/capture` | **frame capture** — per-frame cost, zones and a ranked summary. `target: "headless"` (C++ zones) or `"live"` (the whole frame, GPU included) |
| `POST /api/render` | **look at your own work** — render one frame of a scene headlessly and return a PNG |
| `POST /api/publish` | `{"project"}` → compile the project's scenes and write the playable roster from `project.json`, so `/game.html` plays what was just saved (editor: File ▸ Publish for Playtest) |
| `POST /api/build` | bundle a project into one standalone `.html` |
| `POST /api/rebuild` | rebuild the engine, return the log |

`POST /api/author` body:

```json
{ "project": "apitest", "scene": "arena", "new": "Arena",
  "target": "headless", "save": true, "tree": false,
  "ops": [ ... ] }
```

* `new` — create the scene when it does not exist (a string sets its
  display name). Without it, a missing scene is an error.
* The body may be up to 64 MB (a 413 past it): a whole house of 136k ops is
  about 33 MB as compact JSON. Send it compact (no indent).
* `save: false` — dry run: ops are applied to a throwaway session and
  nothing is written.
* `tree: true` — return the resulting hierarchy alongside the results.
* `target` — `"headless"` (default) authors on the server. `"live"` hands
  the same batch to a browser editor attached over the `/api/editor/*`
  channel, so the human watches it happen in their open scene; the batch
  targets the editor's *current* scene (`project`/`scene` are ignored) and
  the human saves. With no editor attached it returns `503` with a plain
  "no editor attached" error rather than authoring somewhere else.

The reply is `{ok, project, applied, results, saved}` — `results` has one
entry per op in order (`object.create` / `object.instantiate` / `ui.add`
return `{id}`), and `saved` names both written files. Engine refusals come
back verbatim, e.g.
`op 0 (component.set): component Health has no field "hitpoints" (have: hp, max_hp)`.

### Worked example (this runs)

There are two ways to authenticate, and which one you want depends on whether
you are a person or a program.

**A person** logs in and gets a session cookie. A fresh server has the account
`admin` with the documented default password **`password`** (`docs/auth-model.md`). The server says so at start while it is still
the default; change it in the editor's Account panel on any box others can
reach. `python server/serve.py --reset-admin [USER]` puts an admin back to the
default (`--password PASS` sets PASS instead). Sign-up is open, so you can also
just make your own account:

```bash
curl -s -c jar -X POST localhost:8300/api/register \
     -d '{"user":"you","pass":"something-long-and-yours"}'
```

**A program** — an agent, a script, MCP — uses an API token instead. A token
belongs to a real account, carries that account's identity into every ownership
check, and carries a *scope* that is a ceiling on what that account could
otherwise do:

```bash
# Minted with a session (that is what `-b jar` is), and shown ONCE:
curl -s -b jar -X POST localhost:8300/api/tokens \
     -d '{"label":"my-agent","scope":"author"}'
#  -> {"ok":true,"token":"blsk_...","scope":"author", ...}

export BLISS_API_TOKEN=blsk_...
```

Present it in the **header**, never in the URL and never as a cookie — a
credential in a query string ends up in server logs, in shell history and in
Referer headers, and none of those forget:

```bash
AUTH="Authorization: Bearer $BLISS_API_TOKEN"
```

Scopes: `author` is everything the account can do; `read` is queries only and
cannot write anything, *even on an admin account*. Revoke with
`DELETE /api/tokens/<id>`; revocation takes effect immediately.

Two things follow from accounts existing, and they are the ones most likely to
surprise an agent written against the old API:

- **You only see your own projects.** `GET /api/projects` lists what your
  account owns, plus any unowned project (one placed on the server by hand),
  which any logged-in user may read. Reaching for somebody else's project answers `404`,
  not `403` — telling you it exists would make guessing names a directory of
  everyone's work.
- **`403` means "not yours", `401` means "log in".** A `403` will not be fixed
  by authenticating again; re-reading it is the fastest way to know whether you
  need a different account or a different project.

```bash
curl -s -H "$AUTH" localhost:8300/api/schema | head        # what can I attach?

curl -s -H "$AUTH" -X POST localhost:8300/api/author -d '{
  "project": "apitest", "scene": "arena", "new": "Arena",
  "ops": [
    {"op":"scene.set","name":"Arena","speed":1},
    {"op":"object.create","name":"Camera","pos":[0,40,-60],
     "components":{"Camera":{"enabled":1,"dist":60,"height":40}}},
    {"op":"object.create","name":"Props","as":"$props"},
    {"op":"object.create","parent":"$props","name":"Crate","as":"$crate",
     "components":{"MeshRenderer":{"mesh":"crate"},
                   "Collider":{"radius":1.5}}},
    {"op":"object.instantiate","src":"$crate","parent":"$props",
     "name":"Crate 2","pos":[10,0,0]},
    {"op":"ui.add","type":"canvas","as":"$hud"},
    {"op":"ui.add","parent":"$hud","type":"text","text":"Ready",
     "fields":{"offset_l":20,"offset_t":20,"offset_r":220,"offset_b":52,
               "text_size":20,"text_weight":700}},
    {"op":"scene.finish"}]}'
# → {"ok":true,"applied":8,"results":[...],
#    "saved":{"scene":"projects/apitest/scenes/arena.bscene",
#             "bsb":"projects/apitest/scenes/arena.bsb",
#             "bytes":1081,"objects":6}}

curl -s -H "$AUTH" "localhost:8300/api/tree?project=apitest&scene=arena"
node tools/sim_runner.js --scene projects/apitest/scenes/arena.bsb --ticks 30
# → {"ok":true,"scene":"Arena","ticks_run":30,"state_hash":"61ab2e6490cb86b4",...}
```

## Frame capture

The profiler's per-frame ring, read back as a document. Averages hide
stutters — `frame_cost_ms` is an EMA and one bad frame in sixty vanishes into
it — so the ring keeps the last 240 frames *individually*, each with its own
zone slice, and the capture ranks them.

**A frame has four parts and they live in three places.** The engine's C++
zones are in the wasm ring. The JS that submits the draws, and the 2D overlay
drawn on top, are in the page. The GPU's per-pass time is in the driver. Which
door you use decides how much of that you get:

| door | sees | blind to |
| --- | --- | --- |
| `target: "headless"` | C++ zones: `sim.tick`, `sim.movement`, `scene.update_world`, `comps.tick`, `sim.hash`, `render.build_instances`, `render.build_sprites`, `view.export_entities`, `ui.solve`… | GL submit, GPU passes, the 2D overlay — there is no page and no GPU |
| `target: "live"` | all of the above **plus** `js.*` phases, `gpu.*` passes and the per-frame counters | nothing |

**If the question is about rendering, ask the live door.** Cheap engine zones
in a headless capture are evidence the bottleneck is elsewhere, not evidence
the frame is fast. `target: "live"` needs an editor with **Project ▸ Agent
Control** on; without one it returns 503 like any other live-channel call.

```bash
# headless: is the engine itself slow?
curl -s -H "$AUTH" -X POST localhost:8300/api/capture -d '{
  "target": "headless", "project": "mygame", "scene": "level_1",
  "frames": 240, "run": 300 }'

# live: why is RENDERING slow? (editor open, Agent Control on)
curl -s -H "$AUTH" -X POST localhost:8300/api/capture -d '{"target":"live","frames":240}'
```

Request fields: `frames` (≤ 240, the ring's depth) · `run` (headless only —
frames to step before reading; a live editor is already running and is never
stepped from under the human) · `dt` (headless synthetic frame time) ·
`records` (default `false` — the summary alone; `true` adds every frame, which
is a few hundred KB) · `profiler` (live only — flip the toggle first; note it
CLEARS the ring, so let frames accumulate before capturing).

The reply is `{ok, target, capture}`. The capture document:

```jsonc
{ "format": "bliss-frame-capture", "version": 1,
  "source": "editor" | "headless",
  "realtime": true,          // display fps vs tight-loop throughput — see below
  "scene": "First Contact", "frames": 240,
  "zones": [...], "phases": [...], "gpu_passes": [...] | null,
  "gpu_available": true,     // live/editor only: the page has a GPU timer at all
  "gpu_timing": "webgpu-timestamp-query" | "webgl2-timer-query" | null,
  "counters": ["draw_calls", "upload_bytes", "mesh_tris", ...],
  "summary": {
    "span_ms": 3980.2, "fps_mean": 60.3,
    "frame_ms":  {"mean":..,"p50":..,"p95":..,"p99":..,"max":..,"min":..},
    "engine_ms": {...},               // C++ work
    "js_ms":     {...} | null,        // this page's frame callback
    "gpu_ms":    {...} | null,        // sum of the GPU passes
    "worst_frame": {"frame": 8412, "dt_ms": 48.9, "cost_ms": 1.2},
    "top_gpu":    [{"name":"gpu.meshes","mean_ms":3.99,"max_ms":12.66,"frames":238}],
    "top_phases": [...], "top_zones": [...],
    "counters": {"mesh_tris": {"mean": 4017664, "max": 4017664}, ...}
  },
  "records": [ /* only with records:true */ ] }
```

Two things to read carefully:

* **`realtime`** decides what `fps_mean` means. `true` — frames came from a
  display loop, so it is display fps. `false` — frames were pushed through a
  tight loop, so it is uncapped throughput (the `bliss_benchmark` number).
* **`mean_ms` in the rankings divides by EVERY frame, not by the frames the
  entry appeared on** (`frames` tells you that separately). The sim runs at
  10 Hz inside a 60 Hz frame feed, so `sim.tick` shows up on one frame in six;
  reporting "8 ms when it runs" would make a 1.3 ms/frame tax look like the
  thing making frames late.

And one thing that is *not* in the document: any interpretation. It reports
where the time went and where the work went; the diagnosis is yours.

## Look at your own work (`POST /api/render`)

Every other endpoint on this page returns numbers, and numbers cannot show you
a rendering bug. A bug survived in this repo where the engine wrote **5 floats
per icon and the shells read 7**: invisible to every test, because none of them
looks at pixels, and obvious in one frame to the first person who opened the
editor. If you are building anything that draws, render it and look at it.

```bash
# the authored scene, as a PNG on disk
curl -s -H "$AUTH" -X POST localhost:8300/api/render \
  -d '{"project":"mygame","scene":"level_1","width":1280,"height":720}' -o shot.png

# the scene PLAYING — game components tick, so this is where tints, movement
# and anything else game code decides actually show up
curl -s -H "$AUTH" -X POST localhost:8300/api/render \
  -d '{"project":"mygame","scene":"level_1","play":true,"settle":6000}' -o shot.png
```

| field | default | means |
| --- | --- | --- |
| `project` · `scene` | — | bare scene name, as everywhere else here. Omit both for the editor's boot scene, which is empty (an untitled scene and the two player cameras) |
| `width` · `height` | 1280 × 720 | the size of the **picture**, not the window; the reply is exactly this |
| `play` | `false` | press Play first. **Game components do not tick in an editor**, so without this you are looking at authored data and nothing else |
| `settle` | `2500` | ms to let the frame come together before the shutter. Headless GL is software — see below |
| `chrome` | `false` | keep the editor's panels and menus in the shot. For looking at the EDITOR rather than the scene |
| `select` | — | select the object of this NAME before the shutter. Some of what the editor draws is an authoring aid for the SELECTED object — the transform gizmo, the collider wire sphere — and without this none of it can be seen through this door, because the `chrome:false` path clears the selection on purpose. An unknown name is an error, not an unselected picture |
| `transparent` | `false` | omit the page background |
| `gpu` | — | `"webgpu"`: launch Chromium on the machine's REAL GPU. The only way to see the **advanced lighting model** (WebGL2 draws simple). Without a usable GPU the page falls back to WebGL2 and `backend` in the reply says so |
| `camera` | — | `[cx, cy, cz, yaw°, pitch°, dist]`: where to look (an orbit centre, angles, distance). Without it the frame is wherever the editor's camera opened |
| `encoding` | — | `"base64"` returns `{ok, png_b64, ...}` as JSON instead of raw bytes |

The reply is `image/png` bytes. What was rendered comes back in headers —
`X-Bliss-scene`, `X-Bliss-objects`, `X-Bliss-project`, `X-Bliss-playing`,
`X-Bliss-width`, `X-Bliss-height`, `X-Bliss-backend` (`webgpu` / `webgl2`) and
`X-Bliss-lighting` (`simple` / `advanced`: which model drew it) — because a blank frame of the right size is
otherwise indistinguishable from a correct one, and `objects: 0` tells you
which one you got. **Read `X-Bliss-scene`.** With `encoding: "base64"` the same
fields are keys in the JSON.

Things worth knowing before you trust or blame a frame:

* **It drives the real editor page in a real headless Chromium**
  (`server/render_runner.js`, the same machinery as the e2e suite). It is not
  a second renderer — a second answer to "what does this look like?" would be
  free to disagree with the real one exactly where a rendering bug lives.
* **It is the expensive door.** A browser launch, a project open, a scene load
  and a settle: seconds, not milliseconds, and **one at a time** (a lock
  serializes them). Do not put it in a loop you would not watch.
* **Headless WebGL2 is SwiftShader — software.** A few million triangles
  render at a handful of frames a second, which is what `settle` is for. It is
  a conformant rasterizer, so the colours are the shaders' answer, not an
  approximation; it is only slow. A browser that has WebGPU (Microsoft Edge,
  the browser `BLISS_CHROMIUM` names on Windows) may draw through WebGPU even
  without `gpu`; `X-Bliss-backend` always says which.
* **`select` survives the chrome strip.** It is applied after it, so
  `select` + the default `chrome:false` gives you the scene at the requested
  size WITH the selection's authoring aids on it, which is the combination the
  gizmo and the collider sphere need.
* **`play: false` renders what the editor renders**, camera gizmos and all,
  because that is what the authored scene looks like to a person authoring it.
  `play: true` renders the game's own view.
* **Never render while the e2e suite is running.** A second browser against the
  same dev server is a way to silently corrupt a whole
  run. This endpoint IS a
  second browser.

Available over MCP as `bliss_render`, which was not true before BE-38 — see
below.

## MCP (`server/mcp_server.py`)

Stdio MCP server, zero dependencies. Register with any MCP client:

    { "command": "python3", "args": ["server/mcp_server.py"], "cwd": "<repo>",
      "env": { "BLISS_API_TOKEN": "blsk_..." } }

**MCP is a REST client now.** It used to `import agent_ops` and write scene
files directly, which meant it read and wrote *any* project on the box with the
authority of whoever launched the process — not "MCP without credentials" but
MCP outside the security model, and a second write path outside the one authorised pipeline. Every tool is now an HTTP call to the dev server,
authenticated with an API token belonging to a real account, so ownership and
capabilities are decided in one place for every caller.

What that costs and what it buys:

* **Costs:** MCP used to work with no dev server running. It now needs one at
  `$BLISS_SERVER` (default `http://127.0.0.1:8300`). Start it before your MCP
  client.
* **Costs:** it needs `$BLISS_API_TOKEN`. Mint one from the editor or with
  `POST /api/tokens`; never a password, and never committed — the registration
  snippet above names the variable, never a value.
* **Buys:** an agent can no longer touch a project its account does not own.
* **Buys:** `bliss_render` — rendering means driving a real headless browser
  against a real server, which the in-process path could never do.

A `read`-scoped token makes every write tool refuse with a legible `403`, which
is a cheap way to run an agent you do not fully trust yet.

| tool | does |
| --- | --- |
| `bliss_component_schema` | components + fields + kinds/ranges, and the UI field surface — **call this before authoring** |
| `bliss_author` | apply an op batch to a project scene and save it; its description teaches the vocabulary |
| `bliss_scene_tree` | a project scene's hierarchy as JSON |
| `bliss_list_projects` · `bliss_list_scenes` | projects; scenes in a project (which have `.bscene` / `.bsb`) |
| `bliss_read_scene` | the `.bscene` XML (format 3), read-only |
| `bliss_compile_scene` | `.bscene` → `.bsb` |
| `bliss_simulate` | deterministic headless run → state hash + summary |
| `bliss_frame_capture` | per-frame profile: zones, p50/p95/p99, worst frame, ranked costs. Headless, so **C++ zones only** — see Frame capture above for the rendering half |
| `bliss_build_game` | bundle a project into one standalone `.html` |
| `bliss_render` | **look at your own work** — one frame of a scene as a PNG (base64) through a real headless browser |
| `bliss_rebuild` · `bliss_run_tests` | rebuild the engine; native unit tests. **Admin only** — these act on the box, not on a project, so a token on a plain user account gets a `403` saying so |

There is deliberately **no** raw-XML write tool: hand-written scene XML was
how content used to be produced, and it bypassed every check the engine
does. Author with ops; read the XML if you want to see the result.

## The plumbing

`server/agent_ops.py` is the one Python implementation behind the REST
server (name checks, the schema cache, author/tree/compile/simulate/build).
MCP reaches it *through* that server rather than beside it, so there is one
implementation and one set of authorisation rules.
It drives `server/author_runner.js`, which wraps `tools/scene_api.js`: one
node process per call, the request handed over in a temp file (op batches
can be large), argv-only invocation (never a shell string), and exactly one
JSON object on stdout. Engine errors come back verbatim.

`tools/scene_api.js` boots the same `bliss.wasm` the browser runs, applies
ops through `tools/scene_ops.js`, and writes the `.bscene` + `.bsb`.
`tools/sim_runner.js` is the determinism workhorse: same scene + same
commands ⇒ same `state_hash`, every run, every machine — that is what
agents lean on to verify an edit or compare variants.

---

# The engine surface (JS ⇄ WASM)

Everything above is a wrapper over one flat C API exported from
`shell/main.cpp` (`grep BLISS_EXPORT shell/main.cpp` is the authoritative
list; this section mirrors it). Call as `Module._bliss_*`; anything taking
or returning a `const char*` goes through `Module.ccall` /
`Module.UTF8ToString`. All integer scene values are **milli-quantized**
(1000 = 1.0).

## The model in one paragraph

A scene IS its implicit root — it is never listed, selected or serialized,
and `bliss_object_parent` returns `-1` for top-level objects. There are no
object kinds: every object is parent + ordered children + transform +
active flag + name, and all behavior comes from attached **components**.
Query what an object *is* by asking what it carries (`bliss_comp_has`), not
by asking for a type.

## Lifecycle, tick and stats

| export | does |
| --- | --- |
| `bliss_init_config(persist_mb, sim_mb, asset_mb, frame_mb, debug_mb)` | heap budgets before boot; 0 if the total (frame counted twice) exceeds 2048 MB |
| `bliss_init()` | boot: heaps, entity pool, component registry, and an EMPTY scene (the engine has no default scene) |
| `bliss_frame(dt_ms)` | advance one display frame; the project's sim ticks (`sim_hz`, 10 by default) fire inside |
| `bliss_sim_reset()` | reset the tick counter |
| `bliss_current_tick()` | current sim tick |
| `bliss_state_hash_lo/hi()` · `bliss_tick_hash_lo/hi(tick)` | current hash; 64-entry hash ring by tick |
| `bliss_set_speed_milli(v)` · `bliss_get_speed_milli()` | sim-rate multiplier (a sim input, ≤ 10000) |
| `bliss_frame_number()` | the display-frame counter (cheap; a capture keys on it) |
| `bliss_stats_json()` | heaps, profiler zones, net, hash — one JSON blob |
| `bliss_set_profiling(on)` · `bliss_profiling()` · `bliss_benchmark(frames)` | profiler toggle; read it back; timed run |
| `bliss_now_ms()` | the engine's own clock, so JS-side timings share its timeline |

### Frame-capture ring

The profiler keeps the last 240 frames individually, gated on the profiler
toggle. Read it back as a flat float buffer — the same "C++ emits binary, JS
walks it blind" contract as the render buffers. `tools/scene_ops.js` already
does the walk (`BlissOps.readCaptureRing(Module, n)`); reach for these only if
you are writing another decoder.

| export | does |
| --- | --- |
| `bliss_capture_read(max_frames)` | fill the buffer with the most recent N frames, **oldest first**; returns the count |
| `bliss_capture_buffer()` · `bliss_capture_stride()` | the buffer; floats per frame record (`5 + zone_count*2`) |
| `bliss_capture_zone_count()` · `bliss_capture_zone_name(i)` | the zone table (grows as zones are first hit; older frames read 0 for later arrivals) |
| `bliss_capture_frames_available()` · `bliss_capture_clear()` | ring depth; empty it |
| `bliss_capture_origin_ms()` | absolute start of the newest captured frame |

Record layout: `[0]` frame number · `[1]` sim tick · `[2]` dt_ms · `[3]`
cost_ms (this frame, **not** the EMA) · `[4]` start time relative to
`bliss_capture_origin_ms()` (≤ 0) · then per zone `calls, ms`. Times are
relative because a float holds a duration exactly and a clock reading — in the
millions of ms after an hour — does not.

## Scene and objects

| export | does |
| --- | --- |
| `bliss_scene_new(name)` · `bliss_scene_finish()` | tear down / build the scene; `finish` composes world transforms and captures baselines |
| `bliss_scene_name()` · `bliss_set_scene_name(n)` | scene name |
| `bliss_object_new(parent)` | create an object (`-1` = top level); returns the entity id |
| `bliss_instantiate(src, parent)` | deep-copy a subtree — structure, transforms, names, active flags, every component's field prefix. **This is prefab instantiation.** |
| `bliss_object_destroy(e)` | destroy the object, its subtree and their components |
| `bliss_object_reparent(e, parent)` | move a subtree; rejects cycles |
| `bliss_object_alive(e)` · `bliss_object_count()` · `bliss_high_index()` | liveness; live-object count; iteration bound (slots inside it may be dead) |
| `bliss_object_parent/first_child/next_sibling(e)` | walk the hierarchy |
| `bliss_object_name(e)` · `bliss_object_set_name(n, e)` | name (string arg first) |
| `bliss_object_active(e)` · `bliss_object_active_world(e)` · `bliss_object_set_active(e, on)` | own flag; effective (hierarchical) flag; set |
| `bliss_object_set_pos_milli(e,x,y,z)` · `bliss_object_get_pos_milli(e,axis)` | local position |
| `bliss_object_set_rot_milli(e,qx,qy,qz,qw)` · `bliss_object_get_rot_milli(e,axis)` | local rotation (quaternion, axis 0..3) |
| `bliss_object_set_scale_milli(e,s)` · `bliss_object_get_scale_milli(e)` | uniform scale |

## Components and the data table

| export | does |
| --- | --- |
| `bliss_components_json()` | THE schema: `{"components":[{id,name,unique,fields:[{name,kind,def,min,max,step}]}]}` |
| `bliss_comp_find(name)` · `bliss_comp_type_count()` | type id by name (`-1` unknown); registered type count |
| `bliss_attach(t, e)` · `bliss_detach(t, e)` | attach (returns the instance index, `-1` refused) / detach |
| `bliss_comp_has(t, e)` | is it attached? (**type first, entity second**) |
| `bliss_comp_get(t, e, f)` · `bliss_comp_set(t, e, f, v)` | read/write a field; writes clamp to the field's range |
| `bliss_comp_count(t)` · `bliss_comp_instance_entity(t, i)` | iterate a type's instances in attach order |
| `bliss_table_add_str(s)` · `bliss_table_str(idx)` | the scene DataTable: intern a string (deduplicating), read one back |

Field `kind`: **0** = milli number · **1** = string, whose *value is a
DataTable index* (set with `bliss_table_add_str`, read with
`bliss_table_str`) · **2** = entity reference, stored inline as an id.

Registration order is part of the serialized contract: engine built-ins
`MeshRenderer, SpriteRenderer, AudioSource, AudioListener, Camera, Collider,
RigidBody, Joint, ConvexHull, Region, RegionOccupant, Portal, AudioReverb,
Follower, Animator, Attach`, then the UI types `Canvas, RectTransform, UiImage,
UiText, UiButton, UiInput, UiScroll, UiRichText, UiTextStyle, UiTextArea`, then the
presentation types `Environment, Light, PointLight, SpotLight, Atmosphere,
AtmosphereKey, ParticleEmitter, Decal`, then whatever the game registers, in its
registration order. Ticking follows the same order. New types are always
appended, so no existing type id moves. Every field of every type is in
`bliss_components_json` (and `docs/site/index.html` ▸ Component reference).

Useful derivations, since kinds are gone: a **drawn thing** carries
`MeshRenderer` or `SpriteRenderer`; a **solid** carries `Collider`; a
**camera** carries `Camera`; an **interface node** carries `RectTransform`.
Everything else an object is, its game's components say.

## Serialization

| export | does |
| --- | --- |
| `bliss_bsb_buffer()` · `bliss_bsb_capacity()` | the shared `.bsb` staging buffer (2 MB unless `caps.scene_kb` says otherwise) |
| `bliss_bsb_write()` | serialize the scene to that buffer; returns byte length, 0 on overflow |
| `bliss_bsb_load(len)` | load `.bsb` v6 from the buffer; 1 on success |
| `bliss_snapshot_buffer()` · `bliss_snapshot_capacity()` | the snapshot buffer (4 MB unless `caps.save_kb` says otherwise) |
| `bliss_snapshot_write()` · `bliss_snapshot_restore(len)` | an exact snapshot of the running world, for debugging and tests: resumes at the same tick with the same state hash; the same build only (not a save) |
| `bliss_serialize()` · `bliss_serialized()` · `bliss_deserialize_now(p, len)` | the world's changes since its scenes were built, the members marked SERIALIZED by name (engine/scene/serialize.h); what a game's save system keeps |

`.bsb` is the portable scene (compacted data table, objects in depth-first
order, per-component field payloads, unknown component types skipped by
their length prefix). A snapshot is an exact copy of one process (pool slots
verbatim, both band watermarks and free chains, full component instance states
and lifecycle memos). A serialized world is the changes a session made, by name,
readable by later builds (shell/world_serial.inc). Format details: `docs/bliss-engine-architecture.md` §6.6.

## Commands (the lockstep shape)

Commands are quantized at submission and applied at the *next* tick
boundary — the only route into sim state.

| export | does |
| --- | --- |
| `bliss_cmd_game(op, e, a, b, c, d)` | the game command channel: an op code a game claimed (`game_register_cmd_range`), an entity and four ints, delivered to the game's hook at the next tick boundary |

## Networking

`bliss_net_start(players, local, delay)`, `bliss_net_stop()`,
`bliss_net_active()`, `bliss_net_in_buffer()`, `bliss_net_packet_in(len)`,
`bliss_net_out_count()`, `bliss_net_out_ptr(i)`, `bliss_net_out_len(i)`,
`bliss_net_out_clear()`, `bliss_net_desync_tick()` (the tripwire; `-1` = in
sync), `bliss_net_waiting_tick()`. JS only moves opaque bytes.

Drop-in sessions (`docs/networking.md` ▸ Drop-in sessions): `bliss_net_host(delay)`
opens a session over the running world; `bliss_net_admit(slot)` /
`bliss_net_drop(slot)` queue a member's JOIN / LEAVE; `bliss_net_package_write(slot,
resync)` / `bliss_net_package_ptr()` / `bliss_net_package_reserve(len)` /
`bliss_net_package_load(len)` write and load a join or resync package (snapshot
plus session, packed: `NETPKG_VERSION` 2, `engine/core/lz`);
`bliss_net_local_slot`, `bliss_net_is_host`, `bliss_net_member(slot)`,
`bliss_net_member_count`, `bliss_net_behind`, `bliss_net_desync_mask`,
`bliss_net_desync_clear(slot)`, `bliss_net_foreign_world`. `shell/bliss_net.js`
drives all of it in both shells.

## Input, camera, play mode, selection

`bliss_input_clear_bindings`, `bliss_input_bind(code_hash, action)`,
`bliss_input_key`, `bliss_input_button`, `bliss_input_move`,
`bliss_input_wheel`, `bliss_input_release_all`, `bliss_actions_json` (the
active bindable game-function table), `bliss_actions_begin(project)` /
`bliss_actions_add(name, desc, keys_csv, handler)` / `bliss_actions_commit()` /
`bliss_actions_reset()` (a project's own table, project.json "actions"),
`bliss_player_entity()` (the object the game names as its player, or -1).

Devices (docs/controls.md "Devices"): `bliss_input_pad_button(pad, index, value)`,
`bliss_input_pad_axes(pad, lx, ly, rx, ry)`, `bliss_input_pad_connected(pad, on, family)`
(the shell polls the Gamepad API each frame), `bliss_input_touch(id, phase, x, y)` (the zone that
took the contact, or -1: a free touch), `bliss_input_touch_pointer(phase, x, y)` (a free touch the
UI declined: the code `TouchPoint`), `bliss_input_device()` (0 keyboard/mouse, 1 touch, 2 pad),
`bliss_set_safe_area(l, t, r, b)`. The navigation layer's table: `bliss_nav_clear()`,
`bliss_nav_bind(code, verb)`, `bliss_nav_defaults()`. `bliss_actions_mirror_add` takes the
action's keyboard AND pad code.

Boot: `bliss_init_config(...)` (heaps), `bliss_set_cap(name, value)` /
`bliss_get_cap(name)` (project.json "caps": entities, ui_nodes, renders,
colliders, collider_pairs, physics_bodies, physics_colliders, physics_pairs,
scene_roots, scene_kb, save_kb, strings, strings_kb, strings_max,
strings_max_kb, `component:<Type>`), then `bliss_init()`. The project's
settings follow (`bliss_set_sim_hz`, `bliss_set_physics_model`,
`bliss_set_physics_awake_budget`, `bliss_set_camera_clip`,
`bliss_set_lighting_model`). See docs/project-json.md for which shell sets what.

`bliss_set_viewport(w,h,dpr)`, `bliss_camera_vp()`, `bliss_camera_eye()`,
`bliss_ui_state()` (the viewer's band select), `bliss_camera_orbit/pan/zoom/focus/reset`,
`bliss_cursor_plane(px,py,plane_y)`, `bliss_set_play_mode(on)`,
`bliss_play_mode()`, `bliss_set_authoring(on)`, `bliss_set_mouse_captured(on)`,
`bliss_frame_owned()` (1 when a game's frame hook owns the frame).

`bliss_selection_count/list/version`, `bliss_select_single/toggle/clear`.

Mouse-look (docs/controls.md ▸ Mouse-look): `bliss_input_axis(action)` (this
frame's signed amount), `bliss_actions_axis(name, per_count, per_second)` (a
project's axis scale, project.json "axis"),
`bliss_input_axis_player(action, sensitivity, invert)` /
`bliss_input_axis_sensitivity` / `bliss_input_axis_inverted` (the player's
setting), and the pointer-lock handshake `bliss_pointer_lock_wanted()` /
`bliss_pointer_lock_feed(locked)` / `bliss_pointer_locked()` — the game asks, the
shell asks the browser and reports back. Cameras: `bliss_camera_follow(e)` /
`bliss_camera_followed()` (look through an object), `bliss_set_camera_clip(near,
far)` / `bliss_camera_clip`.

Regions and rooms (docs/regions.md, docs/portals.md): `bliss_region_of`,
`bliss_region_awake`, `bliss_region_frozen`, `bliss_region_set_control`,
`bliss_region_fit` (the `region.fit` op), `bliss_portal_traverse`,
`bliss_audio_entity_region` / `bliss_audio_listener_region`.

## Rendering

`bliss_render_instances()` (per-instance records of `bliss_render_instance_floats()` floats,
16 since 2026-11-27: pos3 quat4 scale1 tint3 packed1, then the per-axis scale x y z (1 = none)
and a reserved 0. Read the stride from the engine, never hardcode it), `bliss_render_draw_list()`
(`[cmd_count, then per command: mesh-name **DataTable index**, first,
count]` — map the index through `bliss_table_str` to your GL mesh
registry), `bliss_render_instance_count()`, `bliss_render_sprites()` /
`bliss_render_sprite_count()` / `bliss_render_sprite_stride()` (world-anchored
2D sprites: x y z size tint_r tint_g tint_b sprite-name-index entity — ALWAYS
read the stride from the engine, never hardcode it),
`bliss_rendered_instances()`, `bliss_render_draw_materials()` (per draw command, the
material name's DataTable index, 0 = the mesh's own), the advanced lighting model's
`bliss_render_lights(time_ms)` / `bliss_render_light_count()` / `bliss_render_light_stride()`
/ `bliss_render_env()` / `bliss_set_lighting_model` / `bliss_set_shadow_budget`
(`shell/render_lights.inc` documents the record), `bliss_camera_basis()`,
`bliss_camera_fov_y()`, `bliss_camera_look_at(...)`, and
`bliss_entity_view()` — 10 floats per entity id (world pos 3, forward 3,
quaternion 4), zeroed for dead slots.

Animation and attaching (docs/animation.md): `bliss_render_anims()` /
`bliss_render_anim_count()` / `bliss_render_anim_stride()` (each drawn Animator's
clip, time and crossfade, for the shell to pose), the socket table the shell fills
once per skinned mesh (`bliss_render_mesh_sockets_clear(mesh)`,
`bliss_render_mesh_socket(...)`, `bliss_render_mesh_socket_count`), and
`bliss_render_attaches()` / `_count()` / `_stride()`. Streaming:
`bliss_render_boot_wants()` (what the awake rooms need first) and
`bliss_render_prefetch_region(region, on)`. Every stride is the engine's to grow;
read it, never hardcode it.

## Interface

The `bliss_ui_*` surface is a thin adapter over the UI components: **node
ids ARE entity ids**, and UI objects are ordinary scene objects allocated
from the entity pool's presentation band. `bliss_ui_add(parent, type)`,
`bliss_ui_remove`, `bliss_ui_clear`, `bliss_ui_count`, `bliss_ui_at(i)`
(solved order, parent before child), `bliss_ui_alive`, `bliss_ui_parent`,
`bliss_ui_type`, `bliss_ui_get/set(node, field, float)`,
`bliss_ui_set_text/text`, `bliss_ui_set_event/event`,
`bliss_ui_set_image/image` (a UiImage's texture name — the same library
SpriteRenderer draws from), `bliss_ui_rect`, `bliss_ui_find(event)`,
`bliss_ui_pointer_move/button/over`, `bliss_ui_wheel(x, y, dx, dy)` (returns
1 = a scroll viewport took it), `bliss_ui_content(node, axis)` (the MEASURED
content size of a viewport, reference px),
`bliss_ui_text_width(node)` (how wide a label's or a button's text is drawn,
reference px), `bliss_ui_poll_event`, `bliss_ui_draw_list`, `bliss_ui_draw_count`,
`bliss_ui_draw_stride` (floats per node — ASK, never assume: the list grows
columns, and it has: 23 → 24 → 30 → 33 → 41 → 47 → 52), `bliss_ui_schema_json`,
`bliss_ui_sync_strings` (intern live labels into their serialized string
fields before writing a scene).

TEXT ENTRY. `bliss_ui_focus` / `bliss_ui_set_focus(node)` — exactly one node
holds keyboard focus, a UiInput or a UiTextArea; a pointer press sets it and a
press anywhere else clears it. While a field holds it, `bliss_input_key` takes
no presses (a key is a character, never a binding) and the keys held when it
took focus are released at the next frame. **Ask focus() before deciding whether a key is
a game binding or a character.** `bliss_ui_key(code, shift, ctrl)` takes an
editing key (UiKey in engine/ui/ui.h — Backspace, Delete, arrows, Home, End,
Enter, Escape, select-all) and returns 1 when it was consumed;
`bliss_ui_insert_text(utf8)` is the ONE door for characters, so a typed
letter, a paste and an IME commit travel the same road. `bliss_ui_selection`
returns the selected substring for copy/cut (the clipboard itself stays the
shell's). `bliss_ui_set_caret(node, byte_index, extend)` /
`bliss_ui_caret(node)` — byte offsets, snapped to a code-point boundary; the
engine has no font, so a shell that wants click-to-caret measures its own
glyphs and calls this. `bliss_ui_placeholder(node)` is the hint drawn when the
value is empty. A UiInput's VALUE is its UiText live buffer, so it is read and
written with `bliss_ui_text` / `bliss_ui_set_text` like any other label.

THE TEXT AREA (`UiTextArea`, UI type 7; `ui.add {type: "text_area"}`;
`engine/ui/text_area.h`). Many lines of plain text: word wrap, a scrolling view
that follows the caret, Up/Down by visual line (UiKey `UIK_UP`, `UIK_DOWN`,
`UIK_PAGE_UP`, `UIK_PAGE_DOWN`), Home/End per line (with ctrl, the whole text),
Enter a new line, ctrl+Enter its `submit` event, Escape lets go. Its value is
`bliss_ui_text` / `bliss_ui_set_text` too, UNBOUNDED there (up to `max_len`
characters: default 4000, at most 16384), and `bliss_ui_selection` is
unbounded. Its style is its UiText's (size, colour, weight, font family);
`max_len` and `readonly` are `UIF_MAX_LEN` / `UIF_READONLY` on a text-area node;
`ta_wrap`, `ta_line_height` and `ta_scroll_y` are its own fields; its
placeholder and its `change`, `submit` and `commit` event names are string
fields (1, 2 and 8). A player's edit pushes `change` through
`bliss_ui_poll_event` at most once a frame; a script's `set_text` sends none;
losing focus, any way, pushes `commit` (after the last `change`). The engine lays the lines out with the shell's
measurer (as rich text does); a shell draws them from `bliss_ui_text_area(node)`
— floats: line count (-1 = not one), line height, inset, scroll, content height,
caret x, caret top, text size (the node's layout px), then each line's start
and end byte — and sends a press or a drag to
`bliss_ui_text_area_hit(node, x, y, extend)`. With a pad, `world_ui_nav_drive`
gives a focused field the D-pad as caret keys and turns Back into "leave the
field" (that Back is used up for the frame). Both shells draw it and show an
IME's pre-edit at the caret.

A DASHED BORDER. `UIF_BORDER_DASH` (UiImage `border_dash`) is the length of a dash
and of the gap after it, px, fitted so the outline closes evenly on any shape; 0 is
solid.

A PLAIN BUTTON. `UIF_BUTTON_PLAIN` (UiButton `plain`) turns off the shell's own
hover and press look, for a game that draws its own from `world_ui_hover()` and
`world_ui_pressed_since()`. The button clicks and takes navigation as before.

A SCROLL BAR'S COLOUR. A text area's bar takes its text's colour; a viewport's is
`UIF_BAR_R`, `_G`, `_B` (UiScroll `bar_r` ..), white by default. A text area's
selection is `UIF_SEL_R`, `_G`, `_B` (UiTextArea `sel_r` ..).

LETTER SPACING. `UIF_LETTER_SPACING` (UiText `letter_spacing`) spaces a label or
a button's label, in em of its size (0.08 for a title); `ls=0.08` does the same in
rich text, in a tag, a paragraph or a named style. Wrapping and
`bliss_ui_text_width` include it. The text fields do not use it.

RICH TEXT (`engine/ui/rich_text.h`). A `UiRichText` node's layout is read back
as fragments and styles: `bliss_ui_rich_frags` / `_frag_count` /
`_frag_stride`, `bliss_ui_rich_styles` / `_style_count` / `_style_stride`,
`bliss_ui_rich_family`, `bliss_ui_rich_rev(node)` (the node's layout revision:
redraw when it changes). Pages:
`bliss_ui_rich_page_count`, `bliss_ui_rich_page`, `bliss_ui_rich_set_page`,
`bliss_ui_rich_page_start`, `bliss_ui_rich_page_of_byte`. The engine has no
font: the shell installs its canvas measurer, and `bliss_ui_rich_invalidate`
re-lays out everything once fonts arrive.

Nothing here is hashed and nothing here rides the lockstep wire.

## Typical agent loop

1. `bliss_component_schema` → what can be attached, and with which fields
2. `bliss_scene_tree` → the current setup, with ids
3. `bliss_author` → an op batch (tune `component.set {type:"Collider",
   fields:{radius: 2}}`, move objects, `object.instantiate` a prefab,
   attach or detach components); the save writes `.bscene` + `.bsb`
4. `bliss_simulate` with a command script; compare `state_hash` /
   `entities_active` / the sample positions across variants
5. `bliss_build_game` when happy — or the family just opens the scene in
   the editor, since these are the editor's own files

<!-- ===== BEGIN: live editor control (channel owner: server/serve.py editor_* ) ===== -->
## Live editor control

An agent can drive a *running* editor page instead of a headless session, so
the human watching sees the work appear in their open scene. Same op
vocabulary (`tools/scene_ops.js`), different transport: the dev server holds
a one-batch queue, the editor long-polls it and executes with its own
`BlissOps.createSession(Module)`.

| endpoint | who calls it | behaviour |
| --- | --- | --- |
| `POST /api/editor/ops` | agent | `{ops:[...], timeout?}` → blocks up to 30 s → `{ok:true, results}` or HTTP 409 `{ok:false, error}` |
| `GET /api/editor/poll` | editor | long poll, holds ~20 s, returns `{id, ops}` or `{}` |
| `POST /api/editor/result` | editor | `{id, ok, results\|error}` — unblocks the agent |
| `GET /api/editor/status` | anyone | `{attached, pollers, last_poll_age, busy}` |

All four are admin-gated. With no editor polling in the last 15 s,
`/api/editor/ops` fails immediately with "no editor attached" so a caller can
fall back to the headless path (`tools/scene_api.js`). One batch is in flight
at a time; every wait has a deadline, and an abandoned batch is dropped rather
than left to wedge the channel. Other server routes can reuse the channel via
the in-process `editor_dispatch(ops) -> (ok, payload)`.

Safety: the editor **never** polls unless a human turns on
**Project ▸ Agent Control** (default OFF, admin + dev-server only). While it
is on, an `AGENT` badge sits in the menu bar (highlighted while a batch runs)
and every batch toasts + logs to the console. After each batch the editor
refreshes structure, tree, UI tree and inspector, so the change is visible
without a reload. Failed batches report the error back to the agent and the
poll loop keeps running; it also survives server restarts with backoff.
<!-- ===== END: live editor control ===== -->
