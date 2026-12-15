// ---- THE LIGHT LIST: what the ADVANCED lighting model reads (2026-11-25) ------------------
//
// Included by main.cpp after the instance/draw-list builder, whose buffers it reads. It is
// the lighting half of "C++ emits binary draw lists, JS walks them blind" (docs/decisions.md
// ▸ Rendering): which lights exist, where they are THIS FRAME (blended between sim ticks,
// exactly as meshes and sprites are), how bright a flickering one is right now, which few get
// a shadow map, and whether that shadow map is still good. Both shells read the same buffer
// through the same exports, so the editor and a built game cannot light a scene differently.
//
// NOTHING HERE IS SIMULATION. Lights are presentation types (game/game_env.cpp), the
// list is floats, flicker runs on the wall clock the shell passes in, and nothing reads the
// list back into the world. A game that wants light to MEAN something (a dark room) decides
// that in its own sim from the authored fields — never from this list, which differs per peer.
//
// THE SIMPLE MODEL NEVER CALLS ANY OF THIS. Its shells read one Light through bliss_comp_get
// as they always have, so a project that does not opt in pays exactly nothing.

static i32 g_lighting_model = 0;                 // 0 simple, 1 advanced (project.json "lighting_model")
BLISS_EXPORT void bliss_set_lighting_model(int m) { g_lighting_model = m == 1 ? 1 : 0; }
BLISS_EXPORT int bliss_lighting_model() { return g_lighting_model; }
namespace game { int world_lighting_model() { return g_lighting_model; } }

// One record per light, LIGHT_FLOATS floats (bliss_render_light_stride: readers take the
// stride from the export, never a literal):
//    0  kind            0 sun (directional), 1 point, 2 spot
//    1-3 position       world (sun: 0)
//    4  range           metres (sun: 0)
//    5-7 colour         the authored colour, display space (0..1)
//    8-10 direction     where it points: the object's forward (point: 0)
//   11  cos outer       spot cone, cos of the half-angle where it reaches zero
//   12  cos inner       spot cone, cos of the half-angle of full strength
//   13  shadow slot     sun: 0 = cascades on, -1 off; point/spot: cube slot 0..budget-1, -1 none
//                       (also -1 for a light whose slot is new and has not been drawn yet)
//   14  bounce          share of the light added as direction-less fill
//   15  entity
//   16  shadow dirty    1 = the slot's shadow map must be redrawn this frame
//   17  shadow distance sun: metres the cascades cover; point/spot: 0
//   18  flicker         the multiplier applied this frame (1 = steady)
//   19  strength        intensity × this frame's flicker (multiplies the colour AFTER it is
//                       linearised: a renderer must not raise the intensity to a power)
//   20  beam            spot: the air's density in its cone (SpotLight.beam / 1000; 0 none), a
//                       visible beam in the advanced model (docs/lighting.md ▸ Beams); others 0
static constexpr u32 LIGHT_FLOATS = 21;
static constexpr u32 LIGHT_MAX = 256;            // per frame, after culling to the view
static constexpr int SHADOW_SLOTS_MAX = 32;      // 8 until 2026-11-26 (big rooms)
static float g_lights[LIGHT_MAX * LIGHT_FLOATS];
static int g_light_count = 0;
// THE SHADOW BUDGET: how many point/spot lights hold a cube shadow map at once. Lights that
// ask for one beyond it are drawn unshadowed (nearest to the eye win). The engine default is
// 4 — a cube is six depth passes, and the web is the ship target. project.json
// "lighting" ▸ "shadow_lights" sets it (0..32).
//
// BIG ROOMS (2026-11-26, docs/lighting.md ▸ Big rooms). A hall of 60 candles under galleries
// wants most of them shadowed — an unshadowed candle on a gallery lights the floor below
// THROUGH the deck. So the budget goes to 32 (at a smaller cube_size: 32 × 256² cubes are
// 50 MB), and two rules keep that affordable:
//   * a slot is KEPT by its light after the light leaves the view (it is evicted only when a
//     nearer light needs a slot, least recently seen first), so turning round in the hall
//     finds the maps still good instead of redrawing them;
//   * at most `shadow_updates` maps are redrawn a frame (project.json "lighting" ▸
//     "shadow_updates", default 4), nearest first, a never-drawn slot before a stale one. A
//     stale map keeps drawing its old shadow for the frame or two it waits; a map not drawn
//     yet is reported as no slot (an unshadowed light) until its turn.
//   * (2026-11-28, docs/lighting.md ▸ No one-time hitches) and at most `shadow_work` caster
//     faces: a map's cost is the casters its light reaches times its six faces, and the redraws
//     a frame stop when the next would pass the budget (the first always goes, so a big one
//     still gets its turn). Four lamps over a full shelf hall no longer redraw in one frame.
//     A mesh that finishes loading redraws only the maps whose light reaches it: its bounds are
//     part of what each map was drawn from (hash_casters), so there is no blanket redraw.
static int g_shadow_budget = 4;
static int g_shadow_updates = 4;
static int g_shadow_work = 12000;                // caster faces redrawn a frame at most (0: no limit)
static int g_shadow_work_last = 0;               // what the last build handed out (tests, the profiler)
// SMALL CASTERS (2026-11-28, docs/lighting.md ▸ Small props at scale): a caster whose bounding radius is under
// g_small_caster metres casts into a lamp's cube only within g_small_reach metres of the lamp (and no sun
// shadow: the shell's cull). 0 = off. The shell sets both from project.json lighting (setModel) and
// culls with the same rule, so a book moving across the room redraws no lamp's cube it does not reach.
static float g_small_caster = 0.f;
static float g_small_reach = 1.5f;
static int g_casters_last = 0;                   // shadow casters the last build hashed (tests, the profiler)
static i32 g_slot_owner[SHADOW_SLOTS_MAX] = {};  // the light's entity + 1; 0 = free
static u64 g_slot_hash[SHADOW_SLOTS_MAX] = {};   // what the map was drawn from (0 = must redraw)
static u8 g_slot_drawn[SHADOW_SLOTS_MAX] = {};   // the map holds its owner's shadow
static u32 g_slot_seen[SHADOW_SLOTS_MAX] = {};   // the build its owner was last chosen in
static u32 g_light_build = 0;

