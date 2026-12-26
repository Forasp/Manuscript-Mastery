// ---- GRAPHICS QUALITY (2026-11-28, docs/lighting.md ▸ Graphics quality) ------------------------
// Included by main.cpp before render_atmo.inc. What the player's MACHINE can afford: render scale
// and dynamic resolution, the lighting model, shadows, shafts, particle density, a frame cap. The
// project says what the game looks like at best (project.json "lighting"); these trim it for a modest
// machine. Presentation only: nothing here is sim state, nothing is hashed or saved in a game save,
// and two peers may play at different settings.
//
// THE LIGHTING IS THE ENGINE'S CHOICE, NOT THE PLAYER'S (design ruling, 2026-12-02: "Lighting settings being
// customizable by the user are unnecessary and out of scope."). The preset (the lighting tier) and the
// lighting keys (model, shadow lights, shadow and cascade sizes, shafts, shading, SSAO) are set only by
// the shell's auto-detect and first-run benchmark (on the GPU's own time), through the bliss_graphics_*
// exports below; game code can read them but world_graphics_set refuses them. The DISPLAY keys (render
// scale, dynamic resolution and its floor, particle density, the frame cap) stay the player's: a game's
// Settings screen may set them (world_graphics_set), and the shell remembers them with the tier.
//
// Every setting is an int; -1 on the lighting ones means "the project's own value".
struct GraphicsSettings {
    i32 preset = -1;          // 0 Low, 1 Medium, 2 High, 3 Ultra; -1 custom (a setting changed by hand)
    i32 render_scale = 1000;  // milli: the 3D picture's resolution against the device's pixels (the HUD stays sharp)
    i32 dynamic_res = 0;      // 0/1: lower the scale (down to dyn_min) when frames run long, raise it back when they do not
    i32 dyn_min = 500;        // milli: dynamic resolution's floor
    i32 lighting_model = -1;  // 0 simple, 1 advanced, -1 the project's
    i32 shadow_lights = -1;   // lights holding a cube shadow (0..32), -1 the project's
    i32 shadow_size = -1;     // cube shadow face, px (64..2048), -1 the project's
    i32 cascade_size = -1;    // the sun's cascades, px (256..4096), -1 the project's
    i32 shafts = -1;          // the shafts' and beams' march steps (0 off .. 32), -1 the project's
    i32 particles = 1000;     // milli: particle density (every emitter's rate and bursts)
    i32 frame_cap = 0;        // frames a second (30, 60, 120); 0 the display's own rate (vsync)
    i32 shading = 1;          // 1 full (metals reflect the room, sheen, clearcoat); 0 simple: the ambient as it
                              // was before 2026-11-28, no sheen lobe, no clearcoat (docs/lighting.md ▸ Graphics quality)
    i32 ssao = 1;             // 1: screen-space ambient occlusion (the project's lighting.ao_*); 0 none (Low)
    i32 wear = 1;             // 1: the materials' wear layers (docs/lighting.md ▸ Wear); 0 none (Low)
};
static GraphicsSettings g_gfx;
static i32 g_gfx_version = 1;    // the shell re-applies when it changes
static i32 g_gfx_detected = -1;  // the preset the shell's auto-detect chose (-1 none yet)
static const char* const GFX_KEYS[] = { "preset", "render_scale", "dynamic_res", "dyn_min", "lighting_model", "shadow_lights",
                                        "shadow_size", "cascade_size", "shafts", "particles", "frame_cap", "shading", "ssao", "wear" };
