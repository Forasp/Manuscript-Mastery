// ---- MAGIC'S LIGHT AND AIR (2026-11-28, docs/atmosphere.md ▸ Spell and magic effects) ----------
// Included by main.cpp after render_lights.inc. Generic, presentation-only pieces a game builds
// its spell and magic effects from, beside ParticleEmitter's bursts:
//   * a FLASH: a point light that swells and dies on its own (a cast, a dispel), at a point or
//     riding an object (world_light_flash);
//   * a GUTTER: a lamp that sputters and dips for a while, then steadies (world_light_gutter): a
//     spell that drinks the light;
//   * a DIRECTED BURST: a ParticleEmitter's puff thrown along a world direction this once,
//     whatever way the emitter faces (world_particles_burst_toward): an object drawn to you, pushed
//     away, fleeing;
//   * HEAT SHIMMER: a component; the air over it wavers on screen (the advanced model's
//     composite warps the picture in its circle): a brazier, an enchanted object.
// None of it is simulation: nothing is hashed, it runs on the display clock the shell hands the
// light list (wall milliseconds), and two peers may see a flash a frame apart.

// ---- flashes ----------------------------------------------------------------------------------
struct LightFlash {
    i32 ent = -1;                 // rides this object (-1: a fixed point)
    float off[3] = {};            // world offset from the object, or the point
    float col[3] = {};            // display-space colour
    float k = 0.f, range = 0.f;   // peak strength, reach (m)
    float attack = 0.f, decay = 0.f;   // seconds
    double t0 = -1.0;             // wall ms of its first frame (-1: not drawn yet)
    bool live = false;
};
static constexpr int FLASH_MAX = 32;
static LightFlash g_flashes[FLASH_MAX];
static int fx_flash(int entity, const float* p, const float* c, float k, float range, int attack_ms, int decay_ms) {
    int slot = -1;
    for (int i = 0; i < FLASH_MAX; ++i) if (!g_flashes[i].live) { slot = i; break; }
    if (slot < 0) {                                  // all burning: the one nearest its end makes way
        double best = 1e300;
        for (int i = 0; i < FLASH_MAX; ++i) {
            const double end = g_flashes[i].t0 < 0 ? 1e299 : g_flashes[i].t0 + 1000.0 * (g_flashes[i].attack + g_flashes[i].decay);
            if (end < best) { best = end; slot = i; }
        }
    }
    LightFlash& f = g_flashes[slot];
    f = LightFlash{};
    f.ent = entity; f.live = true;
    for (int a = 0; a < 3; ++a) { f.off[a] = p[a]; f.col[a] = c[a]; }
    f.k = k > 0.f ? k : 0.f; f.range = range > 0.05f ? range : 0.05f;
    f.attack = float(attack_ms < 0 ? 0 : attack_ms) / 1000.f;
    f.decay = float(decay_ms < 1 ? 1 : decay_ms) / 1000.f;
    return slot;
}
// the strength now (0 when done: the flash is let go)
static float fx_flash_env(LightFlash& f, double time_ms) {
    if (f.t0 < 0.0) f.t0 = time_ms;
    const float t = float((time_ms - f.t0) / 1000.0);
    if (t < f.attack) return f.attack > 0.f ? t / f.attack : 1.f;
    const float u = (t - f.attack) / f.decay;
    if (u >= 1.f) { f.live = false; return 0.f; }
    return (1.f - u) * (1.f - u);                      // a quick fall, a long tail
}

// ---- glows (2026-12-13, the director's FP playtest FP-5/7: "a point light glowing inside the shelf") -------------
// A STEADY presentation light, at a point or riding an object, on until the game turns it off: the shelf a held book
// goes home to, glowing warm inside its compartment. Eased in and out over fade seconds (a light that pops reads as a
// fault). Presentation only, never hashed; no shadow; a handle per glow (the game keeps it and turns it off).
struct LightGlow {
    i32 ent = -1;                 // rides this object (-1: a fixed point)
    float off[3] = {};            // world offset from the object, or the point
    float col[3] = {};            // display-space colour
    float k = 0.f, range = 0.f;   // strength, reach (m)
    float fade = 0.25f;           // seconds in and out
    float level = 0.f;            // 0..1 now
    bool on = false, live = false;
    double t_last = -1.0;         // wall ms of the last frame it was eased
};
static constexpr int GLOW_MAX = 16;
static LightGlow g_glows[GLOW_MAX];

