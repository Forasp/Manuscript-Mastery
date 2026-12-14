// ---- ATMOSPHERE, PARTICLES, DECALS: what the renderer reads (2026-11-25) --------------------
//
// Included by main.cpp before render_lights.inc (whose sun this drives). Same contract as the
// light list: C++ says what is there this frame, as floats; the shells walk it blind. All of it
// is presentation — the TIME a scene is drawn at is a value a game hands over
// (world_atmosphere_set) from its own deterministic clock; nothing here ever reaches the sim.
// docs/atmosphere.md is the reference.

// ---- the keyframes -----------------------------------------------------------------------
enum { A_SUN = 0, A_SUNK = 3, A_ELEV = 4, A_AZIM = 5, A_SKY = 6, A_AMB = 9, A_GND = 12, A_AMBK = 15,
       A_FOG = 16, A_FOGD = 19, A_EXPO = 20, A_SHAFT = 21, ATMO_N = 22 };
struct AtmoOut { int active = 0; i32 sun_entity = -1; int drive_dir = 1; float v[ATMO_N] = {}; };

static void atmo_key_vec(const game::AtmosphereKeyState* k, float* v) {
    const float m = 1.f / 1000.f;
    v[A_SUN] = k->sun_r * m; v[A_SUN + 1] = k->sun_g * m; v[A_SUN + 2] = k->sun_b * m;
    v[A_SUNK] = k->sun_intensity * m;
    v[A_ELEV] = k->sun_elevation * m; v[A_AZIM] = k->sun_azimuth * m;
    v[A_SKY] = k->sky_r * m; v[A_SKY + 1] = k->sky_g * m; v[A_SKY + 2] = k->sky_b * m;
    v[A_AMB] = k->ambient_r * m; v[A_AMB + 1] = k->ambient_g * m; v[A_AMB + 2] = k->ambient_b * m;
    v[A_GND] = k->ground_r * m; v[A_GND + 1] = k->ground_g * m; v[A_GND + 2] = k->ground_b * m;
    v[A_AMBK] = k->ambient * m;
    v[A_FOG] = k->fog_r * m; v[A_FOG + 1] = k->fog_g * m; v[A_FOG + 2] = k->fog_b * m;
    v[A_FOGD] = k->fog_density * m; v[A_EXPO] = k->exposure * m; v[A_SHAFT] = k->shafts * m;
}
static void atmo_lerp(const float* a, const float* b, float f, float* o) {
    for (int i = 0; i < ATMO_N; ++i) o[i] = a[i] + (b[i] - a[i]) * f;
    float d = std::fmod(b[A_AZIM] - a[A_AZIM], 360.f);        // azimuth the short way round
    if (d > 180.f) d -= 360.f; else if (d < -180.f) d += 360.f;
    o[A_AZIM] = a[A_AZIM] + d * f;
}
// One season's look at hour t: its own keys MERGED OVER the every-season keys (a season names
// only the hours it changes — a winter noon — and borrows the rest), then the two keys either
// side of t on the 24-hour circle, smoothstepped between.
static bool atmo_keyset(int season, float t, float* out) {
    if (game::TYPES.atmosphere_key < 0) return false;
    const u32 T = u32(game::TYPES.atmosphere_key), n = g_comps.instance_count(T);
    static const game::AtmosphereKeyState* keys[64];
    int k = 0;
    for (int pass = 0; pass < 2; ++pass)                       // the season's own first, then the rest
        for (u32 i = 0; i < n && k < 64; ++i) {
            if (!g_entities.active_world(g_comps.instance_entity(T, i))) continue;
            const auto* s = static_cast<const game::AtmosphereKeyState*>(g_comps.instance_state(T, i));
            if (pass == 0 ? s->season != season * 1000 : s->season >= 0) continue;
            bool shadowed = false;                             // an every-season key at an hour the season names
            for (int j = 0; pass == 1 && j < k; ++j) if (keys[j]->time == s->time) { shadowed = true; break; }
            if (!shadowed) keys[k++] = s;
        }
    if (!k) return false;
    for (int a = 1; a < k; ++a) {                              // by time (a handful of keys)
        const auto* c = keys[a]; int b = a - 1;
        while (b >= 0 && keys[b]->time > c->time) { keys[b + 1] = keys[b]; --b; }
        keys[b + 1] = c;
    }
    const float tm = t * 1000.f;
    int prev = k - 1;                                          // the last key at or before t (wrapping)
    for (int a = 0; a < k; ++a) if (float(keys[a]->time) <= tm) prev = a;
    const int next = (prev + 1) % k;
    float va[ATMO_N], vb[ATMO_N];
    atmo_key_vec(keys[prev], va);
    if (next == prev) { std::memcpy(out, va, sizeof(va)); return true; }
    atmo_key_vec(keys[next], vb);
    const float t0 = keys[prev]->time / 1000.f, t1 = keys[next]->time / 1000.f;
    float span = std::fmod(t1 - t0 + 24.f, 24.f); if (span <= 0.f) span = 24.f;
    float f = std::fmod(t - t0 + 24.f, 24.f) / span;
    f = f < 0.f ? 0.f : (f > 1.f ? 1.f : f);
    f = f * f * (3.f - 2.f * f);
    atmo_lerp(va, vb, f, out);
    return true;
}
static AtmoOut g_atmo;
static u64 g_atmo_frame = ~0ull;
static const AtmoOut& atmo_eval() {
    if (g_atmo_frame == g_engine.frame_number()) return g_atmo;
    g_atmo_frame = g_engine.frame_number();
    g_atmo = AtmoOut{};
    if (game::TYPES.atmosphere < 0) return g_atmo;
    const u32 T = u32(game::TYPES.atmosphere), n = g_comps.instance_count(T);
    const bool regions = region_gate();
    for (u32 i = 0; i < n; ++i) {
        const i32 ae = g_comps.instance_entity(T, i);
        if (!g_entities.active_world(ae) || (regions && region_frozen(ae))) continue;
        const auto* a = static_cast<const game::AtmosphereState*>(g_comps.instance_state(T, i));
        if (a->on <= 500) continue;
        const float t = std::fmod(float(a->rt_time) / 1000.f + 2400.f, 24.f);
        const float s = std::fmod(float(a->rt_season) / 1000.f + 400.f, 4.f);
        const int s0 = int(s) % 4, s1 = (s0 + 1) % 4;
        float A[ATMO_N], B[ATMO_N];
        const bool ha = atmo_keyset(s0, t, A), hb = atmo_keyset(s1, t, B);
        if (!ha && !hb) break;                                 // an Atmosphere with no keys: nothing to say
        if (!ha) std::memcpy(A, B, sizeof(A));
        if (!hb) std::memcpy(B, A, sizeof(B));
        atmo_lerp(A, B, s - float(int(s)), g_atmo.v);
        g_atmo.active = 1;
        g_atmo.sun_entity = a->sun;
        g_atmo.drive_dir = a->drive_sun_dir > 500;
        break;
    }
    return g_atmo;
}
// where the directional light POINTS, from the elevation / azimuth it comes from
static void atmo_sun_forward(const AtmoOut& A, float* f) {
    const float d2r = 3.14159265f / 180.f;
    const float el = A.v[A_ELEV] * d2r, az = A.v[A_AZIM] * d2r;
    f[0] = -std::sin(az) * std::cos(el);
    f[1] = -std::sin(el);
    f[2] = std::cos(az) * std::cos(el);
}