BLISS_EXPORT void bliss_set_shadow_budget(int n) {
    g_shadow_budget = n < 0 ? 0 : (n > SHADOW_SLOTS_MAX ? SHADOW_SLOTS_MAX : n);
    for (int s = g_shadow_budget; s < SHADOW_SLOTS_MAX; ++s) { g_slot_owner[s] = 0; g_slot_drawn[s] = 0; }
}
BLISS_EXPORT int bliss_shadow_budget() { return g_shadow_budget; }
BLISS_EXPORT void bliss_set_shadow_updates(int n) { g_shadow_updates = n < 1 ? 1 : (n > SHADOW_SLOTS_MAX ? SHADOW_SLOTS_MAX : n); }
BLISS_EXPORT int bliss_render_light_stride() { return int(LIGHT_FLOATS); }
BLISS_EXPORT int bliss_render_light_count() { return g_light_count; }
// The shell redrew (or lost) its shadow maps for a reason this side cannot see — a resize,
// a mesh that finished loading. Every slot is reported dirty on the next build.
BLISS_EXPORT void bliss_render_lights_invalidate() { g_lights_dirty_all = 1; }
BLISS_EXPORT int bliss_shadow_updates() { return g_shadow_updates; }
BLISS_EXPORT void bliss_set_shadow_work(int n) { g_shadow_work = n < 0 ? 0 : n; }
BLISS_EXPORT int bliss_shadow_work() { return g_shadow_work; }
BLISS_EXPORT int bliss_shadow_work_last() { return g_shadow_work_last; }
// MESH BOUNDS (2026-11-26). The shadow-dirty test below asks which casters a light reaches; it
// used to guess every mesh at ~4.5 m across (2.5 × scale around the origin), so a 20 m floor or
// a tall rack whose origin sat outside a lamp's reach could move without its cube being
// redrawn. The shell hands each mesh's own bounding sphere over (centre in mesh space, radius,
// both before the instance's scale) once it has the mesh; a mesh it has not described yet keeps
// the old guess. Indexed by the mesh's data-table index, the same key as the draw list's.
static float* g_mesh_bounds = nullptr;      // cx cy cz r per table index; r < 0 = not described
static int g_mesh_bounds_cap = 0;
BLISS_EXPORT void bliss_render_mesh_bounds(int t_idx, float cx, float cy, float cz, float r) {
    if (t_idx < 0 || t_idx > (1 << 24)) return;
    if (t_idx >= g_mesh_bounds_cap) {
        int cap = g_mesh_bounds_cap ? g_mesh_bounds_cap : 256;
        while (cap <= t_idx) cap *= 2;
        float* nb = static_cast<float*>(std::realloc(g_mesh_bounds, sizeof(float) * 4 * usize(cap)));
        if (!nb) return;
        for (int i = g_mesh_bounds_cap; i < cap; ++i) nb[i * 4 + 3] = -1.f;
        g_mesh_bounds = nb; g_mesh_bounds_cap = cap;
    }
    float* b = g_mesh_bounds + usize(t_idx) * 4;
    b[0] = cx; b[1] = cy; b[2] = cz; b[3] = r;
}
// small casters (docs/lighting.md ▸ Small props at scale): radius and reach in milli-metres; 0 radius = off
BLISS_EXPORT void bliss_set_small_caster(int radius_milli, int reach_milli) {
    g_small_caster = radius_milli > 0 ? float(radius_milli) / 1000.f : 0.f;
    g_small_reach = reach_milli >= 0 ? float(reach_milli) / 1000.f : 1.5f;
    g_lights_dirty_all = 1;                          // which casters each map counts changed
}
BLISS_EXPORT int bliss_shadow_casters() { return g_casters_last; }