// ---- gutters ----------------------------------------------------------------------------------
struct LightGutter { i32 ent = -1; float depth = 0.f, dur = 0.f; double t0 = -1.0; };
static constexpr int GUTTER_MAX = 64;
static LightGutter g_gutters[GUTTER_MAX];
// a lamp's strength multiplier now: 1 steady; a guttering one sputters (fast, uneven) and dips by
// up to `depth`, the dip easing back to steady over the gutter's length
static float fx_gutter(i32 e, double time_ms) {
    for (auto& g : g_gutters) {
        if (g.ent != e || g.dur <= 0.f) continue;
        if (g.t0 < 0.0) g.t0 = time_ms;
        const float u = float((time_ms - g.t0) / 1000.0) / g.dur;
        if (u >= 1.f) { g.ent = -1; g.dur = 0.f; return 1.f; }
        const float env = u < 0.08f ? u / 0.08f : 1.f - (u - 0.08f) / 0.92f;
        const float ph = float((u32(e) * 2246822519u) >> 8) / float(1u << 24) * 6.2831853f;
        const float t = float(std::fmod(time_ms / 1000.0, 10000.0));
        // a sputter: two quick sines and a slow one, mostly down (a flame starved, not a strobe)
        const float n = 0.5f + 0.5f * (0.55f * std::sin(t * 31.f + ph) + 0.3f * std::sin(t * 47.3f + 2.f * ph) +
                                       0.15f * std::sin(t * 7.1f + ph));
        float m = 1.f - g.depth * env * (0.45f + 0.55f * n);
        return m < 0.f ? 0.f : m;
    }
    return 1.f;
}

// ---- the game's side (game/world_api.h) ----
namespace game {
int world_light_flash(int entity, float x, float y, float z, float r, float g, float b,
                      float intensity, float range, int attack_ms, int decay_ms) {
    if (entity >= 0 && !g_entities.is_object(entity)) entity = -1;
    const float p[3] = { x, y, z }, c[3] = { r, g, b };
    return fx_flash(entity, p, c, intensity, range, attack_ms, decay_ms);
}
void world_light_gutter(int entity, float depth, int ms) {
    if (!g_entities.is_object(entity) || ms <= 0) return;
    LightGutter* slot = nullptr;
    for (auto& g : g_gutters) if (g.ent == entity) { slot = &g; break; }     // again: it starts over
    if (!slot) for (auto& g : g_gutters) if (g.ent < 0 || g.dur <= 0.f) { slot = &g; break; }
    if (!slot) return;
    slot->ent = entity; slot->dur = float(ms) / 1000.f; slot->t0 = -1.0;
    slot->depth = depth < 0.f ? 0.f : (depth > 1.f ? 1.f : depth);
}
int world_light_glow(int handle, int entity, float x, float y, float z, float r, float g, float b,
                     float intensity, float range, int fade_ms) {
    if (entity >= 0 && !g_entities.is_object(entity)) entity = -1;
    int slot = (handle >= 0 && handle < GLOW_MAX && g_glows[handle].live) ? handle : -1;    // the same glow, moved
    if (slot < 0) for (int i = 0; i < GLOW_MAX; ++i) if (!g_glows[i].live) { slot = i; break; }
    if (slot < 0) return -1;                                   // (all sixteen burning: none)
    LightGlow& G = g_glows[slot];
    if (!G.live) G = LightGlow{};
    G.live = true; G.on = true; G.ent = entity;
    G.off[0] = x; G.off[1] = y; G.off[2] = z; G.col[0] = r; G.col[1] = g; G.col[2] = b;
    G.k = intensity > 0.f ? intensity : 0.f; G.range = range > 0.05f ? range : 0.05f;
    G.fade = float(fade_ms < 1 ? 1 : fade_ms) / 1000.f;
    return slot;
}
void world_light_glow_off(int handle) {
    if (handle < 0 || handle >= GLOW_MAX || !g_glows[handle].live) return;
    g_glows[handle].on = false;                                // (it fades, then is let go: by the light list's pass,
    if (g_lighting_model != 1) g_glows[handle].live = false;   //  which the simple model never runs)
}
void world_particles_burst_toward(int entity, int count, float dx, float dy, float dz, float spread_deg) {
    if (game::TYPES.particle_emitter < 0 || count <= 0) return;
    auto* P = static_cast<game::ParticleEmitterState*>(g_comps.state(u32(game::TYPES.particle_emitter), entity));
    if (!P) return;
    const float l = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (l > 1e-6f) { P->rt_dx = dx / l; P->rt_dy = dy / l; P->rt_dz = dz / l; P->rt_dir = 1; }
    P->rt_spread = spread_deg >= 0.f ? i32(spread_deg * 1000.f) : -1;
    P->rt_burst += count;
}
void world_particles_burst_at(int entity, int count, float x, float y, float z, float dx, float dy, float dz, float spread_deg) {
    if (game::TYPES.particle_emitter < 0 || count <= 0) return;
    auto* P = static_cast<game::ParticleEmitterState*>(g_comps.state(u32(game::TYPES.particle_emitter), entity));
    if (!P) return;
    P->rt_px = x; P->rt_py = y; P->rt_pz = z; P->rt_at = 1;
    world_particles_burst_toward(entity, count, dx, dy, dz, spread_deg);
}
}
// the same for a shell or a test (wall-clock presentation, like the game's)
BLISS_EXPORT int bliss_light_flash(int entity, float x, float y, float z, float r, float g, float b,
                                   float intensity, float range, int attack_ms, int decay_ms) {
    return game::world_light_flash(entity, x, y, z, r, g, b, intensity, range, attack_ms, decay_ms);
}
BLISS_EXPORT void bliss_light_gutter(int entity, float depth, int ms) { game::world_light_gutter(entity, depth, ms); }
BLISS_EXPORT void bliss_particles_burst_toward(int entity, int count, float dx, float dy, float dz, float spread_deg) {
    game::world_particles_burst_toward(entity, count, dx, dy, dz, spread_deg);
}
BLISS_EXPORT void bliss_particles_burst(int entity, int count) { game::world_particles_burst(entity, count); }
BLISS_EXPORT void bliss_particles_burst_at(int entity, int count, float x, float y, float z, float dx, float dy, float dz, float spread_deg) {
    game::world_particles_burst_at(entity, count, x, y, z, dx, dy, dz, spread_deg);
}