// The time and season the scene is drawn at — what a game's clock hands the renderer, every
// frame or whenever it changes. Runtime only: the authored scrubber is left alone.
void game::world_atmosphere_set(int milli_hours, int milli_season) {
    if (game::TYPES.atmosphere < 0) return;
    const u32 T = u32(game::TYPES.atmosphere), n = g_comps.instance_count(T);
    for (u32 i = 0; i < n; ++i) {
        auto* a = static_cast<game::AtmosphereState*>(g_comps.instance_state(T, i));
        a->rt_time = milli_hours; a->rt_season = milli_season;
    }
    g_atmo_frame = ~0ull;                          // a value set mid-frame shows this frame
}
BLISS_EXPORT void bliss_atmosphere_set(int milli_hours, int milli_season) { game::world_atmosphere_set(milli_hours, milli_season); }

// THE SIMPLE MODEL'S SHARE. It has one sun and a clear colour and no fog or shafts, so a day
// cycle there is the sun's colour, strength and direction and the sky's colour, and nothing
// else. [active, sky r g b, toward-light x y z (valid when [8] = 1), sun r g b (× strength)].
static float g_atmo_simple[12];
BLISS_EXPORT float* bliss_atmosphere_simple() {
    const AtmoOut& A = atmo_eval();
    float* o = g_atmo_simple;
    std::memset(o, 0, sizeof(g_atmo_simple));
    if (!A.active) return o;
    o[0] = 1.f;
    o[1] = A.v[A_SKY]; o[2] = A.v[A_SKY + 1]; o[3] = A.v[A_SKY + 2];
    float f[3]; atmo_sun_forward(A, f);
    o[4] = -f[0]; o[5] = -f[1]; o[6] = -f[2];
    o[8] = A.drive_dir ? 1.f : 0.f;
    o[9] = A.v[A_SUN] * A.v[A_SUNK]; o[10] = A.v[A_SUN + 1] * A.v[A_SUNK]; o[11] = A.v[A_SUN + 2] * A.v[A_SUNK];
    return o;
}

