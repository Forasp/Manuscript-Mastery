# project.json — what a project declares to the engine and the shells

A project (`projects/<name>/project.json`, or a game's own repository) is the
one place a game describes itself to Bliss. Nothing in the engine, the shells
or the editor names a game's nouns: a game's keys, its start screen, its pause
menu entries and its pool sizes are **data here**, and the game answers through
generic commands and exports. This page lists every key the engine, the shells,
the build and publish tools and the dev server read. A key not listed here is
kept in the file and ignored.

## Every key

| Key | Type | Default | Read by | What it does |
|---|---|---|---|---|
| `name` | string | the project's folder name | dev server, editor | the project's id. The server writes it on every settings save and on a rename; the listing fills it from the folder. The editor passes it to `bliss_actions_begin` |
| `title` | string | the start scene's name | build_game.py, editor | the page title of a built game and the name on its boot curtain |
| `icon` | string | none | build_game.py, export_static.js, editor | a `data:image/...` URI, the built page's favicon. Anything else is ignored (an export also takes a file, under `export`) |
| `web` | object | none | the player shell, publish_project.js, build_game.py, export_static.js | the player page's messages: `theme` (`background`, `text`, `accent`, `backdrop`, `font`) and `require_webgpu` (default true for an advanced-lighting project: ask before falling back to WebGL2); see `docs/shipping.md` ▸ Robustness. `report`: a button beside Copy details that opens a new issue on the project's tracker with the details report filled in (`url`: the tracker's new-issue address, https only; `template`: its issue form's file; `label`: the button's words, default "Report a bug"; none: no button; see `docs/shipping.md` ▸ Robustness). `turn_notice`: for a game played on its side, the words a phone held upright shows over everything until it is turned (default none). `build_gone`: the words of the notice a page shows when a release has replaced its build (▸ A page open across a release), each with a default: `title`, `message`, `message_save` (when the game can save), `save`, `reload`, `keep`, `saving`, `failed`, `not_saved`, `retry`, `reload_anyway` |
| `docview` | object | none | publish_project.js, build_game.py, the player shell | the document view's `forms` (a name and its scale in the hand) and `fonts` (a name and its family list); see `docs/docview.md` ▸ Forms and fonts |
| `export` | object | none | export_static.js | the static web bundle's title, icon, entry page, co-op signaling URL and pack size; see **Export** |
| `default_scene` | string | none (a publish takes the first scene) | publish_project.js, dev server (`/api/build`, scene create / rename / delete), editor | the scene a game boots into and the editor opens, as a file name (`main.bscene`). A build with no start scene, or one whose name does not end in `.bscene`, is refused. The server sets it when the first scene is created and keeps it in step on a rename |
| `scenes` | array of strings | every `.bscene` in `scenes/` | publish_project.js, dev server (`/api/build`), editor | the `.bscene` files that make up the game. A publish compiles each one. A build embeds each one that exists, plus the start scene (absent: the start scene only) |
| `sim_hz` | integer | 10 | engine (`bliss_set_sim_hz`), every shell and tool | the sim tick rate, clamped to 1..240 |
| `net_input_delay_ticks` | integer | 2 | engine (`bliss_set_net_input_delay`), both shells, publish_project.js, build_game.py | the lockstep input delay a session this game HOSTS uses, in ticks, clamped to 1..6. Ticks, not ms: at `sim_hz` 10 the default is 200 ms, at 30 it is 67 ms. A joiner takes the host's from the join package. See `docs/networking.md` |
| `physics_model` | `"simple"` \| `"advanced"` | `"simple"` | engine (`bliss_set_physics_model`), both shells | `"simple"`: the positional response, byte-identical to every game before the advanced model. `"advanced"`: fixed-point rigid bodies (`RigidBody`, `Joint`). Anything else is `"simple"`. See `docs/physics.md` |
| `physics_substeps` | integer | 0 | engine (`bliss_set_physics_substeps`), both shells | advanced model only: substeps a tick, clamped to 0..64. 0 is automatic, about 200 a second (7 at 30 Hz, 20 at 10 Hz) |
| `physics_awake_budget` | integer | absent: 120 | engine (`bliss_set_physics_awake_budget`), both shells, publish_project.js, build_game.py | advanced model only: the SETTLE BUDGET, the awake bodies solved in one tick. 0 is no limit. Above it, islands take turns, so a woken room stays inside the tick. See `docs/physics.md` ▸ Waking a room |
| `camera` | object | `{ "near": 1, "far": 9000 }` | engine (`bliss_set_camera_clip`), both shells | the player camera's clip planes, see **Camera** |
| `lighting_model` | `"simple"` \| `"advanced"` | `"simple"` | both shells, engine (`bliss_set_lighting_model`) | which renderer draws the project, see `docs/lighting.md` |
| `lighting` | object | see **Lighting** | both shells, engine (`bliss_set_shadow_budget`, `bliss_set_shadow_updates`) | the advanced model's budgets: shadows, shafts, levels of detail, culling and texture streaming |
| `actions` | array | none | engine (`bliss_actions_*`), both shells | the project's input action table, see **Actions** |
| `nav` | object | the engine's table | game shell (`bliss_nav_*`) | the navigation layer's verbs and codes, see **Nav** |
| `caps` | object | the engine's sizes | engine (`bliss_set_cap`), every boot path | pool and buffer sizes, see **Caps** |
| `heaps` | object | `HeapConfig::dev_small` | both shells, the node tools that boot the engine, dev server | heap budgets in MB (`bliss_init_config`), see **Heaps** |
| `fonts` | array | none | both shells, publish_project.js, build_game.py, dev server | the project's own font files, by family, see **Fonts** |
| `audio_boot` | array of strings | none: every clip is embedded | build_game.py | clip names a single-file build EMBEDS. Every other clip is written beside the page (`audio/<file>`) and fetched on first play. See `docs/audio.md` |
| `audio_stream` | `false` \| object | absent: stream every Ogg Vorbis clip of 200 KB or more | the audio layer (shell/bliss_audio.js), publish_project.js, build_game.py | which clips STREAM (decoded a piece at a time as they play: their bytes and first second are kept, not their PCM) and which decode whole. `false`: none streams. `{ "min_kb": n, "stream": [name prefixes always], "decoded": [name prefixes never] }`. Needs WebCodecs' AudioDecoder (else every clip decodes whole). See `docs/audio.md` ▸ Streamed clips |
| `owner` | string | none | dev server | the user who owns the project. Written once, when the server creates the project. No owner: any signed-in user may read it, only an admin may write it. See `docs/auth-model.md` |
| `collaborators` | array | none | dev server | `[{ "user", "access": "edit" \| "read" }]`. Read by `project_access()`; nothing writes it yet |
| `public_read` | boolean | false | dev server | any signed-in user may read an owned project |

### How the keys travel

- **A built page** (`tools/build_game.py`, which `/api/build` runs) carries `actions`, `caps`,
  `nav`, `camera`, `lighting_model` and `lighting` as `window.BLISS_PROJECT`, `heaps` as
  `window.BLISS_HEAPS`, and the simulation keys as `BLISS_SIM_HZ`, `BLISS_NET_DELAY`,
  `BLISS_PHYSICS_MODEL`, `BLISS_PHYSICS_SUBSTEPS` and `BLISS_PHYSICS_AWAKE_BUDGET`.
- **A publish** (`tools/publish_project.js`) writes the published index (`index.json`) with the
  same keys, `heaps` included, beside the start scene, the scene list, the meshes, the materials
  and the clip index. The dev server's `game.html` reads it. The game shell reads either source
  through `projectCfg(key)`.
- **The editor** reads `project.json` from `/api/projects` (or from a local project folder) and
  applies `sim_hz`, `net_input_delay_ticks`, the physics keys, `camera`, the lighting keys and
  `actions` when it opens the project. It does not apply `nav`.
- **The editor's Project Settings dialog** writes `title`, `default_scene`, `scenes`, `icon`,
  `sim_hz`, `net_input_delay_ticks`, `lighting_model`, most of `lighting` and `heaps`. The dev
  server's `PUT /api/projects/<name>` also takes the three physics keys and clamps every number
  to the ranges on this page. It does not take `actions`, `nav`, `caps`, `camera` or
  `audio_boot`: edit those in the file.

## Actions

An action is a named game function an input can drive. The engine ships no
actions of its own: **a project declares its table**, its names and its default
keys, and a project with none has none.

```json
"actions": [
  { "name": "Accelerate", "keys": ["KeyW", "ArrowUp"],   "label": "Throttle" },
  { "name": "Brake",      "keys": ["KeyS", "ArrowDown"], "label": "Brake / reverse" },
  { "name": "SteerLeft",  "keys": ["KeyA"],              "label": "Steer left" },
  { "name": "SteerRight", "keys": ["KeyD"],              "label": "Steer right" },
  { "name": "Nitro",      "keys": ["ShiftLeft"],         "label": "Nitro" },
  { "name": "LookBack",   "keys": ["KeyC"],              "label": "Look behind" },
  { "name": "Camera",     "keys": ["Wheel"],             "desc": "chase-camera distance" }
]
```

- `name` (required, under 28 characters), `keys` (up to four DOM codes:
  `KeyW`, `Digit1`, `ShiftLeft`, `MouseLeft`, `MouseRight`, `MouseMiddle`,
  `Wheel`), `desc` (the editor's description), `label` (the Settings ▸
  Controls row; a table with labels lists only its labelled rows, in order),
  `handler` (optional: a C++ handler registered under that name, below),
  `axis` (optional: an axis row's scale, below).
- A player's rebinds are saved per page by action name and applied over the
  defaults. A wheel-only action is listed but not rebindable.

**Axes: mouse-look and sticks** (2026-11-25). An action whose keys are AXIS codes
is moved, not pressed — `MouseX` / `MouseY` (pointer motion; it keeps counting
under a pointer lock) and `PadLStickX` / `PadLStickY` / `PadRStickX` /
`PadRStickY` (a stick's position). `axis` scales it: `per_count` is the output
per CSS px of mouse motion, `per_second` per second of a fully pushed stick, in
whatever unit the game turns (degrees, radians). Either one left out is 1:

```json
{ "name": "LookX", "label": "Look left / right", "keys": ["MouseX", "PadRStickX"],
  "axis": { "per_count": 0.12, "per_second": 180 } },
{ "name": "LookY", "label": "Look up / down",    "keys": ["MouseY", "PadRStickY"],
  "axis": { "per_count": 0.12, "per_second": 120 } }
```

The game reads `world_input_axis("LookX")` (or `player_input()->axis(id)`) once a
frame and asks for the pointer with `world_pointer_lock(true)`
(`docs/controls.md` ▸ Mouse-look). The player's sensitivity and invert per axis
go through the same settings path as rebinds (`world_input_set_axis`); a
capture on an axis takes the next clear mouse motion or stick push.

**C++.** A game polls its actions by name; the id is stable for the life of
the page, and asking registers the name, so it is safe to cache any time after
the engine has booted (even before the project's table arrives) — the first
frame is the usual place:

```cpp
#include "game/game_actions.h"
#include "game/player.h"

static unsigned short A_ACCEL = 0xFFFF, A_NITRO = 0xFFFF;

static bool racer_frame(double now_ms, float dt) {
    if (A_ACCEL == 0xFFFF) { A_ACCEL = game::game_action_id("Accelerate"); A_NITRO = game::game_action_id("Nitro"); }
    const bliss::InputSystem* in = game::player_input();
    if (in->held(A_ACCEL)) throttle_up(dt);
    if (in->held(A_NITRO)) fire_nitro();
    return true;     // this game owns the frame
}
static bool _hook = (game::player_register_frame_hook(&racer_frame), true);
```

An action with an edge-triggered C++ handler instead of a poll:

```cpp
static void on_horn(const bliss::InputEvent& e) { if (e.type == bliss::EV_PRESSED) honk(); }
static bool _h = (game::game_register_action_handler("Horn", &on_horn), true);
// project.json: { "name": "Horn", "keys": ["KeyH"], "handler": "Horn" }
```

**Exports** (the shells use these; a test may too): `bliss_actions_begin(project)`,
`bliss_actions_add(name, desc, keys_csv, handler)` (1 = accepted),
`bliss_actions_axis(name, per_count, per_second)` (an axis row's scale, after its add),
`bliss_actions_commit()` (makes the table active and binds its defaults),
`bliss_actions_reset()` (no actions), `bliss_actions_json()`
(the active table: `{game, project_table, actions:[{id, name, desc, defaults}]}`).
The editor loads a project's table when it opens the project.

## Nav: menus on a pad or the arrows

The navigation layer's own table (`docs/controls.md` ▸ The navigation layer): verb → codes. A
project with no `"nav"` gets the engine's defaults, which are these:

```json
"nav": { "up": ["PadUp", "PadLStickUp", "ArrowUp"], "down": ["PadDown", "PadLStickDown", "ArrowDown"],
         "left": ["PadLeft", "PadLStickLeft", "ArrowLeft"], "right": ["PadRight", "PadLStickRight", "ArrowRight"],
         "accept": ["PadA", "Enter", "NumpadEnter"], "back": ["PadB", "Backspace"],
         "tab_prev": ["PadLB", "PageUp"], "tab_next": ["PadRB", "PageDown"],
         "alt1": ["PadX"], "alt2": ["PadY"], "leave": ["PadView"] }
```

A project's `nav` REPLACES the defaults: a verb it leaves out has no codes. A code here may
also be an action's key (`PadA` is usually Interact too): while the UI holds the controller
the nav table eats it; otherwise it is both.

## Screens are the game's

The engine has no title screen, main menu, new-game form, pause menu, settings
dialog or save dialog, and project.json declares none. A game builds every screen
it wants with the UI system, in its own scenes, and calls the engine for what only
the engine and the shell can do (`game/world_api.h`, "services a game's own
screens call"):

| Call | What it does |
|---|---|
| `world_set_sim_paused(on)` | hold the sim; frames, input, UI, rendering and audio keep running (the voice bus holds too) |
| `world_serialize()` / `world_serialized()` | the world's changes since its scenes were built (the SERIALIZED members, objects copied, moved, removed) — what a save keeps |
| `world_deserialize(bytes, len)` / `world_deserialize_status()` | lay such bytes over a world freshly built from the same scenes, at the start of the next frame |
| `world_snapshot_take()` / `world_snapshot_restore(bytes, len)` | an exact copy of the running world, for debugging (the same build only; not a save) |
| `world_file_write/read/size/delete/count/name` | named byte files the shell keeps in IndexedDB, loaded before the game's first frame |
| `world_audio_bus_volume(bus)` / `world_audio_set_bus_volume(bus, v)` | the mixer (master, music, effects, voice, interface), kept in the browser |
| `world_input_action_count/name/label/key`, `world_input_capture_key(i)`, `world_input_capturing()`, `world_input_reset_keys()` | the project's labelled actions and their keys; capture the next press as a new binding |
| `world_scene_go/load/unload` | switch or stack scenes |
| `world_set_escape_handler(fn)` | Escape is offered to the game first; the shell does nothing of its own with it |

What a save is (slots, names, an autosave, how many), what a menu looks like and
when it appears are the game's.

## Camera: the clip planes

```json
"camera": { "near": 0.05, "far": 500 }
```

The player camera's near and far clip planes, in world units. Without it they are 1 and 9000,
the engine's values from before this was a setting, so nothing that exists changes. A key that
is missing or not above 0 takes its default. A first-person game built in real metres wants a
near plane of a few centimetres, or a wall you stand beside is cut away. Refused (with a console
warning, the planes in force stand) unless `0.0001 <= near <= 10000` and
`near * 2 < far <= 1e7`. Game code may change them at run time (`world_camera_set_clip`); an
orbit camera's far plane still grows with its distance. A `Camera` component may set its own
lens (`Camera.near` / `far`, 0 = inherit).

Depth precision goes as distance² / near. Both render paths keep 24-bit depth: at a 5 cm near
plane that resolves 0.1 mm at 10 m (a 16-bit buffer would resolve ~6 mm there, ~0.5 m at 100 m).
The far plane barely matters for precision; the near plane is what to keep as large as the game
allows.

## Lighting

`"lighting_model": "advanced"` turns on the advanced renderer (WebGPU only; WebGL2 always draws
the simple model). `"lighting"` holds its budgets. Every key is optional; the simple model
reads none of them. Reference: `docs/lighting.md`, `docs/atmosphere.md`.

| Key | Default | Range | What it sets |
|---|---|---|---|
| `shadow_lights` | 4 | 0..32 | point and spot lights with a cube shadow at once (the C++ shadow budget, nearest first) |
| `shadow_updates` | 4 | 1..32 | cube shadows redrawn in one frame; the rest wait their turn |
| `auto_exposure` | false | true/false | the eye adapting (both lighting models): docs/lighting.md ▸ Auto-exposure |
| `ae_key` | 0.18 | 0.01..2 | the brightness auto-exposure aims for (middle grey; lower is moodier) |
| `ae_min` / `ae_max` | 0.5 / 4 | 0.05..64 | the least and most it may expose (keep `ae_max` low enough that night stays lamp-lit) |
| `ae_up_s` / `ae_down_s` | 3 / 1.2 | 0..60 | seconds to adapt to the dark (opening up) / to the bright (closing down) |
| `ae_comp` | 0 | -8..8 | a bias on the target, in stops |
| `ae_strength` | 1 | 0..1 | how far it adapts: 1 brings every scene to the key; below 1 a dark room is lifted but stays darker than a bright one |
| `shadow_work` | 12000 | 0..1000000 | the most casting geometry those redraws cover in one frame (casters reached × 6 faces; the first redraw always goes; 0: no limit) |
| `small_caster` | 0 | 0..2 (metres) | a caster whose bounding radius is under this casts no sun shadow, and into a lamp's cube only within `small_caster_reach` of it: small props on racks (docs/lighting.md ▸ Small props at scale); 0: off |
| `small_caster_reach` | 1.5 | 0..20 (metres) | how near a lamp a small caster still casts into its cube |
| `ao_strength` | 0.8 | 0..2 | screen-space ambient occlusion's depth (docs/lighting.md ▸ Ambient occlusion); 0: off. The player's graphics `ssao` switches it per machine (off on Low) |
| `ao_radius` | 0.4 | 0.05..2 (metres) | how far the occlusion reaches: a book's foot, a shelf's underside |
| `depth_prepass` | "auto" | "auto"/true/false | draw the view's depth first so each pixel is shaded once: a large saving where many objects overlap on screen (docs/lighting.md ▸ Depth prepass); auto: from `prepass_instances` in view |
| `prepass_instances` | 1000 | 1..1000000 | with `depth_prepass` "auto": the instances in view from which the prepass is drawn |
| `specular_aa` | true | true/false | widen the roughness where a surface turns faster than a pixel shows, so gilt, brass and bumpy glazes stop sparkling at a distance (docs/lighting.md ▸ Specular anti-aliasing) |
| `cube_size` | 512 | 64..2048, a power of two | each cube shadow face, in texels |
| `cascade_size` | 1024 | 256..4096, a power of two | each sun cascade, in texels |
| `shaft_steps` | 16 | 0..32 | the light-shaft march (0: no shafts, for a slow GPU) |
| `lod_bias` | 1 | 0.125..8 | above 1 keeps detailed levels of detail further out; below 1 drops them sooner |
| `cull_pixels` | 1 | 0..16 | an object smaller than this on screen is not drawn (0: never culled for size) |
| `region_fit` | true | | the sun's last cascade covers the drawn region when the region is the smaller (`room_fit`, its old name, is still read) |
| `texture_fetches` | 6 | 1..32 | material images in flight at once (`docs/lighting.md` ▸ Texture streaming) |
| `asset_fetches` | 8 | 1..32 | meshes (`.bmesh`) and materials (`.bmat`) in flight at once; each holds its place until the page has taken it in |
| `texture_decodes` | 6 | 1..32 | material images decoding at once; the fetch slot is freed when the body is in |
| `near_rooms` | `"whole"` | `"whole"`, `"first_sight"` | what a room near but not drawn gets: everything, or its meshes, materials and base maps (`docs/lighting.md` ▸ Rooms ahead) |
| `texture_release_s` | 30 | 0 and up (the server caps 3600) | seconds an unused material stays resident |

A size that is not a power of two is rounded to the nearest one. The Project Settings dialog
edits every key but `shaft_steps`, `region_fit`, `texture_decodes` and `asset_fetches`.

## Materials: the `.bmat` asset

Materials are not project.json keys. Each is a `<name>.bmat` JSON file in the project's
`assets/`, beside the images it names. Its keys: `base_color`, `base_map`, `normal_map`,
`normal_scale`, `orm_map`, `roughness`, `metallic`, `occlusion_strength`, `emissive`,
`emissive_strength`, `emissive_map`, `uv_scale`, `wrap`, `cast_shadows`; the variant lists
`base_maps`, `normal_maps`, `orm_maps`, `emissive_maps` and `emissive_variants`; and an atlas,
`atlas: [cols, rows]` with `atlas_pad` (texels). There is no `variants` key: a variant is one
entry of the `*_maps` lists, picked per object by `MeshRenderer.variant`.
Reference: `docs/lighting.md` ▸ The material asset, ▸ Variants, ▸ Atlases.

A publish and a build carry every `.bmat` and every map it names (single maps and lists) that
sits beside it in `assets/`.

## Caps

The engine's pools and boot buffers are sized **per project**, at boot. A
board game with forty objects and a world of thousands do not pay for the
same memory. Defaults are the engine's own:

| Cap | Default | Range | Sizes |
|---|---|---|---|
| `entities` | 8192 | 1024..1,048,576 | the object pool and every per-object buffer |
| `ui_nodes` | 512 | 64..8192 | the UI band of the object pool, every UI component pool, the UI draw list |
| `renders` | 5000 | 256..1,048,576 | the MeshRenderer and SpriteRenderer pools and the render lists |
| `colliders` | 1024 | 64..262,144 | the Collider pool and the collision bodies (and the RigidBody pool, unless `components` sets it) |
| `collider_pairs` | 2048 | 256..1,048,576 | contact pairs a tick |
| `physics_bodies` | the RigidBody pool | 0, or 16..1,048,576 | ADVANCED model: bodies stepped at once (its solver buffers); never more than the pool. See *Awake budgets* |
| `physics_colliders` | `colliders` | 0, or 64..262,144 | ADVANCED model: colliders in the world at once; never more than `colliders` |
| `physics_pairs` | `collider_pairs` | 0, or 256..1,048,576 | ADVANCED model: solver pairs (its buffers hold 2x, contacts 4x) |
| `physics_solver_colliders` | `physics_colliders` | 0, or 64..262,144 | ADVANCED model: colliders the solver steps at once (`physics_colliders` sizes the query world, every live collider) |
| `scene_roots` | 256 | 16..262,144 | root objects one loaded scene may have |
| `scene_kb` | 2048 | 256..262,144 | the scene-object (.bsb) buffer |
| `save_kb` | 4096 | 256..524,288 | the snapshot buffer. It must hold the whole unpacked snapshot, on a host and on every joiner |
| `strings` | 4096 | 1024..1,048,576 | entries the scene string table BOOTS with: every object name, component type name and string field of every loaded scene |
| `strings_kb` | 256 | 64..262,144 | ...and its bytes at boot |
| `strings_max` | 4,194,304 | 1024..8,388,607 | what the string table may GROW to, in entries: past `strings` / `strings_kb` it takes more room instead of refusing (`engine/core/datatable.h` ▸ THE TABLE GROWS). The top of the range is 2^23 − 1 since 2026-11-28: 2^23 marks a presentation side-table index (`docs/decisions.md` ▸ Presentation strings) |
| `strings_max_kb` | 262,144 (256 MB) | 64..1,048,576 | ...and in bytes |
| `components` | — | 1..1,048,576 each | `{ "TypeName": capacity }`: one component type's pool, engine or game |

A value out of range is clamped. 0 for a `physics_*` cap means "unset".

```json
"caps": { "entities": 20000, "renders": 15000, "ui_nodes": 768,
          "components": { "Projectile": 4000, "Enemy": 600 } }
```

Every boot path applies them before `bliss_init`: the game shell (from
`BLISS_PROJECT` or the published index), `tools/scene_api.js`, `scene_compiler.js`,
`publish_project.js`, `sim_runner.js` (all through `tools/project_boot.js`),
and a native harness through `bliss_set_cap(name, value)` (`component:<Type>`
for a component pool; an unknown name returns 0 and prints, so a typo shows up).
`bliss_get_cap(name)` reads back what is in force. After `bliss_init` caps are fixed.

The **editor** boots once for every project it may open, so it boots with
room for a large one (`EDITOR_CAPS` in `shell/editor.html`). A project that asks
for more than that reopens the editor **booted for it**: `editor.html?project=<name>`
on the dev server reads the project's `caps` and `heaps` from `/api/projects`
before `bliss_init` (its caps raise `EDITOR_CAPS`, never lower them) and opens the
project. Opening such a project from the picker does this by itself; a local
(guest) project cannot, and logs a warning instead.

### One scene, many rooms

A game whose rooms are regions of ONE scene keeps all of them in the string
table, the collider pool and the object-reference list at once. Its numbers grow
with the rooms: about 250 strings and 260 colliders a room, so 31 rooms are
~7,750 strings and ~8,000 colliders. Caps for that, measured by
`bliss_smoke --scene-capacity` (31 rooms, 8,400 objects, 8,402 strings, 8,370
colliders, 4,929 object references, 620 rigid bodies):

```json
"caps":  { "entities": 32768, "colliders": 16384, "collider_pairs": 32768,
           "strings": 16384, "strings_kb": 1024, "scene_kb": 8192, "save_kb": 16384 },
"heaps": { "persistent": 8, "sim": 128, "asset": 32, "frame": 4, "debug": 8 }
```

Since the string table grows (2026-11-26), `strings` and `strings_kb` only set where it starts;
a scene past them no longer needs them raised.

The pools at those caps take ~30 MB of the sim heap; the ADVANCED physics
model's buffers take 49 MB more on its first tick (they scale with `colliders`
and `collider_pairs`, or with the awake budgets below; `bliss_physics_heap_bytes()`
reads what they took, and a heap too small says so in the console and leaves
physics off).

### Awake budgets (the advanced model)

Only what is awake is simulated: a dormant room (`docs/regions.md`) is never
gathered. So the solver need not be sized for the whole scene. `physics_bodies`,
`physics_colliders` and `physics_pairs` size it for what can be in the world
**at once** (unset: the pools' sizes, as before, so nothing moves for a project
that sets none). Measured on 32 rooms of 625 small resting bodies (`bliss_smoke
--library-stress`), colliders 32768 and pairs 65536: the solver took **94.1 MB**;
with `physics_bodies` 4096, `physics_colliders` 8192, `physics_pairs` 16384 (four
players in four rooms of 1000 bodies) it takes **20.8 MB**, and the whole sim
heap in use goes from 137.6 to 64.4 MB. Past a budget the gather stops, in
attach order and so the same on every peer; the console says which cap to raise
(`bliss_physics_stat(10)` is the budgets this tick ran into, 11-13 the budgets in
force, 14 the bodies the settle budget left for a later tick). A body left out is
out of the world that tick, colliders and all. Reference: `docs/scale.md`.

A component pool that does not fit the sim heap says so at boot and holds
nothing (it used to register with no memory, and its first attach failed as
"component cap?"). A scene load that outgrows a cap refuses and says which,
never drops data — including object references (entity fields), of which a load
holds 2 x `entities`. A string table at `strings_max` says so on the first string
it refuses, and a scene SAVE that would lose a component type's name to it is
refused (it used to save, and the load then skipped every component of that type
as unknown).

## Fonts

The project's own fonts, which its UI names by family (2026-11-27):

```json
"fonts": [
  { "family": "Display Serif", "src": "assets/fonts/DisplaySerif[wght].ttf" },
  { "family": "Body Text", "src": "assets/fonts/BodyText[wght].ttf", "weight": "300 700", "style": "normal" }
]
```

| key | | |
|---|---|---|
| `family` | required | the name the UI uses: a UiText's `font`, a UiRichText's `font`, `<font=...>` in rich markup |
| `src` | required | the file, a path inside the project (`.ttf`, `.otf`, `.woff`, `.woff2`); a name with brackets is fine |
| `weight` | `"100 900"` | the weights the file answers: the full axis of a variable `[wght]` font by default; `"400"` for a static one |
| `style` | `"normal"` | `"italic"` for an italic file |
| `features` | none | OpenType features to turn on in this family, as tags: `["lnum"]` for lining figures, `["lnum", "tnum"]` for lining figures of one width, `"cv05=2"` for a feature with a value. They hold for all text in the family, measured and drawn. A feature the font lacks does nothing. To have both looks, list the file twice under two family names |
| `after_boot` | `false` | `true`: not waited for at boot. The player page fetches and registers it once the first frame is up, and rich text lays out again when it lands. A static export keeps it out of the boot pack. For faces the first view does not show (a book's pages, a margin hand) |

- **Each shell registers every entry with `FontFace`** under its family before the UI uses
  it. The player page starts them with its boot assets and waits for them at most 4 s (an
  `after_boot` entry: neither, it is fetched once the first frame is up). The
  editor starts them when a project opens. A variable font's weight axis gives every
  `text_weight` / rich `weight` / `<w=...>` in its range.
- **The files go with the project, nothing is fetched from elsewhere:**
  - publish (`tools/publish_project.js`) copies each file to `published/fonts/` and lists it
    in the index;
  - a built page (`tools/build_game.py`) carries the bytes inline;
  - the editor reads the project's own file through `GET /api/project_font/<project>?src=<path>`,
    which serves only font files inside the project.
- **A file that is missing, outside the project or not a font is named in a warning** (by
  publish, by the build, by the page) and left out. Text in that family is drawn in the UI
  font. Nothing stops.
- **UiText `font`** (FIELD_STRING, appended after `text_weight`; `""` = the UI font) is set like
  any field. Use `ui.add` / `ui.set` with `font` (also accepted inside `fields`),
  `world_ui_set_font` / `world_ui_font` in C++, or `bliss_ui_set_font` / `bliss_ui_font` from JS.
  UI is presentation: no tick hash, no pins move. An older scene's labels get `""`.

`tests/e2e_project_fonts.js` checks all of it in Edge on the player page, a built page and the
editor. It uses a static and a variable test font (`tests/fixtures/make_test_fonts.js`) and
proves each label's font, and a font feature, by the width it draws. `bliss_tests` ▸ ui font field and
`bliss_smoke` ▸ "ui font" (a `.bsb` round trip) cover the field.

## Heaps

`"heaps": { "persistent", "sim", "asset", "frame", "debug" }`, MB each. The total, with `frame`
counted twice (two frame buffers), is at most 2048 (`bliss_init_config` refuses more, and the
page boots on the defaults). Minimums 8/16/16/2/1: a smaller value is raised to them.

| Boot path | A key left out | No `heaps` at all |
|---|---|---|
| a built page (`BLISS_HEAPS`), the dev server's game page (the published index), an editor booted `?project=<name>`, `tools/scene_api.js` | the release default (64/512/1024/64/256), so name all five | `HeapConfig::dev_small` (4/32/32/2/8) |
| `publish_project.js`, `scene_compiler.js`, `sim_runner.js` (`applyProjectBoot { heaps: 'sim' }`) | only `persistent` and `sim` are taken (16 and 64 when left out); asset, frame and debug stay 16/2/8 | `dev_small` |

A compile or a publish does not need a project's release heaps, which can be ~2 GB. It does need
its sim heap: the component pools the caps size live there.

The dev server's settings save (`PUT /api/projects/<name>`) fills a missing heap with its release
default, writes all five and refuses a total over 2048.

**Component types** are different: every game compiled into a build registers
its types at boot, whichever project is open, so their number is a BUILD
setting — the CMake cache variable `BLISS_MAX_COMPONENT_TYPES` (default 64; a
game in its own repository that compiles more in raises it in its own
CMakeLists before `add_subdirectory(engine)`).

## Export

What `tools/export_static.js` gives the static web bundle (`docs/shipping.md`), all optional:

```json
"export": { "title": "My Game", "icon": "export/icon.svg", "entry": "index.html",
            "signal_url": "https://signal.example/api/signal", "pack_mb": 32,
            "cache_mb": 96 }
```

| key | default | what |
|---|---|---|
| `title` | `title`, then the project name | the page title and the boot curtain |
| `icon` | `icon` | a `.png` / `.svg` / `.ico` / `.webp` inside the project, copied beside the page, or a `data:image/...` URI |
| `entry` | `"index.html"` | the page's file name (a plain `.html` name) |
| `signal_url` | none | where drop-in co-op signals (`window.BLISS_SIGNAL_URL`). Without it a bundle plays single-player only: a static host has no `/api/signal` |
| `pack_mb` | 32 | the size of each pack (`--pack-mb` overrides it) |
| `pack_salt` | `""` | any text: gives every pack other bytes and another name, to replace a bad copy a host keeps by content (`docs/shipping.md` ▸ A page open across a release) |
| `cache_mb` | 96 | how many MB of fetched room blocks the page keeps (`docs/shipping.md` ▸ Room by room) |

The dev server keeps the block on a settings save; nothing else reads it.

## Not project.json keys

These look like project keys but are not:

- **The published index** (`index.json`, written by `publish_project.js`) adds `start`,
  `scenes` (the compiled ids), `assets`, `project_assets`, `materials` (the project's `.bmat`
  names), `mesh_info` (each mesh's `[KB, reach in metres]`, for the order meshes are fetched in)
  and `audio` (which file each clip name is). They are derived from the project's
  folders, never authored.
- **`--audio-base <url>`** is a `build_game.py` flag, not a key: a URL the built page tries first
  for the clips left out of `audio_boot`. The dev server passes `/api/project_audio/<project>/`.
- `--start`, `--scenes`, `--assets`, `--sprites`, `--audio`, `--materials` are the build's file
  lists, which the dev server assembles from the project's folders.
