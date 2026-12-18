# Lighting models and the material asset

(Days and seasons, light shafts, spot-light beams, particles and decals build on this:
`docs/atmosphere.md`.)

This page is the reference: what a project sets, what each component carries, what a
`.bmat` holds, what a frame costs.

## Choosing a model — `project.json`

```json
"lighting_model": "advanced",
"lighting": { "shadow_lights": 4, "cube_size": 512, "cascade_size": 1024 }
```

| key | default | |
|---|---|---|
| `lighting_model` | `"simple"` | `"simple"`: one sun, Lambert + rim, the mesh's own texture, tint, bloom — what every Bliss game has always drawn. `"advanced"`: everything below. |
| `lighting.shadow_lights` | `4` | how many point/spot lights hold a cube shadow at once (0..32). The nearest ones that ask (`shadows` on) win; the rest light unshadowed. A light that leaves the view keeps its map until a nearer light needs the slot. |
| `lighting.cube_size` | `512` | each cube face, px (64..2048, rounded to a power of two). Memory: size² × 24 bytes per shadowed light (32 at 256 = 50 MB) |
| `lighting.cascade_size` | `1024` | each of the sun's 3 cascades, px (256..4096, a power of two) |
| `lighting.shadow_updates` | `4` | the most cube shadows redrawn in one frame (1..32); the rest wait their turn — see Big rooms |
| `lighting.shaft_steps` | `16` | steps of the light-shaft and beam march (0..32). 0 turns shafts and beams off — `docs/atmosphere.md` ▸ Light shafts |
| `lighting.lod_bias` | `1` | levels of detail (0.125..8): above 1 keeps the detailed level further out, below 1 drops it sooner |
| `lighting.cull_pixels` | `1` | an object smaller than this on screen (px, 0..16) is not drawn; 0 never culls for size |
| `lighting.region_fit` | `true` | the sun's last cascade covers the drawn region when the region is the smaller (Big rooms). `room_fit`, its old name, is still read |
| `lighting.texture_fetches` | `6` | material images fetched at once (1..32) — Texture streaming |
| `lighting.asset_fetches` | `8` | meshes and materials fetched at once (1..32); `?assetfetches=N` for one run — Room-by-room streaming |
| `lighting.texture_decodes` | `6` | material images decoded at once (1..32); a fetch slot is freed once the body is in — Texture streaming |
| `lighting.decode_worker` | `true` | material images decoded in a worker, off the page's thread (`false`: on the page, as before; `?decodeworker=0` for one run) — Texture streaming |
| `lighting.near_rooms` | `whole` | what a room near but not drawn gets: `whole`, or `first_sight` (meshes, materials and base maps) — Rooms ahead |
| `lighting.mip_near` | `6` | metres: a material whose nearest drawn use is past 1.5× this keeps only its lower mips (0 = off, every material whole) — Mip residency |
| `lighting.texture_budget_mb` | `1024` | MB of every texture resident at once, materials' and meshes' own; over it unused ones go first and the farthest step down (0 = no budget) — Mip residency |
| `lighting.texture_release_s` | `30` | seconds: a material no drawn room (or room one portal away) has used for this long is let go (the editor's settings take 0..3600) |

Editor: Project ▸ Settings ▸ LIGHTING edits every key but `shaft_steps` and `region_fit` (set
those in `project.json`); the server clamps each key to the ranges above. The viewport switches
at once, so what you author is what ships. **WebGL2 always draws the simple
model** (it logs once that it is doing so; What WebGL2 leaves out, below). Game code may ask `world_lighting_model()` (0 / 1);
nothing it decides from it may reach the simulation.

### What WebGL2 leaves out

WebGL2 is a fallback that keeps a game running, not a second look for it. A game made for the advanced model looks plain
and unfinished there. It draws each mesh with the texture stored **in the mesh**, its tint, one sun with a rim light, the
sky panorama, sprites, the UI and bloom. It leaves out:
- **materials** (`.bmat`): their maps, colours, variants and regions, glow, glass. A mesh with no texture of its own is
  its tint alone, so props that get their look from a material are blank shapes;
- **light:** point and spot lights, shadows, ambient occlusion, fog, beams, the day's light, auto-exposure and the grade;
- **skinning:** a skinned mesh stands in its bind pose;
- **decals, particle emitters and outlines.**

Who can meet it: a page opened with `?gpu=webgl2`, a simple-model project in a browser without WebGPU, and a player who
picks "Continue with basic graphics" (`docs/shipping.md` ▸ Robustness). A **gated export** never offers it, "Try anyway"
included: without WebGPU its player is told that the browser could not start the game.

The shells apply the block in `BlissLighting.setModel` (`shell/rhi_lighting.js`); the engine
gets `bliss_set_lighting_model`, `bliss_set_shadow_budget` and `bliss_set_shadow_updates`, so
the C++ light list is never built for a simple project.

## Graphics quality — what the machine draws
The project says what the game looks like at its best (`project.json` above). The **graphics
settings** trim that for the machine in front of it: a web release runs on whatever laptop opens
the page. They are **presentation only**: nothing here is sim state, nothing is hashed or saved in
a game save, and two peers in one session may play at different settings (the native smoke checks
that the tick hash is the same at Low and at Ultra).

**The lighting is the engine's choice, not a player setting:**
- **The lighting is chosen by the page.** The **tier** (`preset`) and every lighting key
  (`lighting_model`, `shadow_lights`, `shadow_size`, `cascade_size`, `shafts`, `shading`, `ssao`) are
  set only by the player page's auto-detect and first-run benchmark (▸ The auto-detect and the
  benchmark).
- **A game offers no lighting options.**
- **The display keys stay the player's** (`render_scale`, `dynamic_res`, `dyn_min`, `particles`,
  `frame_cap`): a Settings screen may offer render scale and a frame cap.

The engine holds them (`shell/render_quality.inc`). The player page applies them and picks the tier
the first time a game runs on a device. It remembers (localStorage, per game:
`bliss:graphics:<page path>`) **the tier, the detect and the benchmark, and the display values**, and
no lighting key on its own. A save that holds lighting keys is read for its tier and display values only.
Game code goes through `game/world_api.h`:

```cpp
world_graphics_set(const char* key, int value); // a DISPLAY key (clamped); a lighting key is ignored
int  world_graphics_get(const char* key);       // any key, to read; -2 for an unknown key
int  world_graphics_detected();                 // the tier the auto-detect chose (-1 before it ran)
const char* world_graphics_preset_name(int p);  // "Low" .. "Ultra", "Custom"
```

There is no `world_graphics_preset`. The shell's own exports (`bliss_graphics_preset`,
`bliss_graphics_set`, `bliss_graphics_restore`) can set anything. They belong to the auto-pick, the
tests and tools, and are not a game API.

A change takes effect on the next drawn frame and is saved at once.

