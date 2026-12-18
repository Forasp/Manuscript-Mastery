# Bliss Engine — Architecture & Optimization Plan

**A lightweight browser-based game engine, built for a family team on a local network. It holds what nearly any game needs and no game of its own.**

Version 0.1 — August 2026, with status notes to 2026-11-27
Decisions locked in this document: C++ core via Emscripten · deterministic lockstep simulation · WebGL2 with a thin RHI · 2 GB hard memory cap with managed heaps · binary scene format compiled from XML · vector GUI · event bus · WebRTC P2P now, Photon later · web-based editor · MCP + REST agent interface.

> **Status, 2026-11-27.** The contract below still holds. What was built on it since this plan
> was written, so you do not read a "later" here as "not done":
>
> - **Rendering** is WebGPU first (`shell/rhi_webgpu.js`, `shell/rhi_lighting.js`) with WebGL2 as
>   the fallback, behind the same draw-list contract (§5). Two **lighting models**, chosen per
>   project: simple (one sun) and advanced (point and spot lights, shadows, fog, `.bmat`
>   materials and atlases). Culling, levels of detail, a shadow cache, GPU skinning and texture
>   streaming are built. `docs/lighting.md`, `docs/animation.md`.
> - **Physics** has two models, chosen per project: simple (positional separation, §6's
>   `Collider`) and advanced (fixed-point rigid bodies and joints, `engine/sim/rigid.*`).
>   `docs/physics.md`.
> - **Regions**: a scene's rooms sleep when nobody is in them, and a dormant room costs nothing
>   per object (§6.1, §6.2). `docs/regions.md`, `docs/portals.md`, `docs/scale.md`.
> - **Multiplayer** has drop-in sessions: late join, leave and resync by snapshot plus command
>   replay (§9). The input delay is a fixed project setting, not adaptive.
> - **The component set** grew to 33 built-in types (§6.2), nine of them UI (§8).
> - **The agent interface** shipped, with a headless render endpoint (§11).

---

## 1. Design philosophy

Three rules govern every decision below:

1. **Budgets before features.** Every subsystem gets a memory, frame-time, and bandwidth budget *now*, before any code exists. A feature that can't state its budget doesn't get built.
2. **YAGNI, enforced.** The engine is intentionally smaller than Unity/Unreal. A subsystem earns its place only when a concrete game need demands it. The architecture leaves *sockets* for future features (RHI backend slot, transport slot, component registry) without building the features themselves.
3. **Determinism is a load-bearing wall.** Lockstep networking means the simulation must produce bit-identical results on every machine. This is not a networking feature — it constrains math, containers, iteration order, and RNG throughout the sim core, and it must be respected from the first line of code.

---

## 2. System overview

```
┌───────────────────────────── Browser tab (≤ 2 GB) ─────────────────────────────┐
│                                                                                │
│  JS/TS Shell (thin)                     C++ → WASM Core (the engine)           │
│  ┌──────────────────────┐               ┌──────────────────────────────────┐   │
│  │ bootstrap / loader   │               │ SIM (deterministic, fixed-point) │   │
│  │ input capture        │──commands──▶  │  objects · components · managers │   │
│  │ WebGPU / WebGL2      │               │  physics · regions · components  │   │
│  │ WebRTC / WebSocket   │◀─draw lists── │──────────────────────────────────│   │
│  │ audio (WebAudio)     │               │ PRESENTATION (non-deterministic) │   │
│  │ SVG/HTML GUI layer   │◀──events────  │  interpolation · fx · culling    │   │
│  │ file/asset fetch     │               │  render-list build               │   │
│  └──────────────────────┘               │──────────────────────────────────│   │
│         ▲                               │ CORE: heaps · event bus · scene  │   │
│         │ RHI calls (WebGPU, WebGL2)    │  graph · asset registry · RHI FE │   │
│         └───────────────────────────────┴──────────────────────────────────┘   │
└────────────────────────────────────────────────────────────────────────────────┘
        ▲                          ▲                              ▲
   WebRTC DataChannel         Local web server              Editor (browser app)
   (P2P lockstep)             (assets, signaling,           reuses engine WASM +
   later: Photon Realtime      MCP/REST agent API)          adds authoring UI
```

The **JS shell stays thin on purpose**: it owns things only the browser can own (DOM, GL context, sockets, input events, audio) and forwards everything else across the WASM boundary in batched, binary form. All game logic, memory management, and scene data live in C++.

**The sim/presentation split is the deepest line in the engine.** The simulation is fixed-timestep, fixed-point, and deterministic; the presentation layer (rendering, interpolation, particles, camera, UI) runs at display rate, uses floats freely, and is allowed to differ between machines. Nothing in presentation may ever write back into sim state.

---

## 3. Memory: the 2 GB hard cap and managed heaps

### 3.1 Why 2 GB is the right cap (not just an arbitrary one)

Emscripten compiles with `INITIAL_MEMORY` + `MAXIMUM_MEMORY`, and a `MAXIMUM_MEMORY` of exactly 2 GB keeps every pointer below 2³¹. That matters: under 2 GB, the toolchain can treat pointers as signed 32-bit ints without masking, which measurably speeds up generated code, and we never pay the cost of Memory64. The 2 GB cap is therefore an *optimization*, not only a safety rail. We set `ALLOW_MEMORY_GROWTH=1` with `MAXIMUM_MEMORY=2GB` so small scenes don't reserve the full amount, and growth halts exactly at the cap.

Note the WASM linear memory is not the whole story: GPU memory (textures, buffers) and browser-side objects (SVG DOM, audio buffers, JS heap) live *outside* the 2 GB. We budget those separately (§3.3) so total tab footprint stays sane on a family laptop.

