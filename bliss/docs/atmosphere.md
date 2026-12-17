# Atmosphere, particles and decals

This page is the
reference. Everything here is **presentation**: none of it is hashed, none of it reaches the
lockstep wire, and nothing reads it back into a simulation. It builds on the advanced lighting
model (`docs/lighting.md`), and says below what the simple model keeps. All of it is declared in
`game/game_env.cpp` / `game/game_registry.h` and listed for the renderer by
`shell/render_atmo.inc`. History: added 2026-11-25; spot-light beams, soft particles and the
half-resolution shaft passes on 2026-11-26.

## The day: `Atmosphere` and `AtmosphereKey`

A scene is drawn at a **time** and a **season**. A game keeps its clock in its own sim (ticks,
never the wall, so seeded runs reproduce) and hands the renderer the value:

```cpp
#include "game/world_api.h"
world_atmosphere_set(milli_hours /* 0..24000 */, milli_season /* 0 winter, 1000 spring, 2000 summer, 3000 autumn; wraps */);
```

Every frame or only when it changes, either way; a value set mid-frame shows that frame. It sets
every Atmosphere in the scene. JS can call `Module._bliss_atmosphere_set` with the same arguments.

**Atmosphere** (one per scene, capacity 4; fields are milli):

| field | default | |
|---|---|---|
| `on` | 1000 | |
| `time` | 12000 | hours (0..24): the scene opens at this, and the inspector scrubs it |
| `season` | 0 | 0 winter · 1 spring · 2 summer · 3 autumn, wrapping (3.4 = late autumn) |
| `sun` | -1 | the `Light` it drives (an object reference; -1 = the first Light) |
| `drive_sun_dir` | 1000 | the keys' elevation/azimuth turn that Light (0: only its colour and strength) |

The authored `time` / `season` are the editor's scrubber. `world_atmosphere_set` writes their
runtime copies (`rt_time`, `rt_season`), so play never edits the scene.

**AtmosphereKey** objects (anywhere in the scene, capacity 64; the preset puts them under the
Atmosphere) describe one hour, of one season or of every season. Defaults in brackets:

`time` (hours, [12]), `season` (-1 = every season [-1], else 0…3), `sun_r/g/b` [1 0.95 0.88],
`sun_intensity` [1, up to 5], `sun_elevation` (degrees above the horizon the light comes
**from** [45]), `sun_azimuth` (degrees, from −Z toward +X [0]: −90 means it comes from −X and
shines toward +X), `sky_r/g/b`, `ambient_r/g/b` + `ground_r/g/b` + `ambient` (the hemisphere),
`fog_r/g/b`, `fog_density`, `exposure`, `shafts` (these default to the Environment's defaults,
`docs/lighting.md` ▸ Components).

**How a time is drawn.** For the season on each side of `season`, take that season's own keys
**merged over** the every-season keys (a season names only the hours it changes, such as a
winter noon, and borrows the rest). Blend the two keys on each side of the hour around the
24-hour circle, smoothstepped; azimuth takes the short way round. Then blend the two seasons by
the fraction. An Atmosphere with no keys does nothing.

What it drives:

| | advanced model | simple model |
|---|---|---|
| the directional Light's colour, strength, direction | ✓ | ✓ |
| the clear (sky) colour | ✓ | ✓ |
| hemisphere ambient, fog, exposure | ✓ (replacing the Environment's) | — (simple has none) |
| light shafts | ✓ | — |

Editor: Assets ▸ Environment ▸ **Day & Seasons** makes an Atmosphere (opening at noon in
spring, season 1), a shadowed **Window Light** it drives, and eight keys (dawn, noon, dusk and night for
every season; winter, summer and autumn noons; autumn dusk), all ordinary objects you can edit.
Select the Atmosphere and drag its `time` / `season` to watch the day.

### Light shafts — the sun in the air

`Environment.shafts` (0..4, or the keys' `shafts`, which replace it) makes the directional light
visible in the air wherever its cascaded shadows say it reaches; the sun must have `shadows` on.
A pass of its own, after the scene, marches `lighting.shaft_steps` (default 16, 0..32) from the
eye to each surface at half resolution, sampling the sun's cascades, with a forward-scattering
phase; a 4×4 Bayer jitter gives every 4×4 block of half pixels all 16 sub-step offsets, and the
composite averages that block (weighted by distance, so a beam never bleeds across a
silhouette) and adds it to the scene. Until 2026-11-26 the mesh shader marched every pixel with
an unfiltered jitter, which showed as a fine grid on sunlit surfaces.

A window lets a shaft through and the wall around it does not, so a shaft "falls only at dusk"
when the dusk key puts the light low in the window's direction. A game checks such a puzzle in
its own sim, from its own clock and geometry, never from pixels. Range: up to the sun's
`shadow_distance`, and indoors to the drawn room's far side (`docs/lighting.md` ▸ Big rooms).

Cost: `gpu.shafts`. `tests/perf_beam.js` read 0.25 ms at 1920 × 1080 with 24 steps in the
furnished hall fixture on a mid-to-high-end laptop GPU (the Beams table below). Fewer steps cost
less; `lighting.shaft_steps: 0` turns shafts (and beams) off.

### Beams — a spot light's cone in the air

`SpotLight.beam` (milli, 0 = none, up to 8000) makes a spot light's cone visible in the air: a
desk lamp, a lantern through dust, a searchlight. It is the light's own beam, not a separate
object, so it always matches what the lamp lights. It points where the lamp points, has the
lamp's colour, flicker, range and inner/outer cone, and is cut by the lamp's own cube shadow.
An object held in the beam throws a dark wedge through it. With `shadows` off the beam is
unshadowed.

It runs in the light shafts' passes: the same half-resolution march, the same 4×4 dither and the
same distance-aware composite. Over each pixel, the ray is marched across the stretch inside
the light's reach and in front of the surface (`lighting.shaft_steps`, at least 8). Each step
adds the light's falloff × its cone × its cube shadow × a forward-scattering phase (g = 0.35),
times `beam / 1000` as the air's density per metre. A beam is also drawn against the sky; there
the composite averages the 4×4 block of sky half-pixels. Either a sun shaft or a beam runs the
passes; up to **8** beams a frame, the first 8 lit spot lights the view keeps. The renderer
reports `stats.beams`. Editor: the **Lamp Beam** light preset is a shadowed SpotLight with
`beam` 1.5.

| `beam` | looks like |
|---|---|
| 0 | no beam (the default: existing scenes are unchanged) |
| 500–1500 | a dusty room: a soft cone you notice |
| 2000–3000 | a lamp in smoke: a solid shaft (`tests/e2e_beam.js` uses 2500 with intensity 4) |

What it is NOT:
- **It is presentation, like every light**: never hashed, and nothing the sim decides may read it.
  If a lamp must reveal something, the game works that out in its own sim from the lamp's
  angle and the geometry.
- **There is no beam in the simple model or on WebGL2.** Those draw one sun and no spot lights at
  all, so a spot light's beam has nothing to belong to. This is the reason it is a field of
  SpotLight rather than a mesh or particles: in the advanced model it comes free with the
  lamp's light and shadow. The editor already marks SpotLight as advanced-only. A project that
  must show a beam in the simple model can place an emissive mesh shaped like a cone
  (`ParticleEmitter` is advanced-only too).
- Point lights have no beam (a point light's glow is a later piece).

Cost: per beam, the march's steps over the half-resolution pixels the beam's reach covers, each
with one cube-shadow tap; the GPU timing is `gpu.shafts`. **Measured 2026-11-26**
(`tests/perf_beam.js`, two runs):
- the setup: the furnished hall fixture (`bighall`: 3,000 props, 60 lights), 1920 × 1080, Edge,
  a mid-to-high-end laptop GPU, `shaft_steps` 24;
- eight shadowed SpotLights hang down the view at 3.6 m. They are lit in every row; only how many
  have `beam` 2000 changes.

| beams | `gpu.shafts`, the hall's sun shafts on | the sun's shafts off | frame, shafts on (run 1 / run 2) |
|---|---|---|---|
| 0 | 0.25 ms | 0 (no pass) | 3.82 / 3.08 ms |
| 1 | 0.28 ms | 0.14 ms | 4.40 / 3.65 ms |
| 4 | 0.38 ms | 0.29 ms | 4.54 / 3.80 ms |
| 8 | 0.55 ms | 0.46 ms | 4.92 / 4.09 ms |

So a beam costs the pass about **0.04 ms**, and a scene with no sun shafts pays about 0.1 ms more
for the pass itself with its first beam. The whole frame moves more than the pass:
+0.5 to 0.6 ms with the first beam and +1.0 to 1.1 ms with eight, in both runs. That
is not explained yet; the pass's timestamps do not account for it. Budget about 1 ms for a room's
beams at 1080p until it is understood.

## `ParticleEmitter`

A pool of 32,768 GPU-simulated billboards shared by every emitter (at most 256 emitters, the
component's capacity). Each emitter owns a ring of `max` slots, and its spawns reuse the oldest;
an emitter that does not fit in what is left of the pool waits. The emitter list is built in
C++ on the presentation clock (`bliss_render_emitters`; a frame's step is capped at 100 ms, so a
tab coming back does not flood the room). Spawning and integration run in one compute pass, and
drawing is one instanced draw for soft particles and one for additive ones. Emission is along
the object's **+Y**. A dormant room's emitters are not listed: they owe nothing while it sleeps.

**Near the eye (2026-11-28).** Particles fade out as they
near the camera:
- gone within 0.25 m plus their size;
- whole from 0.6 m plus twice their size.

A dust mote drifting a hand's length from the eye used to draw a 40–100 px blob over whatever
the player looked at (a held item). Soft particles still fade them against what is
behind them. Verified by `tests/e2e_particle_near.js`: with the fade, a dense cluster adds 0 at
0.22 m; without it, 65 on a 0–255 scale.

| field | default | |
|---|---|---|
| `on` | 1000 | |
| `rate` | 20 | per second (0..2000) |
| `lifetime` | 3 | seconds (±20 % per particle; 0.05..60) |
| `speed` | 0.3 | m/s (±20 %) |
| `spread` | 25 | degrees: the cone's half-angle around +Y (180 = every way) |
| `gravity` | 0 | m/s² along world Y (negative falls) |
| `drag` | 0 | per second |
| `turbulence` | 0 | m/s of curling drift |
| `size`, `size_end` | 0.06 | metres, at birth and death |
| `col_*`, `col_end_*` | white | display-space colour at birth and death |
| `alpha`, `alpha_end` | 1, 0 | |
| `shape` | 0 | 0 point · 1 sphere · 2 box |
| `extent` | 0 | the sphere's radius / the box's half-size (m) |
| `blend` | 0 | 0 soft (alpha) · 1 additive (glow) |
| `lit` | 1000 | lit by the sky, the sun (shadowed, so dust glints in a shaft) and the nearest lights |
| `max` | 256 | pool slots this emitter owns (1..16384), also the most it spawns in one frame |
| `emissive` | 0 | its colour added on top, unlit (0..20) |

`world_particles_burst(entity, count)` asks for a one-off puff (a spell, an impact, a magic
effect): `count` particles on the emitter's next frame, capped at its `max`. A burst asked of a
dormant room's emitter waits for the room to wake.

Particles are **soft** against the scene (2026-11-26): each billboard fades out over its own
half-size as it nears the surface behind it, so smoke meets a floor or a wall without a hard
line. They are not sorted against each other (soft smoke can show its order), and they do not
collide. Advanced model only; the simple model draws none.

## Spell and magic effects — flashes, gutters, directed bursts, heat shimmer

Generic pieces a game builds its magic from, beside `ParticleEmitter` and its bursts. All are
**presentation**: nothing is hashed, they run on the display clock the shell hands the light
list, and two peers may see a flash a frame apart. Call them from the sim when the thing happens.
They are advanced-model only, like particles.

| call | what it does |
|---|---|
| `world_light_flash(entity, x, y, z, r, g, b, intensity, range, attack_ms, decay_ms)` | a point light that swells over `attack_ms` and dies over `decay_ms` by itself: the cast, the dispel. At (x, y, z), or riding `entity` offset by it (-1: none). Colour display-space, intensity as a PointLight's, range in metres. It falls quickly with a long tail, `(1 − u)²`. Up to 32 at once (the one nearest its end makes way). No shadow. |
| `world_light_gutter(entity, depth, ms)` | the PointLight or SpotLight on `entity` sputters (fast, uneven, mostly downward) and dips by up to `depth` (0..1), easing back to steady over `ms`. A spell that drinks the light: gutter every lamp within reach. Again on the same lamp: it starts over. Up to 64. |
| `world_particles_burst_toward(entity, count, dx, dy, dz, spread_deg)` | `world_particles_burst` thrown along a world direction this once, in a cone of `spread_deg` (< 0: the emitter's own): an object drawn toward you, pushed away, fleeing. The emitter's own facing is untouched. |
| `world_particles_burst_at(entity, count, x, y, z, dx, dy, dz, spread_deg)` | the same from a WORLD POINT instead of the emitter, this once: one cue emitter (a room's, the player's) streams particles from any object toward any other without moving anything. |
| **`HeatShimmer`** (a component) | the air over the object wavers on screen: an enchanted object, a brazier. Fields: `on`; `radius` (milli m, 350); `rise` (milli m above the object, 250: heat rises); `strength` (1000 bends the picture by 1 % of the screen's height at the circle's heart); `speed` (1000). The composite warps the scene inside each projected circle, most at the heart and none at the edge, in ripples sized to the circle, so they keep their size with distance. Up to 8 at once, the nearest the eye first. |

Shell and test exports: `bliss_light_flash`, `bliss_light_gutter`,
`bliss_particles_burst_toward`, `bliss_particles_burst_at`, `bliss_particles_burst`, `bliss_render_flash_count`, and
`bliss_render_shimmers` with `_count` and `_stride` (8 floats: centre, radius, strength,
speed, entity).

Verified by `bliss_smoke` ("fx OK") and `tests/e2e_spellfx.js` (Edge). The e2e measures the
picture:
- a flash brightens the wall by it, then lets go;
- a guttered lamp's wall dips, then steadies;
- a burst thrown right brightens only the right, and thrown left, only the left;
- the shimmer moves the pixels in its circle and none outside, and nothing while it is off;
- the player page shows the shimmer through a compiled scene.

Cost: a flash is a light in the clustered list for its life. A gutter is a multiply.
The shimmer is a few sines per pixel in the composite, and only inside its circles.

## `Decal`

A box that paints what lies inside it, projected along the object's **−Y**, so an upright decal
object paints the floor beneath it.

| field | default | |
|---|---|---|
| `on` | 1000 | |
| `material` | "" | a `.bmat`: its `base_map` (with alpha) or `base_maps` + `variant`, and `base_color` |
| `size_x/y/z` | 1, 0.5, 1 | metres: the box (y is the depth it reaches) |
| `opacity` | 1 | |
| `mode` | 0 | 0 **multiply** (soot, water, stains: darkens what is there and keeps its lighting) · 1 **lit paint** (dust, chalk, a scrap of paper: lit like the surface it lies on) |
| `variant` | 0 | as `MeshRenderer.variant` |
| `angle_fade` | 0.5 | fades where the surface turns away from the projection |
| `col_r/g/b` | white | tint. With no material, or a material with no base map, the decal is a soft round mark of this colour |

The scene's depth is read back after the opaque pass, so decals land on every mesh, cross
corners and fade at the box's ends. Decals are culled to the view; up to 512 in view (capacity
512). A decal's material streams like any other (`docs/lighting.md` ▸ Texture streaming).
Advanced model only.

## Editor presets — Assets ▸ Effects

Drop a preset on an object to attach it there, or click with nothing selected to make a new
object. Each is an ordinary component with these fields set; edit them freely.

| preset | component | what it sets |
|---|---|---|
| **Dust Motes** | ParticleEmitter | slow lit specks drifting in a 5 m box (additive, 600 slots) |
| **Candle Smoke** | ParticleEmitter | a thin soft plume that widens as it rises (64 slots) |
| **Magic Wisps** | ParticleEmitter | purple-to-teal glowing wisps curling around a 0.4 m sphere (additive, unlit, emissive 2) |
| **Embers** | ParticleEmitter | orange sparks thrown up and falling back (additive, unlit, emissive 3) |
| **Dark Motes** | ParticleEmitter | dark lit motes lifting off a surface, from a 2 m box (600 slots) |
| **Glow Points** | ParticleEmitter | a few still points with a faint glow (additive, unlit, emissive 1.6) |
| **Soot** | Decal | a dark multiply patch, 1.2 m |
| **Dust Patch** | Decal | a pale lit-paint patch, 2 m |
| **Tea Stain** | Decal | a brown multiply ring mark, 0.8 m |

The day preset (**Day & Seasons**) is in the Environment folder, with the light presets.

## The C++ ⇄ JS contract

`bliss_render_env()` gains [19] shafts and [20] "an Atmosphere drives this".
`bliss_atmosphere_simple()` (12 floats: active, sky rgb, toward-light xyz, —, has-direction,
sun rgb × strength). `bliss_render_emitters(dt_ms)` with `_count`/`_stride` (32 floats, laid
out in `shell/render_atmo.inc`). `bliss_render_decals()` with `_count`/`_stride` (20 floats).
`bliss_atmosphere_set(milli_hours, milli_season)`.

## Fixture

`tests/fixtures/projects/candlelit` ▸ **window_room**: a 12 m room with one west window, keys
that throw the dusk shaft onto a brass plate, dust in the air, a smoking candle, wisps over a
prop, soot, a dust patch, a stain and a scrap of paper. `tests/e2e_atmosphere.js` pins it.