| key | values | what it does |
|---|---|---|
| `preset` | -1, 0..3 | the lighting tier the auto-pick chose; -1 (custom) only through the engine's own path (tests, tools) |
| `render_scale` | 250..2000 (milli) | the 3D picture's resolution against the device's pixels; the browser stretches it. The overlay (HUD, text, menus) stays at full resolution |
| `dynamic_res` | 0 / 1 | lower the scale while frames run long, raise it back when they do not |
| `dyn_min` | 250..1000 (milli) | dynamic resolution's floor |
| `lighting_model` | -1, 0, 1 | -1 the project's model; 0 simple; 1 advanced (an advanced project only: a simple project's content is not authored for it) |
| `shadow_lights` | -1, 0..32 | lights holding a cube shadow (`lighting.shadow_lights`); -1 the project's |
| `shadow_size` | -1, 64..2048 | each cube shadow face, px (`lighting.cube_size`) |
| `cascade_size` | -1, 256..4096 | the sun's cascades, px (`lighting.cascade_size`) |
| `shafts` | -1, 0..32 | the shaft and beam march steps (`lighting.shaft_steps`); 0 is no shafts or beams |
| `particles` | 0..2000 (milli) | particle density: every emitter's rate and every burst (a burst of one stays one; 0 is none) |
| `frame_cap` | 0, 15..240 | frames a second, as near as the display can keep evenly (below); 0 is the display's own rate (the browser's vsync) |
| `shading` | 0 / 1 | 1 full: metals reflect the room, sheen, clearcoat (▸ The ambient's reflection, sheen and clearcoat). 0 simple: the ambient as it was before them, no sheen lobe, no clearcoat. The advanced model only |
| `ssao` | 0 / 1 | screen-space ambient occlusion (▸ Ambient occlusion): creases and a prop's foot darken the ambient. The advanced model only |

**A cap is kept in whole refreshes** (2026-12-16, `capPacer` in `shell/game.html`). Every picture stays up for the same
number of the display's refreshes: the fewest whose rate is at most 1.26 times the cap. A cap of 60 is 55 a second at
165 Hz (3 refreshes), 72 at 144, 60 at 120 and 240, 75 at 75; a cap of 90 is 82.5 at 165. Kept by the clock instead,
60 at 165 Hz left a quarter of the pictures up for 12 ms and the rest for 18, which shows as a shake in every turn, and
a 60.1 Hz display dropped a frame every ten seconds or so. The refresh is learnt from the callbacks, so a window moved to
another display follows; with no rhythm to learn, the cap is a rate. `blissGraphics.pace` says what is in force.
`tests/e2e_frame_pace.js` checks it on 20 simulated displays and on the real one.

### The presets

| | scale | dynamic (floor) | shadow lights | cube / cascade px | shaft steps | particles | cap | shading | ssao |
|---|---|---|---|---|---|---|---|---|---|
| **Low** | 0.5 | on (0.4) | 0 | 256 / 512 | 0 | 0.35 | 30 | simple | off |
| **Medium** | 0.75 | on (0.5) | 4 | 256 / 1024 | 8 | 0.65 | 60 | full | on |
| **High** | 1.0 | off | 8 | 512 / 2048 | 16 | 1.0 | display | full | on |
| **Ultra** | 1.0 | off | 16 | 1024 / 4096 | 24 | 1.0 | display | full | on |

Every preset keeps the project's lighting model: in an advanced game the lamps are the light, and
the simple model's single sun is a different picture, not a cheaper one. The project's other `lighting` keys (`lod_bias`,
`cull_pixels`, `shadow_updates`, texture streaming) stay as the project set them.
`cull_pixels` counts the drawn pixels, so at a lower render scale small things drop out sooner.

### The auto-detect and the benchmark

The first time a game runs on a device (nothing saved), the player page picks a preset from
what it can see:
- **Low:** no WebGPU (the WebGL2 fallback), a software adapter, a phone or tablet, or 2 GB of memory or less;
- **Medium:** an integrated GPU (the adapter's vendor or description: Intel, Qualcomm, ARM, Adreno,
  Mali; or a laptop's built-in Radeon, told by its model name), or 4 cores or fewer, or 4 GB of memory or less;
- **High:** anything else (a discrete or Apple GPU). Ultra is never picked (it is left for tools and tests).

**A built-in Radeon** (2026-12-17): WebGPU names an AMD GPU only by vendor and architecture ("amd",
"rdna-2"), the same for a laptop's small built-in chip as for a desktop card, so such a laptop started on
High at about 25 fps (a Radeon 610M: about 40 ms a frame) until the benchmark stepped it down. The page
reads the GPU's model from the WebGL2 renderer string (`BlissWebGPU.adapterInfo.renderer`, kept only when
it names the WebGPU adapter's vendor): "Radeon(TM) Graphics", "Radeon 610M" (a number and M) and "Radeon
Vega 8 Graphics" are built in; "Radeon RX ..." and "Radeon Pro ..." are not.

**The GPU in use** is `blissGraphics.adapter` (`{ vendor, architecture, name, builtIn }`). A laptop with
two GPUs may run the browser on the built-in one whatever the page asks for (the WebGPU
`powerPreference` changes nothing there, and which one it gets can change from one start of the browser
to the next). A Settings screen can show the name, and on a built-in GPU the player's way out,
`blissGraphics.twoGpusHint` (Windows' Graphics settings, the browser on High performance). The details
report (▸ shipping.md, Copy details) has a **Graphics** line: the GPU, the tier and why it was picked, the
benchmark's steps, the render scale, the cap and the display's step.

Then, about 1.5 s into the game and once its frames have **settled** (two 30-frame windows in a
row within 20% of each other, so the start room's waking spike is past; 4 s at most), it
**benchmarks** the choice: 90 drawn frames. It steps one preset down, and measures again (at most
twice), only when **both** of these hold:
- the frames average more than 1.3 times the frame the cap or the display wants;
- the **GPU's own time** (the renderer's pass timestamps, median per frame) is over 0.8 of that frame, and at least half of
  the frames' own length (the GPU is what they wait for).

Slow frames with the GPU under budget are the CPU's (the simulation, scripts, a busy machine): the
preset stays, since fewer pixels or shadows would not make them faster. A strong GPU on a busy CPU therefore does not
step down to Low. Where the device has no timestamps (WebGL2, or a
WebGPU adapter without `timestamp-query`) the frame time alone decides, as before. Each step is
recorded with `ms`, `want`, `gpu` and `bound` (`none`, `cpu`, `gpu` or `unknown`).

The pick, the reason and the benchmark are saved with the settings. A first run that ended before
its benchmark did benchmarks on the next run. `?gfxbench=0` on the page skips it (for tests). Read
them with `window.blissGraphics` (`detect`, `bench`, `get()`, `scale`, `frameMs`, `gpuMs`); a
Settings screen can show "Detected: Medium" with `world_graphics_detected()`, as information only.
`blissGraphics.gpuOverride(ms)` (or `window.BLISS_GPU_OVERRIDE` set before boot) stands in for the
GPU's time, for tests and debugging; `null` clears it.

### Dynamic resolution and the frame cap

The **controller** watches the interval between drawn frames (an average over about 10 frames). It
compares that with the display's frame (the fastest interval seen) or the cap's (as kept, in whole refreshes), every half second:
- over 1.25 times the target **and** the GPU over 0.8 of it and over half of the frame: the scale drops 15% (not below
  `dyn_min`), and it waits 3 s before climbing. After a climb that did not last 10 s it waits twice as long each time, up
  to a minute: each step makes the render targets anew;
- under 1.08 times the target, **or** the GPU under 0.55 of it: the scale climbs 8% (not above
  `render_scale`).

The GPU's time is sampled every 4th drawn frame (every frame while the benchmark measures). CPU-bound
frames therefore leave the scale alone. With no timestamps, the frame time alone decides.

It sleeps while the game boots and for 1.5 s after a settings change, so a load or new shadow maps
are not taken for a slow machine. The **cap** skips animation frames until the next frame is
due. The simulation's fixed tick catches up on the next drawn frame, so a cap never slows the game.

### Measured — the densest rooms, per preset

A large published indoor scene from a real project (41–47k objects), Edge, a mid-to-high-end
laptop GPU. The player stands in each of five of its densest regions, A to E. Each cell is 60 frames
back to back, three runs with the best kept, the GPU drained. WebGPU timestamps read zero in this harness, so the split below
is the sim against the whole draw (CPU and GPU together).

**A whole frame (one sim tick and one draw), 1280 × 720, ms (mean of two passes):**

| region | sim | Low | Medium | High | Ultra | Low, simple model |
|---|---|---|---|---|---|---|
| A | 22 | 24.7 | 23.4 | 24.3 | 24.5 | 23.1 |
| B | 19 | 21.3 | 22.4 | 23.1 | 21.1 | 20.2 |
| C | 23 | 24.8 | 25.3 | 25.3 | 25.5 | 25.5 |
| D | 14 | 16.1 | 16.8 | 16.6 | 16.5 | 15.7 |
| E | 22 | 24.2 | 24.5 | 23.4 | 22.5 | 24.2 |

**The draw alone, 1920 × 1080 at device pixel ratio 2 (3840 × 2160 at full scale), ms**,
measured in play (how, below):

| region | Low (1920×1080) | Medium (2880×1620) | High (3840×2160) | Ultra |
|---|---|---|---|---|
| A | 1.5 | 2.3 | 4.1 | 4.9 |
| B | 1.8 | 2.7 | 4.7 | 5.5 |
| C | 1.1 | 2.2 | 4.0 | 4.6 |
| D | 1.4 | 2.8 | 5.1 | 5.9 |
| E | 1.0 | 1.9 | 3.5 | 4.0 |
| **mean** | **1.37** | **2.38** | **4.29** | **4.98** |

At 1280 × 720 the draw alone is 0.8–2.0 ms at every preset.

*How it is measured.* The title is skipped and the player stands in each region. Each preset is
set once and left **7 s to settle**. The page's own loop is held off while timing (the frame
cap's skip), and 40 frames are drawn back to back with the GPU drained, best of two. Without the
hold-off, the page's loop would run whole game frames inside the timing wherever no frame cap holds
it back (High and Ultra, with vsync off).
- Right after a switch the frames read fast for a few seconds: the new shadow maps are drawn under
  the budgeted redraws (▸ No one-time hitches), so the first frames skip shadow work.

- **In this measurement the scene is CPU-bound in game code.** The sim is 14–23 ms of a 16–26 ms frame,
  and the draw is under 6 ms at every preset, even at 4K. The presets are for the GPU-bound
  machines a web release meets: integrated GPUs and high-DPI laptop panels.
- **There, the pixel count is the lever, and every preset costs in proportion.** At 4K, Medium
  draws 1.7 times Low for 2.25 times the pixels. High draws 1.8 times Medium for 1.78 times the
  pixels. Ultra is 1.16 times High.
- **High's lighting, split out** (High at Medium's resolution, in two regions): it costs 0.25–0.3 ms
  over Medium's lighting, about 10%. Most of that is the 2048 px cascades (+0.15–0.25 ms). Eight
  shadow lights instead of four, 512 px cube faces, 16 shaft steps and full particles each change
  less than the noise. This scene's lamps are authored without `shadows`, so no cube map is drawn.
  High needed no rebalance.
- A modest machine has not been measured: the auto-detect and the benchmark are there for it.

### What the new shading costs
This covers the material polish, auto-exposure and the grade, measured as above. Within
each settled preset, 13 measurements alternate full shading, simple shading, auto-exposure off and
the grade active, so any drift falls on every config alike. Each cell is the mean of the five
regions' medians, in ms.

| at 3840 × 2160 (dpr 2) | Low (1920×1080) | Medium (2880×1620) | High | Ultra |
|---|---|---|---|---|
| the draw, as shipped | 1.37 | 2.38 | 4.29 | 4.98 |
| **full shading** (metal reflection, sheen, clearcoat) against simple | −0.06 (noise) | +0.04 | **+0.08** | **+0.07** |
| auto-exposure against off | noise | +0.03 | 0.00 | +0.02 |
| the grade active (saturation, exposure, ghost, edge) | 0.00 | +0.02 | +0.04 | +0.03 |

At 1280 × 720 every difference is under ±0.08 ms, with both signs, at every preset.

- **Full shading** is the one cost that grows with the picture. It is about 2% of the draw at
  Medium and up (about 0.01 ms per million pixels on this GPU). It shows in every region at High
  (5 of 5) and in 4 of 5 at Medium and Ultra. It is the reflection model, the sheen lobe and the clearcoat's second lobe
  (added for every light), all per pixel; they were not timed apart.
- **Low draws simple shading** (`shading` 0). Here it is below the noise at Low's pixel count. On a
  GPU a tenth as fast, it would be about 0.2 ms of Low's picture. Low is the fallback, so it skips
  it. Medium and up keep full shading.
- **Auto-exposure is free at any size.** It meters a fixed 64 × 64 grid in one workgroup, whatever
  the resolution. So Low keeps it: it keeps small text and detail readable at night.
- **The grade** costs next to nothing and only while a moment runs (the composite's second sample
  is taken only while the ghost is above 0), so it stays at every preset.

`tests/e2e_materials.js` checks that simple shading drops the sheen and the clearcoat, and that
full brings them back. `tests/e2e_graphics.js` checks that Low sets it. The native smoke
(`graphics OK`) checks the key's clamp and restore.

`tests/e2e_graphics.js` (Edge, real WebGPU) covers the rest on the player page:
- the first run's detect and benchmark, saved; a slow first run steps down to Low;
- Low's half-resolution 3D canvas under a full overlay, no cube shadows, no shafts, and the 30 fps cap;
- particle density, and the model switch;
- dynamic resolution walking down to its floor and back;
- a custom set surviving a reload;
- no WebGPU error.

The native smoke (`graphics OK`) covers the engine's half and the tick hash.

**Not done:** the editor keeps its own viewport settings (the project's). The editor's Play
button runs the project as authored, which is what an author must see.

## Components

All are presentation (never hashed, never on the wire), registered in
`game/game_env.cpp` after Environment and Light, so no existing type id moved. Fields are
milli units, as everywhere. A light's position is its object's; its direction is the
object's forward (-Z). Light carriers are blended between sim ticks like sprites, so a
carried light moves at the display rate.

**PointLight** (fields 0..9, capacity 256) and **SpotLight** (all 13, capacity 128):

| field | default | range | |
|---|---|---|---|
| `on` | 1000 | 0/1000 | |
| `intensity` | 1000 | 0..50000 | the colour's strength at the centre |
| `col_r/g/b` | 1000 820 600 | 0..1000 | display-space colour (inspector swatch). The default is a warm, incandescent white: set the colour for any other light |
| `range` | 6000 | 100..200000 | metres ×1000 — the light reaches exactly zero here (default 6 m) |
| `flicker` | 0 | 0..1000 | 0 steady … 1000 gutters to black |
| `flicker_speed` | 6000 | 0..30000 | Hz ×1000. Three incommensurate sines, a phase per light: a room of flickering lights does not breathe in unison |
| `shadows` | 0 | 0/1000 | asks for a cube shadow (subject to `shadow_lights`) |
| `bounce` | 150 | 0..1000 | share of the light added as direction-less, unshadowed fill — a cheap bounce that warms the corner a small light sits in |
| `inner_angle` | 15000 | 0..89000 | SpotLight: half-angle of full strength, degrees ×1000 |
| `outer_angle` | 30000 | 1000..89000 | SpotLight: half-angle where it reaches zero |
| `beam` | 0 | 0..8000 | SpotLight: how thick the air in its cone is, a visible beam (0 none); `docs/atmosphere.md` ▸ Beams |

Falloff: `(1 − (d/range)⁴)² / (1 + d²)` — physically motivated, artist-bounded.

The warm default colour (1000, 820, 600) and 6 m range are kept on purpose: changing them would
recolour every authored light that never set a colour.

### Beams

A SpotLight with `beam` above 0 shows its cone in the air, cut by its own cube shadow, in the
light shafts' half-resolution passes; up to 8 a frame. Advanced model only. The reference,
the look of each value and the measured cost are in `docs/atmosphere.md` ▸ Beams.

**Light** (the sun; the simple model's one light; capacity 16):

| field | default | range | |
|---|---|---|---|
| `on` | 1000 | 0/1000 | |
| `intensity` | 1000 | 0..3000 | |
| `col_r/g/b` | 1000 950 880 | 0..1000 | |
| `shadows` | 1000 | 0/1000 | advanced: three texel-snapped cascades |
| `shadow_distance` | 30000 | 1000..500000 | advanced: metres ×1000 the cascades cover |

**Environment** (one per scene, the first active one is used; capacity 4). Both models read
`sky_r/g/b` (20 27 50), `sky_texture` (an equirectangular image; "" = the colour) and
`sky_tint_r/g/b` (1000). Read by the advanced model only:

| field | default | range | |
|---|---|---|---|
| `ambient_r/g/b` | 420 440 520 | 0..2000 | hemisphere, the sky half |
| `ground_r/g/b` | 260 230 200 | 0..2000 | hemisphere, the ground half |
| `ambient` | 350 | 0..4000 | how much of the hemisphere reaches a surface |
| `fog_r/g/b` | 120 110 100 | 0..2000 | |
| `fog_density` | 0 | 0..1000 | per metre ×1000 (0 = no fog) |
| `fog_start` | 0 | 0..1000000 | metres ×1000 from the eye before fog begins |
| `exposure` | 1000 | 50..8000 | scales the frame before tone mapping |
| `shafts` | 0 | 0..4000 | the sun seen in the air (`docs/atmosphere.md` ▸ Light shafts) |

An `Atmosphere` replaces the advanced fields with its keys' (`docs/atmosphere.md`); a region's
`RegionGrade` then grades them (below).

**MeshRenderer** gains `material` (string: a material asset's name; empty = the mesh's own,
see below), `cast_shadows` (1000), `variant` (milli like every field: 1000 = variant 1, up to
4095 in the field, drawn up to 1023; picks one of the material's `base_maps`, see
**Variants**), and a runtime `rt_material` a script swaps with
`world_mesh_material(entity, name)` (`""` goes back to the authored one) — the authored field
is the level data, as with tint.

### A region's grade — `RegionGrade`
A scene has one day: the `Atmosphere`'s keys (or the scene's Environment) give the ambient, the
fog and the exposure. A region's own Environment is ignored while an Atmosphere drives the day, so
without a grade a warm region and a cold one share the same light, and a region whose lamps are out
goes to black.

A **`RegionGrade`** on an object in a region **grades** whatever the day gives while the eye is in
that region. "In a region" means under the Region in the tree, or inside its box. (It was called
`RoomMood` until 2026-12; scenes and saves that say so still load.) Its fields:

| field | default | range | |
|---|---|---|---|
| `on` | 1000 | 0/1000 | |
| `grade_r/g/b` | 1000 | 0..4000 | multiplies the ambient's colour, both halves of the hemisphere (a swatch) |
| `ambient` | 1000 | 0..8000 | multiplies the ambient's strength |
| `floor_r/g/b` | 0 | 0..2000 | ADDED to the ambient afterwards, in the units of `ambient_r × ambient`: the shadow floor |
| `exposure` | 1000 | 50..8000 | multiplies the exposure |
| `fog_r/g/b`, `fog_density` | 120 110 100, -1 | | replaces the fog when `fog_density` ≥ 0; -1 keeps the day's |

- **The floor is what keeps a region from going black.** A floor of about
  `40 30 20` (0.04, 0.03, 0.02), a deep warm brown, keeps an unlit place's wood and stone
  readable at night, whatever the hour and the lamps. The grade colours
  only the day's share; the floor adds its own colour, so a violet region stays violet at midnight.
- **One grade in no region** (not under a Region, not inside any box) is the scene's: it applies
  wherever no region's grade does. With none, nothing changes.
- **The eye's region picks it**: the camera's position, by the smallest Region box that holds it.
  A portal's fade covers the change, so the grade switches rather than blends.
- It is presentation like every light: not hashed, never on the wire, and nothing the sim
  decides may read it. The **advanced model** reads it; the simple model has no ambient to grade.
- Cost: one pass over the grades per frame (a few per scene).

Verified by `bliss_smoke` ("grade OK": each region's grade, the scene's, none when off, on top of an
Atmosphere's day, a scene and a save with the old name, tick hash untouched) and `tests/e2e_region_grade.js` (Edge). The e2e checks that the
grade turns a grey crate violet, that the region next door is untouched, the inspector, and the
published player page, from a scene written with the old name.

Editor: the asset browser's Environment folder has light presets — **Candle** (a small warm
flickering point light with a shadow), **Point Light**, **Spot Light**, **Lamp Beam** (a
shadowed spot light with `beam` 1.5) and **Sun**. Click with objects selected: the light goes
on them. Click with nothing selected or drop in the viewport: a new object carrying it.
Selected lights draw their reach (a point's three rings, a spot's cone, the sun's direction);
every light draws a small marker in its colour while authoring. Any `x_r/x_g/x_b` triple gets a
colour swatch in the inspector.

## The material asset — `.bmat`

A JSON file in the project's `assets/` beside the meshes and images it names:

```json
{
  "bmat": 1,
  "base_color": [1, 1, 1],
  "base_map": "",
  "normal_map": "oak_normal.png",
  "normal_scale": 1.0,
  "orm_map": "oak_orm.png",
  "roughness": 0.85,
  "metallic": 0.0,
  "occlusion_strength": 1.0,
  "emissive": [0, 0, 0],
  "emissive_strength": 1.0,
  "emissive_map": "",
  "uv_scale": [1, 1],
  "wrap": "repeat",
  "base_maps": []
}
```

| key | default | |
|---|---|---|
| `bmat` | `1` | the format version |
| `base_color` | `[1, 1, 1]` | display-space RGB; multiplies the base map (or the mesh's own texture) and the instance tint |
| `base_map` | `""` | image file. `""` = **the mesh's own embedded texture** |
| `normal_map` | `""` | tangent space, glTF convention (+Y up the image). No tangents are stored: the frame is built from screen derivatives |
| `normal_scale` | `1` | strength of the normal map's XY |
| `orm_map` | `""` | glTF packing: **R occlusion, G roughness, B metal** |
| `roughness`, `metallic` | `0.85`, `0` | 0..1, multiplied by the map's G / B |
| `occlusion_strength` | `1` | 0..1: how much the map's R darkens ambient (0 for a map with no occlusion in R) |
| `emissive`, `emissive_strength`, `emissive_map` | `[0,0,0]`, `1`, `""` | added after lighting, before fog; above white it blooms. A material that names a glow map does not glow until that map is in |
| `emissive_sky` | `0` | 0..1: how much the glow follows **the sky's colour now** (an Atmosphere's hour, or the Environment's sky), multiplied in linear light. `1` for a translucent window pane lit by the sky: pale at noon, warm at dusk, a faint cool note at midnight. The sky's linear value at a pale noon is about 0.8, at midnight about 0.01, so author `emissive_strength` for noon. `0` (every material until now) glows the same at every hour |
| `sheen` | unset | 0..1: cloth and leather's soft grazing glow, a lobe per light (Charlie) and the ambient rim. **Unset** keeps the old look: only the simple model's ambient rim, and none on a metal |
| `sheen_tint` | `1` | 0..1: the sheen's colour, white (0) to the base colour (1) |
| `clearcoat` | `0` | 0..1: a second, smooth gloss over the material (wax, varnish, a glazed tile). It lies on the **geometric** normal, smooth over the grain the normal map carves; it takes its own share of the light (Fresnel) from what is under it |
| `clearcoat_roughness` | `0.1` | 0.03..1: the coat's roughness |
| `opacity` | `1` | 0..1: under 1 the material is **glass**: drawn in the blended pass, sorted far to near, more opaque at a grazing angle (▸ Glass). Clear glass about `0.12`. The importer writes it from a glTF material's blend alpha or transmission |
| `uv_scale` | `[1, 1]` | repeats every map **and the mesh's own texture** (a 2 m floor tile drawn 4× sharper: `[4, 4]`) |
| `wrap` | `"repeat"` | texture addressing past 0..1: `"repeat"`, `"clamp"` or `"mirror"`. The importer takes it from the base colour texture's glTF sampler (glTF's default is repeat) |
| `base_maps` | `[]` | **variants**: several base colour images, one layer each; an object picks one with `MeshRenderer.variant`. When present it replaces `base_map` |
| `normal_maps`, `orm_maps`, `emissive_maps` | `[]` | the same, for the other maps (metal trim in one variant's ORM, a glowing band in its emissive). A map with no list is the single `normal_map` etc., shared by every variant; lists need not be the same length (a variant past a list's end draws its last layer) |
| `emissive_variants` | `[]` | `[[r, g, b, strength], …]` by variant: that variant's emissive colour and strength, replacing `emissive` / `emissive_strength` (with an emissive map, it tints the map's glow; without one, the whole surface glows). Up to 4096 entries |
| `atlas` | none | `[cols, rows]` (each 1..64): every layer of every map is a grid of tiles, one variant per tile — see **Atlases**. `[1, 1]` is none |
| `atlas_pad` | `0` | texels of edge-extended padding around each tile; caps the mip level so tiles never bleed |
| `cast_shadows` | `true` | `false`: never drawn into a shadow map (glass, a flame). On top of `MeshRenderer.cast_shadows` per object. A mesh casts until its `.bmat` is in; when the `.bmat` says otherwise the lamps' maps are drawn again (`bliss/tests/late_glass_shadow_test.js`). The importer writes `false` for transparent and emissive-dominant glTF materials |

Images: PNG / JPEG / WebP in the project's `assets/` (base and emissive are read as sRGB,
normal and ORM as data). Unknown keys are kept and ignored (the importer writes `source`).

**Which material a mesh draws with:** `MeshRenderer.material` if set; otherwise the material
**named like the mesh** (`<mesh>.bmat`, which the importer writes) if there is one; otherwise
factors only over the mesh's own texture.

**The simple model ignores materials entirely**, so it draws exactly what it always drew
(including its clamped mesh texture: tiling is an advanced-model feature).

### The ambient's reflection, sheen and clearcoat
There is no environment map, so the ambient stood in for one crudely: a fixed share of `f0` times
the hemisphere colour. That made brass a dim diffuse, where real brass brightens at
its top and its grazing edges. Now a surface reflects:
- the ambient's two colours **along its reflection** (an upturned face of brass catches the sky
  colour, a downturned one the floor's), blurred toward their mean as it roughens;
- plus the bounce fill and, **for a metal, a share (0.3) of the light arriving at it**, standing
  in for the lit room around it that it mirrors. A dielectric keeps the ambient alone, because the
  dim mirror of the room would only grey its colour.

This is all scaled by the split-sum's analytic DFG (Karis). Metals read as metal: in
`tests/e2e_materials.js` smooth brass is 0.35 of a same-coloured dielectric on screen, against
0.21 before. **A dielectric keeps the ambient specular it always had**, so authored colours stay as
they were (`tests/e2e_atlas.js`'s red tile is unchanged). The reflection model comes in with metalness,
so the metal parts of an ORM map get it too.

**Sheen** and **clearcoat** are the keys above. A material without them draws as before, except
that metals no longer get the simple model's rim (their reflection replaces it).

Starting values for common materials:

| material | keys |
|---|---|
| leather | `roughness 0.66`, `sheen 0.55`, `sheen_tint 0.6` |
| cloth | `roughness 0.85`, `sheen 0.7`, `sheen_tint 0.8` |
| gilt trim, as variants | `roughness 0.4` and metal in the gilt variants' ORM (B = 1), `sheen 0.2` |
| polished brass (fittings, plates) | `metallic 1`, `roughness 0.32–0.42`, base about `[0.84, 0.66, 0.32]` |
| aged brass | `metallic 1`, `roughness 0.55–0.65` |
| paper, card | `roughness 0.92`, `sheen 0.3`, `sheen_tint 0.2` |
| vellum | `roughness 0.75`, `sheen 0.4`, `sheen_tint 0.3` |
| waxed wood (desks, cabinets) | `clearcoat 0.35`, `clearcoat_roughness 0.22`, its own roughness from the ORM |

The editor's material inspector edits every key. The optional ones show "default" until set,
and "×" unsets them.

### Variants — many looks, one draw

Many objects share a handful of meshes and UV layouts but each wears its own look: crates with
different labels, signs, posters, packaging. A material per look would work
(`MeshRenderer.material` is per object) but costs a draw bucket each, and there are at most
256 buckets (a bucket is one mesh + material pair). Instead, one material lists the looks:

```json
{ "bmat": 1, "base_maps": ["label_0.png", "label_1.png", "label_2.png", "label_3.png"], "wrap": "clamp" }
```

and each object sets `MeshRenderer.variant` (0, 1, 2 … in the inspector and the op protocol;
1000 per step in the raw field). The maps become ONE 2D-array texture (sized to the first
image; the rest are scaled to it), the variant rides the instance record, and every object of
that mesh + material is a single instanced draw. 600 objects on 5 meshes with 5 variant
materials is 25 draws, not 600. Out-of-range variants draw the last layer. Editor: the material
editor's "variants" list (add from the project's images, ✕ to remove).

Memory is the art's to budget: 600 layers at 256² is ~150 MB of RGBA before mips. A map holds
at most the device's `maxTextureArrayLayers` layers (256 by default in WebGPU); for more
variants, use an atlas.

Every map may carry variants, not only the base colour:

```json
{ "base_maps": ["look_a.jpg", "look_b.jpg", "look_c.jpg"],
  "normal_map": "shared_normal.png",
  "orm_maps": ["orm_plain.png", "orm_trim.png", "orm_trim.png"],
  "emissive_maps": ["none.png", "none.png", "band.png"],
  "emissive_variants": [[0, 0, 0, 0], [0, 0, 0, 0], [0.5, 0.8, 1, 6]] }
```

The shared normal map is one layer for all three, look b's ORM puts metal in its trim, and only
look c's band glows, in its own colour. A layer image that fails to load keeps its index (the
first good image fills it, with a console warning), so a later variant never slides onto the
wrong object. Editor: the material editor lists layers per map, the per-variant emissive
colours, and a "casts shadows" box.

### Atlases — a thousand variants in one material

Layers alone stop at WebGPU's default `maxTextureArrayLayers` (256). An atlas multiplies them.
Each layer image is a grid of tiles, and variant `v` draws tile `v % (cols × rows)` of layer
`v / (cols × rows)`, counted left to right, then top to bottom:

```json
{ "bmat": 1, "base_maps": ["tiles_00.png", "tiles_01.png", "…"], "atlas": [4, 4], "atlas_pad": 8 }
```

4 × 4 tiles over 64 layers is 1024 variants. It is still one material and ONE instanced draw
per mesh: the variant rides the instance record as before. Rules:

- **The variant stops at 1023**: the instance record has 10 variant bits, and above them sits
  the skinned meshes' joint palette. A variant past 1023 draws 1023; the engine clamps it.
- **Every map of the material is laid out the same way**: base, normal, ORM and emissive maps
  all use the same grid. A map with fewer layers draws its last layer for the variants past it,
  as without an atlas. Per-variant emissive colours (`emissive_variants`) are still per variant.
- **The mesh's 0..1 UVs map into the tile's inner rectangle**, inset by `atlas_pad` texels on
  every side. A `uv_scale` above 1 tiles the image inside its tile.
- **`atlas_pad`** is the padding in texels that the baker put around each tile, as edge-extended
  colour; it is measured in each map's own texels. The renderer picks the mip level itself and
  caps it at `log2(2 × pad)`, so a sample never reaches the neighbouring tile. With 8 texels,
  the cap is level 4. A distant object then reads a slightly sharper mip than plain filtering
  would pick; that is the price of no bleed. `atlas_pad` 0 means no cap, and the tiles bleed
  into each other at a distance (the e2e's negative control shows it).
- An atlas material is advanced-model only, like every material.

Editor: the material editor's "atlas" row (columns, rows, padding); 1 × 1 is none and is not
written. Verified by `tests/e2e_atlas.js`:
- seven crates with variants across two 4 × 4 layers each show their tile, as one draw;
- a crate with its UVs tiled 64 times stays inside its tile with padding, and bleeds without it;
- the material editor shows the atlas;
- the published player page draws it the same.

`bliss_smoke` ("lights OK") pins the clamp at 1023.

### Material regions — one mesh, three looks
A labelled prop can have three looks on one body: its cover (one tile of many), a trim band (its
state), and a number plate (its cell). A variant picks one tile per material, so such a prop
used to be three objects: three renderers, and three draws per mesh size. Now it can be one
mesh, one renderer, one instanced draw. The UV says which face belongs to which look:

- a face whose **U lies in [0, 1)** is the **body**: the material itself, at `MeshRenderer.variant`;
- **U in [1, 2)** is **region 1**, and **U in [2, 3)** is **region 2**. Each draws with another
  material's maps and values, at `fract(U)`, V as it is;
- the body material names its regions:

```json
{ "bmat": 1, "base_maps": ["cover_00.jpg", "…"], "atlas": [4, 2], "atlas_pad": 4,
  "regions": ["trim_bands", "number_plates"] }
```

- each object picks each region's look: `MeshRenderer.variant2` (region 1) and `variant3`
  (region 2), in the same units as `variant` (0, 1, 2 in the inspector and the op protocol; 1000 a
  step in the raw field). **-1, the default, is none**: those faces keep the body's look.

A region draws with the region material's base, ORM and emissive maps (as layers, or as its atlas
with its own grid and padding), its `base_color`, `roughness`, `metallic`, `occlusion_strength`,
`sheen` and `sheen_tint`, and its `emissive` and per-variant emissive (`emissive_variants`, so a
band state can glow). It takes the mesh's normal, not the body's normal map; it has no clearcoat,
and it does not follow the sky (`emissive_sky`). The object's tint colours the body only.

- **Encoding.** The two variants ride the instance record's spare float (15) as `variant + 1`
  (0 none), base 4096, so they are exact up to 4094 each. Every object of a mesh + material is
  still one instanced draw, whatever its regions show.
- **Cost.** Six more maps on the material's bind group (13 sampled textures a stage of WebGPU's
  16) and a branch on the face; a body face reads what it read before.