### 3.2 Heap design — a few heaps, each with one job

`malloc` free-for-all is banned in engine code. All allocations go through one of five named heaps, each a fixed-size region carved out of linear memory at boot, each with an allocator matched to its lifetime pattern:

| Heap | Size | Allocator | Lifetime pattern | Contents |
|---|---|---|---|---|
| **Persistent** | 64 MB | linear bump, never freed | whole session | engine singletons, registries, string/hash tables, config |
| **Sim** | 512 MB | pool allocators (fixed-size blocks per component type) | game session | entities, components, order queues, spatial hash, pathfinding grids |
| **Asset** | 1024 MB | buddy/TLSF allocator with handle indirection | ref-counted, load/unload | mesh data, texture staging, scene binaries, audio (decoded on demand) |
| **Frame** | 128 MB | double-buffered bump; wholesale reset each frame | one frame | draw lists, event payloads, sort keys, scratch math |
| **Debug/Editor** | 256 MB (0 in release) | general TLSF | editor session | undo stack, editor metadata, profiling capture |

That's 1 984 MB reserved at maximum, inside the 2 GB cap with a small margin for the C runtime and stack.

These are the release budgets (`HeapConfig::release_default`). A page boots with much smaller
ones (`HeapConfig::dev_small`: 4 / 32 / 32 / 2 / 8 MB) unless the project sets its own
(`project.json` `"heaps"`, applied by `bliss_init_config` and validated against the cap). The
pool sizes inside the heaps are project settings too (`"caps"`: objects, UI nodes, drawn
instances, colliders, physics budgets, strings, per-component capacities) — `docs/project-json.md`.

Rules that make this fast and debuggable:

- **The Sim heap uses pools exclusively.** Each component type gets a pool of fixed-size slots stored as a dense array (structure-of-arrays where it pays). Allocation is O(1) free-list pop, iteration is cache-linear, and — critically for lockstep — **iteration order is deterministic** because storage order is deterministic. No pointer-chasing scene-graph traversal in the hot sim loop.
- **The Frame heap makes per-frame allocation free.** Anything that lives less than one frame comes from here; the reset is a single pointer assignment. This eliminates the largest class of fragmentation and leak bugs before they exist.
- **Assets are referenced by 32-bit handles, never raw pointers.** Handle = {16-bit index, 16-bit generation}. This allows defragmentation/eviction of the Asset heap, catches use-after-free (generation mismatch), and makes handles serializable straight into the binary scene format.
- **Every heap tracks high-water marks**, exported to a debug overlay. Exceeding a heap budget is a loud assert in dev builds — the budget is the contract.

### 3.3 Non-WASM budgets (the memory the cap doesn't see)

| Pool | Budget | Notes |
|---|---|---|
| GPU: textures | 512 MB | enforced by asset system's texture ledger; KTX2/Basis compressed |
| GPU: geometry + targets | 256 MB | instancing keeps this small |
| JS heap + DOM/SVG GUI | 128 MB | thin shell; GUI is retained SVG, not re-created per frame |
| Audio buffers | 64 MB | compressed at rest, decoded on demand |

---

## 4. WASM core (C++ / Emscripten)

- **Toolchain:** Emscripten, C++20, `-O3` + LTO release builds; `-g` + SAFE_HEAP + ASan dev builds. CMake with two presets so the whole family builds with one command.
- **Discipline over framework:** no exceptions (`-fno-exceptions`), no RTTI, no STL containers in the sim hot path (we provide `FixedVector`, `Pool`, `HashMap` over heap allocators). Error handling via result codes + the event bus. These constraints keep code size small, performance predictable, and — for pools — determinism guaranteed.
- **Boundary calls are batched and binary.** JS↔WASM calls have real overhead; the design permits a *fixed, small* number of crossings per frame (input command batch in; draw list, audio triggers, GUI event batch out) through preallocated SharedArrayBuffer-style ring buffers in linear memory. No chatty per-object calls, no string traffic at runtime.
- **Threading:** start single-threaded (determinism is easiest to prove there). The architecture reserves worker-thread slots for *presentation-side* jobs only (culling, particle update, asset decode) so sim determinism is never at risk. Requires COOP/COEP headers from our local server for SharedArrayBuffer — our server sets those from day one.

### 4.1 Deterministic simulation contract

The rules every sim system must obey — worth printing and taping to the monitor:

1. **Fixed timestep.** Sim ticks at a project-set rate (10 Hz by default; a character game wants 30); presentation interpolates between the last two sim states at display rate.
   **What is blended, and how** (2026-12-02):
   - **Meshes** blend by instance row (`g_world_prev` / `g_world_curr`, `interp_alpha`).
   - **Sprites, lights, emitters and decals** blend through the per-entity pose cache rolled at each tick.
   - **Anything else** `world_render_pos` / `world_render_quat` is asked about is now blended too: an entity that
     draws nothing, like a first-person body whose mesh is hidden, is tracked from the first time it is asked
     for (up to 64, dropped after 4 s unasked).
   - **What a frame hook moves** (what hangs at a first-person eye) is drawn where the hook put it, in the same frame.
     Until 2026-12-16 a mesh was not: it was drawn between its places at the last two ticks, ~95 mm behind at a walk
     and by an amount that changed with every frame's length. Place such a thing with `world_set_world_pose_frame`
     (a micrometre, not a millimetre: near the eye a millimetre is two or three pixels). `bliss_smoke --frame-moved`.
   - **Shared rules:** a pose changed since the tick draws raw; a teleport, or a move faster than anything
     travels (90 m/s for a tracked entity, 400 m/s for sprites, lights, emitters and decals, at any tick rate),
     starts its blend where it landed.

   The game's first-person camera stands on that body, so this took the view from 59% frozen frames at 60 Hz
   (78% at 165) to none (game `tests/probe_smooth.js`; `bliss_render_drawn_pose(e)` reads where an object was
   drawn). The blend shows the last tick one tick late: about 33 ms at 30 Hz, on top of the input delay.