static inline u64 light_fnv(u64 h, const void* p, usize n) {
    const u8* b = static_cast<const u8*>(p);
    for (usize i = 0; i < n; ++i) { h ^= b[i]; h *= 0x100000001b3ull; }
    return h;
}

// Candle flicker: three incommensurate sines with a per-light phase, so a room of candles does
// not breathe in unison. Wall-clock seconds; presentation only.
static float light_flicker(i32 e, float amount, float speed_hz, double time_ms) {
    if (amount <= 0.f || speed_hz <= 0.f) return 1.f;
    const float ph = float((u32(e) * 2654435761u) >> 8) / float(1u << 24) * 6.2831853f;
    const float t = float(std::fmod(time_ms / 1000.0 * double(speed_hz), 10000.0)) * 6.2831853f;
    const float n = 0.5f * std::sin(t + ph) + 0.3f * std::sin(2.37f * t + 1.3f * ph) +
                    0.2f * std::sin(5.71f * t + 2.1f * ph);          // -1 .. 1
    float m = 1.f - amount * (0.5f + 0.5f * n);
    return m < 0.f ? 0.f : m;
}

// The pose to light from: blended between the last two ticks like a sprite (the cache is
// rolled for light carriers too, see cache_sprite_poses), or raw when it moved outside a tick.
static void light_pose(i32 e, float* out) {
    if (!sprite_render_pose(e, out)) pose_floats(g_entities.world(e), out);
}
// pose: pos3 + quat4 (x y z w). Until 2026-11-26 both callers passed `pose + 3`, so this read
// pose[6..9] — past the end of the 7-float pose — and every sun and spot pointed wherever the
// stack said (an Atmosphere that drives the sun's direction hid it in the window room)
static void quat_forward(const float* q, float* f) {       // q · (0,0,-1)
    const float x = q[3], y = q[4], z = q[5], w = q[6];
    f[0] = -2.f * (x * z + w * y);
    f[1] = -2.f * (y * z - w * x);
    f[2] = -(1.f - 2.f * (x * x + y * y));
}

// The view frustum from the player layer's VP (Gribb–Hartmann). A light whose sphere is
// wholly outside it lights nothing on screen and is dropped here, once.
static bool light_sphere_visible(const float* vp, const float* c, float r) {
    for (int p = 0; p < 6; ++p) {
        const int row = p >> 1; const float sgn = (p & 1) ? -1.f : 1.f;
        float pl[4];
        for (int k = 0; k < 4; ++k) pl[k] = vp[k * 4 + 3] + sgn * vp[k * 4 + row];
        const float len = std::sqrt(pl[0] * pl[0] + pl[1] * pl[1] + pl[2] * pl[2]);
        if (len <= 0.f) continue;
        if ((pl[0] * c[0] + pl[1] * c[1] + pl[2] * c[2] + pl[3]) / len < -r) return false;
    }
    return true;
}

static void light_cache_carriers();   // cache_sprite_poses calls this (it rolls the pose cache)
// SPELL AND MAGIC EFFECTS (render_fx.inc): a lamp guttering, and the flashes in the list
static float fx_gutter(i32 e, double time_ms);
static float fx_wave(const float* pos, double time_ms);   // the lamp wave (render_moment.inc)
static void fx_emit_flashes(const float* vp, double time_ms);
static void fx_emit_glows(const float* vp, double time_ms);