- **Streaming.** A material that is wanted brings its regions with it (they are fetched, kept
  and released together). A region's own regions are not followed.
- **Which materials.** A material without `regions` ignores U past 1 as it always did (a tiled
  wall keeps tiling). The simple model has no regions: on WebGL2 the player page leaves the region faces out, so
  put them just over a complete body and the body shows there.
- **Authoring.** Keep each region's UVs inside its own unit square, with no seams across the
  integer lines. Editor: the material editor's "regions" row (two material pickers); the
  inspector shows `variant2` and `variant3` on MeshRenderer.

Verified by `tests/e2e_regions.js` (Edge, the published player page): a three-strip card draws
its body, region 1 at variant 0 and region 2 at variant 1; a second card at other variants (and
region 2 at none, which keeps the body's look) shares the first card's draw; a material without
regions draws the body on all three strips.

### Glass — seeing through
Until now every material was opaque, so "clear" glass drew as a smooth white panel, and a display
case or a cabinet's glass lid hid what it held. A material with **`opacity` under 1** is glass:

- **Drawn last, blended.** After every opaque mesh and the decals. Each glass instance in view is
  sorted **far to near** (its bounding sphere's distance from the eye), so a pane seen through a
  pane composes right. It is depth-tested against the opaque scene but writes no depth.
- **Particles around it.** When glass is in view, its depth (the nearest pane per pixel) is drawn
  first into a target of its own; the particles then draw in two halves, the part behind the
  nearest pane before the glass (so the pane veils a mote in a display case) and the rest after
  it. With no glass in view the particles draw once, as before.
- **Lit like any surface.** The same shader: lamps, sun, shadows on it, sheen and the ambient's
  reflection. The output is premultiplied: the lit surface at its opacity, rising toward opaque at
  a grazing angle (Schlick's Fresnel, so a pane seen edge-on reads as a pane), and its **glow at full
  strength** (an `emissive_sky` window pane still glows as before).
- **Shadows.** A material under 0.5 opacity casts no shadow, whatever `cast_shadows` says.
- **The cheap path on Low** (graphics `shading` 0). A nearly clear pane (under 0.35) is left out
  altogether: no pass, no cost, and what is behind it is seen. Tinted or frosted glass (0.35 and up)
  still draws.
- **Authoring.** `"opacity": 0.12` with a white `base_color` and `roughness` about 0.08 is clear
  glass; raise it for frosted or dusty glass, tint `base_color` for coloured glass. The importer
  writes `opacity` from a glTF material's `alphaMode: BLEND` base-colour alpha, or 1 − its
  `KHR_materials_transmission` factor. Editor: the material editor's "opacity" row.
- **Not done.** No refraction, and no tint of what is seen through the pane (it is laid over it,
  not multiplied). Behind two panes, a particle is veiled by the nearer one only. A skinned mesh
  with a glass material draws unskinned in the glass pass.

Verified by `tests/e2e_glass.js` (Edge, the published player page):
- a card behind a clear pane reads as the bare card;
- the same pane with no opacity hides its card;
- a red pane in front of a blue one composes red-over-blue, though listed near-first (the reversed
  sort fails this check);
- Low leaves the clear pane out and draws the tinted ones;
- a cloud of motes behind a dark pane is veiled by it, the same cloud in front of one is not (with
  the old order, both read the same and the check fails).

### Wear — age without new textures

A material's optional `"wear"` block lays grime, stains, scratches and chipped edges over it, with no direction of its own: blotches as wide as they are tall, scratches level. They come from one
shared mask texture, placed in **world space**, so they never line up with the material's own tile. A wall of one panel
looks aged and uneven, and the panels' repeat stops showing, with no new texture set per worn variant.

```json
"wear": { "map": "wear_mask.png", "amount": 0.6, "scale": 3, "detail_scale": 0.5 }
```

| key | default | |
|---|---|---|
| `map` | (required) | the mask: **R** grime, **G** scratches, **B** stains, **A** chips. A material without it has no wear |
| `amount` | `0.6` | 0..1: how much of the surface is worn. Grime covers where R is above 1 − amount |
| `scale`, `detail_scale` | `3`, `0.5` | metres per repeat of the large layer (grime, stains) and the fine one (scratches, chips) |
| `projection` | `"planar"` | `"planar"`: along the surface's main axis, one sample per layer (walls, ceilings, floors). `"triplanar"`: three, blended by the normal, for curved and angled surfaces |
| `grime`, `grime_color`, `grime_rough` | `0.7`, `[0.11, 0.095, 0.075]`, `0.95` | strength, colour (display space), roughness |
| `stains`, `stain_color`, `drips` | `0.5`, `[0.32, 0.17, 0.08]`, `0` | strength, tint, and how far a wall's large layer is stretched downward into runs (0, the default, or `false`: none; it reads as streaks, so leave it off unless runs are wanted) |
| `scratches`, `scratch_color`, `scratch_rough`, `scratch_metal` | `0.4`, `[0.62, 0.62, 0.6]`, `0.35`, `1` | bare marks: strength, colour, roughness, and how metallic they show |
| `cavity` | `0.5` | more grime, and corrosion in the stain colour, where the material's occlusion (its ORM's R) and the ambient occlusion are dark: seams, round rivets, in corners |
| `edges` | `0.3` | chips where the surface bends (its curvature from the screen derivatives of its normal), showing the scratch colour |
| `seed` | `"object"` | `"object"`: each object's position offsets the mask and turns it a half-turn or not, so two copies wear apart (never a quarter-turn: that would stand the mask's level scratches upright). `"none"`: they wear alike |
| `scuffs`, `scuff_height` | `0`, `1` | scrapes and dirty scuff marks low on a wall: strength (0: none), and the world height (y, metres) under which they come, fading over 0.3 m either side |
| `by_variant` | `[]` | an amount by `MeshRenderer.variant` (× `amount`): an object is aged more or less by its variant. A variant past the list takes its last |
| `along` | none | `{"from": [x, y, z], "to": [x, y, z], "amount": [a, b]}`: the amount (× `amount`, × `by_variant`) runs from `a` at `from` to `b` at `to`, along the line between them, per pixel in world space, and holds its end value past either end. One end of a room heavily aged and the other nearly clean, with no change to the scene. Ends that are not three numbers, or that are the same point, are none |

- **Off costs nothing.** With no block, no map, an amount of 0 or the graphics key `wear` at 0, the shader skips the
  layer in a uniform branch. Every material from before draws exactly as it did (`tests/wear_params.js` reads every
  `.bmat` in the project and checks it). Low turns it off; Medium and up keep it.
- **The mask** is loaded once for every material that names it, at once and kept (an internal material
  `wear:<file>`). Until it is in, the wear is not drawn. `bliss/tools/make_wear_mask.py OUT.png` makes a tileable
  default (1024², seeded noise: grime blotches, scratch strokes, stain patches, chip noise). A hand-made mask in the
  same four channels can replace it. It is read as data (linear), not colour.
- **Far from the origin** the coordinates stay exact: they are the camera-relative position plus the origin's own
  fraction of a repeat (▸ Far from the origin).
- **Per place:** `along`, a gradient in world space (two more entries after the by-variant amounts).
- **Per object:** the seed and `by_variant`. There is no `MeshRenderer.wear` field: every one of the instance record's
  16 floats is taken, and a 17th would grow every draw's upload.
- **The advanced model only.** The WebGL2 fallback draws no materials (▸ What WebGL2 leaves out), so it has no wear.
- The mask is sampled at two scales with explicit gradients: 2 samples planar, 6 triplanar, plus one of the ambient
  occlusion, on wear materials only.

### Per-axis scale — one mesh, any proportions
`MeshRenderer.scale_x`, `scale_y`, `scale_z` (milli, default 1000) stretch a mesh along its own
x, y and z, on top of `vis_scale`. One mesh drawn at many proportions (a ghost marker the shape
of whichever item is held: its height, depth and thickness) is still one instanced draw. Each
copy's proportions ride its instance record (floats 12-14).

- **Every path draws it:** the advanced model (the lit pass, the sun's cascades, the cube
  shadows, the skinned twins), the simple model on WebGPU, and WebGL2.
- **Normals take the inverse transpose of the per-axis scale** (`normalize(n / axis)`), so a
  stretched sphere lights as the ellipsoid it now is. Normal maps need nothing more: they are
  read with screen-space derivatives, not vertex tangents.
- **Culling, levels of detail and the shadow cache** see the shape. A sphere's centre scales
  axis by axis and its radius by the largest axis. A change of proportions redraws the cube
  shadows the object is in.
- **Presentation only.** The object's Transform scale stays uniform, so the sim, the tick hash
  and physics are untouched. A collider sizes itself with `half_x/y/z`. An Attach rider sits at
  its target's socket scaled by the uniform scale only.
- **Not the object's own scale.** The Transform's uniform scale still does not reach the drawing
  (a known limitation). Draw scale is
  `vis_scale` × the per-axis scale.

Tests: `bliss_smoke` ▸ lights checks that the record carries the axes, that unscaled instances
read 1 1 1, and that a change redraws its shadow. `tests/e2e_mesh_axis_scale.js` compares a unit
box and sphere scaled per axis (1 × 3 × 0.2 and others, four boxes in one draw) with the same
shapes baked into their vertices, in Edge on the advanced model, the simple model and WebGL2:
pixel for pixel. Its negative control, the ellipsoid baked with uncorrected normals, must differ.

### Import

`tools/mesh_compiler.py` (and therefore `/api/import_mesh` and an editor drop):

- **walks the glTF scene**: every node with a mesh, its node transform through the
  hierarchy (TRS or matrix; a mirrored node keeps its triangles facing out), every
  triangle primitive — **except** nodes named `COL_*` / `UCX_*` / `UBX_*` (collision
  proxies) and `SOCKET_*` (empties), with their subtrees. They are skipped, not drawn: a
  socket under a skinned joint is kept in the skeleton (`docs/animation.md` ▸ Attaching), and
  the proxies go to `<stem>.colliders.json` (`docs/physics.md`).
- **skins and clips**: a skinned model writes its skeleton and clips into the same `.bmesh`
  (`docs/animation.md`).
- **levels of detail**: a node named `*_LOD1`, `*_LOD2` … and its subtree is a
  lower level. It is split by material like the model and placed by the same transform, and
  each part gets `<part>_LOD1.bmesh`, `<part>_LOD2.bmesh` …. A part the level has no
  triangles for gets a mesh that draws nothing (small details a far level drops vanish at
  that distance). The reply lists them in `lods`; the editor loads them and does not list
  them as assets. See Big rooms.
- **one part per material**: `<stem>.bmesh` for the first material met, `<stem>-1.bmesh`,
  `<stem>-2.bmesh` … for the rest, all in one model space (place them at the same point and
  they reassemble), each with its own `.bmat`. The reply lists them in `parts`.
- **placement**: `--origin center` (default: centred on the bounds, as always) or
  `--origin authored` (the glTF origin kept — a cabinet authored with its origin at the
  back-bottom stays standing on it); `--length L` scales the longest axis to L (default 4.5),
  `--length 0` keeps the authored size; `--forward` names the model's front (`+z` by default).
  `/api/import_mesh` takes `origin` and `length: 0`; the editor has an **authored origin** box
  and size 0 = as authored.
- writes, beside each part, `<part>.bmat` and its maps at `--mapsize` (1024):
  `<part>_normal.png`, `<part>_orm.png`, `<part>_emissive.png`, and `<part>_base.jpg` when
  the source base colour is larger than the mesh's embedded copy. Occlusion: the glTF
  `occlusionTexture`, else the metallic-roughness texture's R channel **when it carries data**
  (kits that pack R AO / G rough / B metal), else none. Factors come across
  (`baseColorFactor` and `emissiveFactor` encoded to display space;
  `KHR_materials_emissive_strength`), and `wrap` from the base texture's sampler.
  `--no-material` skips it. Only `TEXCOORD_0` is read; a part must fit u16 indices.
- **map formats** (the defaults are what it always wrote):
  - `--map-format webp` writes the normal, ORM and emissive maps as **lossless** WebP
    (`<part>_normal.webp` …), pixel for pixel what the PNG holds. They are usually 20–40%
    smaller: 23% on a 48-map tiling kit, 40.8 MB to 31.6 MB.
  - These maps are never written lossy. Their channels are separate data, and lossy WebP or
    JPEG subsample chroma (YUV 4:2:0), which bleeds one channel into another.
  - `--map-format avif444` writes them as **lossy AVIF with no chroma subsampling** (YUV 4:4:4)
    at `--map-quality` (default 85). The per-channel error stays small because nothing is
    subsampled. Measured in Edge through the runtime's own decode (`createImageBitmap`, no colour
    conversion) on a 1024² map of independent channels: 3–5 of 255 at worst at q80. The same map
    at 4:2:0 erred by 137. A 1024² map decodes in about 7 ms, off the main thread. It is a
    fraction of lossless WebP's size; choose it when the download matters more than exact data.
    It needs a browser with AVIF: Edge or Chrome 121+, Firefox 93+, Safari 16+.
  - `--base-format webp` writes the base colour map as **lossy** WebP at `--base-quality`
    (default 88, the JPEG's). Without it the base map stays a JPEG.
  - The `.bmat` names whatever was written. Publish and export copy only what a `.bmat` names,
    so an older map in the other format left beside it is not shipped. Delete it when you
    re-import.
  - The web runtime decodes any image the browser does (PNG, JPEG, WebP, AVIF), and every map
    becomes RGBA8 plus mips on the GPU. A smaller file shortens the download; it does not save
    GPU memory. There is no GPU-compressed texture path (KTX2/Basis).
  - `tests/mesh_compiler_maps.py` (ctest `mesh_compiler_maps`) checks the names, the lossless
    round trip, the lossy base, and that the `.bmesh` does not change.
- **`cast_shadows`**: `false` when the glTF material is **transparent** (`alphaMode`
  `BLEND`, `KHR_materials_transmission`, or a material **named** like glass, since kits often
  export glass opaque) or **emissive-dominant** (emissive factor × strength over about 0.5 in
  luminance, across at least half the surface: a flame part, not a lamp base whose texture
  glows in one corner). The log names each one, and `"cast_shadows": true` in the .bmat
  overrides it.
- **The source's own .bmat keys**: a material's glTF `extras` (Blender: the
  material's custom properties) may carry `emissive_sky`, `cast_shadows`, `wrap`, `uv_scale`,
  `atlas` and `atlas_pad`, and `sheen`, `sheen_tint`,
  `clearcoat` and `clearcoat_roughness`. Each is checked by type and range, and then taken over what was
  inferred. So a re-import keeps what the art set: a translucent pane's `emissive_sky`, a pane
  that should cast a shadow after all. Other extras are ignored, and an invalid value is reported
  and skipped. Verified by `tests/bmat_extras.js` (node, no browser).

A model with one node and one material comes out byte-for-byte as before.

### Editor

Assets ▸ **New Material** makes `material_N.bmat` and opens the material editor: colour
swatches, map pickers (the project's images), sliders, UV scale, variants, atlas — live in the
viewport; **Save** writes the file, **Assign to selection** sets `MeshRenderer.material`
through the op protocol (undoable). Click a material to edit it; drop one on an object to
assign it.

### Shipping

`publish_project.js` stages every `.bmat` and the maps it names into `published/assets/`
and lists them in `index.json` (`materials`, plus `lighting_model` / `lighting`).
`build_game.py --materials` embeds them (`BLISS_EMBEDDED_MATERIALS`, the maps as data: URIs
in `BLISS_EMBEDDED_TEXTURES`) and inlines `rhi_lighting.js`; the server passes the
project's materials on every build. `build_game.py` carries `lighting_model` and `lighting`
from `project.json` into the page.

## The frame (advanced)

`shell/rhi_lighting.js`, WebGPU only:

1. **shadows** — the sun's 3 cascades (depth32float array), then a cube for each light
   holding a shadow slot, **only when its slot is dirty**. The C++ list
   (`shell/render_lights.inc`) hashes each slotted light and every shadow caster in its reach
   each frame; a still room redraws nothing, one object carried past a light redraws that
   light's cube. "In its reach" is the caster's own bounding sphere (the shell hands each
   mesh's to the engine, `bliss_render_mesh_bounds`), so a 20 m floor or a tall cabinet counts
   wherever its origin is. A spot draws only the faces its cone reaches. **Every instance** is
   culled per pass (view, cascade, cube face) by its bounding sphere, and the survivors are
   drawn from one compacted buffer (Big rooms).
2. **clusters** — a compute pass bins lights into 16×9×24 froxels (log depth from 0.5 m to the
   drawn room's far side, between 10 m and 250 m; 250 m with no room fit), up to **127 lights
   per froxel** (a lower cap before). A froxel that overflows drops lights by list order. At
   most 256 point/spot lights a frame survive the C++ side's cull to the view.
3. **ambient occlusion** — when `ssao` is on: a depth-only prepass of the opaque view, a
   half-resolution AO pass and its blur (▸ Ambient occlusion). The scene then loads that depth.
   The prepass also runs alone in a dense view (▸ Depth prepass).
4. **scene** — 4× MSAA into rgba16float: wrapped diffuse, a modest GGX lobe, the cluster's
   lights with 4-tap cube PCF, the sun with 4-tap cascade PCF, hemisphere ambient + bounce,
   the simple model's rim kept as a soft sheen, emissive, exponential fog.
5. **light shafts and beams** — their own half-resolution passes, when the sun has shafts or a
   spot light has a beam (`docs/atmosphere.md`).
6. **post** — bloom, exposure, ACES-fit tone curve, sRGB out. World sprites draw over it as in
   the simple model.

GPU pass names in the Performance capture: `gpu.shadow_sun`, `gpu.shadow_cube`,
`gpu.cluster`, `gpu.ao` (the depth prepass, AO pass and blur, when `ssao` is on), `gpu.scene`, `gpu.shafts`,
`gpu.bright`, `gpu.blur_h`, `gpu.blur_v`, `gpu.composite`, `gpu.outline` (when something is outlined).

### Ambient occlusion
A room's ambient and bounce fill used to reach every surface alike, so a prop's foot sat on its
support as if pasted there and the angle of a wall and floor read flat. **Screen-space ambient
occlusion** darkens the ambient where geometry crowds it:

- **Far from the origin.** Its world points are rebuilt from depth relative to the frame's origin point (the inverse of the
  camera-relative projection, ▸ Far from the origin), not in world coordinates. Rebuilt from the plain inverse, a room
  kilometres out got its points rounded to about a millimetre in float32, which tilted the normals of a flat wall in steps
  and drew sharp vertical bands of false occlusion on it, floor to ceiling.

- **The passes.** When it is on, the opaque view is drawn depth-only first (the same culled
  instances; skinned meshes are left out, so a moving figure neither occludes nor is occluded),
  and the scene pass loads that depth and draws with a less-equal test instead of clearing it. At
  **half resolution** a full-screen pass rebuilds each pixel's position and normal from the depth
  and tests 12 taps in a spiral within `ao_radius` (world metres, shrinking with distance on
  screen); a 5×5 depth-aware blur smooths it without bleeding across an edge. Two r8 targets.
- **Ambient only.** It scales the hemisphere ambient, the bounce fill and the ambient's reflection
  (`envS`/`envC`). **Lamps, the sun and emissive are untouched**: a lamp's own light in a crease
  is the lamp's shadow's business, not the AO's.
- **The floor is kept.** A region's grade sets an ambient floor (`RegionGrade`, the darkest the player
  ever sees): occlusion never takes the ambient under it, so a dark corner still reads.
- **Presets.** Graphics key `ssao` (0/1): off on **Low**, on at Medium, High and Ultra. It is the
  engine's choice, by tier (▸ Graphics quality), not a player setting.
- **Project keys.** `lighting.ao_strength` (0.8; 0 turns it off for the game, up to 2) and
  `lighting.ao_radius` (0.4 m, 0.05..2). Editor: Project Settings ▸ Lighting.
- **Not sim state.** Presentation only, never hashed.
- **Probe.** `BlissLighting.probeAO()` reads the blurred AO target back: `{ w, h, min, mean }`.

Verified by `tests/e2e_ssao.js` (Edge, the published player page):
- the floor at a box's foot is darker than open floor with AO on, and the same with it off;
- a scene lit by a lamp alone reads the same on or off (the AO touches the ambient only);
- under a grade's ambient floor the crease stays at or above the floor.

### Specular anti-aliasing
A glossy surface seen at a distance covers many bumps per pixel, and a highlight that lands on
one of them makes a single pixel blaze, then the next frame another: gilt lettering, brass rims and
a bumpy glaze **sparkle** as the camera moves. The shader now widens the roughness where the
surface turns faster than a pixel can show:

- **The normal map's spread** (Toksvig 2005): a mip-filtered normal map averages the bumps a
  distant pixel covers; the shorter that average, the wider they spread. It is steady from frame
  to frame (derivatives of the bumped normal flicker themselves, and made the shimmer worse).
- **The surface's own curvature** (Kaplanyan, Hill, Patney & Lefohn 2016): screen derivatives of
  the smooth normal, for a brass edge or a tightly rounded corner.
- Their sum is added to the roughness's square (capped at 0.18): `α' = sqrt(α² + min(2σ², 0.18))`.
  A surface seen close and flat keeps its own roughness.
- **Every preset**, no graphics key. `lighting.specular_aa` (true; false turns it off for the
  game). Editor: Project Settings ▸ Lighting ▸ Specular anti-aliasing.

Verified by `tests/e2e_specaa.js` (Edge): a glossy metal floor with a fine normal map tiled 30
times, under a lamp, at a grazing angle. With it on, a turn of a fraction of a pixel changes the
far floor at least 25% less (measured 0.344 → 0.220), its hot pixels halve (3382 → 1615), and the
near floor and the mean brightness stay close.

### Depth prepass
The ambient occlusion needs the view's depth before the scene is shaded, so it draws the opaque view
depth-only first and the scene pass then tests less-equal against it: **each pixel is shaded once**,
however many surfaces overlap it. A wall of small props, a row of racks seen end-on or a furnished gallery is
overdrawn many times, and where shading is costly (lamps with shadows, a weak GPU) that one-shade rule
saves far more than the extra geometry pass costs. So the prepass also runs **on its own**:

- `lighting.depth_prepass`: `"auto"` (the default) runs it when the view holds at least
  `lighting.prepass_instances` instances (1,000); `true` always; `false` never (the AO
  still draws it when it is on). Editor: Project Settings ▸ Lighting ▸ Depth prepass.
- Skinned meshes are left out of it and shade as before. The picture is the same with or without it
  (`tests/e2e_ssao.js` checks this).
- Its time is in `gpu.ao` (with the AO passes when those run). `BlissLighting.stats.prepass` says
  whether it ran this frame.

Measured by `tests/perf_ssao_books.js` (the bighall fixture, 3,000 small props then 50,000; three views;
24 shadowed lamps, shafts; small casters 0.3). Five interleaved rounds, each configuration compared with
the same round's all-off, the GPU's own pass timestamps tagged to the configuration that drew them.
The run was on the laptop's **integrated GPU** (AMD RDNA2, the one headless Edge is offered while the
discrete one sleeps): the Low preset's class of machine. 1280×720:

| small props (in view) | all off | depth prepass alone | SSAO (its prepass + AO) | specular AA |
|---|---|---|---|---|
| 3,000 (2,200–2,800) | 47–54 ms | **−17 to −21 ms** (−40%; the prepass 0.7–1.1 ms) | −13 to −18 ms (the AO passes 4–4.5 ms more) | −0.4 to +0.5 ms |
| 50,000 (37,000–44,600) | 161–194 ms | **−110 to −139 ms** (−70%; the prepass 5.5–6 ms) | −104 to −133 ms | +0.2 to +1.7 ms |

The scene pass itself falls from 39–46 ms to 20–25 ms at 3,000 props, and from 153–187 ms to 37–42 ms
at 50,000. Specular AA stays within the noise at any prop count. (A first, untagged run read the
asynchronous timestamps against the wrong configuration and is not used.)

In a large indoor scene from a real project (the one of ▸ Measured — the densest rooms, per preset,
same region letters), on the same integrated GPU, by the method of ▸ What they cost below (the page's
loop held, wall time with the GPU drained, the configurations alternated three times, medians):

| preset (3D picture) | region | all off | prepass alone | SSAO (prepass + AO) |
|---|---|---|---|---|
| Low (640×360) | B | 30.5 ms | −13.5 ms | −12.1 ms |
| Low | D | 12.7 ms | −3.5 ms | −2.0 ms |
| Low | E | 44.6 ms | −4.5 ms | −1.5 ms |
| Medium (960×540) | B | 46.2 ms | −8.5 ms | −15.5 ms |
| Medium | D | 84.0 ms | −12.9 ms | −24.7 ms |
| Medium | E | 52.1 ms | −17.3 ms | −0.2 ms |

These regions hold a few thousand instances in view, and the prepass alone is faster in every one of them
(Low −7 ms on average, a quarter of the frame). On the discrete GPU the whole SSAO, prepass included,
cost +0.13 to +0.23 ms (▸ What they cost). So the auto threshold is low, **1,000 instances in view**:
Low, where SSAO is off, still gets the prepass in any furnished room. A project that measures otherwise
sets `prepass_instances`, or `depth_prepass` false.


### What they cost — measured in a large indoor scene

The same scene in headless Edge at 1280×720, the player in four of its densest
regions, each preset's own render scale. The draw alone (the page's loop held, the GPU drained), 60
frames back to back, two runs, best kept, the four configurations alternated three times within a
preset and the median kept. The same machine as ▸ What the new shading costs (frames there are
1.1–1.9 ms here, so a tenth of a millisecond is real but small).

| preset (3D picture) | frame, both off | + SSAO | + specular AA | both |
|---|---|---|---|---|
| Low (640×360) | 1.40 ms | +0.23 ms (off by default) | +0.08 ms | +0.18 ms |
| Medium (960×540) | 1.46 ms | +0.15 ms | −0.01 ms | +0.09 ms |
| High (1280×720) | 1.51 ms | +0.13 ms | +0.02 ms | +0.16 ms |
| Ultra (1280×720) | 1.54 ms | +0.13 ms | −0.02 ms | +0.15 ms |

- **SSAO costs about 0.1–0.25 ms**, roughly 10% of these frames. It does not fall with the render
  scale (Low's quarter of the pixels costs as much), so it is most likely the depth prepass, which
  is per instance (not timed apart). The AO and blur passes are half resolution. Low leaves it off.
- **Specular AA is free**: within the run-to-run noise at every preset (a few more operations a pixel, no extra pass).
- In this scene, at `ao_strength` 0.8 and `ao_radius` 0.4 (the engine's defaults), the occlusion is
  real but faint. Its blurred target averages 0.98 over a room, and the picture moves only one to
  three grey levels: the lamps and the sun carry most of the scene's light, and they are never
  occluded. At **1.5 and 0.6 m** the backs of the racks, the furniture's feet and the gap under a
  fallen prop read as grounded, and the cost is unchanged (the same taps). Raise both for dense,
  lamp-lit interiors.


### Far from the origin: camera-relative projection

A world position is float32 on the GPU. Kilometres from the origin it is rounded to half a millimetre, and
the view-projection times it (a sum of kilometre-sized products that cancel to a few metres) loses the
centimetres two faces' depth order turns on. A wall panel 12 mm proud of its plaster flickered through it in a
room 7.75 km out. So every pass projects relative to a point near the eye:

- **The origin:** the eye snapped to 64 m (`ORG_SNAP`), so it seldom moves. The shell's `S.org`, the same for
  both lighting models and the outlines drawn over them.
- **The matrices:** the CPU makes view-projection × translate(origin) in float64 (`shiftM`), and the same for
  each sun cascade and each cube-shadow face.
- **The shaders** project `(iPos − org) + the vertex's offset`, never the world position whole: the mesh pass
  and its depth prepass, the shadow passes, particles, decals, the outlines' mask and the WebGL2 fallback.
- **The mesh pass's position varying** is relative too, so its screen derivatives (a face's own normal, the
  normal map's frame) are not those of a position rounded to half a millimetre. Shading adds the origin back
  where it needs a world position (the eye, the lights).
- **Everything else stays in world space:** the lights, fog, the regions and the CPU's culling.
- **Measured** by `tests/probe_far_depth.js` (node, float32 emulated, with and without fused multiply-add, a
  24-bit depth buffer). With a panel 12 mm proud of a wall, the old projection flips the depth order in 14.5% of
  samples at 7.75 km and none here. With a 1 mm gap it flipped in 0.9% at 250 m and 16% at 1 km; the
  camera-relative projection still never flips.
- **No save or scene changes:** rooms stay where they are; only the drawing changed.

### Bloom

Both models bloom, with no project setting: a bright pass, a 9-tap blur across and then down
at quarter resolution, and the composite adds it back.

- **Simple model:** what is brighter than 0.55 in the 8-bit image blooms, added ×1.15 before a
  soft tone curve.
- **Advanced model:** the HDR image's brightest channel above 0.9 blooms (capped at 16), added
  ×0.8 before exposure and the ACES curve. A flame or an emissive surface above white blooms;
  a lit wall does not. Raise `emissive_strength` to make a material bloom.
  An infinite or NaN pixel does not bloom: it stays one black pixel, which is a shader bug to fix.

### Budget — measured

`tests/fixtures/projects/candlelit` ▸ reading_room: 32 point/spot lights (25 ask for
shadows, 4 get cubes), a moon with cascades, 7 materials, 128 objects; 1920×1046, 4× MSAA.
GPU throughput (40 frames submitted, then the queue drained; WebGPU timestamps read as 0
in this browser build):

| | ms / frame |
|---|---|
| simple model, same scene | 0.27 |
| advanced, cubes cached (the normal case) | 0.62 |
| advanced, all 4 cubes (24 faces) redrawn every frame | 0.69 |
| CPU (engine frame + light list + encoding) | 0.19 |

Measured on a mid-to-high-end **laptop** GPU — well above the "mid-range" target. A mid-range
part (GTX 1650 / RTX 3050 laptop / recent iGPU) is roughly 5–10× slower in fill rate, which
puts this scene at about 3–7 ms: inside 16.6 ms with room, but **not yet measured on such
a GPU**.

## Big rooms

The scale target is rooms of 2,000 sq ft (~186 m²) and more, several floors with galleries and
mezzanines (`docs/regions.md`, `docs/scale.md`). They are distant locations
joined by portal doors, and only the occupied room simulates and renders. **What is awake** is
the physics side's regions (`docs/regions.md`). This section covers **rendering inside the
awake room**, in the advanced model.

### The contract with regions — "dormant = not drawn"

Regions decide what is **emitted**; the renderer culls what was emitted. The advanced model
sees only the C++ buffers: `bliss_render_instances`, `bliss_render_lights`,
`bliss_render_emitters`, `bliss_render_decals`, `bliss_render_env` and the Atmosphere. Every
one of them skips entities that fail `g_entities.active_world(e)`. Environment takes the first
active one, so each room may carry its own Environment. A dormant room whose entities fail
that test therefore has no meshes, lights, shadows, particles, decals or sky. Everything below
then works on the awake room:

- the **room fit** (the sun's cascade and the cluster depth) uses the box around every
  emitted shadow caster — the awake room. Two rooms awake at once (a portal crossing, rooms
  250 m apart) make a box too big to fit, and the fit switches itself off: plain view slices.
- **cube shadows survive a round trip**: a light that drops out of the list (dormant) keeps
  its slot until a nearer light needs it, and its map is still good if nothing in its reach
  moved. Don't invalidate shadows on wake; a scene load or unload already does.

### Culling and levels of detail

- **Per-instance culling, per pass.** Each frame every instance gets a world bounding sphere
  (the mesh's box centre and radius, turned and scaled). The view keeps those inside the
  frustum and bigger than `cull_pixels`. Each sun cascade keeps the casters inside its box,
  each redrawn cube face the casters within the light's reach on that face's side. The
  survivors of every pass are copied into **one compacted instance buffer**, uploaded once,
  and each pass draws ranges of it. Before, the unit was the draw command, and 3,000 props
  can share one (mesh, material) bucket.
- **Levels of detail.** A mesh `X` with meshes `X_LOD1`, `X_LOD2` … draws level *n* while its
  bounding sphere covers less than 12 % / 5 % / 2 % / 0.8 % / 0.3 % of the screen's height
  (× `lod_bias`). The level is picked once a frame from the camera; the shadow passes draw the
  same level. Every level uses level 0's texture and the object's material. The importer
  makes the meshes from a kit's `*_LOD1` nodes. The simple model always draws level 0.
- Presentation only: nothing here is hashed or reaches the sim, and each peer picks its own
  levels.

### Shadows in a hall

- **More shadowed lights, cached.** A light on a gallery that casts no shadow lights the
  floor below **through the deck**. So the budget goes to 32 (`shadow_lights`), at a smaller
  `cube_size`: 24 at 256 is 37.7 MB. Slots are kept per light, least recently seen evicted
  first, and a map is redrawn only when the light or a caster in its reach moved.
- **`shadow_updates` a frame.** At most that many cube maps are redrawn in one frame, a
  never-drawn slot first, then the nearest stale one. A stale map keeps its old shadow for the
  frame or two it waits; a map not drawn yet reports no slot (the light is unshadowed until
  its turn), never another light's old map. The hash per slot sums one 64-bit hash per
  caster, made once a frame; it used to run FNV over every caster in reach for every slot,
  which cost 1.2 ms of wasm a frame at 24 slots and 3,000 casters.
- **Room-fitted cascade.** A cascade whose slice of the view is bigger than the room covers
  the room instead, from a fixed centre and size (no swim as the view turns), takes the
  rest of the view's depth, and the cascades after it are not drawn. In the 19 × 10 × 7.5 m
  hall that is 2 cascade passes instead of 3, and a texel of 1.2 cm at `cascade_size` 2048.
  **Light shafts** march to the room's far side, not past it.
- **Galleries.** Sun: the deck is a caster like any other, so the room-fitted cascade lays
  its shadow on the floor below. Point and spot lights: only a shadowed light respects the
  deck, so give the lights on and under galleries `shadows` on and enough `shadow_lights`. The
  `bounce` fill is unshadowed by design and does leak a little through decks; keep it low
  (0.1–0.25) there.

### Measured — `tests/e2e_bigroom.js`

The fixture `tests/fixtures/projects/bighall` (built by `make_bighall_assets.py` and
`build_bighall.js`): a 19 × 10 m hall (190 m²), 7.5 m high, a U-shaped gallery at 3.5 m on
columns, 18 racks holding **3,000 small props** (three prop meshes with `_LOD1`, 16
variants of one material), **60 lights** (40 small flickering point lights and 8 lamps that
all ask for a shadow, 24 shadow slots at 256², 12 unshadowed spots), and the evening sun
through five windows with light shafts (24 steps). 3,158 mesh instances, 1920 × 1080, 4×
MSAA, Edge 158, a mid-to-high-end laptop GPU. GPU = WebGPU timestamps (Edge reports them only with
`--enable-dawn-features=allow_unsafe_apis --enable-webgpu-developer-features
--disable-dawn-features=timestamp_quantization`; without them every timestamp reads 0).
"Before" = every instance in every pass at level 0 with no room fit, the renderer before
per-instance culling.

| view | | GPU ms | of it: scene / sun cascades | instances drawn | triangles | shadow-pass instances | lights in view, froxel max |
|---|---|---|---|---|---|---|---|
| the hall from the west door | before | **3.56** | 3.37 / 0.14 | 3,158 / 3,158 | 151,560 | 9,354 | 60, 37 |
|  | after | **3.24** | 3.09 / 0.08 | 2,722 / 3,158 | 37,608 | 4,252 | 60, 37 |
| along the gallery | before | **4.54** | 4.33 / 0.16 | 3,158 / 3,158 | 151,560 | 9,354 | 57, 37 |
|  | after | **4.11** | 3.97 / 0.09 | 2,005 / 3,158 | 30,972 | 5,141 | 57, 37 |
| at the windows (racks behind) | before | **1.87** | 1.75 / 0.08 | 3,158 / 3,158 | 151,560 | 9,354 | 48, 30 |
|  | after | **1.86** | 1.76 / 0.06 | 9 / 3,158 | 1,116 | 3,160 | 48, 30 |
| the whole hall from the high corner | before | **3.84** | 3.68 / 0.12 | 3,158 / 3,158 | 151,560 | 9,354 | 60, 38 |
|  | after | **3.14** | 3.04 / 0.06 | 2,783 / 3,158 | 38,496 | 3,309 | 60, 38 |

CPU, as shipped: per-instance culling and compaction for every pass **0.64 ms** a frame (3,158
instances), the C++ light list with 24 shadow slots **0.20 ms** (1.2 ms before its hash was
reworked). The editor's whole frame (sim, light list, culling, encoding, its own overlays; back
to back with the GPU drained) runs at 116–189 fps in every view.

One setting at a time, the hall view, as shipped (GPU ms):

| | GPU ms | |
|---|---|---|
| as shipped | 3.15 | 24 shadowed lights at 256², shafts 24 steps |
| room fit off | 3.12 | the cascades as view slices |
| LOD off | 3.69 | level 0 everywhere |
| culling off | 3.16 | every instance in every pass |
| no light shafts | 2.02 | shaft_steps 0 |
| shafts 12 steps | 2.69 | shaft_steps 12 |
| 8 shadowed lights | 2.88 | shadow_lights 8 |
| no shadowed lights | 2.79 | shadow_lights 0 |
| cube shadows 512 | 3.21 | cube_size 512 |
| 100 lights hall | 3.39 | 40 more shadow-asking point lights; froxel max 51 (cap 127), mean 26.3 |
| 100 lights overview | 3.20 | 40 more shadow-asking point lights; froxel max 54 (cap 127), mean 20.9 |
| 100 lights, 32 shadowed | 3.43 | 40 more shadow-asking point lights; froxel max 51 (cap 127), mean 26.3 |

Read it this way: on this GPU the hall is **pixel-bound**, not geometry-bound. The scene pass
is most of the GPU time, and of that the light shafts were the biggest share. Culling and LOD
cut the view's triangles 4× and the shadow passes' instances by half or more (the cube
faces, redrawn only when something moves, gain the most), which is worth 0.3–0.7 ms of GPU
here and more on a GPU with less geometry throughput. The knobs that move the frame on any GPU
are `shaft_steps`, the number of shadowed lights in view, and resolution / MSAA.

**Since then:** the light shafts left the mesh shader for two passes of their own
(`docs/atmosphere.md` ▸ Light shafts): a half-resolution march (a quarter of the pixels) and a
depth-aware composite, which also removed the fine grid their unfiltered jitter left on sunlit
surfaces. Their timestamps are `gpu.shafts`. The shaft rows above are from the old per-pixel
march and **have not been re-measured** with the bighall suite: the machine was locked when
the change was tested, and Edge then rendered at a fraction of the GPU's speed (the "before"
mode, unchanged code, read 126 ms instead of 3.6 ms), so no timing from that run means
anything. Re-run `tests/e2e_bigroom.js --alternate` on an unlocked machine. (`tests/perf_beam.js`
later read `gpu.shafts` at 0.25 ms in the same hall with 24 steps: `docs/atmosphere.md` ▸ Beams.)

### Small props at scale
A large indoor scene can hold about 18,000–35,000 small props, about 1,000 a region, and test scenes
reach 50,000. Each prop is a MeshRenderer: one of a few meshes, one material per region, its look a
variant (and its trim and number plate material regions, above). What keeps that cheap:

- **Instancing.** Every object of one mesh + material is one instanced draw, its variant and
  colour per instance. 50,000 props on three meshes draw in about 55 calls, the same as 3,000.
- **Culling.** A dormant room (regions, docs/regions.md) is not emitted at all: the large
  indoor scene with 45,000 extra props spread over its regions emits only the awake region's 2–3,000, and
  the instance build, which still steps over every MeshRenderer, stays at 0.1–0.25 ms. In the awake room,
  each instance is culled per pass, as above.
- **Copies by runs.** The survivors of each pass are copied into the compacted buffer a run of
  consecutive instances at a time (a row of props in one bucket is one copy), not 16 floats at a
  time. At 50,000 props in view the renderer's JS went from 12.7 ms to 5.5 ms.
- **Small casters** (`lighting.small_caster`, metres, 0 off; `small_caster_reach`, 1.5). A caster
  whose bounding radius is under `small_caster` casts **no sun shadow**, and into a lamp's cube
  **only within `small_caster_reach` of the lamp**. A small prop's shadow inside a rack is the
  rack's own; the sun sees the rack. A candle on a board still throws the props beside it. The
  C++ light list counts the same casters for a cube's "is it still good?" test, so a prop moved
  across the room redraws no lamp's cube it does not reach. **0.3 suits an interior dense with small props**:
  it takes the props (radius 0.15–0.26 m there) and leaves furniture.
- **The light list's casters, compacted, and small casters on a grid.** The cube-dirty test walks a
  list of the casters, not every instance, once per shadowed light. With `small_caster` on, the small
  ones go into a coarse spatial grid (1 m cells, by their origin) and each shadowed lamp looks only at
  the cells within its reach of them; a caster's hash and sphere are made the first time a lamp
  counts it. Measured in a Release build at 50,000 props: the light list 2.5–2.7 ms -> 1.7–2.0 ms with
  `small_caster` 0.3. Without small casters the grid is not built and every caster is walked as
  before; that path costs 0.3–0.6 ms more than it did at 50,000 casters (3.8–4.1 ms) and about 0.1 ms
  at 3,000: the price of sorting the casters each frame.
- **Draw buckets** are found through a small hash table, not a search over up to 256 buckets per
  instance.

**Measured: 50,000 small props in ONE awake hall** (`tests/e2e_books.js`: the bighall fixture and 47,000
more in tall double-sided stacks, 1920 × 1080, 24 shadowed lights, Edge, a mid-to-high-end laptop
GPU; ms):

| | instances | draw calls | instance build | light list | renderer JS | GPU | frame |
|---|---|---|---|---|---|---|---|
| 3,000 props | 3,158 | 46 | 0.12 | 0.27 | 1.5 | 1.9 | 2.1–2.6 |
| 50,000 props, before the culling and batching work | 50,158 | 55 | 1.8–2.4 | 4.1–4.6 | 11.6–13.2 | 6.6–8.1 | 19–23 |
| 50,000 props | 50,158 | 55 | 1.6–1.8 | 3.7–4.2 | 6.4–7.1 | 7.0–8.3 | 12.7–14.8 |
| 50,000 props, `small_caster` 0.3 | 50,158 | 36–55 | 1.6–1.8 | 3.0–3.2 | 4.4–5.2 | 6.4–8.1 | 10.8–12.3 |

With small casters, a full redraw of every shadow map draws 5,301 instances instead of 269,430.

**Measured: the large indoor scene with 45,000 more small props** (spread over its 32 regions,
`small_caster` 0.3), three of its densest regions (the letters of the tables above), the draw alone (the
sim held; ms):

| preset (3D picture) | region | instances emitted | in view | draw calls | instance build | light list | renderer JS | draw |
|---|---|---|---|---|---|---|---|---|
| Low (960 × 540) | B | 3,224 | 873 | 436 | 0.11 | 0.09 | 0.90 | 2.0 |
| Medium (1440 × 810) | B | 3,224 | 947 | 440 | 0.13 | 0.11 | 1.03 | 2.4 |
| High (1920 × 1080) | B | 3,224 | 1,032 | 441 | 0.25 | 0.22 | 2.06 | 4.1 |
| Ultra (1920 × 1080) | B | 3,224 | 1,032 | 442 | 0.21 | 0.19 | 1.76 | 3.6 |
| Low | A | 3,165 | 466 | 369 | 0.11 | 0.10 | 0.79 | 1.6 |
| High | A | 3,165 | 501 | 375 | 0.25 | 0.25 | 1.81 | 4.2 |
| Low | D | 2,640 | 311 | 352 | 0.14 | 0.17 | 1.02 | 2.5 |
| High | D | 2,640 | 375 | 353 | 0.15 | 0.16 | 1.15 | 2.8 |

- **The draw-call budget is the buckets, not the props.** 350–440 calls a frame at every preset,
  every pass counted (the view, the cascades, the cube faces redrawn). That is the scene's meshes ×
  materials × levels of detail, three renderers per prop as measured (cover, trim, plate). Merging the prop
  into one mesh with material regions takes the trim's and the plates' buckets out. Keep the awake region
  under about 600 calls.
- **The awake region's prop count is what costs**: about 0.1 µs of renderer JS a prop at 50,000 (with
  small casters), and the GPU's pixels. The regions above are 1–2 ms of renderer JS at High. The
  scene's total does not matter.
- The 50,000-prop table above was measured with the test build (`-O1`); a Release build's C++
  parts are a little faster (the light list 3.2–3.8 ms without small casters, 1.7–2.0 ms with).
- Not done: every caster is still sorted once a frame (about 1 ms at 50,000 in one room); only
  change tracking per caster would avoid that. There is no occlusion culling: a stack behind a
  stack is drawn (the GPU's depth test discards it).

### Occlusion — measured, not needed
There is no occlusion culling: an instance in the view's frustum is drawn even if a rack hides
it. Whether that costs anything was measured before building one. **The occlusion probe**
(`BlissLighting.probeOcclusion()`, a measuring tool): on the next frame every instance the view
drew is drawn again alone, with an occlusion query against the finished depth, and those with no
sample passing are the hidden ones. `BlissLighting.setDebug({ visibleOnly: true })` then draws only
the seen ones (the camera still), so the frame can be timed with and without what is hidden.

The bighall fixture in Edge (a Release build, a mid-to-high-end laptop GPU; each preset's resolution and
lighting settings, `small_caster` 0.3), three views. GPU ms, everything in view -> only the seen:

| | Low | Medium | High | Ultra |
|---|---|---|---|---|
| **6,000 props** (3,000 on the walls, 3,000 in four stacks): 3,100–5,800 in view, 12–48% seen | 0.64–1.14, saved −0.02–0.10 | 1.37–2.84, saved −0.26–0.04 | 2.48–5.29, saved −0.50–(−0.04) | 2.92–6.71, saved −0.47–(−0.04) |
| **50,000 props** (58 tall double-sided stacks): 37,000–44,700 in view, 6–22% seen | 1.47–2.01, saved 0.26–0.64 | 3.28–3.93, saved 0.43–1.19 | 6.28–7.37, saved 0.70–2.46 | 7.08–8.13, saved 0.80–2.45 |

- **In a room of a few thousand small props, hidden geometry costs nothing measurable**, even when
  80–90% of it is hidden: the depth test throws a hidden fragment away before it is shaded, and the
  vertices are few. The frame's GPU time is the pixels that are seen.
- **Only 50,000 props in one hall** costs something, at most 0.6 ms on Low and 1.2 ms on Medium
  here; a room is never that (the large scene's regions hold 1,000–3,000 props, and a dormant region is not
  drawn at all).
- So no occlusion culling is built: below the 2 ms on Low or Medium that would pay for one. If a
  room ever holds tens of thousands of drawn things, the cheapest fix is a coarse room-cell
  visibility list (which stack cells a cell can see), not a Hi-Z pass.

## Texture streaming

A level of many rooms can carry a variant material per room per prop mesh, each with dozens of
base, normal, ORM and emissive layers. The shells used to fetch every layer of every material
at boot: about 1,400–2,100 image requests at once for a real multi-room project. Edge refused
hundreds of them (`net::ERR_INSUFFICIENT_RESOURCES`, "20 of 24 orm layers failed to load"),
and most objects drew without their images. It was intermittent, depending on how fast the
requests drained. Both shells now stream:

- **One queue for every image** (`rhi_lighting.js`). At most `texture_fetches` (6) are in flight
  at a time. The rest wait their turn by priority: the base maps of what is on screen this frame,
  then of everything else in the awake rooms; then those rooms' other maps, on screen first; then
  the rooms one portal away, base maps first. So a drawn room has its colours all round before
  anything in it gets its detail (2026-12-16). A refused, dropped
  or overloaded request (no status, 408, 429, 5xx) is retried with backoff, up to five times.
  A 404 is not retried. A layer that still fails keeps its place, filled from the first good
  image so later variants do not slide, and the warning names the file.
- **Decoded in a worker** (2026-12-17, `decode_worker`). Entering a room, most of a slow frame's
  extra time was the page's own tasks between frames while 20-37 MB of maps a frame landed: the
  decoder's frames copied out as bytes, and the promise work around them. One worker now does the
  decode and the copy (RGBA bytes, the YUV planes of a JPEG or lossy WebP, or an ImageBitmap where
  the browser gives no bytes) and sends the result back by transfer; the page gets the same images
  as before. What is decoded next is still the page's choice: the worker is handed one map per free
  decode slot (`texture_decodes`), so a priority changed while bytes wait still counts. A closed
  image's bytes go back to the worker's pool. A browser with no `ImageDecoder` in a worker, or a
  worker that fails, leaves the page to decode as before. `BlissLighting.streamStats().imagePath.worker`
  counts the maps done, failed and in flight.
  The worker's memory is the app's: `BlissDiag.appMemory()` counts it among the caches
  (`lighting.decodeWorker`). That is its buffer pool, up to 64 MB, as of its last reply plus what was given back since,
  and the files sent to it and not yet answered. The page's own pool is `lighting.bufPool`.
- **Only what a drawn room uses.** `bliss_render_material_wants` (C++, `shell/render_stream.inc`)
  lists the materials of every MeshRenderer (its `material`, else its mesh's own `.bmat`) and
  Decal:
  - priority 0: in a room that is drawn (awake, or under no Region);
  - priority 1: in a dormant room one engine `Portal` away, or a room the game names with
    `world_render_prefetch_region(region, on)` (for games whose doors are their own components).

  A shell asks for the list every 8 frames, or every 150 ms when frames are slow. A material is fetched the first time it is wanted,
  and released (its GPU textures destroyed) once nothing has wanted it for
  `texture_release_s` (30 s). Until its images arrive, a material draws with its colours and
  no maps.
- `loadMaterial(name, def, urlFor)` only registers a material now. `{ eager: true }` fetches at
  once and never releases; the editor's material editor uses it for the material being edited.
  A page that never calls `BlissLighting.stream()` (a tool) fetches everything, through the
  queue. `BlissLighting.streamStats()` reports requested / loaded / retried / failed / in flight
  and what is resident. Its `view` says whether what the camera sees is in: `n` materials drawn in
  the last frame, `waiting` of them without all their maps on the GPU at the detail asked for,
  `bare` of those with no base map yet, and up to 8 `names`. To wait after a camera move, read
  `view.frame` as `f` at the move, then wait until `view.scan > f` and `view.waiting` is 0.
  Textures that belong to a streamed mesh are not counted.
- **Is the view covered?** While an opaque, full-screen UI covers the world, a game calls
  `world_view_covered()` every frame, and the page leaves out drawing the 3D view. The UI is drawn,
  ticks run and textures go on arriving. The first frame without the call draws the world again.
- **Is the view in?** A game asks `world_view_ready()` (`game/world_api.h`), for example to keep a
  title up until a loaded game can be shown. True: the frames just drawn had every mesh the camera
  sees, and the base map of each (the material's, or the mesh's own texture where the material
  names none). Sharper levels and the other maps may still be coming.
  - Ask every frame while waiting. The page judges a frame only while the game is asking, and it
    takes three good frames running to say true.
  - It is false while a scene load, a `world_deserialize` or a `world_snapshot_restore` is waiting,
    and after one lands or the camera jumps (1 m or 15 degrees between frames), until the new view
    has been judged.
  - Only what the loader wants now counts: the meshes of the rooms that are drawn, at priority 0.
    After a load the page first waits for a tick, so the right rooms are awake, and for the
    loader's next look. A mesh nobody asks for is never waited for; `BLISS_VIEW.unasked` names one
    that was drawn all the same.
  - A mesh that has not arrived has no known size, so it counts wherever it stands in those
    rooms. A file that failed, or that no index names, is not waited for. A slow one is: give up
    after a few seconds.
  - Decals, sprites and particles are not counted.
  - Native shells, the editor and the WebGL2 fallback answer true.
  - `BLISS_VIEW.why` in the page names the first thing the last judging missed.
- **Are the regions in?** `world_regions_ready(&done, &total)` asks the same of everything the drawn regions
  want, whichever way the camera looks: a player let in will turn round. It counts meshes and
  materials (a material is in with its base map, and those of its regions), so a game can show
  progress. The counts are 0 until the first judging after a load. A file that failed, or that no
  index names, is not waited for. Ask every frame, and give up after a while.
  `BLISS_REGIONS` in the page has `why`, `done` and `total`.
- **Presentation only.** It reads the regions' awake flags and writes nothing back, and each peer
  loads what its own camera needs.

Measured in Edge 158:

- **`tests/e2e_texture_streaming.js`:** 10 rooms × 60 variants × 3 maps of 256 px, 1,800 images,
  published, booted in `/game.html`.
  - Before: 1,819 requests all in flight at once, 162 failed with `ERR_INSUFFICIENT_RESOURCES`,
    all 10 rooms resident.
  - After: 360 requests, at most 6 in flight, 0 failed, rooms 0 and 1 resident.
  - Room 0's images were complete after 1.03 s before and 1.06 s after.
  - The next room's images are in place 57 ms after a portal hop (prefetched).
  - A jump to an unprefetched room takes 0.4 s.
  - Rooms left behind are released after the timeout.
- **A real multi-room project**.
  - Before: 2,065 image requests at boot; 775 failed on one boot and none on the next.
  - After: 201 requests, 0 failed, at most 6 in flight.
  - Images settled after 1.9–2.1 s instead of 2.7–2.8 s.
  - Every material the awake start room draws is complete, every layer.

### One file, one fetch and one decode

Materials often name the same map (one wood's base map was named by 171 materials in one boot), so the
texture queue shares it: a map asked for while the same file is waiting, coming, or decoded and not yet
let go of joins that request or that image instead of fetching and decoding it again
(`rhi_lighting.js` ▸ `shareRequest`).

- **While it waits or comes**, every material asking is one more user of the one request. The request
  takes the best priority any user asks for. A user cancelled before the fetch starts leaves, and the
  request is cancelled only when every user has left.
- **Once decoded**, the image counts its users (`__blissRefs`). Each material closes it once its copy is
  on the GPU (`rhi_webgpu.js` ▸ `closeImg`), and only the last close lets it go. A material asking while
  it is still held gets it at once. A file named for two layers of one material is two uses: two closes.
- **Once it is gone**, the next ask fetches it anew (its bytes usually come from the browser's cache).
  No decoded image is kept any longer than before.
- `BlissLighting.streamStats()`: `requested` (every ask), `shared` (asks that joined a request),
  `reused` (asks that joined a held image), `sharing` (files shared right now).

### Mip residency
A resident material used to be uploaded whole, top mip and all, however far away its nearest use was. Now
the top levels are kept only where they can be seen.

- **Distance.** `bliss_render_material_dist()` gives the nearest use of each entry in the
  `bliss_render_material_wants` list: metres from the eye to the nearest instance's bounding sphere
  (the mesh's own, scaled; a decal's box). A mesh not described yet counts as 0 m.
- **Tiers.** With N = `lighting.mip_near` (6 m) and F = 3N:

  | Tier | Kept | Taken when the nearest use is |
  |---|---|---|
  | 0 | the whole chain | within 1.5N (9 m) |
  | 1 | levels at most 512 texels a side | within 1.15F (≈21 m) |
  | 2 | levels at most 256 texels a side | further |

- **Same pixels.** A far tier is the full chain's own lower levels. The image is decoded and the chain
  built as before, then levels k.. are copied into a texture of their size (`setMaterial` ▸ `opts.maxDim`).
  Where the sampler would have read those levels anyway, it reads the same texels. Near range is tier 0:
  exactly as before.
- **No blur on approach.** Upgrades come early: whole within 1.5N, before the player is near. Downgrades
  come late: only once the use has stayed 1.35× past the line for 10 s. A tier change keeps the old
  texture drawn until the new one lands (`opts.keep`), so nothing goes blank or pops.
- **Download.** Every tier decodes the same file, so a tier change fetches nothing new from the network
  (the HTTP cache serves it). Smaller files made at publish time would cut the first download of things
  only ever seen far, but the maps are AVIF, WebP and JPEG: making them means re-encoding lossy images,
  which is not done.
- **Budget.** `lighting.texture_budget_mb` (1024): one total for every texture resident at once, the
  materials' and the streamed meshes' own (▸ Mesh texture residency). There is no per-room cap:
  size each prop's images to the prop. Once a second, if the total exceeds it:
  materials no drawn room used in the last scan are released, oldest first; then mesh textures not
  drawn nor wanted for 2 s, oldest first, ahead of their 30 s idle release; then the farthest drawn
  materials step down to tier 2 and stay there until the player comes within 1.5N or usage falls under
  85% of the budget. A material within 1.5N is never touched.
- **Not tiered.** Pinned materials (the editor's material editor), atlases (their padding and mip cap are
  in full-image texels), and the simple model's mesh textures: the simple model looks as it did.
- **Seen in** `BlissLighting.streamStats()` (`tiers`, `texMB` = `matMB` + `meshMB`, `budgetMB`, `evicted`,
  `tierChanges`, `meshEvictPasses`), `BLISS_STREAM.meshTex.stats.budgetReleased`, and
  in the memory accounting (`BlissDiag.mem().texture`).

### The boot burst: meshes and materials

Texture streaming fixed the images. The player shell still fetched every `.bmesh` and `.bmat`
the published index names at once: 643 requests in flight for the same project, the same kind
of burst Edge refuses. `game.html` now does this:

- **The start scene first.** It loads the index, the project's actions and the start scene,
  then the assets the rooms that will be drawn use, and runs **no frame** until those are in.
  The sim still starts at tick 0; the loading screen covers the wait. That is now
  only the start rooms' assets: see *Room-by-room streaming* below.
- **Ordered by the awake rooms.** `bliss_render_boot_wants` (C++) lists each MeshRenderer's
  mesh and material and each Decal's material. It predicts which rooms will wake with the
  region boundary's own rule (held awake or dormant, else an enabled occupant inside), since no
  boundary has run before the first tick. The awake rooms' files, and their `_LODn` meshes, go
  first; everything else follows.
- **Through a queue.** A sibling of the texture queue in `rhi_lighting.js`
  (`BlissLighting.fetchAsset`, `assetStats`) keeps at most **8** in flight (fixed, not a
  project setting) and applies the same transient-retry rule. A file that still fails is named
  in a warning. The editor's loaders are unchanged. Materials registered this way are
  `{ lazy: true }`, so their images wait for `stream()` instead of being fetched because no
  frame has run yet.
- **Texture wants predict too.** Before a scene's first tick every Region still says what its
  file said, so wants built from the awake flags asked for every room.
  `bliss_render_material_wants` uses the same prediction (`bliss_render_predicted_drawn`, which
  the audio clip queue also uses). It can lead the boundary by the fraction of a tick an
  occupant has been through a door, which suits prefetching.

Measured by `tests/e2e_texture_streaming.js`, which now also gives each of its 10 rooms 30
props, each with its own `.bmesh` and `.bmat` (643 files), and fails if more than 64 requests
of **any** kind are ever in flight:

- **Before:** 643 requests in flight at once, other rooms' files mixed in from the 30th
  request, room 0's images complete at 1.9 s.
- **After:** at most 8 in flight, all of room 0's files first, 0 failed, room 0's images
  complete at 1.4 s. The sim starts at 1.37 s instead of 0.99 s, because the old boot let it
  start before the assets were in.

## Room-by-room streaming

A big level no longer fetches all its meshes, materials and clips at boot.
It fetches what the rooms around the player use.

**The rule.** `bliss_render_asset_wants` (C++, `shell/render_stream.inc`) lists every asset the
wanted rooms use:
- **Kinds:** each MeshRenderer's mesh (kind 1) and material (kind 0; with none named, the mesh's
  own `.bmat`), each Decal's material, and each AudioSource's clip (kind 2).
- **Priority 0:** a room that is drawn: awake, or under no Region.
- **Priority 1:** a room one Portal away from a drawn one, or a room the game named with
  `world_render_prefetch_region`.
- **Further rooms** are not listed.
- **In a co-op session, this player's room first** Every room a player is
  in is awake, so drawn. With `bliss_render_focus_local(1)`, which the player shell sets while a
  session is active, only the room this peer's ears are in (its AudioListener's) stays at
  priority 0 (`bliss_render_focus_region()`). The other drawn rooms move to 1, beside the near
  ones. A joiner then fetches its own room before the other players' rooms. Off: as above.

Texture streaming uses the same rooms and the same prediction (`bliss_render_material_wants`;
the shared helpers are `wants_begin` / `wants_prio`). Before a scene's first tick, the awake
rooms are predicted by the region boundary's own rule.

**What the player shell does** (`shell/game.html` ▸ `loadAssets`, `streamTick`):
- **Boot** fetches the priority-0 meshes and materials, with their `_LODn` levels, and holds the
  first frame for those alone. Priority-1 assets follow behind, in the background.
- **Every 250 ms** it asks the list again:
  - a room that has just become drawn has its assets queued at the front;
  - one that has just come one portal near, behind them;
  - clips go to the audio clip queue (`bliss_audio.js`). The scene prewarm also decodes only
    drawn and near rooms' clips; a clip further off loads when it is first played.
- **Within a priority, the biggest on screen first** (2026-12-18). `bliss_render_asset_dist` gives
  each listed mesh its nearest use, in the mesh's own units (distance over scale). The page divides
  that by the mesh's reach from the index's `mesh_info`, and the asset queue takes the meshes fewest
  radii away first: a room's walls and bookcases before the books on them. Materials keep their
  place ahead of the meshes. A mesh waiting in the queue moves when the player comes much nearer.
  The export orders each room's meshes by reach too, the largest first, so a room's first pack
  holds what fills the view.
- **Missing assets.** A mesh not loaded yet draws as nothing and casts no shadow (`glMeshFor` gives
  -1). The editor draws the placeholder cube for it instead, so an author sees what is missing. A material
  draws with its colours and no maps until its images stream in. A late mesh is drawn from the
  frame it arrives (the mesh cache, LODs and cube shadows are refreshed).
- **`window.BLISS_STREAM`** has the counts (`stats`: requested, loaded, failed, late) and
  `bootDone`, for tests and tools.
- **Without Regions** every room is drawn, so a small game still loads everything before its
  first frame, as before.

**The sim never waits.** All of this is presentation:
- the lists only read (the sim keeps world poses current; the lists update them only before
  the first tick, as boot did);
- what a peer has loaded is its own, and appears in no hash or packet;
- `bliss_smoke` ▸ "streaming" runs the same 80 ticks with every list asked each frame and
  never, and gets identical hashes;
- `tests/e2e_room_streaming.js` shows a late joiner, loading at its own pace, with the host's
  hashes.

**What a game must provide.** Rooms are Regions, and what is in a room is under it.
Adjacency comes from Portal doors. A game whose doors are its own components, which move the
player with `world_teleport`, has no Portals for the engine to read. It should name the rooms
behind the player's doors with `world_render_prefetch_region(room, true)` and release them on
leaving. Otherwise a room's assets start loading when the player walks into it.

#### Rooms ahead

`world_render_prefetch_region` names rooms, the likeliest first: the first named is fetched at priority 1,
the next at 2, and so on, all behind what the drawn rooms want. A new scene forgets them.

With `lighting.near_rooms: "first_sight"` (2026-12-17) a room near but not drawn gets only what it is
first seen with: meshes, materials and base maps. Its finer maps and sounds are asked for when it is
drawn, and a static bundle does not fetch its whole block. On one project that is 7 MB of a 33 MB room,
so several rooms can be ready at once.
- The base maps are kept small (the far tier, Mip residency) and sharpen on arrival from the same files.
- A room left keeps its finer maps for `texture_release_s`, then only its base maps while it is near.
- Over 85 % of the texture budget nothing new is started for a room ahead; over the budget its maps go
  before anything drawn is made coarser, the last named first.
- A mesh that comes for a room ahead does not redraw the lamps' shadows; they are drawn again once,
  when the room is.

**Eviction.**
- Material images are released after `texture_release_s` (30 s) unused, as before.
- Meshes stay loaded once fetched. They are small next to the images: 24 MB for a 30-room
  project's 896 meshes, packed.
- A static bundle keeps fetched room blocks under a memory budget (`docs/shipping.md` ▸ Room by
  room).

**Measured:** `docs/shipping.md` ▸ Room by room.

#### Only what the wait is for

The title and a door's black wait for the drawn rooms' meshes, materials and base maps (`world_regions_ready`). While
such a wait is on, and any of those is queued or on its way (priority 0 or less), nothing else starts (`rhi_lighting.js` ▸
`holdExtras`, 2026-12-18). A wait is the game asking whether the regions or the view are in (`bliss_regions_asked`,
`bliss_view_asked`), or the boot until its first such set is in. In ordinary play nothing is held, so the rooms ahead keep
coming while the player walks. While it holds:
- not their detail maps, not the rooms ahead, not a room one door away (both queues: priority above 0 waits);
- not a pack nobody reads from (`static_fetch.js`): on a host without Range, only a pack a waited-for file is read
  from goes out; the room blocks, the first load's other packs and the detail-map packs wait their turn;
- not a sound for a room not drawn (`bliss_audio.js`: clips of priority 1 and up).

300 ms after the last of them lands the rest goes on (`bliss:extras-free`), which leaves time for the next look to ask
for what it names. A wait held 15 s lets the rest go until the next wait begins, so a file that keeps failing holds
nothing for good. Before this, the line carried the room's detail maps, the rooms ahead and the room blocks beside
what the wait was for: 12 to 20 s of "Loading" at 25 Mbit/s for 3.7 to 12 MB of it.

**What arrived, in order:** `BlissLighting.arrivals()` (each mesh, `.bmat` and map as it landed: ms, queue, name,
bytes, priority, ms asked) and `BLISS_STATIC_API.lineLog()` (each pack or span the line carried: ms asked, ms in,
pack, bytes, how), both on the page clock. `tests/wait_only_test.js` counts the bytes before a wait ends.

#### The app's memory

The memory a game is held to is its own: what this app's code made and holds, counted by that code. The
browser's own figures are not the measure: not its process totals, and not the JS heap size
(`performance.memory`), which holds the browser's own parts too. `BlissDiag.appMemory(capMb)` gives it:
- **Categories, MB:** `wasm` (the memory reserved; it never shrinks), `gpu_textures` and `gpu_buffers`
  (what the page created), `audio` (decoded clips and those decoding), `packs` (a static bundle's whole
  packs and kept spans, `BLISS_STATIC_API.heldBytes()`), `caches` (the ArrayBuffers, pixels and images the
  page's and the engine's caches hold). A cache whose memory the page cannot reach, such as a worker's, gives its
  getter `{ offHeapBytes }` as its owner counts it.
- **`total_mb` against `cap_mb`** (the argument, else `window.BLISS_APP_MEM_CAP_MB`), with `over_cap`. With
  no cap there is no verdict. Each category's own budget (`texture_budget_mb`, the clip cache, the kept
  spans) is listed under `budgets_mb`.
- **Complete only with the hooks** (`?memdiag=1`): they count every GPU texture and buffer the page makes.
  Without them, `gpu_textures` is the materials' and meshes' textures alone, `gpu_buffers` is 0,
  `complete` is false, and `uncounted` says what is missing. A check of memory runs with the hooks.

`BlissDiag.mem()` and `tools/diag/mem_walk.js` set this beside the browser's process figures, to find what
the app does not account for. That is a diagnosis, not the measure.

### Mesh texture residency
A streamed mesh's own texture (the one in its `.bmesh`, which the simple model draws and the advanced model
reads for a mesh with no material) is released once the mesh has been neither wanted by a room (prio 0 or
1, the same list materials follow) nor in the draw list for 30 s, and fetched again (the `.bmesh`, an HTTP-cache
hit) as soon as a room wants it or the draw list draws it; meanwhile it draws white, as one whose texture has
not arrived. Its geometry stays. Before this, every mesh texture made stayed for the whole session: a 44-minute
walk grew them from 154 to 552 MB. `window.BLISS_MESH_TEX_IDLE_MS` sets the 30 s (0 = never
release); `BLISS_STREAM.meshTex.stats` counts what was released and reloaded. WebGPU only; meshes embedded in
a single-file page are never released.

## No one-time hitches
Three kinds of work used to land, all at once, in whatever frame first needed them:

- **Pipelines compiled on first use.** The advanced model's pipelines were created on the first
  frame that drew it. The particles' and decals' pipelines were created on the first frame that
  had an emitter or a decal. A pipeline created at that moment stalls the frame on a cold shader
  cache: measured 100 ms to over 1 s on first use.
- **Texture uploads in the promise that delivered the image.** That meant one copy plus one
  render pass per mip level, per variant layer. A room's images arrive dozens at a time, so one
  frame could take all of them.
- **Cube shadows redrawn wholesale.** Every mesh and every texture that landed called
  `invalidate()`, which marked every cube shadow dirty. The redraws were capped by count
  (`shadow_updates`) but not by how much geometry each one covered.

What the engine does now:

1. **Every pipeline compiles asynchronously, at device start.** `rhi_webgpu.js` calls
   `BlissLighting.prewarm(S)` when the device comes up. For an advanced project (or when
   `setModel` turns advanced), `init()` makes every resource and asks for all 18 pipelines with
   `create*PipelineAsync`: the mesh, shadow, skinned, sky, post, shaft, particle and decal
   pipelines. Until all are in, `init()` returns false and the shell draws the simple model. In
   practice they are ready long before the loading screen goes: 250–370 ms on the test
   machine, under a boot of several seconds. For a small game whose boot is shorter than that,
   the player page keeps the loading screen up until they are in (`lightingReady`, 4 s at most),
   so its first frames are never the simple model's. The editor draws the simple model for those
   few hundred milliseconds instead, and `tests/lib/open_project.js` waits for them. The mip blit
   pipeline is made with the device too.
   `BlissLighting.pipelines` says how many were asked for, how long they took, and whether they
   are ready.
2. **The upload queue.** A landed image becomes a job: its copy and its mip chain, one job per
   variant layer. `render()` runs jobs for at most 3 ms of each frame, and always at least one,
   so the queue always moves. While no frame is drawing (the loading screen), a timer runs them
   in 8 ms slices. A variant material takes its texture when its last layer is in. A material
   replaced while its jobs wait skips them. `BlissWebGPU.uploads` gives the jobs queued, the jobs
   done, and the most one frame ran. `setUploadBudget(ms)` changes the per-frame budget.
3. **Shadow redraws budgeted by work.** A map's cost is the casters its light reaches times
   six faces. The redraws of one frame stop at `lighting.shadow_work` caster faces (default
   12000, 0 for no limit) as well as at `shadow_updates` maps. The first redraw always goes, so
   one big map still gets its turn. A map that has never been drawn waits unshadowed, as before.
   **Nothing invalidates every map any more.** Each mesh's bounds reach the engine when it loads
   (`bliss_render_mesh_bounds`), and they are part of the hash each map was drawn from. So a
   mesh that lands redraws only the maps whose light reaches its instances, and a texture
   redraws none. `invalidate()` stays for a real reason, such as lost maps.
4. **The sprites' macro noise** (a 256 px texture, ~100 ms in one piece in the browser) is
   built in idle slices of 16 rows while the game boots. It is the same texture, byte for byte.

### Measured

**`tests/e2e_hitches.js`** (Edge, vsync on). Six cold rooms with no portals between them, so
nothing is prefetched. Each room has:
- 40 small props on 30 × 3 image layers of 512 px;
- 20 props, each with its own mesh;
- four shadowed lamps;
- from room 1 on, the level's first smoke.

On every first visit the longest frame is 16.8–17.5 ms (none over 50) and no pipeline or shader
module is created. At most 20 upload jobs run in one frame (3.7 ms), and the cube redraws stay
within the work budget. The control is the last room with the upload budget lifted: its 90
layers land at most 30 to a frame (5.7 ms). On a mid-to-high-end laptop GPU an image copy
is cheap, so the queue mostly protects slower machines.

**`bliss_smoke` "shadow work OK"** has four shadowed lamps, two of them over 1500 casters each.
Under the budget their first draws spread over two frames. With no limit they all go in one.
When a mesh by one lamp lands, only that lamp's map redraws.

**A large indoor scene from a real project** (Edge, vsync off): no region's first visit has a frame over
33 ms in the seven regions probed (the longest is 10–23 ms). The first frame in the game is 86–105 ms with no
shader or pipeline created in it (the first tick, ~60 ms, and the first render's bind groups and
culling, ~45 ms); the boot's other long tasks are the engine's start (~470 ms) and the start scene
with its audio prewarm (~430 ms), both under the loading screen. A 15 s walk through two regions,
logging every frame over 50 ms, finds none. Isolated 100 ms–1 s stalls on first use depend on a cold
driver shader cache, which is where moving pipeline creation to the boot counts.

`tests/e2e_hitches.js` counts frame intervals; on a machine loaded by other work it can see long
frames that are not the page's, so rerun it alone before believing a failure.

### Where a slow frame's time goes

`tests/lib/frame_split.js` is a measuring tool for a game's own walk. A test injects it into the player page
(nothing of it ships), and it times every frame: each stage of the page's loop, the profiler's C++ zones, the
GPU's passes, what was made and uploaded, and, from a browser trace, garbage collection, the main thread's other
tasks and the browser's GPU process. `split()` gives the extra time of the slow frames (over the ordinary frames'
median) to those parts, and reports what none of them explains as "unaccounted".

- A part's share can be negative: the slow frames spent less than usual on it (usually waiting).
- Work given to the graphics shows up as a wait for the GPU process, up to three frames later. Read it with the
  "here or up to 3 frames before" lines.
- A slow frame is measured from one callback's start to the next, so counts differ a little from displayed gaps.

`tests/e2e_frame_split.js` plants stalls of four kinds and checks that each is named.

**Counted and attributed, without calling any frame slow.**

`attribute(rec, ranges)` takes stretches of a record, such as the seconds after a mark or a whole load, and reports per frame:

- **The main thread's busy ms.** This is the loop's callback, what ran between it and the next, garbage collection, and the trace's other tasks on the thread. It is split into parts.
- **The counts:** uploads and their KB, layout reads, pointer-lock asks, handlers, worker replies, decodes and timers. Up to four counters of the test's own (`start(page, watch, counters)`) are read once a frame.
- **The engine zones** that differ most between the stretches.

Waiting for the display, the cap or the GPU process is given separately; it is not busy time. `attributeText()` prints the stretches side by side.

Before the page's own scripts run, the tool times and counts these:

- every event handler, grouped as input, pointer lock, window, worker replies and other;
- timers and other animation-frame callbacks;
- layout read back from the page;
- pointer-lock requests and exits;
- image decode calls on the page.

Promise callbacks can't be attributed from outside: the trace counts them among the main thread's other tasks.

## Moments: the grade and the lamp wave
Two presentation pieces for a game's set pieces: an ending, a pause, a reveal.
`shell/render_moment.inc` holds both. They run on the presentation clock: neither is sim state,
neither is hashed, and a peer may see them a frame apart. Never read them back into the sim.

### The grade

`world_grade(key, value, ms)` eases a key from where it is to `value` over `ms`, starting on the
next frame drawn (smoothstep). `world_grade_reset(ms)` sends every key home, and
`world_grade_get(key)` reads one now. Both models' composites apply it (the simple one too, so a
player on the Simple setting sees the same moments).