// ---- particle emitters ---------------------------------------------------------------------
// One record per emitter, EMIT_FLOATS floats (bliss_render_emitter_stride):
//   0-2 position   3-6 rotation (quat)   7 spawn THIS frame   8 entity   9 lifetime s
//   10 speed   11 spread (radians)   12 gravity   13 drag   14 turbulence   15 size   16 size_end
//   17-19 colour   20-22 colour at death   23 alpha   24 alpha_end   25 shape   26 extent
//   27 blend   28 lit   29 max (slots)   30 emissive   31 on
// Emission is a presentation clock (wall milliseconds from the shell), so two peers' smoke
// differs — which is fine, because nothing reads it back.
static constexpr u32 EMIT_FLOATS = 32, EMIT_MAX = 256;
static float g_emitters[EMIT_MAX * EMIT_FLOATS];
static int g_emitter_count = 0;
BLISS_EXPORT int bliss_render_emitter_stride() { return int(EMIT_FLOATS); }
BLISS_EXPORT int bliss_render_emitter_count() { return g_emitter_count; }
static void light_pose(i32 e, float* out);   // render_lights.inc
static std::vector<int> g_burst_size;         // reduced motion: the burst an emitter is letting out
BLISS_EXPORT float* bliss_render_emitters(double dt_ms) {
    BLISS_PROF_SCOPE("render.build_emitters");
    g_emitter_count = 0;
    if (game::TYPES.particle_emitter < 0) return g_emitters;
    if (dt_ms < 0) dt_ms = 0;
    if (dt_ms > 100) dt_ms = 100;                      // a tab coming back does not flood the room
    const u32 T = u32(game::TYPES.particle_emitter), n = g_comps.instance_count(T);
    // a dormant region's emitters are not listed: they owe nothing while it sleeps (no flood of
    // smoke when it wakes), and a burst asked of one waits for it
    const bool regions = region_gate();
    for (u32 i = 0; i < n && u32(g_emitter_count) < EMIT_MAX; ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        if (!g_entities.active_world(e) || (regions && region_frozen(e))) continue;
        auto* P = static_cast<game::ParticleEmitterState*>(g_comps.instance_state(T, i));
        float* o = g_emitters + u32(g_emitter_count) * EMIT_FLOATS;
        float pose[7]; light_pose(e, pose);
        for (int k = 0; k < 7; ++k) o[k] = pose[k];
        int spawn = 0;
        if (P->on > 500) {
            P->rt_accum += int(double(P->rate) * dt_ms / 1000.0 * double(g_gfx.particles) / 1000.0);   // graphics quality
            spawn = P->rt_accum / 1000;
            P->rt_accum -= spawn * 1000;
        }
        // a burst is added below, at the player's particle density (gfx_particles) and, with reduced
        // motion, let out over a third of a second
        // a burst thrown along a world direction (world_particles_burst_toward): this frame's
        // spawn goes along it, +Y turned onto it (q = normalise(Y x d, 1 + Y.d))
        float spread_now = -1.f;
        if (P->rt_dir) {
            float q[4] = { P->rt_dz, 0.f, -P->rt_dx, 1.f + P->rt_dy };
            if (q[3] < 1e-4f) { q[0] = 1.f; q[1] = q[2] = q[3] = 0.f; }   // straight down: a half turn about X
            const float ql = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            for (int k = 0; k < 4; ++k) o[3 + k] = q[k] / ql;
            if (P->rt_spread >= 0) spread_now = float(P->rt_spread) / 1000.f;
            P->rt_dir = 0; P->rt_spread = -1;
        }
        if (P->rt_at) {                                    // ...from a world point (world_particles_burst_at)
            o[0] = P->rt_px; o[1] = P->rt_py; o[2] = P->rt_pz;
            P->rt_at = 0;
        }
        const int maxp = P->max < 1000 ? 1 : (P->max + 500) / 1000;
        // REDUCED MOTION (the player's): a burst is let out evenly over about a third of a second,
        // not at once (g_burst_size: the burst each emitter is letting out, by instance)
        if (g_reduced_motion && P->rt_burst > 0) {
            if (g_burst_size.size() < n) g_burst_size.resize(n, 0);
            int& b0 = g_burst_size[i];
            if (b0 < P->rt_burst) b0 = P->rt_burst;          // a new burst (or one added to it)
            int take = int(double(b0) * (dt_ms / 333.0) + 0.999);
            if (take < 1) take = 1;
            if (take > P->rt_burst) take = P->rt_burst;
            spawn += gfx_particles(take); P->rt_burst -= take;
            if (!P->rt_burst) b0 = 0;
        } else { spawn += gfx_particles(P->rt_burst); P->rt_burst = 0; if (i < g_burst_size.size()) g_burst_size[i] = 0; }
        if (spawn > maxp) spawn = maxp;
        const float m = 1.f / 1000.f;
        o[7] = float(spawn); o[8] = float(e);
        o[9] = P->lifetime * m; o[10] = P->speed * m * (g_reduced_motion ? 0.5f : 1.f); o[11] = P->spread * m * 3.14159265f / 180.f;
        if (spread_now >= 0.f) o[11] = spread_now * 3.14159265f / 180.f;
        o[12] = P->gravity * m; o[13] = P->drag * m; o[14] = P->turbulence * m * (g_reduced_motion ? 0.4f : 1.f);
        o[15] = P->size * m; o[16] = P->size_end * m;
        o[17] = P->col_r * m; o[18] = P->col_g * m; o[19] = P->col_b * m;
        o[20] = P->col_end_r * m; o[21] = P->col_end_g * m; o[22] = P->col_end_b * m;
        o[23] = P->alpha * m; o[24] = P->alpha_end * m;
        o[25] = float((P->shape + 500) / 1000); o[26] = P->extent * m;
        o[27] = P->blend > 500 ? 1.f : 0.f; o[28] = P->lit > 500 ? 1.f : 0.f;
        o[29] = float(maxp); o[30] = P->emissive * m; o[31] = P->on > 500 ? 1.f : 0.f;
        ++g_emitter_count;
    }
    return g_emitters;
}
// A one-off puff (a spell, an impact, a magic effect): `count` particles on the emitter's next frame.
void game::world_particles_burst(int entity, int count) {
    if (game::TYPES.particle_emitter < 0 || count <= 0) return;
    if (auto* P = static_cast<game::ParticleEmitterState*>(g_comps.state(u32(game::TYPES.particle_emitter), entity)))
        P->rt_burst += count;
}