static constexpr int GFX_N = int(sizeof(GFX_KEYS) / sizeof(GFX_KEYS[0]));
static i32* gfx_field(int k) { return reinterpret_cast<i32*>(&g_gfx) + k; }
// the lighting keys (the engine's, internal): preset, lighting_model, shadow_lights, shadow_size, cascade_size,
// shafts, shading, ssao, wear. The rest (render_scale, dynamic_res, dyn_min, particles, frame_cap) are display keys.
static bool gfx_lighting_key(int k) { return k == 0 || (k >= 4 && k <= 8) || k == 11 || k == 12 || k == 13; }
static int gfx_key(const char* key) {
    if (!key) return -1;
    for (int k = 0; k < GFX_N; ++k) if (!std::strcmp(GFX_KEYS[k], key)) return k;
    return -1;
}
static i32 gfx_clamp(int k, i32 v) {
    auto c = [](i32 x, i32 lo, i32 hi) { return x < lo ? lo : (x > hi ? hi : x); };
    switch (k) {
    case 0: return c(v, -1, 3);
    case 1: return c(v, 250, 2000);
    case 2: return v ? 1 : 0;
    case 3: return c(v, 250, 1000);
    case 4: return c(v, -1, 1);
    case 5: return c(v, -1, 32);
    case 6: return v < 0 ? -1 : c(v, 64, 2048);
    case 7: return v < 0 ? -1 : c(v, 256, 4096);
    case 8: return c(v, -1, 32);
    case 9: return c(v, 0, 2000);
    case 10: return v <= 0 ? 0 : c(v, 15, 240);
    case 11: return v ? 1 : 0;
    case 12: return v ? 1 : 0;
    case 13: return v ? 1 : 0;
    }
    return v;
}
// THE PRESETS. Low keeps the advanced model (the game's lamps are its light) but draws a quarter
// of the pixels and no cube shadows, shafts or most particles, at 30 fps; Ultra is the project's
// best with bigger maps and full pixels.
//                          preset scale dyn  min  model lights cube cascade shafts particles cap shading ssao wear
static const i32 GFX_PRESETS[4][GFX_N] = {
    /* Low    */ {  0,  500, 1,  400, -1,   0,  256,  512,   0,  350,  30,  0,  0,  0 },
    /* Medium */ {  1,  750, 1,  500, -1,   4,  256, 1024,   8,  650,  60,  1,  1,  1 },
    /* High   */ {  2, 1000, 0,  700, -1,   8,  512, 2048,  16, 1000,   0,  1,  1,  1 },
    /* Ultra  */ {  3, 1000, 0,  700, -1,  16, 1024, 4096,  24, 1000,   0,  1,  1,  1 },
};
static void gfx_preset(int p) {
    if (p < 0 || p > 3) return;
    for (int k = 0; k < GFX_N; ++k) *gfx_field(k) = GFX_PRESETS[p][k];
    ++g_gfx_version;
}
// particle density applied to a count (rate per second, a burst): a burst of at least one stays one
static int gfx_particles(int n) {
    if (n <= 0 || g_gfx.particles >= 1000) return n;
    const int m = int((i64(n) * g_gfx.particles + 500) / 1000);
    return m < 1 && g_gfx.particles > 0 ? 1 : m;
}

// one key, as the engine sets it: the preset applies a whole tier; a lighting key changed on its own makes the
// tier custom (-1, tests and tools only); a display key leaves the tier as it is
static void gfx_set(int k, int value) {
    if (k < 0) return;
    if (k == 0) { gfx_preset(value); return; }
    const i32 v = gfx_clamp(k, value);
    if (*gfx_field(k) == v) return;
    *gfx_field(k) = v;
    if (gfx_lighting_key(k)) g_gfx.preset = -1;
    ++g_gfx_version;
}

// ---- the game's side (game/world_api.h): display keys only; every key readable ----
namespace game {
void world_graphics_set(const char* key, int value) {
    const int k = gfx_key(key);
    if (k < 0) return;
    if (gfx_lighting_key(k)) {
        static bool told = false;
        if (!told) { told = true; std::fprintf(stderr, "[bliss] world_graphics_set(\"%s\"): the lighting is the engine's choice "
                                                "(auto-detect and benchmark), not a setting (docs/lighting.md ▸ Graphics quality)\n", key); }
        return;
    }
    gfx_set(k, value);
}
int world_graphics_get(const char* key) {
    const int k = gfx_key(key);
    return k < 0 ? -2 : *gfx_field(k);
}
int world_graphics_detected() { return g_gfx_detected; }
const char* world_graphics_preset_name(int preset) {
    static const char* const N[] = { "Low", "Medium", "High", "Ultra" };
    return preset >= 0 && preset <= 3 ? N[preset] : "Custom";
}
}
// the shell's side (INTERNAL: the auto-detect and benchmark, dynamic resolution, tests and tools; not a game API):
// the tier, any key, the version to watch, the auto-detect's pick
BLISS_EXPORT void bliss_graphics_preset(int p) { gfx_preset(p); }
BLISS_EXPORT void bliss_graphics_set(const char* key, int v) { gfx_set(gfx_key(key), v); }
BLISS_EXPORT int bliss_graphics_get(const char* key) { return game::world_graphics_get(key); }
BLISS_EXPORT int bliss_graphics_version() { return g_gfx_version; }
BLISS_EXPORT void bliss_graphics_set_detected(int p) { g_gfx_detected = p < -1 ? -1 : (p > 3 ? 3 : p); }
BLISS_EXPORT int bliss_graphics_detected() { return g_gfx_detected; }
// the whole set restored as it was saved (the shell's localStorage), preset included, one version step
BLISS_EXPORT void bliss_graphics_restore(int preset, int scale, int dyn, int dyn_min, int model, int lights, int cube,
                                         int cascade, int shafts, int particles, int cap, int shading, int ssao) {
    // (wear: the preset's, as saved sets from before it hold no wear; a custom set keeps what it has)
    const i32 wear = preset >= 0 && preset <= 3 ? GFX_PRESETS[preset][13] : g_gfx.wear;
    const i32 v[GFX_N] = { preset, scale, dyn, dyn_min, model, lights, cube, cascade, shafts, particles, cap, shading, ssao, wear };
    for (int k = 0; k < GFX_N; ++k) *gfx_field(k) = gfx_clamp(k, v[k]);
    ++g_gfx_version;
}
