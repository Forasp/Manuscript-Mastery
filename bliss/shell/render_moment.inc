// ---- MOMENTS (2026-11-28, docs/lighting.md ▸ Moments) ------------------------------------------
// Included by main.cpp after render_fx.inc. Two presentation pieces for a game's set pieces (an
// ending, a revelation, a held breath), both on the presentation clock, neither sim state nor
// hashed, so peers may see them a frame apart:
//
//   THE GRADE: the whole picture, eased from where it is to a target over `ms`:
//     saturation    1 as drawn; 0 grey; 0.35 "the colour drained"
//     exposure      a multiplier on the scene's own exposure (2: "the light doubled"; 0: black)
//     tint_r/g/b    a multiplier per channel (1 1 1 none; warm page-light ~1.08 1.0 0.86)
//     edge          0..1: the frame's edges darken, a rectangle with soft corners (a page's
//                   edges), never a circle
//     ghost         0..1: a fainter second image, offset by ghost_dx / ghost_dy (a share of the
//                   screen's height): "two turns on one page"
//     particle_time 1 as ever; 0 freezes every particle where it is, emission included
//   world_grade(key, value, ms); world_grade_reset(ms) eases every key home.
//
//   THE LIGHT WAVE: every point and spot light (not the sun, not a flash) dims to `level` in a
//   wave over distance from a point: the lights `from_m` away or more go first, those `to_m` or
//   nearer last, `duration_ms` apart, each fading over `fade_ms`. from_m > to_m runs far to
//   near ("the lamps go out from the far rooms toward you"); from_m < to_m the other way.
//   world_light_wave_clear(ms) brings every light back. world_light_wave_delay_ms(x, y, z) is
//   the PURE schedule (no clock): when the wave reaches that point, so game code can switch a
//   lamp's own state (its flame mesh, its glow) on the same beat, in ticks.
static const char* const GRADE_KEYS[] = { "saturation", "exposure", "tint_r", "tint_g", "tint_b", "edge", "ghost",
                                          "ghost_dx", "ghost_dy", "particle_time" };
static constexpr int GRADE_N = int(sizeof(GRADE_KEYS) / sizeof(GRADE_KEYS[0]));
static const float GRADE_DEF[GRADE_N] = { 1.f, 1.f, 1.f, 1.f, 1.f, 0.f, 0.f, 0.012f, 0.006f, 1.f };
static const float GRADE_LO[GRADE_N] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, -0.2f, -0.2f, 0.f };
static const float GRADE_HI[GRADE_N] = { 2.f, 8.f, 4.f, 4.f, 4.f, 1.f, 1.f, 0.2f, 0.2f, 4.f };
struct GradeKey { float from, to, cur; float dur; double t0; };
static GradeKey g_grade[GRADE_N];
static float g_grade_out[GRADE_N];
static bool g_grade_init = false;
static double g_moment_now = 0.0;            // the presentation clock's last reading (ms)
static void grade_init() {
    if (g_grade_init) return;
    for (int k = 0; k < GRADE_N; ++k) g_grade[k] = { GRADE_DEF[k], GRADE_DEF[k], GRADE_DEF[k], 0.f, -1.0 };
    g_grade_init = true;
}
static float moment_ease(float u) { u = u < 0.f ? 0.f : (u > 1.f ? 1.f : u); return u * u * (3.f - 2.f * u); }
static int grade_key(const char* key) {
    if (!key) return -1;
    for (int k = 0; k < GRADE_N; ++k) if (!std::strcmp(GRADE_KEYS[k], key)) return k;
    return -1;
}
static void grade_eval(double now) {
    grade_init();
    g_moment_now = now;
    for (int k = 0; k < GRADE_N; ++k) {
        GradeKey& g = g_grade[k];
        if (g.dur <= 0.f) g.cur = g.to;
        else {
            if (g.t0 < 0.0) g.t0 = now;
            g.cur = g.from + (g.to - g.from) * moment_ease(float((now - g.t0) / double(g.dur)));
        }
        g_grade_out[k] = g.cur;
    }
}

// ---- the light wave ----
struct LightWave { bool on = false; float o[3] = {}; float from_m = 0.f, to_m = 0.f, dur = 0.f, fade = 0.f, level = 0.f;
                   double t0 = -1.0; float back = 0.f; double back_t0 = -2.0; };