BLISS_EXPORT float* bliss_render_lights(double time_ms) {
    BLISS_PROF_SCOPE("render.build_lights");
    g_light_count = 0;
    const float* vp = game::player_vp();
    const float* eye = game::player_eye();
    // A DORMANT REGION's lights are not lights this frame (engine/scene/region.h): they are
    // dropped here, before the list, the view cull and the shadow budget — so a hundred candles
    // in rooms nobody is in take none of the 256 places and none of the cube shadow slots.
    const bool regions = region_gate();
    // 1. the sun: the first Light that is on — the same rule the simple model's shells use.
    if (game::TYPES.light >= 0) {
        const u32 t = u32(game::TYPES.light), n = g_comps.instance_count(t);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(t, i);
            if (!g_entities.active_world(e) || (regions && region_frozen(e))) continue;
            const auto* L = static_cast<const game::LightState*>(g_comps.instance_state(t, i));
            if (L->on <= 500) continue;
            float pose[7]; light_pose(e, pose);
            float* o = g_lights;
            std::memset(o, 0, sizeof(float) * LIGHT_FLOATS);
            const float k = float(L->intensity) / 1000.f;
            o[0] = 0.f;
            o[5] = float(L->col_r) / 1000.f; o[6] = float(L->col_g) / 1000.f; o[7] = float(L->col_b) / 1000.f;
            o[19] = k;
            quat_forward(pose, o + 8);
            o[13] = L->shadows > 500 ? 0.f : -1.f;
            // THE DAY (render_atmo.inc): an Atmosphere's keys colour, brighten and turn the
            // Light it names (or the first one) — at the time and season a game handed over
            const AtmoOut& A = atmo_eval();
            if (A.active && (A.sun_entity < 0 || A.sun_entity == e)) {
                o[5] = A.v[A_SUN]; o[6] = A.v[A_SUN + 1]; o[7] = A.v[A_SUN + 2];
                o[19] = A.v[A_SUNK];
                if (A.drive_dir) atmo_sun_forward(A, o + 8);
            }
            o[15] = float(e);
            o[16] = 1.f;
            o[17] = float(L->shadow_distance) / 1000.f;
            o[18] = 1.f;
            g_light_count = 1;
            break;
        }
    }
    // 2. point and spot lights, culled to the view.
    struct Cand { int rec; float score; };
    static Cand cands[LIGHT_MAX];
    int ncand = 0;
    const int types[2] = { game::TYPES.point_light, game::TYPES.spot_light };
    for (int ti = 0; ti < 2; ++ti) {
        if (types[ti] < 0) continue;
        const u32 t = u32(types[ti]), n = g_comps.instance_count(t);
        for (u32 i = 0; i < n && u32(g_light_count) < LIGHT_MAX; ++i) {
            const i32 e = g_comps.instance_entity(t, i);
            if (!g_entities.active_world(e) || (regions && region_frozen(e))) continue;
            const auto* L = static_cast<const game::LocalLightState*>(g_comps.instance_state(t, i));
            if (L->on <= 500 || L->intensity <= 0) continue;
            float pose[7]; light_pose(e, pose);
            const float range = float(L->range) / 1000.f;
            if (!light_sphere_visible(vp, pose, range)) continue;
            float* o = g_lights + u32(g_light_count) * LIGHT_FLOATS;
            std::memset(o, 0, sizeof(float) * LIGHT_FLOATS);
            // reduced motion (the player's): a quarter of the depth, under half the speed; then a
            // spell guttering it (render_fx.inc) and a lamp wave reaching it (render_moment.inc)
            const float fl = light_flicker(e, float(L->flicker) / 1000.f * (g_reduced_motion ? 0.25f : 1.f),
                                           float(L->flicker_speed) / 1000.f * (g_reduced_motion ? 0.4f : 1.f), time_ms) *
                             fx_gutter(e, time_ms) *
                             fx_wave(pose, time_ms);
            const float k = float(L->intensity) / 1000.f * fl;
            o[0] = ti == 0 ? 1.f : 2.f;
            o[1] = pose[0]; o[2] = pose[1]; o[3] = pose[2];
            o[4] = range;
            o[5] = float(L->col_r) / 1000.f; o[6] = float(L->col_g) / 1000.f; o[7] = float(L->col_b) / 1000.f;
            o[19] = k;
            if (ti == 1) {
                quat_forward(pose, o + 8);
                const float deg = 3.14159265f / 180000.f;
                const float outer = float(L->outer_angle) * deg;
                const float inner = float(L->inner_angle < L->outer_angle ? L->inner_angle : L->outer_angle) * deg;
                o[11] = std::cos(outer); o[12] = std::cos(inner);
                o[20] = float(L->beam) / 1000.f;
            }
            o[13] = -1.f;
            o[14] = float(L->bounce) / 1000.f;
            o[15] = float(e);
            o[18] = fl;
            if (L->shadows > 500 && ncand < int(LIGHT_MAX)) {
                const float dx = pose[0] - eye[0], dy = pose[1] - eye[1], dz = pose[2] - eye[2];
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                // nearest first; a light whose reach contains the eye ties at 0 and the nearer wins
                const float s = d - range;
                cands[ncand++] = { g_light_count, (s > 0.f ? s : 0.f) * 1000.f + d };
            }
            ++g_light_count;
        }
    }
    // 2b. FLASHES (render_fx.inc): a cast, a dispel; short, unshadowed
    fx_emit_flashes(vp, time_ms);
    fx_emit_glows(vp, time_ms);
    // 3. THE SHADOW BUDGET. The nearest `budget` candidates get a cube. A light that holds a
    // slot keeps THAT slot, so its cached map stays valid; the rest take a free one, or the one
    // whose light was chosen longest ago.
    ++g_light_build;
    if (g_lights_dirty_all)                                   // a new world, a lost GPU map: all redraw
        for (int s = 0; s < SHADOW_SLOTS_MAX; ++s) g_slot_hash[s] = 0;
    for (int a = 1; a < ncand; ++a) {                        // insertion sort: stable
        Cand c = cands[a]; int b = a - 1;
        while (b >= 0 && cands[b].score > c.score) { cands[b + 1] = cands[b]; --b; }
        cands[b + 1] = c;
    }
    const int take = ncand < g_shadow_budget ? ncand : g_shadow_budget;
    i32 want[SHADOW_SLOTS_MAX]; for (int s = 0; s < SHADOW_SLOTS_MAX; ++s) want[s] = -1;
    float want_score[SHADOW_SLOTS_MAX] = {};
    bool placed[LIGHT_MAX] = {};
    for (int c = 0; c < take; ++c) {                         // keep the slot it had
        const i32 e = i32(g_lights[cands[c].rec * LIGHT_FLOATS + 15]);
        for (int s = 0; s < g_shadow_budget; ++s)
            if (g_slot_owner[s] == e + 1) { want[s] = cands[c].rec; want_score[s] = cands[c].score; placed[c] = true; break; }
    }
    for (int c = 0; c < take; ++c) {                         // …the rest: free, else least recently chosen
        if (placed[c]) continue;
        int best = -1;
        for (int s = 0; s < g_shadow_budget; ++s) {
            if (want[s] >= 0) continue;
            if (g_slot_owner[s] == 0) { best = s; break; }
            if (best < 0 || g_slot_seen[s] < g_slot_seen[best]) best = s;
        }
        if (best < 0) continue;
        want[best] = cands[c].rec; want_score[best] = cands[c].score;
        g_slot_owner[best] = i32(g_lights[cands[c].rec * LIGHT_FLOATS + 15]) + 1;
        g_slot_drawn[best] = 0; g_slot_hash[best] = 0;
    }
    // 4. IS THE MAP STILL GOOD? A hash of the light and of every shadow-casting instance
    // within its reach (the instance list bliss_render_instances built this frame). A room
    // of still props and lamps redraws nothing frame after frame; one prop carried past a
    // lamp redraws that lamp's cube and no other.
    const int cmds = g_draw_list[0];
    // One 64-bit hash per shadow caster per frame (its mesh, material, pose and scale), word by
    // word; each slot then only sums the hashes of the casters within its reach. Before
    // 2026-11-26 every slot ran FNV byte by byte over every caster in reach: 24 slots in a hall
    // of 3,000 props cost 1.2 ms a frame of wasm; this is a tenth of that.
    static u64* inst_hash = nullptr;
    static float* inst_sph = nullptr;                           // each caster's world sphere: x y z r
    static u32 inst_hash_cap = 0;
    const u32 ninst = cmds ? u32(g_draw_list[2 + (cmds - 1) * 3] + g_draw_list[3 + (cmds - 1) * 3]) : 0;
    if (ninst > inst_hash_cap) {
        std::free(inst_hash); std::free(inst_sph);
        inst_hash_cap = ninst + 1024;
        inst_hash = static_cast<u64*>(std::malloc(sizeof(u64) * inst_hash_cap));
        inst_sph = static_cast<float*>(std::malloc(sizeof(float) * 4 * inst_hash_cap));
    }
    static u32* cast_idx = nullptr;
    static u32 cast_cap = 0;
    if (ninst > cast_cap) { std::free(cast_idx); cast_cap = ninst + 1024; cast_idx = static_cast<u32*>(std::malloc(sizeof(u32) * cast_cap)); }
    // THE CASTERS (2026-11-28, docs/lighting.md ▸ Small props at scale). Once a frame each caster is sorted
    // cheaply (its radius from the mesh's bounds): a SMALL one (under small_caster) only ever counts
    // within small_caster_reach of a lamp, so it goes into a coarse spatial grid, by its origin; any
    // other into a list every slot walks. Its hash and world sphere are made LAZILY, the first time a
    // slot asks (memo by build), so a room of 50,000 books hashes only those near a shadowed lamp.
    // The per-slot sum is a commutative add over the same casters as before: the same hashes.
    static u32* memo = nullptr;            // the build each instance's hash and sphere were made in
    static u16* cmd_of = nullptr;          // its draw command (mesh, material, bounds)
    static u32* big = nullptr;             // the casters every slot walks
    static u32* smalls = nullptr;           // the small casters, bucketed by grid cell
    static u32 cap2 = 0;
    static u32 build = 0;
    ++build;
    if (ninst > cap2) {
        std::free(memo); std::free(cmd_of); std::free(big); std::free(smalls);
        cap2 = ninst + 1024;
        memo = static_cast<u32*>(std::calloc(cap2, sizeof(u32)));
        cmd_of = static_cast<u16*>(std::malloc(sizeof(u16) * cap2));
        big = static_cast<u32*>(std::malloc(sizeof(u32) * cap2));
        smalls = static_cast<u32*>(std::malloc(sizeof(u32) * cap2));
    }
    static constexpr u32 GRID_B = 8192;    // spatial hash buckets
    static constexpr float CELL = 1.0f;    // metres
    static u32 gstart[GRID_B + 1];
    u32 nbig = 0, nsmall = 0;
    float gmargin = 0.f;                   // the most a small caster's sphere reaches past its origin
    auto mesh_bounds = [&](int c) -> const float* {
        const int ti = g_draw_list[1 + c * 3];
        return ti >= 0 && ti < g_mesh_bounds_cap && g_mesh_bounds[ti * 4 + 3] >= 0.f ? g_mesh_bounds + usize(ti) * 4 : nullptr;
    };
    auto cell_of = [&](float v) { return i32(__builtin_floorf(v / CELL)); };
    auto bucket = [&](i32 x, i32 y, i32 z) { return (u32(x) * 73856093u ^ u32(y) * 19349663u ^ u32(z) * 83492791u) & (GRID_B - 1); };
    // one caster's hash and world sphere (as made before 2026-11-28, eagerly for every caster)
    auto base = [&](u32 k) {
        if (memo[k] == build) return;
        memo[k] = build;
        const int c = cmd_of[k];
        const u32 mesh = u32(g_draw_list[1 + c * 3]), mat = u32(g_draw_mat[c]);
        const float* mb = mesh_bounds(c);
        const float* in = g_instances + usize(k) * INSTANCE_FLOATS;
        // pose and scale: floats 0-7, and the per-axis scale 12-14 (an object's proportions
        // changing redraws what it shadows)
        u32 w[11]; std::memcpy(w, in, sizeof(u32) * 8); std::memcpy(w + 8, in + 12, sizeof(u32) * 3);
        u64 h = (u64(mesh) << 32 | mat) * 0x9e3779b97f4a7c15ull;
        for (int i = 0; i < 11; ++i) { h ^= w[i]; h *= 0x100000001b3ull; h ^= h >> 29; }
        // the mesh as the shell has it: described (loaded) or not, and its size, so a mesh
        // that lands redraws the maps that reach it, and only those
        { u32 rb = 0; if (mb) std::memcpy(&rb, mb + 3, sizeof(u32));
          h ^= mb ? u64(rb) + 1 : 0; h *= 0x100000001b3ull; h ^= h >> 29; }
        inst_hash[k] = h;
        float* sp = inst_sph + usize(k) * 4;
        const float sc = in[7];
        // per-axis: the centre scales axis by axis, the radius by the largest (a bound)
        const float ax_ = in[12], ay_ = in[13], az_ = in[14];
        const float amax = ax_ > ay_ ? (ax_ > az_ ? ax_ : az_) : (ay_ > az_ ? ay_ : az_);
        if (mb) {
            // the centre turned by the pose: v + 2 q × (q × v + w v)
            const float qx = in[3], qy = in[4], qz = in[5], qw = in[6];
            const float vx = mb[0] * sc * ax_, vy = mb[1] * sc * ay_, vz = mb[2] * sc * az_;
            const float ax = qy * vz - qz * vy + qw * vx, ay = qz * vx - qx * vz + qw * vy,
                        az = qx * vy - qy * vx + qw * vz;
            sp[0] = in[0] + vx + 2.f * (qy * az - qz * ay);
            sp[1] = in[1] + vy + 2.f * (qz * ax - qx * az);
            sp[2] = in[2] + vz + 2.f * (qx * ay - qy * ax);
            sp[3] = mb[3] * sc * amax;
        } else {                                             // not described: a normalised mesh is ~4.5 long
            sp[0] = in[0]; sp[1] = in[1]; sp[2] = in[2]; sp[3] = 2.5f * sc * amax;
        }
    };
    bool hashed = false;
    auto hash_casters = [&]() {
        std::memset(gstart, 0, sizeof(gstart));
        for (int c = 0; c < cmds; ++c) {
            const int first = g_draw_list[2 + c * 3], count = g_draw_list[3 + c * 3];
            const float* mb = mesh_bounds(c);
            for (int k = first; k < first + count; ++k) {
                const float* in = g_instances + usize(k) * INSTANCE_FLOATS;
                cmd_of[k] = u16(c);
                if ((int(in[11]) & 1) == 0) continue;              // not a shadow caster: no map reads it
                const float ax_ = in[12], ay_ = in[13], az_ = in[14];
                const float amax = ax_ > ay_ ? (ax_ > az_ ? ax_ : az_) : (ay_ > az_ ? ay_ : az_);
                const float rad = (mb ? mb[3] : 2.5f) * in[7] * amax;   // the sphere's radius (base's sp[3])
                if (g_small_caster > 0.f && rad < g_small_caster) {
                    const float off = mb ? __builtin_sqrtf(mb[0] * mb[0] + mb[1] * mb[1] + mb[2] * mb[2]) * in[7] * amax : 0.f;
                    if (off + rad > gmargin) gmargin = off + rad;
                    smalls[nsmall++] = u32(k);
                    ++gstart[bucket(cell_of(in[0]), cell_of(in[1]), cell_of(in[2])) + 1];
                } else {
                    big[nbig++] = u32(k);
                    if (g_small_caster <= 0.f) base(u32(k));         // no small casters: one pass, as before
                }
            }
        }
        // the small casters, counting-sorted by bucket (cast_idx holds them in bucket order)
        for (u32 b = 0; b < GRID_B; ++b) gstart[b + 1] += gstart[b];
        {
            static u32 fill[GRID_B];
            std::memcpy(fill, gstart, sizeof(u32) * GRID_B);
            for (u32 j = 0; j < nsmall; ++j) {
                const float* in = g_instances + usize(smalls[j]) * INSTANCE_FLOATS;
                cast_idx[fill[bucket(cell_of(in[0]), cell_of(in[1]), cell_of(in[2]))]++] = smalls[j];
            }
        }
        // a playing animator moves its limbs, and what its sockets carry follows: their hashes now
        for (u32 a = 0; a < g_anim_n; ++a) { const u32 sl = u32(g_anims[a * ANIM_FLOATS]); if (sl < ninst) base(sl); }
        for (u32 a = 0; a < g_attach_n; ++a) {
            const float* r = g_attaches + a * ATTACH_FLOATS;
            if (u32(r[0]) < ninst) base(u32(r[0]));
            if (u32(r[1]) < ninst) base(u32(r[1]));
        }
        anim_mix_hashes(inst_hash, ninst);
        attach_mix_hashes(inst_hash, ninst);
        g_casters_last = int(nbig + nsmall);
        hashed = true;
    };
    struct Need { int s; float score; int cost; };
    Need need[SHADOW_SLOTS_MAX]; int nneed = 0;
    u64 fresh_hash[SHADOW_SLOTS_MAX] = {};
    for (int s = 0; s < SHADOW_SLOTS_MAX; ++s) {
        if (s >= g_shadow_budget) { g_slot_owner[s] = 0; g_slot_drawn[s] = 0; continue; }
        if (want[s] < 0) continue;                           // kept for its light, which is not in view
        float* o = g_lights + want[s] * LIGHT_FLOATS;
        o[13] = float(s);
        g_slot_seen[s] = g_light_build;
        u64 h = 0xcbf29ce484222325ull;
        h = light_fnv(h, o + 1, sizeof(float) * 4);
        h = light_fnv(h, o + 8, sizeof(float) * 5);
        const float r = o[4];
        if (!hashed) hash_casters();
        u64 sum = 0;
        int ncast = 0;
        const float near = g_small_reach < r ? g_small_reach : r;
        // the casters every slot walks: their full reach (written out: this loop runs slots x casters)
        for (u32 j = 0; j < nbig; ++j) {
            const u32 k = big[j];
            if (memo[k] != build) base(k);                      // made once a build
            const float* sp = inst_sph + usize(k) * 4;          // its own sphere (see base)
            const float dx = sp[0] - o[1], dy = sp[1] - o[2], dz = sp[2] - o[3];
            const float reach = r + sp[3];
            if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
            sum += inst_hash[k] * (u64(k) * 2 + 1);             // where in the list, too
            ++ncast;
        }
        // a small caster counts only near the lamp (the shell's cube cull: the same rule): the
        // grid's cells within reach (its origin's cell; each visited once, a shared bucket filtered)
        if (nsmall) {
            const float q = near + gmargin;
            const i32 x0 = cell_of(o[1] - q), x1 = cell_of(o[1] + q), y0 = cell_of(o[2] - q), y1 = cell_of(o[2] + q),
                      z0 = cell_of(o[3] - q), z1 = cell_of(o[3] + q);
            for (i32 cz = z0; cz <= z1; ++cz) for (i32 cy = y0; cy <= y1; ++cy) for (i32 cx = x0; cx <= x1; ++cx) {
                const u32 b = bucket(cx, cy, cz);
                for (u32 j = gstart[b]; j < gstart[b + 1]; ++j) {
                    const u32 k = cast_idx[j];
                    const float* in = g_instances + usize(k) * INSTANCE_FLOATS;
                    if (cell_of(in[0]) != cx || cell_of(in[1]) != cy || cell_of(in[2]) != cz) continue;
                    if (memo[k] != build) base(k);
                    const float* sp = inst_sph + usize(k) * 4;
                    const float dx = sp[0] - o[1], dy = sp[1] - o[2], dz = sp[2] - o[3];
                    const float reach = near + sp[3];
                    if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
                    sum += inst_hash[k] * (u64(k) * 2 + 1);
                    ++ncast;
                }
            }
        }
        h ^= sum; h *= 0x100000001b3ull;
        if (h == 0) h = 1;                                       // 0 means "must redraw"
        o[16] = 0.f;
        fresh_hash[s] = h;
        if (!g_slot_drawn[s] || g_slot_hash[s] != h)
            // never drawn first (it shows no shadow at all until it is), then nearest first
            need[nneed++] = { s, (g_slot_drawn[s] ? 1.0e9f : 0.f) + want_score[s], ncast * 6 };
    }
    for (int a = 1; a < nneed; ++a) {
        Need c = need[a]; int b = a - 1;
        while (b >= 0 && need[b].score > c.score) { need[b + 1] = need[b]; --b; }
        need[b + 1] = c;
    }
    int handed = 0, work = 0;
    for (int i = 0; i < nneed; ++i) {
        const int s = need[i].s;
        float* o = g_lights + want[s] * LIGHT_FLOATS;
        const bool fits = handed == 0 || g_shadow_work <= 0 || work + need[i].cost <= g_shadow_work;
        if (handed < g_shadow_updates && fits) {             // its turn: the shell redraws it this frame
            o[16] = 1.f;
            g_slot_hash[s] = fresh_hash[s]; g_slot_drawn[s] = 1;
            ++handed; work += need[i].cost;
        } else if (!g_slot_drawn[s]) {
            o[13] = -1.f;                                    // nothing in the map yet: unshadowed until then
        }                                                    // (a stale map keeps its old shadow a frame longer)
    }
    g_shadow_work_last = work;
    g_lights_dirty_all = 0;
    return g_lights;
}

