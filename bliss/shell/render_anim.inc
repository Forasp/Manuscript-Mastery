// ---- SKELETAL ANIMATION (2026-11-26, docs/animation.md) ------------------------------------
// Included by main.cpp beside the other render lists. An `Animator` sits on the object whose
// MeshRenderer names a SKINNED mesh (a .bmesh with a skeleton and clips, tools/mesh_compiler.py).
//
// Its FIELDS are what game code says: which clip, how fast, loop or hold, how long to crossfade,
// and a restart counter. Game code decides them from its own hashed state (walking, sitting,
// being petted) in on_tick or on_frame. Its PLAYBACK (the clip clock and the crossfade) runs
// here, on the display clock, after on_frame (anim_frame); the pose is sampled and the joints
// skinned by the shell, on the GPU. None of it is simulation: Animator is not hashed, a peer
// that drops frames shows a different instant of the same clip, and nothing the sim decides
// may read the playback back. A dormant region's animators stand still with the rest of it.
struct AnimatorState {
    i32 on = 1000;
    i32 clip = 0;               // FIELD_STRING: the clip's name in the mesh's file ("" = the bind pose)
    i32 speed = 1000;           // milli: 2000 twice as fast, 0 held, negative backwards
    i32 loop = 1000;            // 0/1000: loop, or hold the last frame
    i32 crossfade = 200;        // milli seconds blended from the clip before (0: a cut)
    i32 restart = 0;            // a counter: any change plays the clip again from its start
    // ---- runtime (the playback; never authored, never hashed)
    i32 rt_clip = 0, rt_prev = 0, rt_restart = 0;
    i32 rt_loop = 1000, rt_prev_loop = 1000;
    float rt_time = 0.f, rt_prev_time = 0.f;       // seconds into each clip (the shell wraps or holds)
    float rt_fade = 0.f, rt_fade_len = 0.f;        // seconds into the crossfade, and its length
};
static const FieldDef ANIMATOR_FIELDS[] = {
    { "on", 1000, 0, 1000, 1000 },
    { "clip", 0, 0, 0, 0, FIELD_STRING },
    { "speed", 1000, -8000, 8000, 50 },
    { "loop", 1000, 0, 1000, 1000 },
    { "crossfade", 200, 0, 5000, 50 },
    { "restart", 0, 0, 0, 0 },
};

static void anim_register() {
    ComponentTypeDef an{};
    an.name = "Animator";
    an.fields = ANIMATOR_FIELDS; an.field_count = sizeof(ANIMATOR_FIELDS) / sizeof(ANIMATOR_FIELDS[0]);
    an.state_size = sizeof(AnimatorState);
    an.capacity = 256;
    an.sim_hashed = false;                       // presentation (docs/animation.md)
    T_ANIMATOR = g_comps.register_type(an);
}

// THE CLOCK, once a displayed frame, after on_frame (whatever it set this frame plays this frame).
// A new clip (or a restart) starts at 0 and blends in over `crossfade` from where the old one is,
// which keeps running under it until the blend is done.
static void anim_frame(double dt_ms) {
    if (T_ANIMATOR < 0) return;
    const u32 T = u32(T_ANIMATOR), n = g_comps.instance_count(T);
    if (!n) return;
    const bool regions = region_gate();
    const float dt = float(dt_ms > 100.0 ? 100.0 : (dt_ms < 0.0 ? 0.0 : dt_ms)) / 1000.f;
    for (u32 i = 0; i < n; ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        if (!g_entities.active_world(e) || (regions && region_frozen(e))) continue;   // sleeps with its room
        auto* A = static_cast<AnimatorState*>(g_comps.instance_state(T, i));
        if (A->on <= 500) continue;
        if (A->clip != A->rt_clip || A->restart != A->rt_restart) {
            if (str_named(A->rt_clip) && str_named(A->clip) && A->crossfade > 0) {
                A->rt_prev = A->rt_clip; A->rt_prev_time = A->rt_time; A->rt_prev_loop = A->rt_loop;
                A->rt_fade = 0.f; A->rt_fade_len = float(A->crossfade) / 1000.f;
            } else {
                A->rt_prev = 0; A->rt_fade = A->rt_fade_len = 0.f;
            }
            A->rt_clip = A->clip; A->rt_time = 0.f; A->rt_restart = A->restart;
        }
        A->rt_loop = A->loop;
        const float step = dt * float(A->speed) / 1000.f;
        A->rt_time += step;
        if (str_named(A->rt_prev)) {
            A->rt_prev_time += step;
            A->rt_fade += dt;
            if (A->rt_fade >= A->rt_fade_len) { A->rt_prev = 0; A->rt_fade = A->rt_fade_len = 0.f; }
        }
    }
}