// ---- decals --------------------------------------------------------------------------------
// One record per decal, DECAL_FLOATS floats: 0-2 position  3-6 rotation  7-9 size (m)
// 10 opacity  11 mode  12 variant  13 material name (DataTable index)  14 entity  15 angle fade
// 16-18 tint  19 reserved
static constexpr u32 DECAL_FLOATS = 20, DECAL_MAX = 512;
static float g_decals[DECAL_MAX * DECAL_FLOATS];
static int g_decal_count = 0;
BLISS_EXPORT int bliss_render_decal_stride() { return int(DECAL_FLOATS); }
BLISS_EXPORT int bliss_render_decal_count() { return g_decal_count; }
static bool light_sphere_visible(const float* vp, const float* c, float r);   // render_lights.inc
BLISS_EXPORT float* bliss_render_decals() {
    g_decal_count = 0;
    if (game::TYPES.decal < 0) return g_decals;
    const float* vp = game::player_vp();
    const u32 T = u32(game::TYPES.decal), n = g_comps.instance_count(T);
    const bool regions = region_gate();
    for (u32 i = 0; i < n && u32(g_decal_count) < DECAL_MAX; ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        if (!g_entities.active_world(e) || (regions && region_frozen(e))) continue;
        const auto* D = static_cast<const game::DecalState*>(g_comps.instance_state(T, i));
        if (D->on <= 500 || D->opacity <= 0) continue;
        float pose[7]; light_pose(e, pose);
        const float sx = D->size_x / 1000.f, sy = D->size_y / 1000.f, sz = D->size_z / 1000.f;
        if (!light_sphere_visible(vp, pose, 0.5f * std::sqrt(sx * sx + sy * sy + sz * sz))) continue;
        float* o = g_decals + u32(g_decal_count) * DECAL_FLOATS;
        for (int k = 0; k < 7; ++k) o[k] = pose[k];
        o[7] = sx; o[8] = sy; o[9] = sz;
        o[10] = D->opacity / 1000.f; o[11] = D->mode > 500 ? 1.f : 0.f;
        o[12] = float((D->variant + 500) / 1000);
        o[13] = float(D->material); o[14] = float(e); o[15] = D->angle_fade / 1000.f;
        o[16] = D->col_r / 1000.f; o[17] = D->col_g / 1000.f; o[18] = D->col_b / 1000.f; o[19] = 0.f;
        ++g_decal_count;
    }
    return g_decals;
}