// the flashes into the light list (bliss_render_lights, after the local lights): kind 1, no shadow
static void fx_emit_flashes(const float* vp, double time_ms) {
    const bool regions = region_gate();
    for (int i = 0; i < FLASH_MAX && u32(g_light_count) < LIGHT_MAX; ++i) {
        LightFlash& f = g_flashes[i];
        if (!f.live) continue;
        if (f.ent >= 0 && (!g_entities.is_object(f.ent) || !g_entities.active_world(f.ent))) { f.live = false; continue; }
        if (f.ent >= 0 && regions && region_frozen(f.ent)) continue;      // sleeps with its room (and waits)
        const float env = fx_flash_env(f, time_ms);
        if (env <= 0.f) continue;
        float pose[7] = {};
        if (f.ent >= 0) light_pose(f.ent, pose);
        const float c[3] = { pose[0] + f.off[0], pose[1] + f.off[1], pose[2] + f.off[2] };
        if (!light_sphere_visible(vp, c, f.range)) continue;
        float* o = g_lights + u32(g_light_count) * LIGHT_FLOATS;
        std::memset(o, 0, sizeof(float) * LIGHT_FLOATS);
        o[0] = 1.f;
        o[1] = c[0]; o[2] = c[1]; o[3] = c[2]; o[4] = f.range;
        o[5] = f.col[0]; o[6] = f.col[1]; o[7] = f.col[2];
        o[13] = -1.f; o[14] = 0.25f; o[15] = float(-2 - i);   // no entity of its own
        o[18] = env; o[19] = f.k * env;
        ++g_light_count;
    }
}
// the glows into the light list, after the flashes: kind 1, no shadow; eased toward on / off on the display clock
static void fx_emit_glows(const float* vp, double time_ms) {
    const bool regions = region_gate();
    for (int i = 0; i < GLOW_MAX; ++i) {
        LightGlow& G = g_glows[i];
        if (!G.live) continue;
        const float dt = G.t_last < 0.0 ? 0.f : float((time_ms - G.t_last) / 1000.0);
        G.t_last = time_ms;
        const float step = dt > 0.f ? dt / G.fade : 0.f;
        G.level = G.on ? std::fmin(1.f, G.level + step) : std::fmax(0.f, G.level - step);
        if (!G.on && G.level <= 0.f) { G.live = false; continue; }
        if (G.ent >= 0 && (!g_entities.is_object(G.ent) || !g_entities.active_world(G.ent))) continue;
        if (G.ent >= 0 && regions && region_frozen(G.ent)) continue;      // sleeps with its room
        if (G.level <= 0.f || u32(g_light_count) >= LIGHT_MAX) continue;
        float pose[7] = {};
        if (G.ent >= 0) light_pose(G.ent, pose);
        const float c[3] = { pose[0] + G.off[0], pose[1] + G.off[1], pose[2] + G.off[2] };
        if (!light_sphere_visible(vp, c, G.range)) continue;
        const float env = G.level * G.level * (3.f - 2.f * G.level);     // smooth in and out
        float* o = g_lights + u32(g_light_count) * LIGHT_FLOATS;
        std::memset(o, 0, sizeof(float) * LIGHT_FLOATS);
        o[0] = 1.f;
        o[1] = c[0]; o[2] = c[1]; o[3] = c[2]; o[4] = G.range;
        o[5] = G.col[0]; o[6] = G.col[1]; o[7] = G.col[2];
        o[13] = -1.f; o[14] = 0.25f; o[15] = float(-2 - FLASH_MAX - i);   // no entity of its own (past the flashes' ids)
        o[18] = env; o[19] = G.k * env;
        ++g_light_count;
    }
}
BLISS_EXPORT int bliss_render_glow_count() {
    int n = 0; for (const auto& G : g_glows) n += G.live ? 1 : 0; return n;
}
BLISS_EXPORT int bliss_light_glow(int handle, int entity, float x, float y, float z, float r, float g, float b,
                                  float intensity, float range, int fade_ms) {
    return game::world_light_glow(handle, entity, x, y, z, r, g, b, intensity, range, fade_ms);
}
BLISS_EXPORT void bliss_light_glow_off(int handle) { game::world_light_glow_off(handle); }
BLISS_EXPORT int bliss_render_flash_count() {
    int n = 0; for (const auto& f : g_flashes) n += f.live ? 1 : 0; return n;
}