static LightWave g_wave;
static float wave_delay(const LightWave& w, float x, float y, float z) {
    const float dx = x - w.o[0], dy = y - w.o[1], dz = z - w.o[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float span = w.from_m - w.to_m;
    float f = span == 0.f ? 0.f : (w.from_m - d) / span;     // 0 at from_m (first), 1 at to_m (last)
    f = f < 0.f ? 0.f : (f > 1.f ? 1.f : f);
    return f * w.dur;
}
// the light's multiplier at `now` (1: untouched)
static float wave_level(LightWave& w, float x, float y, float z, double now) {
    if (!w.on) return 1.f;
    if (w.t0 < 0.0) w.t0 = now;
    auto at = [&](double t) {
        const float s = float(t - w.t0) - wave_delay(w, x, y, z);
        const float u = w.fade > 0.f ? s / w.fade : (s >= 0.f ? 1.f : 0.f);
        return 1.f + (w.level - 1.f) * moment_ease(u);
    };
    if (w.back_t0 > -2.0) {                                    // clearing: from where it was, back to 1
        if (w.back_t0 < 0.0) w.back_t0 = now;
        const float u = w.back > 0.f ? float(now - w.back_t0) / w.back : 1.f;
        if (u >= 1.f) { w.on = false; w.back_t0 = -2.0; return 1.f; }
        const float m0 = at(w.back_t0);
        return m0 + (1.f - m0) * moment_ease(u);
    }
    return at(now);
}
static float fx_wave(const float* pos, double time_ms) { g_moment_now = time_ms; return wave_level(g_wave, pos[0], pos[1], pos[2], time_ms); }

namespace game {
void world_grade(const char* key, float value, int ms) {
    grade_init();
    const int k = grade_key(key);
    if (k < 0 || !(value == value)) return;
    GradeKey& g = g_grade[k];
    g.from = g.cur;
    g.to = value < GRADE_LO[k] ? GRADE_LO[k] : (value > GRADE_HI[k] ? GRADE_HI[k] : value);
    g.dur = float(ms < 0 ? 0 : ms);
    g.t0 = -1.0;                                               // starts on the next frame drawn
}
void world_grade_reset(int ms) { grade_init(); for (int k = 0; k < GRADE_N; ++k) world_grade(GRADE_KEYS[k], GRADE_DEF[k], ms); }
float world_grade_get(const char* key) { grade_init(); const int k = grade_key(key); return k < 0 ? -1.f : g_grade[k].cur; }
void world_light_wave(float x, float y, float z, float from_m, float to_m, int duration_ms, int fade_ms, float level) {
    g_wave.on = true;
    g_wave.o[0] = x; g_wave.o[1] = y; g_wave.o[2] = z;
    g_wave.from_m = from_m < 0.f ? 0.f : from_m; g_wave.to_m = to_m < 0.f ? 0.f : to_m;
    g_wave.dur = float(duration_ms < 0 ? 0 : duration_ms); g_wave.fade = float(fade_ms < 0 ? 0 : fade_ms);
    g_wave.level = level < 0.f ? 0.f : (level > 4.f ? 4.f : level);
    g_wave.t0 = -1.0; g_wave.back_t0 = -2.0;
}
void world_light_wave_clear(int ms) {
    if (!g_wave.on) return;
    g_wave.back = float(ms < 0 ? 0 : ms); g_wave.back_t0 = -1.0;
}
int world_light_wave_delay_ms(float x, float y, float z) { return g_wave.on ? int(wave_delay(g_wave, x, y, z) + 0.5f) : -1; }
float world_light_wave_level(int entity) {
    if (!g_wave.on || entity < 0) return 1.f;
    float pose[7]; light_pose(entity, pose);
    return wave_level(g_wave, pose[0], pose[1], pose[2], g_moment_now);
}
}
// the shell: the grade each frame (on its clock), and the controls as game code has them
BLISS_EXPORT float* bliss_render_grade(double now_ms) { grade_eval(now_ms); return g_grade_out; }
BLISS_EXPORT int bliss_render_grade_count() { return GRADE_N; }
BLISS_EXPORT void bliss_grade(const char* key, float v, int ms) { game::world_grade(key, v, ms); }
BLISS_EXPORT void bliss_grade_reset(int ms) { game::world_grade_reset(ms); }
BLISS_EXPORT float bliss_grade_get(const char* key) { return game::world_grade_get(key); }
BLISS_EXPORT void bliss_light_wave(float x, float y, float z, float from_m, float to_m, int duration_ms, int fade_ms, float level) {
    game::world_light_wave(x, y, z, from_m, to_m, duration_ms, fade_ms, level);
}
BLISS_EXPORT void bliss_light_wave_clear(int ms) { game::world_light_wave_clear(ms); }
BLISS_EXPORT int bliss_light_wave_delay_ms(float x, float y, float z) { return game::world_light_wave_delay_ms(x, y, z); }
BLISS_EXPORT float bliss_light_wave_level(int entity) { return game::world_light_wave_level(entity); }