| key | home | range | |
|---|---|---|---|
| `saturation` | 1 | 0..2 | 0 is grey; 0.35 is "the colour drained" |
| `exposure` | 1 | 0..8 | a multiplier on the scene's own; 2 is "the light doubled", 0 is black (a fade to black) |
| `tint_r` `tint_g` `tint_b` | 1 | 0..4 | per channel, before the tone curve (a warm light ≈ 1.08 1.0 0.86) |
| `edge` | 0 | 0..1 | the frame's edges darken: a rectangle with soft corners, **never a circle** |
| `ghost` | 0 | 0..1 | a fainter second image (35 % at 1), offset by `ghost_dx` / `ghost_dy` |
| `ghost_dx` `ghost_dy` | 0.012 0.006 | ±0.2 | the ghost's offset, a share of the screen's height (a hand's width ≈ 0.014) |
| `particle_time` | 1 | 0..4 | 0 freezes every particle where it is, emission included |

Text, HUD and menus are drawn over the 3D canvas and are not graded. Coloured text on
a card over the picture keeps its colour.

### The lamp wave

`world_light_wave(x, y, z, from_m, to_m, duration_ms, fade_ms, level)` dims every point and spot
light (not the sun, not a flash) to `level` (0 is out) in a wave over distance from a point:
- the lights `from_m` away or more go first, those `to_m` or nearer last, `duration_ms` apart;
- each fades over `fade_ms`;
- with `from_m > to_m` the lamps go out from the far rooms toward you.

`world_light_wave_clear(ms)` brings every light back. `world_light_wave_level(light)` is a light's
multiplier now. `world_light_wave_delay_ms(x, y, z)` is the pure schedule (no clock): when the wave
reaches a point. Game code uses it to switch a lamp's own state (its flame mesh, its glow) on the
same beat, in ticks.

### Presets (the editor's asset browser ▸ Effects)

- **Dark Motes:** dark motes lifting off a surface. A box of half-size `extent`; they rise
  (gravity +0.18), drift and fade over 5 s, 0.04 → 0.025 m.
- **Glow Points:** small points that stay put with a faint glow of their own (green as made: change the colour).

### ParticleEmitter capacity

The capacity is 2048 (it was 256). A scene of 32 regions gave each of its effect props its own FX emitter and
filled all 256, so a new emitter could not be attached at all. Only awake rooms' emitters are listed
and drawn (256 at a time), so the larger pool costs memory (about 100 bytes each), not frames.

Verified by:
- `bliss_smoke` "moments OK": eased values, clamps, reset; the wave's order and schedule and its
  clearing; the tick hash unchanged;
- `tests/e2e_moments.js` (Edge): saturation 0.35 leaves 32 % of the colour; exposure 2 and 0;
  the edges; the ghost; particles frozen and moving again; the wave far to near, then out, then back;
  the simple model taking the grade.

## Outlines

A bright line of constant width round an object's silhouette: what a player has marked, can use or has
to find. It is not a tint: the surface keeps its look, and the line is drawn over the finished picture
(after the tone curve and the grade), so its colour on screen is exactly the one asked for.

```cpp
world_outline_set(entity, 1.0f, 0.8f, 0.2f, 1.0f, /*width_px*/ 3.0f, OUTLINE_PULSE);
world_outline_clear(entity);          // or world_outline_clear_all()
```

- **One silhouette per object.** Its mesh and those of everything under it count as one shape. An
  outlined child of an outlined object keeps its own line. Two outlined objects that touch have one line
  between them.
- **Width** is in CSS pixels, up to 8, whatever the distance and the render scale (never under one pixel
  of the canvas).
- **What stands in front hides it.** Only the part in view is outlined, along the edge of whatever hides
  the rest. `OUTLINE_THROUGH` outlines the whole shape through anything.
- **`OUTLINE_PULSE`** breathes between 45 % and full over 1.6 s. Reduced motion holds it at full.
- **Limits:** 1,024 objects. WebGPU only, under both lighting models; WebGL2 draws none. Under the simple
  model a skinned mesh is outlined in its bind pose, as it is drawn.
- Presentation only: not sim state, not hashed, not saved. It goes with its object, and a new world
  starts with none.

**How it is drawn** (`shell/render_outline.inc`, `shell/rhi_webgpu.js`). The outlined instances are drawn
once more, at the level of detail the view used, into a mask that holds each object's number; a pixel
behind the scene's depth is left out. A second pass looks round each pixel for another object's number
within that object's width. Both passes are cut to the outlined objects' box on the screen.

**Cost.** With nothing outlined: one check a frame, no pass, no memory (the mask, 2 bytes a pixel, is made
on first use and let go after 240 frames without an outline). Measured by `tests/outline_page.js` at
1920 x 1080 on a mid-to-high-end laptop GPU, 50 objects over 56 % of the screen:

| width | `gpu.outline` |
|---|---|
| 2 px | 0.09 ms |
| 3 px | 0.15 ms |
| 4 px | 0.23 ms |
| 8 px | 0.75 ms |

One object on 4 % of the screen, 3 px: 0.02 ms. The cost follows the area and the square of the width, not
the number of objects.

Verified by `bliss_smoke --outline` (the list, the limits, the pulse, the tick hash unchanged) and
`tests/outline_page.js` (both models, pixels read back: the same width near and far, the exact colour,
hiding, showing through, touching objects, nothing left behind).

## Auto-exposure: the eye adapting
An interior lit for mood is dark at dawn and in its windowless rooms. Exposure was a fixed number (the day's
keys, a region's grade), so a dark room stayed dark. **Auto-exposure** meters the picture and brings
it toward a target, slowly, the way an eye adapts. It is off unless a project turns it on. It
works under both lighting models and is presentation only.

**How it meters.** After the scene pass, one compute workgroup reads this frame's scene before any
exposure:
- 64 × 64 points over the screen, with the middle half counted twice;
- a 64-bin histogram of log2 luminance;
- the mean of the 40th–90th percentile, so a lamp's flame, a window or a black doorway does not
  drag it.

**The target** is `ae_key` over that average, in stops, times `ae_strength`, plus `ae_comp`,
clamped to [`ae_min`, `ae_max`].

**Adapting.** The exposure eases toward the target in log space: over `ae_up_s` seconds when it
must brighten (the eye opening to the dark) and `ae_down_s` when it must darken. It never leaves the
GPU (a 16-byte buffer the composites read), so nothing waits on a readback. The simple model's
scene is display-referred, so it meters against 2.5 × the key.

**Combining.** The composites multiply three exposures:
- the scene's own: the day's keys, a `RegionGrade`;
- auto-exposure;
- the grade's (`world_grade "exposure"`).

So the grade's fade to black still goes to black, and the authored exposures stay as compensation.

**Keys** (`project.json "lighting"`; Project ▸ Settings ▸ LIGHTING):

| key | default | |
|---|---|---|
| `auto_exposure` | false | on |
| `ae_key` | 0.18 | the brightness it aims for (middle grey; lower is moodier) |
| `ae_strength` | 1 | how far it adapts: 1 brings every scene to the key; below 1 a dark room is lifted but stays darker than a bright one |
| `ae_min` / `ae_max` | 0.5 / 4 | the least and most it may expose. `ae_max` is what keeps night lamp-lit rather than daylight |
| `ae_up_s` / `ae_down_s` | 3 / 1.2 | seconds to adapt two thirds of the way to the dark / to the bright |
| `ae_comp` | 0 | a bias in stops |

`BlissWebGPU.autoExposure()` reads it back for tests and tools: exposure, mean, target and
frames. `autoExposureReset()` snaps to the target.

### An example: tuned for a large indoor scene (Edge)

The shots are at dawn, noon, evening and night in four rooms of a real project: an entrance hall, a
furnished room, a dark vault and a red-lit room. The lamps are dark by day and lit in the evening and at night.

The scene is dark in linear terms: noon meters around −5.6 stops and the vault at dawn
around −9. With the generic key, the exposure pinned at its maximum everywhere and acted as a
constant gain. A full adaptation (strength 1) evened every room to the same brightness, and the
lamp-lit nights lost their difference from the day. The settings that keep both readability and
mood:

```json
"auto_exposure": true, "ae_key": 0.1, "ae_strength": 0.6, "ae_min": 0.7, "ae_max": 5,
"ae_up_s": 3, "ae_down_s": 1.2
```

The median brightness of the 3D picture (0–255) before → after:

| | dawn | noon | evening | night |
|---|---|---|---|---|
| entrance hall | 13 → 34 | 22 → 44 | 27 → 49 | 29 → 53 |
| furnished room | 13 → 35 | 20 → 41 | 49 → 70 | 19 → 41 |
| vault | 7 → 16 | 12 → 33 | 16 → 50 | 15 → 44 |
| red-lit room | 14 → 37 | 16 → 41 | 29 → 57 | 32 → 61 |

- Pixels crushed to near-black (under 6) fall from up to 38 % to 11 % at most.
- Small props and furniture read at every hour.
- The HUD is drawn over the 3D canvas, unaffected and readable.
- The mood holds: dawn is still the dimmest, evening is warm, the vault stays dark at dawn and
  green at night, and the red-lit room stays red.
- The vault's green at night is its authored lamps, made more visible, not the exposure's doing.

**Not checked:** small detailed surfaces close up (none was framed in these views).

Verified by `tests/e2e_autoexposure.js` (Edge):
- off is 1;
- on adapts at once to a dim room;
- `ae_strength` 0.5 adapts about half as far;
- `ae_max` holds;
- adapting is gradual, two thirds of the way to the bright in about 0.3 s and back to the dark
  in about 1 s, as set;
- `world_grade` exposure 0 is still black and 2 still brighter;
- the simple model adapts too.