2. **Fixed-point math** (`fp32.32` via int64 intermediates) for all sim-visible quantities: positions, velocities, hit points, timers. A small `fpmath` library (sqrt, sin/cos via LUT, vector ops) is one of the first modules we write. Floats are allowed *only* in presentation.
3. **Seeded PRNG per subsystem** (PCG32). One shared seed from the match setup; separate streams per system so adding a combat roll never perturbs pathfinding.
4. **Deterministic iteration and ordering.** Objects iterate in depth-first scene order; component instances iterate in attach order; component types tick in registration order; all multi-peer inputs are merged in player-index order before execution. Container behavior is our own, not implementation-defined.
5. **State hashing.** Every tick the sim folds its state into an FNV hash — the transforms and effective-active flags of every mover and camera, plus the full state bytes of every `sim_hashed` component instance, plus the tick number — and peers exchange the result. Divergence is detected within seconds, with a tick number to bisect against. This shipped in the *first* networked build, not later — desync debugging without it is misery.

   Three opt-ins on a type keep the hash both stable and cheap (`engine/scene/components.h`): `hash_only_if_present` (a type added after games shipped moves no old scene's hash), `hashed_bytes` (only the leading bytes are hashed — a camera's lens is presentation authored beside its simulation fields), and `hash_words` (fold eight bytes at a time, for types no pinned hash covers). A dormant region's contents are folded once, as a digest kept in the hashed `Region`, instead of byte by byte every tick.

The payoff: netplay traffic is just command streams (tens of bytes/tick), a thousand moving objects cost no extra bandwidth, and replays/saves are free — a save file is the initial state + the command log.

---

## 5. Rendering: WebGPU and WebGL2 behind a thin RHI