// The scene's ambient, fog and exposure (Environment's appended fields), as floats:
//    0-2  hemisphere sky colour × ambient     3-5  ground colour × ambient
//    6-8  fog colour      9 fog density /m    10 fog start m     11 exposure
//   12    1 = the scene has an Environment    13-15 sky colour   16-18 sky tint
//   19    light shafts (the directional light seen in the air)   20  1 = an Atmosphere drives it
// When an Atmosphere is on, its keys (render_atmo.inc) replace the sky, ambient, fog, exposure
// and shafts the Environment authored — the Environment is the look with no clock.
static float g_env_params[24];
BLISS_EXPORT float* bliss_render_env() {
    game::EnvironmentState d{};
    const game::EnvironmentState* E = &d;
    float has = 0.f;
    if (game::TYPES.environment >= 0 && g_comps.instance_count(u32(game::TYPES.environment)) > 0) {
        // the first Environment that is ACTIVE and not in a dormant region (bigrooms x regions):
        // a level of rooms gives each its own ambient and fog, and the one drawn is the occupied,
        // awake room's -- the same rule the Atmosphere and the lights follow. None: the first.
        const u32 T = u32(game::TYPES.environment), n = g_comps.instance_count(T);
        const bool gate = region_gate();
        u32 pick = 0;
        for (u32 i = 0; i < n; ++i) {
            const i32 ent = g_comps.instance_entity(T, i);
            if (g_entities.active_world(ent) && !(gate && region_frozen(ent))) { pick = i; break; }
        }
        E = static_cast<const game::EnvironmentState*>(g_comps.instance_state(T, pick));
        has = 1.f;
    }
    const float a = float(E->ambient) / 1000.f;
    float* o = g_env_params;
    o[0] = float(E->ambient_r) / 1000.f * a; o[1] = float(E->ambient_g) / 1000.f * a; o[2] = float(E->ambient_b) / 1000.f * a;
    o[3] = float(E->ground_r) / 1000.f * a;  o[4] = float(E->ground_g) / 1000.f * a;  o[5] = float(E->ground_b) / 1000.f * a;
    o[6] = float(E->fog_r) / 1000.f; o[7] = float(E->fog_g) / 1000.f; o[8] = float(E->fog_b) / 1000.f;
    o[9] = float(E->fog_density) / 1000.f;
    o[10] = float(E->fog_start) / 1000.f;
    o[11] = float(E->exposure) / 1000.f;
    o[12] = has;
    o[13] = float(E->sky_r) / 1000.f; o[14] = float(E->sky_g) / 1000.f; o[15] = float(E->sky_b) / 1000.f;
    o[16] = float(E->sky_tint_r) / 1000.f; o[17] = float(E->sky_tint_g) / 1000.f; o[18] = float(E->sky_tint_b) / 1000.f;
    o[19] = float(E->shafts) / 1000.f;
    o[20] = 0.f;
    const AtmoOut& A = atmo_eval();
    if (A.active) {
        const float k = A.v[A_AMBK];
        for (int c = 0; c < 3; ++c) {
            o[c] = A.v[A_AMB + c] * k; o[3 + c] = A.v[A_GND + c] * k;
            o[6 + c] = A.v[A_FOG + c]; o[13 + c] = A.v[A_SKY + c];
        }
        o[9] = A.v[A_FOGD]; o[11] = A.v[A_EXPO]; o[19] = A.v[A_SHAFT]; o[20] = 1.f;
    }
    o[21] = o[22] = o[23] = 0.f;       // 21-23: the mood's floor (render_mood.inc), for the ambient occlusion
    mood_apply(o);                     // the eye's room grades it (render_mood.inc)
    return g_env_params;
}