// THE LIST THE SHELL POSES FROM, built by bliss_render_instances (anim_pack) each frame. One
// record per drawn instance whose object has a playing Animator:
//   0 instance slot · 1 clip (table index) · 2 its time (s) · 3 the clip fading out (-1: none) ·
//   4 its time · 5 the weight of the clip fading in (0..1) · 6 loop bits (1 current, 2 fading)
//   · 7 entity
// The instance record's spare float carries 2048 × (record + 1) on top of its shadow bit and
// variant, so the GPU finds the instance's joint palette; 0 there = the bind pose.
static constexpr u32 ANIM_MAX = 256, ANIM_FLOATS = 8;
static float g_anims[ANIM_MAX * ANIM_FLOATS];
static u32 g_anim_n = 0;
static void anim_begin_list() { g_anim_n = 0; }
static void anim_pack(u32 slot, i32 e) {
    if (T_ANIMATOR < 0 || g_anim_n >= ANIM_MAX) return;
    const auto* A = static_cast<const AnimatorState*>(g_comps.state(u32(T_ANIMATOR), e));
    if (!A || A->on <= 500 || !str_named(A->rt_clip)) return;
    float* o = g_anims + g_anim_n * ANIM_FLOATS;
    o[0] = float(slot); o[1] = float(A->rt_clip); o[2] = A->rt_time;
    o[3] = str_named(A->rt_prev) ? float(A->rt_prev) : -1.f; o[4] = A->rt_prev_time;
    o[5] = str_named(A->rt_prev) && A->rt_fade_len > 0.f ? A->rt_fade / A->rt_fade_len : 1.f;
    o[6] = float((A->rt_loop > 500 ? 1 : 0) | (A->rt_prev_loop > 500 ? 2 : 0));
    o[7] = float(e);
    g_instances[slot * INSTANCE_FLOATS + 11] += 2048.f * float(g_anim_n + 1);
    ++g_anim_n;
}
BLISS_EXPORT float* bliss_render_anims() { return g_anims; }
BLISS_EXPORT int bliss_render_anim_count() { return int(g_anim_n); }
BLISS_EXPORT int bliss_render_anim_stride() { return int(ANIM_FLOATS); }

// THE SHADOW CACHE (render_lights.inc): a cube map stays good while nothing in its reach moves,
// and a character that only moves its limbs moves no instance record. So a playing animator's pose
// (its clock, and the blend) is mixed into its instance's hash; a held pose (speed 0, no blend)
// keeps the map.
static void anim_mix_hashes(u64* inst_hash, u32 ninst) {
    for (u32 a = 0; a < g_anim_n; ++a) {
        const float* o = g_anims + a * ANIM_FLOATS;
        const u32 slot = u32(o[0]);
        if (slot >= ninst) continue;
        u32 w[4]; std::memcpy(w, o + 1, sizeof(float) * 4);
        u64 h = inst_hash[slot];
        for (int k = 0; k < 4; ++k) { h ^= w[k]; h *= 0x100000001b3ull; h ^= h >> 29; }
        inst_hash[slot] = h;
    }
}

// ---- the game's side (game/world_api.h) ----
namespace game {
static AnimatorState* anim_of(int entity, bool attach) {
    if (T_ANIMATOR < 0 || !g_entities.is_object(entity)) return nullptr;
    auto* A = static_cast<AnimatorState*>(g_comps.state(u32(T_ANIMATOR), entity));
    if (!A && attach) {
        g_comps.attach(u32(T_ANIMATOR), entity);
        A = static_cast<AnimatorState*>(g_comps.state(u32(T_ANIMATOR), entity));
    }
    return A;
}
void world_anim_play(int entity, const char* clip, bool loop, int crossfade_ms) {
    AnimatorState* A = anim_of(entity, true);
    if (!A) return;
    A->clip = i32(g_table.add_str_side(clip ? clip : ""));   // presentation: never a sim index
    A->loop = loop ? 1000 : 0;
    if (crossfade_ms >= 0) A->crossfade = crossfade_ms;
}
void world_anim_restart(int entity) {
    if (AnimatorState* A = anim_of(entity, false)) ++A->restart;
}
void world_anim_set_speed(int entity, int speed_milli) {
    if (AnimatorState* A = anim_of(entity, false)) A->speed = speed_milli;
}
}