- **RHI surface (small on purpose):** `create/destroy Buffer|Texture|Shader|Pipeline`, `updateBuffer`, `submit(drawList)`, `present`. The plan started with one backend (WebGL2) and a door for WebGPU; that door has been used (see the end of this section).
- **Draw-list architecture.** The C++ presentation layer emits a sorted, binary draw list into the Frame heap each frame (64-bit sort keys: pass → material → depth). The JS/WebGL2 backend walks it linearly, applying state changes only on key transitions. This minimizes both GL state churn and boundary chatter, and it's exactly the structure a future WebGPU backend wants.
- **Wins baked in:**
  - **Instancing everything.** Per-object data (transform, tint) goes in per-instance vertex buffers. One draw call per mesh per pass, not per object; world sprites are one instanced draw.
  - A **simple frustum + screen-size cull** suffices; skip heavyweight visibility systems until a game needs them (YAGNI).
  - Visibility of a mesh is a flag the game sets, so a game may swap a mesh for a sprite at distance (its LOD policy, not the engine's).
  - HDR-lite: bloom, tonemapping, and a sky panorama at infinity. Budget: **≤ 300 draw calls, ≤ 2 ms JS-side submit time** per frame at 1080p.
- **Textures:** KTX2/BasisU universal compression at rest, transcoded to the device's format, is still the plan; today meshes carry JPEG basecolor and materials PNG/JPEG maps. Mip-streaming is deferred; **room-level texture streaming is built** (below).

**What was built on this (2026-11).** The WebGPU backend exists and is the one the shells prefer (`shell/rhi_webgpu.js`); WebGL2 is the fallback and draws only the simple lighting model. Both walk the same draw lists.

- **Two lighting models, chosen per project** (`project.json` `"lighting_model"`, `docs/lighting.md`). *Simple* is one sun (`Light`) with Lambert and rim, as every scene always drew. *Advanced* (`shell/rhi_lighting.js`) adds `PointLight` / `SpotLight` with clustered shading, shadows (sun cascades, cube maps, a shadow cache and a per-frame budget), flicker, a spot's in-air `beam`, a hemisphere ambient, fog, exposure, light shafts, and the `.bmat` material asset (base, normal, ORM and emissive maps; layer variants and **atlases**, up to 1024 variants in one material and one draw). Every field only the advanced model reads was appended, so an older scene reads back the default and the simple model never looks at it. `docs/lighting.md`.
- **Inside a big room:** frustum and screen-size culling, mesh levels of detail and a shadow cache (`docs/lighting.md` ▸ Big rooms). Only awake regions are drawn at all.
- **Skinning:** a skinned `.bmesh` is posed on the GPU from a joint palette; the `Animator` clock and `Attach` placement are presentation (`docs/animation.md`).
- **Bounded loading:** material images go through one fetch queue (`lighting.texture_fetches`, 6 in flight), the drawn room and the rooms one portal away first, far rooms released after `texture_release_s`; a player shell's boot meshes and materials go through a sibling queue (8 in flight, awake rooms first). A burst of hundreds of requests is what browsers refuse.
- **Atmosphere:** time-of-day and season keys drive the sun, sky, ambient and fog; particle emitters; projected decals (`docs/atmosphere.md`).

---

## 6. The scene: objects and components

This is the standard model, and the engine commits to it without hedging.

### 6.1 Objects

`engine/scene/entity.h` holds one pool of plain objects:

- **A scene IS its root.** The root is implicit — never listed, never selected, never serialized, never edited. Top-level objects are its children, and `bliss_object_parent` returns `-1` for them.
- **Every object is the same thing:** a parent, an ordered child list, a `Transform` (local + composed world), an active flag, and a name (an index into the scene's data table). **There are no object "kinds."** A camera is an object with a `Camera` component; a prop is an object with `MeshRenderer` + `Collider` (engine) and whatever its game attaches; a group is an empty object with others beneath it. Behavior comes *entirely* from what is attached.
- **Hierarchy is free-form.** Any object may parent any other; reparenting is allowed and cycle-checked; objects are created and destroyed at runtime from a LIFO free list with generation-stamped slots, so stale references are detectable.
- **Active is hierarchical.** An object is effectively active only if it and every ancestor are active. `update_world()` composes world transforms *and* effective-active in one deterministic depth-first pass, children in insertion order.
- **Transform composition is uniform-scale only** — `world = parent_world ∘ local`, rotate/scale/translate, no shear, by design.

Determinism: creation and destruction happen only in tick or load order, the free list is LIFO, and depth-first traversal order is a pure function of the scene — so iteration is bit-identical across peers. Depth-first order (excluding the root) is *the* serialization and iteration order.

**The transform write barrier (2026-11-26).** Every write that can change a world transform — `local()`, `set_active`, create, reparent, destroy, a restore — goes through the pool and marks the object. A **sealed** subtree (a dormant room) is skipped by `update_world()` unless its root changed, its parent's world changed, or something under it was written since the last compose. The result is the full pass's, bit for bit (`worlds_match_full()` is the check); sealing is a hint, never a promise. Each slot also keeps the compose that last changed its world (`world_stamp`), so a reader that keeps a copy (the render floats) refreshes only what moved. A sleeping room therefore costs nothing per object per tick. `docs/scale.md`.

### 6.2 Components

`engine/scene/components.h` is the component machinery — and *only* the machinery. The engine registers its built-ins; everything the game means registers from game code through the same registry. Registration order is part of the serialized contract (a snapshot restores instances type by type in this order), so new types are always **appended**:

1. `shell/main.cpp` ▸ `register_engine_components()`: `MeshRenderer`, `SpriteRenderer`, `AudioSource`, `AudioListener`, `Camera`, `Collider`; the advanced physics model's `RigidBody`, `Joint`, `ConvexHull`; `Region`, `RegionOccupant`; then `Portal`, `AudioReverb`, `Follower` (`shell/portals.inc`), `Animator` (`shell/render_anim.inc`) and `Attach` (`shell/render_attach.inc`).
2. `engine/ui/ui.cpp`: the nine UI types of §8.
3. `mark_engine_types()`.
4. `game/game_env.cpp`, the presentation types every game gets: `Environment`, `Light`, `PointLight`, `SpotLight`, `Atmosphere`, `AtmosphereKey`, `ParticleEmitter`, `Decal`.
5. The game's own scripts, in their registration order.

The boundary between engine and game is **registration order**, not an annotation: `ComponentSystem::mark_engine_types()` is called after the engine's own types, and anything registered later is the game's. That single fact drives three behaviours — the schema reports `"engine": 0|1`, the editor's "Add Engine Component" list filters on it, and game components stop ticking while an editor is authoring. Registering in the wrong place is therefore not a style mistake: your component will run in the editor and be offered as an engine primitive.

A movement component was a built-in until the 2026-08-16 audit; movement is game code — a steering model encodes a specific *feel* (arrival taper, stop distance, face-velocity), which is a decision about one game. See `docs/decisions.md` ▸ THE ENGINE/GAME LINE.

A component type is a `ComponentTypeDef`: a name, a `FieldDef` table, a state size, an instance capacity (a project may override it, `caps.components`), flags (`sim_hashed` and its three opt-ins of §4.1, `unique_per_scene`, `start_needs_game`), an optional `can_attach` predicate, the lifecycle callbacks, and an optional save description (`serial`, engine/scene/serialize.h).

**Instance state layout — the reflection convention:**

```
state = [ field_count × i32 ]  followed by  [ private runtime POD ]
```

The leading `i32` prefix *is* the serialized and inspected property block. Generic code — inspector, XML writer, `.bsb` writer, agent API — reads and writes it directly, clamped by each `FieldDef`'s range. Everything after the prefix belongs to the component's runtime and travels only through the save-game path. Field values are always `i32`, in one of three kinds: milli-quantized numbers (the sim's currency, 1000 = 1.0), `FIELD_STRING` data-table indices (§6.3), or `FIELD_ENTITY` entity ids.

**Lifecycle**, called by the engine in a deterministic order (type registration order, then instance attach order within a type):

| hook | when |
|---|---|
| `on_attach` | immediately on attach; state zeroed, `FieldDef` defaults applied |
| `on_start` | before the instance's first sim tick |
| `on_enable` / `on_disable` | effective-active transitions (hierarchical) |
| `on_tick` | every sim tick (the project's `sim_hz`, 10 by default) while effectively active |
| `on_frame` | every displayed frame, after the frame's ticks: presentation only, never writes hashed state |
| `on_destroy` | detach, or destruction of the object |
| `on_field_changed` | a generic property write from the inspector or a loader |

Instances live in dense per-type pools iterated in attach order. `sim_hashed` types fold their state into the tick hash (§4.1) and snapshot byte-exactly; unhashed types (renderers, lights, sky, animation, all UI) are presentation and can differ per machine.

**Dormant objects are passed over.** An object inside a dormant `Region` gets no start, no enable or disable, no `on_tick` and no `on_frame` (`set_frozen_test`). Each type keeps an **awake-instance list** — its instances the frozen test lets through, in attach order — rebuilt only when the frozen set or the pool's layout changes, so a pass over a scene with thousands of sleeping instances visits only the awake ones, with the same callbacks and the same hash as the per-instance test.

### 6.3 The DataTable

Component fields stay fixed-size `i32`; anything variable-length lives in a **per-scene DataTable** (`engine/core/datatable.h`) and is referenced by index. Adding deduplicates: identical bytes return the existing index, which keeps repeated strings (mesh names, labels) cheap and serialization deterministic. Index 0 is always the empty string. The serialized layout is fixed:

```
byte  0        format version (1)
bytes 1..3     entry count (little-endian, 24-bit)
bytes 4..7     byte offset of the pointer-lookup table
bytes 8..11    byte offset of the data region
bytes 12..19   reserved (zero)
lookup table   entry_count × 8 bytes: 4-byte data offset + 4-byte length
data region    the raw bytes
```

Strings are stored including their NUL, so reading one back is free. The table lives in a caller-provided region out of the managed heaps — no `malloc`, per §3.2.

**The table grows (2026-11-26).** The scene's table is growable: full, it takes more room instead of refusing, up to a hard limit (`caps.strings` / `strings_kb` at boot, `strings_max` / `strings_max_kb` as the ceiling). It never *moves* a payload — callers keep pointers into the data — so the data lives in chunks that are never moved or freed; only the table's own arrays are reallocated. The dedup is a hashed index, so loading a scene with thousands of strings is not quadratic. Indices, dedup and the serialized bytes are exactly what one table booted that big would give, and capacity is never serialized or hashed.

### 6.4 Batch systems are managers, not engine code

A batch system (combat resolution, an economy) is a **manager**: a script component on an ordinary scene object, `unique_per_scene`, reachable as a singleton. Objects register with the manager from their own component's `on_attach` and deregister on destroy; the manager's `on_tick` iterates only its registered pool. Registration appends and deregistration swap-removes — the same discipline as the component system's instance lists — so pool order is identical across peers and across exact-snapshot restores.

The consequence is the point: **no manager object in the scene, and that system simply doesn't run.** A menu scene has no combat because nothing runs combat, not because some code checks a mode flag.

### 6.5 Prefabs, instantiate and destroy

`bliss_instantiate(src, parent)` deep-copies a subtree: structure, local transforms, names, active flags, and every attached component's *field prefix* (its serialized data). Runtime state starts fresh through the normal attach/start lifecycle — which is exactly what instantiating a prefab means. It is cycle-guarded and deterministic (creation order = source child order). `world_instantiate` / `world_destroy_object` are the game-facing pair.

A **prefab** is therefore not a separate asset type: it's an object in the scene (usually under an inactive container) that something holds a `FIELD_ENTITY` reference to. Destruction removes the subtree, its components, and every pool registration those components held.

### 6.6 Formats

The two-format policy holds: human-readable formats for authoring, binary for the runtime. Plus one snapshot format, because a save game is a different problem from a scene.

- **`.bscene` — editor scene XML, format 3.** Human-readable, diff-able in git, hand-editable, trivially produced by agents. A generic nested object tree; format 2 (an old topology-aware dialect) is refused by the compiler.

  ```xml
  <?xml version="1.0" encoding="UTF-8"?>
  <scene format="3" name="Courtyard" speed_milli="1000">
    <o name="Props" pos="60000 0 60000" rot="0 0 0 1000" scale="1000">
      <o name="Crate" pos="0 0 0" rot="0 0 0 1000" scale="1000">
        <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000"/>
        <c n="Collider" radius="1500" allow_overlap="0"/>
      </o>
    </o>
  </scene>
  ```

  `<o>` nests arbitrarily. Attribute values are milli integers except `name` (a string), `active` (`0`/`1`, default 1), `FIELD_STRING` component fields (which serialize as the string itself, not the table index), and `FIELD_ENTITY` fields (which serialize as a **serial**: the 1-based index of the target `<o>` in document order, `-1` = none). Loading is two passes — build every object, then attach and fill components — so forward entity references resolve. Unknown component names and unknown fields are skipped, so an old scene opens in a new engine.

- **`.bcol` — Collection.** The same format-3 dialect wrapped in `<collection>`: a reusable sub-scene (any object with its children and components, optionally a camera) saved out of the editor and merged back into any scene.

- **`.bsb` v6 — portable runtime scene.** Written and read by `shell/main.cpp`, produced by the scene compiler (the same engine running headless under node) and loaded in one validated pass. Magic `BSCN`, version 6, then: scene name, sim speed, the **compacted** data table (only entries the scene still references, in first-use order — which makes write→load→write byte-stable), the object count, and the objects in depth-first order. Each object writes parent serial, own active flag, a presentation-band flag (§8), name index, local transform, and its attached components — each as a type-name table index, a byte length, the field count, and the field values. String fields remap through the compacted table; entity fields write serials. A reader that doesn't know a component type skips it by its length prefix. Entity fields are resolved in a second pass, so forward references survive any serialization order.

- **Snapshot — exact machine copy, for debugging and tests (not a save game; the same build only).** Magic `SNAP`: the build's type table, name, speed, current tick, the data table verbatim, both band watermarks, then every pool slot in depth-first order with its *exact* index, generation, parent, active flag, name and transform; then both free chains head-first; then every component type's instances in attach order with full state bytes and their lifecycle memos (`started`, `was_active`) so a resumed run fires no spurious callbacks; then the state hash. Resuming reproduces the uninterrupted hash sequence bit-for-bit — including through live spawn and destroy churn. Version 2 (2026-11-26) packs the component states (long zero runs dominate a scene of sleeping bodies).
- **Join package — a snapshot on the wire.** Magic `BLJP`, `NETPKG_VERSION` 2: the lockstep session's state (roster, the command blobs after tick N) and the snapshot at tick N, packed with `engine/core/lz` — an LZ4-shaped, lossless byte packer of our own, checked against both buffers on the way in. It is transport, never state: nothing hashed ever sees the packed bytes. Same build only, like every snapshot. `docs/networking.md` ▸ Drop-in sessions.
- **Serialized world — what a game keeps.** Magic `BSER`: the scenes it was made in, its strings, then the session's CHANGES to the world those scenes built — scene objects removed (by stable id: the path of names), copies made (what each copies), objects placed differently, and per component type the members marked SERIALIZED (engine/scene/serialize.h) for every instance that differs from what its scene built. Loaded over a freshly built world, by name, so later builds read it.

- **`.bmesh`, `.be`** — runtime mesh (compiled from glTF/GLB by `tools/mesh_compiler.py`: normalized, nose→−Z, u16 indices, JPEG basecolor; optionally a skeleton, clips and `SOCKET_*` nodes for skinning, and a `<mesh>.colliders.json` of collision proxies) and control scheme (JSON v3).
- **`.bmat`** — a material for the advanced lighting model (JSON: colours, maps, variant layers, `atlas` / `atlas_pad`). `docs/lighting.md` ▸ The material asset.

Asset principles unchanged: 32-bit handles rather than raw pointers, little-endian versioned headers, and mesh vertex data quantized where it is safe to do so. A content-addressed import cache (hash of source + import settings, so recompiles touch only what changed) remains *planned*.

---

## 7. Event bus (subscriber/listener)

One engine-wide pub/sub system, used for *decoupling*, never for *hot-path data flow*:

- **Typed channels, queued delivery.** Publishers write POD event structs into a per-channel ring buffer in the Frame heap; subscribers drain at defined points in the frame. **No immediate (synchronous) dispatch** — deferred delivery keeps sim ordering deterministic and prevents callback-reentrancy bugs, at the cost of ≤1 frame latency, which is fine for everything the bus is for.
- **Two buses, one implementation:** the **sim bus** (events that affect game state — must be deterministic, part of state hashing) and the **app bus** (UI, audio triggers, editor notifications — free to be sloppy). Keeping them separate is what lets the GUI subscribe to "object destroyed" without the GUI existing in the deterministic world.
- Subscription is by channel ID + ordered subscriber list (order = registration order, which is itself deterministic at boot).
- This is also the **game-dev ergonomics layer** you wanted: gameplay scripts mostly *subscribe* (`onDamaged`, `onOrderComplete`, `onEnterSensorRange`) and *publish*, rather than holding references to other systems.

## 8. User interface: BlissUI — the interface IS scene objects

There is **one scene graph**. Interface is not a parallel tree, a widget pool, or a second serialization path — it is ordinary objects carrying UI components (`engine/ui/ui.h`), created, parented, named, activated, inspected and serialized exactly like everything else.

- A **canvas** is an object carrying the `Canvas` component: everything under it renders in fixed screen space over the 3D viewport instead of in world space. `scale_mode` 1 scales every pixel unit by `viewport_height / ref_h` ("scale with screen size", default against 1600×900); 2 fits the reference size inside the viewport; 0 keeps constant pixels.
- Every UI object carries a **`RectTransform`**: anchors (min/max as milli fractions of the parent rect), pixel offsets from the anchored edges, and a pivot. Anchors together = a fixed-size element pinned to a point; anchors apart = an element that stretches with its parent. Y grows *down*.
- Widgets are components too: **`UiImage`** (colored, rounded, bordered rect, optionally textured), **`UiText`** (label), **`UiButton`** (hover/pressed states plus a named click *event* the game consumes), **`UiInput`** (a text field: focus, caret, selection, IME), **`UiTextArea`** (a multi-line one: word wrap, scrolling, Up/Down by line, a change event a frame), **`UiScroll`** (a viewport that scrolls its children), **`UiRichText`** (long text with inline markup, paragraph styles and drop caps, laid out across pages) and **`UiTextStyle`** (a named style a scene carries). A "button" is an object carrying `RectTransform` + `UiImage` + `UiText` + `UiButton` — **composition, not a widget class hierarchy.**
- Menus work on a pad or the arrow keys: `engine/ui/ui_nav.h` moves focus by spatial-navigation distance, through its own verb table (`docs/controls.md` ▸ The navigation layer).
- Layout, hit-testing, states and the packed draw list are all solved by walking the scene graph. Pointer input is offered to the UI *first*; world gestures only see what the UI declines.

Two rules keep this honest:

1. **UI is presentation.** No UI component is `sim_hashed`, so the interface can never enter the state hash or the lockstep wire. A unit test asserts it: the hash is stable across UI edits.
2. **UI allocates from the presentation band.** UI objects are per-user — one peer opening a HUD panel must not shift the entity ids a later sim spawn takes on another peer. So the entity pool reserves a band at its *top* (`[ui_base, cap)`), with its own watermark and free list, and UI objects allocate only from there. Sim ids stay a pure function of the simulation; UI churn is invisible to them. `.bsb` flags each object's band; a snapshot carries both watermarks and both free chains, and a serialized world never carries the presentation band.

Live labels live in the UI components' runtime buffers, so per-frame text churn never grows the scene's string table; they are interned into the authored string fields just before serialization, and writing an authored string field publishes it back to the buffer through `on_field_changed` — so every loader syncs with no "remember to call sync" footgun.

Around that: **in-world overlays** (selection brackets, health arcs, waypoint lines, tactical icons) render in-engine as an instanced quad pass, because they sit in 3D space and scale with zoom. The DOM is still used where the browser is genuinely the better renderer — the game shell keeps its in-match HUD panels as retained DOM updated a few times a second, and the editor's chrome is ordinary HTML. Menus, map select and in-scene interface are BlissUI, authored as scenes.

GUI → engine communication is *commands on the input queue*; engine → GUI is *app-bus events* and polled state. The GUI never writes sim memory, which keeps it out of the determinism blast radius.

---

## 9. Network layer

**Architecture: a transport interface, two implementations, one sim-facing API.**

```
Sim  ◀── commands per tick ──  Lockstep session layer  ◀──▶  ITransport
                                (tick sync, input delay,       ├─ LoopbackTransport (single-player/testing)
                                 hash exchange, resync)        ├─ WebRTCTransport   (P2P, now)
                                                               └─ PhotonTransport   (later)
```

- **The lockstep session layer is transport-agnostic** and holds all the session logic: command batching per tick, input delay, stall handling ("waiting for player…"), state-hash comparison, and late-join/resync by state snapshot + command replay.
  *As built (`engine/net/lockstep.*`, `docs/networking.md`):* the input delay is a fixed project setting (`net_input_delay_ticks`, default 2), not adaptive. **Drop-in sessions** are built: the host's running game is the session; up to three joiners arrive by a join package (§6.6) and replay silently up to the live tick, leave (the host speaks for a departed peer until its leave executes), and are resynced by a fresh package when a hash disagrees. Membership is an engine command executed at a tick every peer agrees on, and games hear it through `game_register_peer_hook` and `CH_NET_PEER`.
- **Phase 1 — WebRTC DataChannel P2P.** Browsers can't open raw sockets; WebRTC DataChannel is *the* browser P2P primitive. We run DataChannels in **reliable-ordered mode** (lockstep needs every command; the command stream is tiny, so TCP-like behavior is fine). Signaling is a ~100-line WebSocket endpoint on our local server. On a LAN, ICE finds direct host candidates immediately — no STUN/TURN needed for the family use case; a public STUN server is a config flag for the future.
- **Phase 2 — Photon.** Photon ships a JavaScript Realtime SDK (WebSocket-based) — `PhotonTransport` maps our session layer onto Photon rooms/events. Because the sim only ever sees `ITransport`, this is an additive backend, not a rewrite. One honest note: Photon's browser transport is client↔relay over WebSocket rather than true P2P, which typically means somewhat higher RTT than LAN WebRTC — our adaptive input delay absorbs this.
- **Wire format:** same binary serialization library as the scene format; a full command packet for a 4-player LAN game should sit well under 1 KB/tick at 10 Hz — bandwidth will never be our problem.

---

## 10. Game Editor

**A browser app served by the local server, embedding the same engine WASM** — the viewport *is* the engine in editor mode, so what you see is what ships. No second renderer to keep in sync.

Capabilities (initial, deliberately minimal):

- **Scenes:** load/save `.bscene` XML via the server; one-click "compile & play" runs the scene compiler and launches the runtime in a new tab.
- **Editing:** hierarchy panel walking the real object tree (top-level objects as roots — there is no visible root node, §6.1; interface objects appear in it like anything else), gizmo-based transform editing in viewport, property inspector generated from the **component registry** — each component declares its editable fields once as a `FieldDef` table, and the inspector, the XML writer, the binary compiler, *and* the agent API (§11) all read that single source of truth through `bliss_components_json`. Structural adds (empty object, mesh object, camera, light, empty scene) create objects and attach components directly; there is no construction-order contract to honor. The XML writer reads live C++ state rather than a JS mirror, so a scene saved right after an edit can never be stale.
- **Assets:** import pipeline for glTF (meshes/materials — the sane interchange choice; the compiler converts to our binaries), PNG→KTX2 textures, and audio. Imported assets land in a content-addressed library panel; drag into viewport to place.
- **Components/scripts:** attach/detach any registered component on any object through a universal Add Component control; a script dropped in the assets panel attaches and enables its component on the target.
- **Undo/redo** as an editor-side command stack (operates on the XML document model, not on live sim state — the sim remains disposable and restartable at all times).
- Explicitly deferred until needed: animation tools, material graph editors, navmesh baking, cinematic tools.

### Scripting note

Gameplay scripting is **C++ components** (the family builds the engine anyway, and hot-reload of WASM is fast with `emcc` incremental links). A script is a `.cpp` file in `game/scripts/` that self-registers a component type at static-init time; nothing in the engine or the editor knows the file exists. See `docs/scripting-plan.md`. A slot is reserved for a small embedded scripting VM later (Lua compiled to WASM, or QuickJS) — but only when a concrete need (modding, faster iteration for the kids) demands it. Determinism warning is pre-written into that slot: any script that touches sim state must obey §4.1.

---

## 11. AI-agent interface (MCP + REST)

The local server exposes the engine and editor to AI agents as first-class users:

- **REST API** (the substrate): CRUD on scenes/collections/assets/scripts, `POST /api/compile`, `POST /api/build`, `POST /api/rebuild`, and a headless-run endpoint (`POST /api/simulate` → run N ticks, return state hash + summary + entity samples) so agents can *test* what they build. Built since: `POST /api/author` (apply an op batch from `tools/scene_ops.js`, the editor's own protocol), `POST /api/render` (one frame as a PNG), `POST /api/capture` (a per-frame profile) and `GET /api/schema`. The schema still comes out of the engine itself as `bliss_components_json`, the same JSON the inspector generates from. Every route that reads or writes a project needs an account: a session cookie or an API token (`docs/auth-model.md`).
- **MCP server** (the agent-friendly face): wraps the same operations as tools — `bliss_component_schema`, `bliss_author` (an op batch, the same protocol the editor uses), `bliss_scene_tree`, `bliss_list_projects`, `bliss_list_scenes`, `bliss_read_scene`, `bliss_compile_scene`, `bliss_simulate`, `bliss_frame_capture`, `bliss_build_game`, `bliss_render` (one frame as a PNG, through a real headless browser), `bliss_rebuild`, `bliss_run_tests`. This lets Claude or other agents sit in the same seat as a human editor user. There is deliberately no raw-XML write tool: scenes change through ops. See `docs/agent-api.md` for the shipped surface.
- **Safety rails:** the agent API only ever touches *editor-format* files and goes through the same validation + compile pipeline as the editor UI — agents can produce invalid XML and get schema errors back, but they can never corrupt runtime binaries or a live game session. Git is the undo button: the server auto-commits agent edits to a branch.
- Because the editor UI itself talks to the server through the *same REST API*, the agent interface is not a bolt-on — it's the editor's own API with an MCP skin. One API to maintain, two kinds of users.

---

## 12. Performance budgets (the contract, on one page)

Frame budget at 60 fps display / 10 Hz sim, targeting a mid-range family laptop:

| System | Budget/frame | Notes |
|---|---|---|
| Sim tick (amortized) | 3.0 ms | full tick ≤ 18 ms at 10 Hz, ~1000 active movers |
| Presentation update | 2.0 ms | interpolation, fx, culling |
| Draw-list build | 1.0 ms | into Frame heap |
| JS: GL submit | 2.0 ms | ≤ 300 draw calls |
| JS: input/net/GUI | 1.0 ms | batched |
| Headroom | ~7.5 ms | thermal + browser overhead reality tax |

Scale targets: **1,000 moving objects** simulated and rendered (instanced) as the design point; 4 players; scene binary ≤ 64 MB; cold load to main menu ≤ 5 s on LAN; runtime allocations in steady-state gameplay: **zero** outside Frame heap.

**Measured since (2026-11, `docs/scale.md`).** One scene of 32 rooms × 625 small dynamic bodies (20,000 rigid bodies, advanced model, 30 Hz), one room awake: about 2 ms of sim a tick in Edge, with 31 rooms dormant at no cost per object. One room of 1000 bodies at rest: under 1 ms a tick. A late joiner's package for the 20,000-body scene is about 2.2 MB. What bounds the worst case is a budget, not luck: `caps.physics_bodies` / `physics_colliders` / `physics_pairs` size the solver for what is awake at once, and `physics_awake_budget` (120) caps how many bodies settle in one tick.

Instrumentation ships in Phase 0, not later: per-system frame timers, heap high-water marks, draw-call/instance counts, tick-hash status — all in a debug overlay toggled with a hotkey. What isn't measured will silently rot.

---

## 13. Phased roadmap

Each phase ends with something *runnable* the whole family can see. Optimization constraints (heaps, determinism, budgets) are baked in from Phase 0 — retrofitting them is the one mistake this plan exists to prevent.

**Phase 0 — Foundations.**
Repo, CMake + Emscripten toolchain, dev server (static files + COOP/COEP), CI build. Heap system with the five heaps + high-water tracking; `fpmath` fixed-point library with unit tests (including cross-platform bit-exactness tests); event bus; debug overlay skeleton. *Exit: a WASM page that boots, allocates from all heaps, and shows the overlay.*

**Phase 1 — Instanced rendering.**
RHI + WebGL2 backend; draw-list pipeline; glTF→binary mesh compiler; instanced rendering; an orbit camera; sky + bloom. *Exit: 1,000 instanced meshes at 60 fps with draw-call counter proving ≤ 300 calls.*

**Phase 2 — Deterministic sim.**
Entity/component pools in Sim heap; fixed-rate tick + interpolation; fixed-point transforms; a command queue; selection & picking; state hashing. *Exit: same commands replayed twice → identical hashes.*

**Phase 3 — Scene pipeline & editor v1.**
XML schema + scene compiler; the component registry; editor app: load/edit/save scenes, hierarchy, inspector, gizmos, asset import, compile-and-play. *Exit: build a scene in the editor, press play.*

**Phase 4 — Multiplayer.**
Lockstep session layer over LoopbackTransport, then WebRTCTransport + LAN signaling; input delay, stall handling, desync detection; replays (free by-product). *Exit: two laptops on the LAN, one session, zero desyncs across 20 minutes.*

**Phase 5 — Game-facing systems.**
What games build on: the component lifecycle and managers, prefabs, the UI system, audio, collision, save files and settings services. *Exit: a game built on them without engine changes.*

**Phase 6 — Agent interface & polish.**
REST API + MCP server over the editor pipeline; headless simulate + screenshot endpoints; git-backed agent edits. Photon transport when/if a game goes beyond the LAN. *Exit: an AI agent builds a scene end-to-end and a family member plays it.*

---

## 14. Risk register (the honest list)

| Risk | Severity | Mitigation baked into the plan |
|---|---|---|
| **Sim desyncs** (lockstep's classic failure) | High | fixed-point everywhere in sim, per-system PRNG, deterministic pools, hash-exchange from first networked build, replay bisection |
| Cross-browser WASM perf variance | Med | budgets measured in the *slowest* family browser; overlay makes regressions visible immediately |
| Scope creep toward Unity | Med | this document *is* the mitigation — features need a budget line and a phase to exist |
| Editor becomes a second engine | Med | editor embeds the engine WASM; the component registry single-sources inspector/schema/compiler/API |
| 2 GB ceiling hit by assets | Low-Med | Asset heap eviction via handles; KTX2 compression; content-addressed cache keeps only what scenes reference |
| Photon browser transport ≠ P2P (relay RTT) | Low | adaptive input delay absorbs it; LAN play never depends on Photon |

---

*End of document.*