// Light carriers ride the sprite pose cache (blended between ticks the same way). An object
// carrying a sprite AND a light is cached once per tick, by whichever sweep reaches it first.
static void light_cache_carriers() {
    const int types[5] = { game::TYPES.light, game::TYPES.point_light, game::TYPES.spot_light,
                           game::TYPES.particle_emitter, game::TYPES.decal };   // emitters and decals ride along
    for (int ti = 0; ti < 5; ++ti) {
        if (types[ti] < 0) continue;
        const u32 t = u32(types[ti]), n = g_comps.instance_count(t);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(t, i);
            if (e < 0 || u32(e) >= ENTITY_CAP || g_spr_stamp[e] == g_spr_tick) continue;
            float c[7]; pose_floats(g_entities.world(e), c);
            float* cur = g_spr_curr[e]; float* prv = g_spr_prev[e];
            const float dx = c[0] - cur[0], dy = c[1] - cur[1], dz = c[2] - cur[2];
            const bool fresh = g_spr_stamp[e] != g_spr_tick - 1 || dx * dx + dy * dy + dz * dz > 40.f * 40.f;
            for (int k = 0; k < 7; ++k) { prv[k] = fresh ? c[k] : cur[k]; cur[k] = c[k]; }
            g_spr_stamp[e] = g_spr_tick;
        }
    }
}