// ---- heat shimmer -------------------------------------------------------------------------------
struct HeatShimmerState {
    i32 on = 1000;
    i32 radius = 350;             // milli m: the circle of wavering air
    i32 rise = 250;               // milli m: its centre above the object (heat rises)
    i32 strength = 1000;          // milli: 1000 bends the picture by 1 % of the screen's height at its heart
    i32 speed = 1000;             // milli: how fast it wavers (1000 = a hot stove)
};
static const FieldDef HEAT_SHIMMER_FIELDS[] = {
    { "on", 1000, 0, 1000, 1000 },
    { "radius", 350, 20, 20000, 10 },
    { "rise", 250, -5000, 5000, 10 },
    { "strength", 1000, 0, 8000, 50 },
    { "speed", 1000, 0, 8000, 50 },
};
static int T_SHIMMER = -1;
static void fx_register() {
    ComponentTypeDef hs{};
    hs.name = "HeatShimmer";
    hs.fields = HEAT_SHIMMER_FIELDS; hs.field_count = sizeof(HEAT_SHIMMER_FIELDS) / sizeof(HEAT_SHIMMER_FIELDS[0]);
    hs.state_size = sizeof(HeatShimmerState);
    hs.capacity = 64;
    hs.sim_hashed = false;                       // presentation
    T_SHIMMER = g_comps.register_type(hs);
}
// the shimmers to draw: x y z (centre, world), radius (m), strength (share of the screen height),
// speed (Hz-ish), entity, 0. At most SHIMMER_MAX, the nearest the eye first.
static constexpr u32 SHIMMER_MAX = 8, SHIMMER_FLOATS = 8;
static float g_shimmers[SHIMMER_MAX * SHIMMER_FLOATS];
static int g_shimmer_n = 0;
BLISS_EXPORT float* bliss_render_shimmers() {
    g_shimmer_n = 0;
    if (T_SHIMMER < 0) return g_shimmers;
    const u32 T = u32(T_SHIMMER), n = g_comps.instance_count(T);
    const float* eye = game::player_eye();
    const bool regions = region_gate();
    struct C { float d; float rec[SHIMMER_FLOATS]; };
    static C cand[256];
    int nc = 0;
    for (u32 i = 0; i < n && nc < 256; ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        if (!g_entities.active_world(e) || (regions && region_frozen(e))) continue;
        const auto* S = static_cast<const HeatShimmerState*>(g_comps.instance_state(T, i));
        if (S->on <= 500 || S->strength <= 0) continue;
        float pose[7]; light_pose(e, pose);
        C& c = cand[nc++];
        c.rec[0] = pose[0]; c.rec[1] = pose[1] + float(S->rise) / 1000.f; c.rec[2] = pose[2];
        c.rec[3] = float(S->radius) / 1000.f; c.rec[4] = float(S->strength) / 100000.f;
        c.rec[5] = float(S->speed) / 1000.f; c.rec[6] = float(e); c.rec[7] = 0.f;
        const float dx = c.rec[0] - eye[0], dy = c.rec[1] - eye[1], dz = c.rec[2] - eye[2];
        c.d = dx * dx + dy * dy + dz * dz;
    }
    for (int a = 1; a < nc; ++a) { C t = cand[a]; int b = a - 1; while (b >= 0 && cand[b].d > t.d) { cand[b + 1] = cand[b]; --b; } cand[b + 1] = t; }
    for (int k = 0; k < nc && u32(k) < SHIMMER_MAX; ++k) std::memcpy(g_shimmers + k * SHIMMER_FLOATS, cand[k].rec, sizeof(float) * SHIMMER_FLOATS);
    g_shimmer_n = nc < int(SHIMMER_MAX) ? nc : int(SHIMMER_MAX);
    return g_shimmers;
}
BLISS_EXPORT int bliss_render_shimmer_count() { return g_shimmer_n; }
BLISS_EXPORT int bliss_render_shimmer_stride() { return int(SHIMMER_FLOATS); }
