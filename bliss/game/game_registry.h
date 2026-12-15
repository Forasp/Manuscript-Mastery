// What game code adds to the engine, and the hooks the engine calls back.
//
// The engine knows no game. A game's code self-registers (static initialisers in its own
// sources): its component types (game_register_script), the range of game-command ops it
// answers (game_register_cmd_range), and anything it wants run per sim tick or at a scene's
// start and end. The shim calls the game_* entry points below; each simply dispatches to
// whatever registered.
#pragma once

#include "../engine/scene/components.h"

namespace game {

// ---- boot: component types --------------------------------------------------
// Called once by the shim, after the engine's own types: the presentation types every scene
// may use (Environment, Light, PointLight, SpotLight — game_env.cpp), then every registered script's types, in
// registration order (part of the serialized contract).
void game_components_register(bliss::ComponentSystem& cs);
void game_register_script(void (*register_fn)(bliss::ComponentSystem&));

// ---- game commands (engine cmd type 4) --------------------------------------
// A game claims a range of op codes (0..255: an op is one byte on the lockstep wire);
// game_cmd forwards any op in [lo, hi] to its hook,
// verbatim, at the tick boundary. One hook per range; up to 8 ranges; ranges must not overlap.
using GameCmdHook = void (*)(int op, int entity, int a, int b, int c, int d, int e, int f, int g);
void game_register_cmd_range(int lo, int hi, GameCmdHook fn);
bool game_dispatch_cmd_hook(int op, int entity, int a, int b, int c, int d, int e, int f, int g);
void game_cmd(int op, int entity, int a, int b, int c, int d, int e, int f, int g);

// ---- per tick and per scene ---------------------------------------------------
using GameTickHook = void (*)(unsigned long long tick);
using GameSceneHook = void (*)();
void game_register_sim_tick(GameTickHook fn);                         // after components tick; up to 8
// MOTION: game code that moves things each tick and wants the physics pass to see the move
// in the same tick (it runs after commands, before world transforms are composed and
// collision resolves). Up to 8.
void game_register_motion_tick(GameTickHook fn);
void game_motion_tick(unsigned long long tick);   // the shim
void game_register_scene_hooks(GameSceneHook on_new, GameSceneHook on_finish);   // up to 8 pairs
void game_on_scene_new();      // the shim: a scene is being torn down
void game_on_scene_finish();   // the shim: a scene was built or loaded

// ---- drop-in multiplayer: a peer joined or left (docs/networking.md) ----------
// Called INSIDE the sim tick at which the membership change executes — after that tick's
// commands, before motion, physics and the component tick — on every peer, the late joiner
// replaying its way up included. That makes it the place to spawn a joining player's avatar
// and remove a leaving one's: what is created here gets the same entity id everywhere, and
// it is in the very next snapshot a later joiner receives. Slot 0 is the host and never
// arrives here (it is present for the whole session). The same change is also published on
// the sim bus (CH_NET_PEER, bliss::NetPeerEvent) for anything that would rather subscribe.
// Up to 8 hooks, called in registration order.
using GamePeerHook = void (*)(int slot, bool joined, unsigned long long tick);
void game_register_peer_hook(GamePeerHook fn);
void game_peer_event(int slot, bool joined, unsigned long long tick);   // the shim

// ---- the page: what the browser is doing to the game (2026-11-28; docs/shipping.md ▸ Robustness) ----
// Called by the player shell BETWEEN frames, never inside a tick, on this peer only:
//   PAGE_HIDDEN    the tab was hidden (another tab, minimised). A single-player game usually
//                  holds its sim here (world_set_sim_paused(true) when !world_net_active());
//                  in a session the shell keeps the world ticking behind the tab, so do not.
//   PAGE_VISIBLE   it is shown again (undo what PAGE_HIDDEN did). The shell never lets the time
//                  away come back as a burst of ticks.
//   PAGE_SAVE_ASKED  the player pressed a save button on a message of the shell's: the GPU device was
//                  lost, or a release replaced this build (docs/shipping.md ▸ A page open across a
//                  release). Save (world_save_*, world_serialize + world_file_write, world_persist_set)
//                  and answer with world_page_saved(...) (world_api.h), in the hook. The shell waits until
//                  it is on storage, tells the player, and reloads. Keep it short, never wait on anything.
// NOTHING IS SENT WHEN THE PAGE CLOSES, reloads or loses its device (design ruling, 2026-12-15: a game is
// saved when the player asks). What a game wrote before that is still written out.
// Up to 8 hooks, called in registration order. world_page_hidden() says the current state.
enum GamePageEvent : int { PAGE_HIDDEN = 1, PAGE_VISIBLE = 2, PAGE_SAVE_ASKED = 4 };   // (3 was PAGE_SAVE_NOW, sent unasked: retired)
using GamePageHook = void (*)(int event);
void game_register_page_hook(GamePageHook fn);
void game_page_event(int event);   // the shim
int  game_page_hook_count();        // how many games registered one (0: the shell offers no save button; nor does it to a joiner)

// ---- presentation types the engine's renderers read (game_env.cpp) ------------
struct EnvironmentState {               // one per scene: the sky
    bliss::i32 sky_r = 20, sky_g = 27, sky_b = 50;
    bliss::i32 sky_texture = 0;         // DataTable string: a panorama asset, or empty
    bliss::i32 sky_tint_r = 1000, sky_tint_g = 1000, sky_tint_b = 1000;
    // ---- APPENDED 2026-11-25: read by the ADVANCED lighting model only (project.json
    // "lighting_model"). The simple model never reads them, so every scene written
    // before them renders exactly as it did. docs/decisions.md ▸ Lighting models.
    bliss::i32 ambient_r = 420, ambient_g = 440, ambient_b = 520;   // hemisphere: the sky half
    bliss::i32 ground_r = 260, ground_g = 230, ground_b = 200;      // hemisphere: the ground half
    bliss::i32 ambient = 350;           // milli: how much of the hemisphere reaches a surface
    bliss::i32 fog_r = 120, fog_g = 110, fog_b = 100;
    bliss::i32 fog_density = 0;         // milli per metre (0 = no fog)
    bliss::i32 fog_start = 0;           // milli metres from the eye before fog begins
    bliss::i32 exposure = 1000;         // milli: scales the whole frame before tone mapping
    bliss::i32 shafts = 0;              // milli: the directional light seen in the air (appended)
};
struct LightState {                     // forward = the light's direction (the SUN: directional)
    bliss::i32 on = 1000;
    bliss::i32 intensity = 1000;
    bliss::i32 col_r = 1000, col_g = 950, col_b = 880;
    // ---- APPENDED 2026-11-25 (advanced model only, see EnvironmentState)
    bliss::i32 shadows = 1000;          // 0/1000: casts cascaded shadows
    bliss::i32 shadow_distance = 30000; // milli metres from the eye the cascades cover
};
// PointLight and SpotLight (2026-11-25). One state struct: a spot is a point with a cone.
// The object's position is the light's; a spot points along the object's forward (-Z), as
// the sun does. Read by the advanced lighting model only — the simple model has one sun.
struct LocalLightState {
    bliss::i32 on = 1000;
    bliss::i32 intensity = 1000;        // milli; 1000 = the colour at full strength at the centre
    bliss::i32 col_r = 1000, col_g = 820, col_b = 600;
    bliss::i32 range = 6000;            // milli metres: the light reaches exactly zero here
    bliss::i32 flicker = 0;             // milli: 0 steady .. 1000 gutters to black
    bliss::i32 flicker_speed = 6000;    // milli Hz
    bliss::i32 shadows = 0;             // 0/1000: wants a cube shadow (budgeted, see lighting.h)
    bliss::i32 bounce = 150;            // milli: share of the light added as soft fill (cheap bounce)
    bliss::i32 inner_angle = 15000;     // SpotLight only: milli DEGREES, half-angle of the full cone
    bliss::i32 outer_angle = 30000;     // SpotLight only: milli degrees, half-angle where it reaches 0
    bliss::i32 beam = 0;                // SpotLight only (2026-11-26): milli, how thick the air is in
                                        // its cone (a visible beam; 0 none): docs/lighting.md ▸ Beams
};
// ---- ATMOSPHERE, PARTICLES, DECALS (2026-11-25, docs/atmosphere.md) -------------------
// All presentation: never hashed, never on the wire. A game that keeps a clock keeps it in
// its own sim and hands the renderer the VALUE (world_atmosphere_set) — the renderer never
// decides what time it is.
//
// Atmosphere: one per scene. The time and season the scene is drawn at. The authored pair is
// the editor's scrubber (and what a scene opens at); rt_* is what a game sets and the
// renderer reads.
struct AtmosphereState {
    bliss::i32 on = 1000;
    bliss::i32 time = 12000;            // milli HOURS, 0..24000
    bliss::i32 season = 0;              // milli seasons, 0..4000 wrapping: 0 winter, 1 spring, 2 summer, 3 autumn
    bliss::i32 sun = -1;                // FIELD_ENTITY: the Light it drives (-1 = the first Light)
    bliss::i32 drive_sun_dir = 1000;    // 0/1000: the keys' elevation / azimuth turn that Light
    // ---- runtime
    bliss::i32 rt_time = 12000, rt_season = 0;
};
// AtmosphereKey: what the scene looks like at one time (of one season, or of every season).
// Anywhere in the scene (conventionally under the Atmosphere object); the renderer blends the
// two keys either side of the time, and the two seasons either side of the season.
struct AtmosphereKeyState {
    bliss::i32 time = 12000;            // milli hours
    bliss::i32 season = -1000;          // -1000 = every season, else 0 / 1000 / 2000 / 3000
    bliss::i32 sun_r = 1000, sun_g = 950, sun_b = 880;
    bliss::i32 sun_intensity = 1000;
    bliss::i32 sun_elevation = 45000;   // milli degrees above the horizon the light comes from
    bliss::i32 sun_azimuth = 0;         // milli degrees, from -Z toward +X
    bliss::i32 sky_r = 20, sky_g = 27, sky_b = 50;
    bliss::i32 ambient_r = 420, ambient_g = 440, ambient_b = 520;
    bliss::i32 ground_r = 260, ground_g = 230, ground_b = 200;
    bliss::i32 ambient = 350;
    bliss::i32 fog_r = 120, fog_g = 110, fog_b = 100;
    bliss::i32 fog_density = 0;
    bliss::i32 exposure = 1000;
    bliss::i32 shafts = 0;              // milli: how visible the directional light is in the air
};
// ParticleEmitter: a pool of GPU-simulated billboards. Emits along the object's +Y.
struct ParticleEmitterState {
    bliss::i32 on = 1000;
    bliss::i32 rate = 20000;            // milli particles per second
    bliss::i32 lifetime = 3000;         // milli seconds
    bliss::i32 speed = 300;             // milli m/s along the emission direction
    bliss::i32 spread = 25000;          // milli degrees: half-angle of the cone around +Y
    bliss::i32 gravity = 0;             // milli m/s² (negative falls)
    bliss::i32 drag = 0;                // milli per second
    bliss::i32 turbulence = 0;          // milli m/s of curling wander
    bliss::i32 size = 60;               // milli m at birth
    bliss::i32 size_end = 60;           // milli m at death
    bliss::i32 col_r = 1000, col_g = 1000, col_b = 1000;
    bliss::i32 col_end_r = 1000, col_end_g = 1000, col_end_b = 1000;
    bliss::i32 alpha = 1000, alpha_end = 0;
    bliss::i32 shape = 0;               // 0 point, 1 sphere, 2 box
    bliss::i32 extent = 0;              // milli m: the sphere's radius / the box's half-size
    bliss::i32 blend = 0;               // 0 soft (alpha), 1 additive (glow)
    bliss::i32 lit = 1000;              // 0/1000: lit by the scene's lights (dust in a beam)
    bliss::i32 max = 256000;            // milli slots (1000 = one): the pool slots this emitter owns
    bliss::i32 emissive = 0;            // milli: glow added on top of the lighting
    // ---- runtime
    bliss::i32 rt_accum = 0;            // milli particles owed (presentation clock)
    bliss::i32 rt_burst = 0;            // a burst asked for (world_particles_burst)
    // a burst thrown along a world direction this once (world_particles_burst_toward, 2026-11-28)
    float rt_dx = 0.f, rt_dy = 1.f, rt_dz = 0.f;
    bliss::i32 rt_dir = 0;              // 1: the next frame's spawn goes along rt_d*
    bliss::i32 rt_spread = -1;          // milli degrees for that frame (-1: the emitter's own)
    // ...and from a world point instead of the emitter (world_particles_burst_at)
    float rt_px = 0.f, rt_py = 0.f, rt_pz = 0.f;
    bliss::i32 rt_at = 0;
};
// Decal: a box that paints what is inside it, projected along the object's -Y (onto a floor
// for an upright object). Uses a MATERIAL's base map, colour and variants.
struct DecalState {
    bliss::i32 on = 1000;
    bliss::i32 material = 0;            // FIELD_STRING: a .bmat (its base_map / base_maps, base_color)
    bliss::i32 size_x = 1000, size_y = 500, size_z = 1000;   // milli m, the full box
    bliss::i32 opacity = 1000;
    bliss::i32 mode = 0;                // 0 multiply (soot, stains), 1 lit paint over (dust, colour)
    bliss::i32 variant = 0;             // milli, as MeshRenderer.variant
    bliss::i32 angle_fade = 500;        // milli: fades where the surface turns away from the projection
    bliss::i32 col_r = 1000, col_g = 1000, col_b = 1000;   // tint (with no map: a soft round mark of this colour)
};
struct PresentationTypes { int environment = -1, light = -1, point_light = -1, spot_light = -1,
                           atmosphere = -1, atmosphere_key = -1, particle_emitter = -1, decal = -1; };
extern PresentationTypes TYPES;
void game_env_register(bliss::ComponentSystem& cs);

} // namespace game
