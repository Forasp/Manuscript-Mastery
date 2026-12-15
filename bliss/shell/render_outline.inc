// ---- SILHOUETTE OUTLINES (2026-12-14, docs/lighting.md > Outlines) -------------------------------------
// Included by main.cpp after render_moment.inc. A bright line of constant pixel width around an object's
// silhouette: what a player has marked, can use, or must find. Presentation only: never sim state, never
// hashed, never saved, so peers may outline different things.
//
//   world_outline_set(entity, r, g, b, a, width_px, flags): the object and everything under it, as ONE
//   silhouette (a lamp and its shade get one line round both). Set again to change it.
//   world_outline_clear(entity), world_outline_clear_all().
//
// An object that goes (or whose slot is reused) loses its outline, and so does every object when a new
// world is built. bliss_render_outlines(now) is what the renderer reads, after bliss_render_instances: one
// record per mesh instance DRAWN this frame under an outlined object. The passes are in rhi_webgpu.js.
static constexpr u32 OUTLINE_MAX = 1024;         // outlined objects
static constexpr u32 OUTLINE_DRAW_MAX = 4096;    // their mesh instances in a frame
static constexpr int OUTLINE_FLOATS = 8;         // slot, object (1-based), r, g, b, a, width px, flags
static constexpr float OUTLINE_WIDTH_MAX = 8.f;  // the edge pass looks this far at most
static constexpr double OUTLINE_PULSE_MS = 1600.0;
struct OutlineRec { i32 e; u16 gen; i32 flags; float c[4]; float width; };
static OutlineRec g_outline[OUTLINE_MAX];
static u32 g_outline_n = 0, g_outline_drawn = 0;
static float g_outline_buf[OUTLINE_DRAW_MAX * OUTLINE_FLOATS];

static void outline_reset() { g_outline_n = 0; g_outline_drawn = 0; }
static int outline_find(i32 e) {
    for (u32 k = 0; k < g_outline_n; ++k) if (g_outline[k].e == e) return int(k);
    return -1;
}
// the instances drawn at or under `e`. An outlined child of an outlined object keeps its own line.
static void outline_walk(i32 e, i32 root, u32 id, const OutlineRec& o, float alpha) {
    if (e != root && outline_find(e) >= 0) return;
    const i32 s = attach_slot_of(e);
    if (s >= 0 && g_outline_drawn < OUTLINE_DRAW_MAX) {
        float* p = g_outline_buf + g_outline_drawn++ * OUTLINE_FLOATS;
        p[0] = float(s); p[1] = float(id);
        p[2] = o.c[0]; p[3] = o.c[1]; p[4] = o.c[2]; p[5] = alpha;
        p[6] = o.width; p[7] = float(o.flags);
    }
    for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c)) outline_walk(c, root, id, o, alpha);
}
BLISS_EXPORT float* bliss_render_outlines(double now_ms) {
    g_outline_drawn = 0;
    for (u32 k = 0; k < g_outline_n;) {          // an object that went (its slot may be another's by now)
        if (g_entities.alive(g_outline[k].e) && g_entities.generation(g_outline[k].e) == g_outline[k].gen) ++k;
        else g_outline[k] = g_outline[--g_outline_n];
    }
    // the pulse: 45 % to full and back, a sine. Reduced motion holds it at full.
    const double ph = now_ms / OUTLINE_PULSE_MS;
    const float beat = game::world_reduced_motion() ? 1.f
        : 0.725f + 0.275f * float(std::sin((ph - std::floor(ph)) * 6.283185307179586));
    for (u32 k = 0; k < g_outline_n; ++k) {
        const OutlineRec& o = g_outline[k];
        if (!g_entities.active_world(o.e)) continue;
        outline_walk(o.e, o.e, k + 1, o, o.c[3] * ((o.flags & game::OUTLINE_PULSE) ? beat : 1.f));
    }
    return g_outline_buf;
}
BLISS_EXPORT int bliss_render_outline_count() { return int(g_outline_drawn); }    // records of the last call above
BLISS_EXPORT int bliss_render_outline_set_count() { return int(g_outline_n); }    // 0: the shell asks nothing else
BLISS_EXPORT int bliss_render_outline_stride() { return OUTLINE_FLOATS; }
// for tests and tools: world_outline_set from the page (presentation only)
BLISS_EXPORT void bliss_outline_set(int e, float r, float g, float b, float a, float width_px, int flags) {
    game::world_outline_set(e, r, g, b, a, width_px, flags);
}
BLISS_EXPORT void bliss_outline_clear_all() { game::world_outline_clear_all(); }

namespace game {
void world_outline_set(int e, float r, float g, float b, float a, float width_px, int flags) {
    if (!g_entities.alive(e)) return;
    if (!(a > 0.f) || !(width_px > 0.f)) { world_outline_clear(e); return; }
    int k = outline_find(e);
    if (k < 0) {
        if (g_outline_n >= OUTLINE_MAX) {
            static bool said = false;
            if (!said) { said = true; std::printf("[bliss] world_outline_set: %u objects are outlined already; the rest are not\n", OUTLINE_MAX); }
            return;
        }
        k = int(g_outline_n++);
    }
    auto unit = [](float v) { return v > 0.f ? (v < 1.f ? v : 1.f) : 0.f; };
    g_outline[k] = { e, g_entities.generation(e), flags, { unit(r), unit(g), unit(b), unit(a) },
                     width_px < OUTLINE_WIDTH_MAX ? width_px : OUTLINE_WIDTH_MAX };
}
void world_outline_clear(int e) {
    const int k = outline_find(e);
    if (k >= 0) g_outline[k] = g_outline[--g_outline_n];
}
void world_outline_clear_all() { g_outline_n = 0; }
bool world_outlined(int e) {
    const int k = outline_find(e);
    return k >= 0 && g_entities.alive(e) && g_entities.generation(e) == g_outline[k].gen;
}
} // namespace game
