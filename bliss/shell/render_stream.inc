// ---- TEXTURE STREAMING: which materials the drawn rooms need (2026-11-26) -----------------------
//
// Included by main.cpp after render_lights.inc. docs/lighting.md ▸ Texture streaming.
//
// A level of many big rooms carries a material per room per prop blank, each with dozens of
// variant layers (art's <Blank>_<set>_<room>.bmat). Loading every layer of every room at boot
// is ~1,500 image requests, and a browser refuses most of them (net::ERR_INSUFFICIENT_RESOURCES).
// So the shells load a material's images only when a room that is DRAWN uses it, prefetch the
// rooms one PORTAL away at a lower priority, and let go of what no such room has used for a
// while (shell/rhi_lighting.js ▸ texture streaming). This export is the "which": a list of
// (name, priority) — the MeshRenderer's material (or, with none named, its mesh's own .bmat)
// and every Decal's material:
//
//   priority 0  in a room that is drawn: awake, or under no Region at all
//   priority 1  in a dormant room one portal away from an awake one (a Portal in one, its
//               target in the other, either way round), or one the game named with
//               world_render_prefetch_region (its doors are its own components): 1 for the
//               first it named, 2 for the second, and so on
//
// Everything else — rooms further off — is not listed. PRESENTATION ONLY: it reads the regions'
// awake flags (sim state) and writes nothing back; what a peer has loaded is its own business.
//
// Out: [count, name_idx0, prio0, name_idx1, prio1, …] (data-table indices of the names).
//
// MIP RESIDENCY (2026-12-06, docs/lighting.md ▸ Mip residency): beside it, bliss_render_material_dist()
// is the same list's NEAREST DISTANCE per entry: metres from the camera's eye to the nearest surface
// of any listed instance using the material (its world position less its bounding radius: the
// mesh's own sphere where the shell described it, scaled; a decal's half box diagonal), never below
// 0. An instance whose mesh is not described yet counts as touching the eye (0): unknown is near.
// The shells keep only the lower mips of a material whose nearest use is far (rhi_lighting.js).
static i32* g_mwant = nullptr;
static u32 g_mwant_cap = 0;
static float* g_mdist = nullptr;
static bool region_will_wake(i32 re);   // below: the boundary's rule, evaluated without writing
// rooms a game asked to have ready (world_render_prefetch_region): its doors are its own
static i32 g_prefetch_rooms[64];
static int g_prefetch_n = 0;
namespace game {
void world_render_prefetch_region(int region, bool on) {
    for (int k = 0; k < g_prefetch_n; ++k)
        if (g_prefetch_rooms[k] == region) {
            if (!on) { for (int i = k + 1; i < g_prefetch_n; ++i) g_prefetch_rooms[i - 1] = g_prefetch_rooms[i]; --g_prefetch_n; }   // (the others keep their order)
            return;
        }
    if (on && region >= 0 && g_prefetch_n < 64) g_prefetch_rooms[g_prefetch_n++] = region;
}
}
BLISS_EXPORT void bliss_render_prefetch_region(int region, int on) { game::world_render_prefetch_region(region, on != 0); }

// ---- ONE MATERIAL AHEAD, AND WHETHER IT IS IN (2026-12-13, FP-12: the held book's sharp cover) ----------------------
// A game about to draw something with a material nothing draws yet (world_mesh_material on a pick-up) asks for it
// first (world_material_prefetch: wanted at priority 0, at 0 m, for PREFETCH_MS from the last ask, with nothing
// drawing it), and swaps once it is in (world_material_ready: its maps landed), so the swap never shows the new
// material bare. world_material_published: the name is one the page can fetch (in the published index), so a cover
// art has not published yet falls back to the book's own instead of drawing plain. The shells answer: a page that
// streams says so (bliss_material_streaming), sends the index's names (bliss_material_published) and, each frame,
// whether the names asked about are in (bliss_material_asked / bliss_material_ready_set). A shell that does none
// of it (native: every material is loaded with the project) answers true to both. PRESENTATION ONLY.
static const double PREFETCH_MS = 4000.0;
// kept by NAME, not by string index: a scene load clears the scene's table, and an index taken before it would
// then name another string (the wants lists intern the name afresh each time: add_str_side)
struct MatAsk { std::string name; double until; bool ready; };
static std::vector<MatAsk> g_mat_ask;                 // every name asked about (prefetched, or asked if ready)
static std::unordered_set<std::string> g_mat_published;
static bool g_mat_streaming = false, g_mat_index = false;
static std::string g_mat_ask_out;
static int g_mat_ask_rev = 0;                       // bumped when the list changes (the shell reads it again)
static double mat_now_ms() {
    return double(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()) / 1000.0;
}
static MatAsk* mat_ask(const char* name) {
    for (MatAsk& a : g_mat_ask) if (a.name == name) return &a;
    if (g_mat_ask.size() >= 256) g_mat_ask.erase(g_mat_ask.begin());        // the oldest ask goes: a game asks again
    g_mat_ask.push_back({ std::string(name), 0.0, false });
    ++g_mat_ask_rev;
    return &g_mat_ask.back();
}
// the prefetched names still wanted, for the two wants lists (put(name_idx, prio, ...))
template <class F> static void mat_prefetch_each(F&& put) {
    if (g_mat_ask.empty()) return;
    const double now = mat_now_ms();
    for (const MatAsk& a : g_mat_ask) if (a.until > now) put(i32(g_table.add_str_side(a.name.c_str())));
}
namespace game {
void world_material_prefetch(const char* name) {
    if (!name || !name[0]) return;
    mat_ask(name)->until = mat_now_ms() + PREFETCH_MS;
}
void world_material_prefetch_end(const char* name) {
    if (!name || !name[0]) return;
    for (MatAsk& a : g_mat_ask) if (a.name == name) { a.until = 0; return; }
}
bool world_material_ready(const char* name) {
    if (!name || !name[0]) return false;
    if (!g_mat_streaming) return true;
    return mat_ask(name)->ready;
}
bool world_material_published(const char* name) {
    if (!name || !name[0]) return false;
    if (!g_mat_index) return true;
    return g_mat_published.count(name) > 0;
}
}
BLISS_EXPORT void bliss_material_streaming(int on) { g_mat_streaming = on != 0; }
// the published index's material names, one call each (reset = 1 first: a new index)
BLISS_EXPORT void bliss_material_published(const char* name, int reset) {
    if (reset) g_mat_published.clear();
    g_mat_index = true;
    if (name && name[0]) g_mat_published.insert(name);
}
// the names a game has asked about, one a line, in order; the shell answers the k-th with bliss_material_ready_set(k, ..)
BLISS_EXPORT const char* bliss_material_asked() {
    g_mat_ask_out.clear();
    for (const MatAsk& a : g_mat_ask) { g_mat_ask_out += a.name; g_mat_ask_out += '\n'; }
    return g_mat_ask_out.c_str();
}
BLISS_EXPORT int bliss_material_asked_count() { return int(g_mat_ask.size()); }
BLISS_EXPORT int bliss_material_asked_rev() { return g_mat_ask_rev; }
BLISS_EXPORT void bliss_material_ready_set(int k, int ready) {
    if (k >= 0 && usize(k) < g_mat_ask.size()) g_mat_ask[usize(k)].ready = ready != 0;
}
BLISS_EXPORT int bliss_material_prefetch(const char* name) { game::world_material_prefetch(name); return 1; }
BLISS_EXPORT void bliss_material_prefetch_end(const char* name) { game::world_material_prefetch_end(name); }
BLISS_EXPORT int bliss_material_is_ready(const char* name) { return game::world_material_ready(name) ? 1 : 0; }
BLISS_EXPORT int bliss_material_is_published(const char* name) { return game::world_material_published(name) ? 1 : 0; }

// ---- IS THE VIEW IN? (2026-12-15; world_view_ready) -----------------------------------------------------------------
// Only the page knows what has arrived (game.html > viewJudge), and only for a frame it has drawn. A page that streams says
// so (bliss_view_judged); while the game asks (bliss_view_asked), it judges each frame it draws (bliss_view_judge_set). An
// answer holds for the world and the camera it was given for: another world (g_view_epoch), or an eye VIEW_MOVE_M
// off or a look VIEW_TURN_COS round since, and the judging starts over. VIEW_RUN good frames running make it true: what
// a room shows can change in the first frame or two after a load (its regions wake, a camera settles).
static constexpr int VIEW_RUN = 3;
static constexpr u64 VIEW_ASK_FRAMES = 8;        // an ask this recent keeps the judging going (a game may ask from a tick)
static constexpr float VIEW_MOVE_M = 1.f, VIEW_TURN_COS = 0.966f;        // 1 m, 15 degrees
static struct { bool judged = false, any = false; u64 asked = 0; u32 epoch = 0; int run = 0; float eye[3] = {}, fwd[3] = {}; } g_view;
static bool view_is_judged_one() {
    if (g_view.epoch != g_view_epoch) return false;
    const float* e = game::player_eye(); const float* f = game::player_camera_basis() + 6;
    float d2 = 0.f, c = 0.f;
    for (int k = 0; k < 3; ++k) { d2 += (e[k] - g_view.eye[k]) * (e[k] - g_view.eye[k]); c += f[k] * g_view.fwd[k]; }
    return d2 <= VIEW_MOVE_M * VIEW_MOVE_M && c >= VIEW_TURN_COS;
}
// a scene, a save or a snapshot still to be laid: what is drawn is the old world
static bool view_load_waiting() { return scene_requests_outstanding() || g_deser_pending || g_restore_pending; }
static bool view_asking() { return g_view.any && g_frames_run - g_view.asked <= VIEW_ASK_FRAMES; }
namespace game {
bool world_view_ready() {
    if (!g_view.judged) return true;
    if (!view_asking()) g_view.run = 0;          // nobody was asking: what was judged then is old
    g_view.any = true;
    g_view.asked = g_frames_run;
    return g_view.run >= VIEW_RUN && !view_load_waiting() && view_is_judged_one();
}
}
BLISS_EXPORT void bliss_view_judged(int on) { g_view.judged = on != 0; g_view.run = 0; }
BLISS_EXPORT int bliss_view_asked() { return view_asking() ? 1 : 0; }
// is the view still the one last judged (its world and its camera)? A page starts over what it waits for when not
BLISS_EXPORT int bliss_view_same() { return view_is_judged_one() ? 1 : 0; }
// the frame just drawn: was all of its view there?
BLISS_EXPORT void bliss_view_judge_set(int in) {
    if (!view_is_judged_one()) g_view.run = 0;
    g_view.run = in ? (g_view.run < VIEW_RUN ? g_view.run + 1 : VIEW_RUN) : 0;
    g_view.epoch = g_view_epoch;
    const float* e = game::player_eye(); const float* f = game::player_camera_basis() + 6;
    for (int k = 0; k < 3; ++k) { g_view.eye[k] = e[k]; g_view.fwd[k] = f[k]; }
}
BLISS_EXPORT int bliss_view_ready() { return game::world_view_ready() ? 1 : 0; }
// ---- ARE THE REGIONS IN? (2026-12-16; world_regions_ready) -----------------------------------------------------------------
// The view's question without the camera: everything the drawn regions want (bliss_render_asset_wants, priority 0) has come. The same
// page answers (game.html > regionsJudge, told by bliss_view_judged), only while the game asks, for one world (g_view_epoch).
static struct { bool any = false; u64 asked = 0; u32 epoch = 0; int run = 0, done = 0, total = 0; } g_regin;
static bool regions_asking() { return g_regin.any && g_frames_run - g_regin.asked <= VIEW_ASK_FRAMES; }
namespace game {
bool world_regions_ready(int* done, int* total) {
    if (done) *done = 0;
    if (total) *total = 0;
    if (!g_view.judged) return true;
    if (!regions_asking()) g_regin.run = g_regin.done = g_regin.total = 0;       // nobody was asking: old
    g_regin.any = true;
    g_regin.asked = g_frames_run;
    if (view_load_waiting() || g_regin.epoch != g_view_epoch) return false;
    if (done) *done = g_regin.done;
    if (total) *total = g_regin.total;
    return g_regin.run >= VIEW_RUN;
}
}
BLISS_EXPORT int bliss_regions_asked() { return regions_asking() ? 1 : 0; }
// which world is drawn: another number after a load or a restore
BLISS_EXPORT int bliss_view_world() { return int(g_view_epoch & 0x7fffffffu); }
// the frame just drawn: was all its regions want there? and how much of it
BLISS_EXPORT void bliss_regions_judge_set(int in, int done, int total) {
    if (g_regin.epoch != g_view_epoch) g_regin.run = 0;
    g_regin.epoch = g_view_epoch;
    g_regin.run = in ? (g_regin.run < VIEW_RUN ? g_regin.run + 1 : VIEW_RUN) : 0;
    g_regin.done = done; g_regin.total = total;
}
BLISS_EXPORT int bliss_regions_ready() { return game::world_regions_ready(nullptr, nullptr) ? 1 : 0; }

// IS THE WORLD COVERED? (2026-12-16; world_view_covered) The game said so in the frame just run (g_frames_run counts
// the frame in progress), or it is not: nothing to clear, so no menu can leave the world undrawn.
static u64 g_view_covered = ~u64(0);
namespace game { void world_view_covered() { g_view_covered = g_frames_run; } }
BLISS_EXPORT void bliss_view_cover() { game::world_view_covered(); }
BLISS_EXPORT int bliss_view_covered() { return g_view_covered == g_frames_run ? 1 : 0; }

// DORMANT AUDIO SOURCES (2026-12-08, the web memory audit): a source the game will not play for now
// (a room tone of another season: four seasons x ruined/restored are authored per room, one pair
// sounds) is left out of the clip wants and the audio shell's prewarm, so its clip is neither
// fetched nor decoded nor kept warm (a decoded 56 s stereo bed is ~20 MB of PCM; the off-season
// tones were ~45% of a room's audio). Playing one still works: the shell decodes on a play's miss,
// and a source that is playing is wanted whatever its flag. PRESENTATION ONLY, this peer's, never
// saved; a new world (scene_new) clears every flag, so a game sets them again (mm: each mix pass).
static std::vector<u8> g_audio_dormant;     // entity -> 1 when dormant
static bool audio_dormant(i32 e) { return e >= 0 && u32(e) < g_audio_dormant.size() && g_audio_dormant[u32(e)]; }
static void audio_dormant_clear() { g_audio_dormant.clear(); }
static void prefetch_rooms_clear() { g_prefetch_n = 0; }       // a new world: its entities are others
namespace game {
void world_audio_set_dormant(int entity, bool on) {
    if (entity < 0) return;
    if (u32(entity) >= g_audio_dormant.size()) { if (!on) return; g_audio_dormant.resize(u32(entity) + 1, 0); }
    g_audio_dormant[u32(entity)] = on ? 1 : 0;
}
bool world_audio_dormant(int entity) { return audio_dormant(entity); }
}
BLISS_EXPORT int bliss_audio_dormant(int e) {
    if (!audio_dormant(e) || T_AUDIO < 0) return 0;
    const auto* a = static_cast<const AudioSourceState*>(g_comps.state(u32(T_AUDIO), e));
    return a && a->playing > 500 ? 0 : 1;
}

// WHICH ROOMS ARE WANTED, shared by every list below (2026-11-28: the material list's own logic,
// moved out so meshes, materials and clips are wanted by one rule). wants_begin() predicts which
// rooms are awake (the boundary's own rule, region_will_wake, so it holds before a loaded scene's
// first tick) and finds the rooms one portal from an awake one, plus those the game named;
// wants_prio(e) is then 0 (drawn: awake, or under no Region), 1 (one portal away) or -1.
// THE WORLD'S POSES FOR THESE LISTS, composed at most once a frame (2026-11-28, the boot profile):
// before a loaded scene's first tick every list composed the whole world on every call, and the
// audio shell's clip prewarm asks one object at a time — hundreds of whole-world composes of a 54k
// object house, 168 ms of its boot. Composed again only when a frame has run, the tick or the pool
// has moved on, a scene came or went, or someone else composed since.
static void wants_compose() {
    static u64 key[4] = { ~0ull, ~0ull, ~0ull, ~0ull };
    const u64 k0 = g_frames_run, k1 = g_engine.current_tick(),
              k2 = (u64(g_entities.high_index()) << 16) ^ u64(g_loaded_count), k3 = g_entities.compose_count();
    if (k0 == key[0] && k1 == key[1] && k2 == key[2] && k3 == key[3]) return;
    g_entities.update_world();
    key[0] = k0; key[1] = k1; key[2] = k2; key[3] = g_entities.compose_count();
}
static bool g_w_regions = false;
// THE LOCAL ROOM FIRST (2026-11-28, joins): in co-op every room a player is in is awake, so drawn,
// and a joiner's assets for its OWN room queued behind three other players' rooms. With the focus
// on (bliss_render_focus_local, the player shell in a session), only the room this peer's ears are
// in is priority 0; the other drawn rooms are 1, beside the near ones. Off (solo, the editor): as before.
static bool g_w_focus_on = false;
static i32 g_w_focus = -1;
BLISS_EXPORT void bliss_render_focus_local(int on) { g_w_focus_on = on != 0; }
BLISS_EXPORT int bliss_render_focus_region() { return g_w_focus_on ? g_w_focus : -1; }
static i32 g_w_rid[512]; static u8 g_w_awake[512]; static int g_w_nr = 0;
static i32 g_w_near[256]; static i32 g_w_npr[256]; static int g_w_nnear = 0;   // the rooms near, and each one's priority (1 and up)
static bool wants_room_awake(i32 r) {
    for (int k = 0; k < g_w_nr; ++k) if (g_w_rid[k] == r) return g_w_awake[k] != 0;
    const bool a = region_will_wake(r);
    if (g_w_nr < 512) { g_w_rid[g_w_nr] = r; g_w_awake[g_w_nr] = a ? 1 : 0; ++g_w_nr; }
    return a;
}
static bool wants_drawn(i32 e) {                                  // under no room that will sleep
    for (i32 r = region_of(e); r >= 0; r = region_of(g_entities.parent(r))) {
        if (!wants_room_awake(r)) return false;
        if (g_entities.parent(r) == EntityPool::ROOT) break;
    }
    return true;
}
static void wants_begin() {
    // rooms sleep only where game components tick (not while authoring in the editor: every room shows)
    g_w_regions = T_REGION >= 0 && g_comps.game_ticks() && g_comps.instance_count(u32(T_REGION)) > 0;
    g_w_nr = 0; g_w_nnear = 0;
    g_w_focus = g_w_focus_on && g_w_regions ? audio_listener_region() : -1;
    // 1. the rooms one portal from an awake room
    if (g_w_regions && T_PORTAL >= 0) {
        const u32 T = u32(T_PORTAL), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i) {
            const i32 p = g_comps.instance_entity(T, i);
            if (!g_entities.is_object(p)) continue;
            const auto* P = static_cast<const PortalState*>(g_comps.instance_state(T, i));
            if (P->enabled <= 500 || !g_entities.is_object(P->target)) continue;
            const i32 ra = region_containing(p), rb = region_containing(P->target);
            if (ra < 0 || rb < 0 || ra == rb) continue;
            const bool aa = wants_drawn(ra), ab = wants_drawn(rb);
            const i32 add = aa && !ab ? rb : (ab && !aa ? ra : -1);
            if (add < 0) continue;
            bool have = false;
            for (int k = 0; k < g_w_nnear; ++k) if (g_w_near[k] == add) { have = true; break; }
            if (!have && g_w_nnear < 256) { g_w_npr[g_w_nnear] = 1; g_w_near[g_w_nnear++] = add; }
        }
    }
    for (int k = 0; k < g_prefetch_n && g_w_nnear < 256; ++k)    // ...and the ones the game named
        if (T_REGION >= 0 && g_entities.is_object(g_prefetch_rooms[k]) && g_comps.has(u32(T_REGION), g_prefetch_rooms[k]))
            { g_w_npr[g_w_nnear] = 1 + k; g_w_near[g_w_nnear++] = g_prefetch_rooms[k]; }       // in the order it named them
}
static i32 wants_prio(i32 e) {                                    // -1: not wanted
    if (!g_entities.active_world(e)) return -1;
    if (!g_w_regions) return 0;
    if (wants_drawn(e)) {
        if (g_w_focus < 0) return 0;
        // the focus room's (or under no room: shared by all) first, the other drawn rooms after
        const i32 r = region_of(e);
        if (r < 0) return 0;
        for (i32 q = r; q >= 0; q = region_of(g_entities.parent(q))) {
            if (q == g_w_focus) return 0;
            if (g_entities.parent(q) == EntityPool::ROOT) break;
        }
        return 1;
    }
    for (i32 r = region_of(e); r >= 0; r = region_of(g_entities.parent(r))) {
        for (int k = 0; k < g_w_nnear; ++k) if (g_w_near[k] == r) return g_w_npr[k];
        if (g_entities.parent(r) == EntityPool::ROOT) break;
    }
    return -1;
}

BLISS_EXPORT int* bliss_render_material_wants() {
    // WHICH ROOMS ARE AWAKE, as the boundary will decide them (2026-11-26): before a loaded scene's
    // first tick no boundary has run and every Region still says what its file said, so asking
    // the awake flags then wanted every room. The prediction is the boundary's own rule; between
    // ticks it can lead the boundary by the fraction of a tick an occupant has been through a door.
    wants_begin();
    // the materials, deduplicated through a small open-addressing table (name -> slot)
    static i32 hkey[2048], hpos[2048];
    std::memset(hkey, 0xff, sizeof(hkey));
    u32 count = 0;
    const float* eye = game::player_eye();
    // the nearest surface of an instance: its world position, less a bounding radius (metres)
    auto near_of = [&](i32 e, float radius) -> float {
        const Transform& w = g_entities.world(e);
        const float dx = w.pos.x.to_float_presentation_only() - eye[0], dy = w.pos.y.to_float_presentation_only() - eye[1],
                    dz = w.pos.z.to_float_presentation_only() - eye[2];
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz) - radius;
        return d > 0.f ? d : 0.f;
    };
    auto put = [&](i32 name, i32 prio, float dist) {
        if (name <= 0) return;
        if (count + 1 >= g_mwant_cap) {
            const u32 cap = g_mwant_cap ? g_mwant_cap * 2 : 512;
            i32* nb = static_cast<i32*>(std::malloc(sizeof(i32) * (1 + 2 * cap)));
            float* nd = static_cast<float*>(std::malloc(sizeof(float) * cap));
            if (g_mwant) { std::memcpy(nb, g_mwant, sizeof(i32) * (1 + 2 * count)); std::free(g_mwant); }
            if (g_mdist) { std::memcpy(nd, g_mdist, sizeof(float) * count); std::free(g_mdist); }
            g_mwant = nb; g_mdist = nd; g_mwant_cap = cap;
        }
        u32 h = (u32(name) * 2654435761u) & 2047u;
        for (u32 probe = 0; probe < 2048; ++probe, h = (h + 1) & 2047u) {
            if (hkey[h] == name) {                                   // seen: keep the higher priority, the nearer use
                i32& pr = g_mwant[2 + 2 * hpos[h]];
                if (prio < pr) pr = prio;
                float& dd = g_mdist[hpos[h]];
                if (dist < dd) dd = dist;
                return;
            }
            if (hkey[h] < 0) { hkey[h] = name; hpos[h] = i32(count); break; }
        }
        g_mwant[1 + 2 * count] = name; g_mwant[2 + 2 * count] = prio; g_mdist[count] = dist;
        ++count;
    };
    {
        const u32 T = u32(T_MESH), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            const i32 pr = wants_prio(e);
            if (pr < 0) continue;
            const auto* mr = static_cast<const MeshRendererState*>(g_comps.instance_state(T, i));
            // the mesh's own sphere (centre offset folded into the radius: a bound), scaled; undescribed: 0 m
            float dist = 0.f;
            const i32 mi = mr->mesh_idx;
            if (mi >= 0 && mi < g_mesh_bounds_cap && g_mesh_bounds[mi * 4 + 3] >= 0.f) {
                const float* b = g_mesh_bounds + usize(mi) * 4;
                const float sx = float(mr->scale_x) / 1000.f, sy = float(mr->scale_y) / 1000.f, sz = float(mr->scale_z) / 1000.f;
                const float amax = std::fmax(std::fabs(sx), std::fmax(std::fabs(sy), std::fabs(sz)));
                const float sc = g_entities.world(e).scale.to_float_presentation_only() * amax;
                dist = near_of(e, (std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]) + b[3]) * sc);
            }
            put(str_named(mr->rt_material) ? mr->rt_material : mr->mesh_idx, pr, dist);
        }
    }
    if (game::TYPES.decal >= 0) {
        const u32 T = u32(game::TYPES.decal), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            const i32 pr = wants_prio(e);
            if (pr < 0) continue;
            const auto* D = static_cast<const game::DecalState*>(g_comps.instance_state(T, i));
            const float hx = float(D->size_x) / 2000.f, hy = float(D->size_y) / 2000.f, hz = float(D->size_z) / 2000.f;
            put(D->material, pr, near_of(e, std::sqrt(hx * hx + hy * hy + hz * hz) * g_entities.world(e).scale.to_float_presentation_only()));
        }
    }
    mat_prefetch_each([&](i32 n) { put(n, 0, 0.f); });          // asked for ahead (world_material_prefetch): near, now
    if (!g_mwant) { g_mwant = static_cast<i32*>(std::malloc(sizeof(i32) * 3)); g_mdist = static_cast<float*>(std::malloc(sizeof(float))); g_mwant_cap = 1; }
    g_mwant[0] = i32(count);
    return g_mwant;
}
// The last material list's nearest distances (metres), one per entry, in its order (see above).
BLISS_EXPORT float* bliss_render_material_dist() { return g_mdist; }

// ---- ROOM-BY-ROOM ASSET STREAMING: every asset the wanted rooms draw or sound (2026-11-28) ----
// docs/lighting.md ▸ Room-by-room streaming. The player shell fetches a mesh, a material (its .bmat;
// its images stream as above) or a clip only when a room that is drawn, or one portal from one,
// uses it, so a big level's boot fetches the start rooms' assets and no more. Same rooms, same
// rule as the material list. PRESENTATION ONLY: nothing the sim does waits on any of it.
//
// Out: [count, name_idx0, prio0, kind0, ...]: kind 0 a material (MeshRenderer.material, else the
// mesh's own .bmat; Decal.material), 1 a mesh (MeshRenderer.mesh), 2 an audio clip
// (AudioSource.clip); prio 0 drawn, 1 one portal away. Rooms further off are not listed.
static i32* g_awant = nullptr;
static float* g_adist = nullptr;   // per entry: a mesh's nearest use in its own units (distance / scale); 0 for the rest
static u32 g_awant_cap = 0;
BLISS_EXPORT int* bliss_render_asset_wants() {
    // a loaded scene's poses before its first tick (as boot_wants); after it the sim keeps them
    if (g_engine.current_tick() == 0) wants_compose();
    wants_begin();
    static i32 hkey[8192], hpos[8192];                           // (name, kind) -> slot
    std::memset(hkey, 0xff, sizeof(hkey));
    u32 count = 0;
    const float* eye = game::player_eye();
    auto put = [&](i32 name, i32 prio, i32 kind, float dist = 0.f) {
        if (name <= 0) return;
        const i32 key = name * 4 + kind;
        u32 h = (u32(key) * 2654435761u) & 8191u;
        u32 probe = 0;
        for (; probe < 8192; ++probe, h = (h + 1) & 8191u) {
            if (hkey[h] == key) {
                i32& pr = g_awant[2 + 3 * hpos[h]];
                if (prio < pr) pr = prio;
                if (dist < g_adist[hpos[h]]) g_adist[hpos[h]] = dist;
                return;
            }
            if (hkey[h] < 0) break;
        }
        if (count + 1 >= g_awant_cap) {
            const u32 cap = g_awant_cap ? g_awant_cap * 2 : 1024;
            i32* nb = static_cast<i32*>(std::malloc(sizeof(i32) * (1 + 3 * cap)));
            float* nd = static_cast<float*>(std::malloc(sizeof(float) * cap));
            if (g_awant) { std::memcpy(nb, g_awant, sizeof(i32) * (1 + 3 * count)); std::free(g_awant); }
            if (g_adist) { std::memcpy(nd, g_adist, sizeof(float) * count); std::free(g_adist); }
            g_awant = nb; g_adist = nd; g_awant_cap = cap;
        }
        if (probe < 8192) { hkey[h] = key; hpos[h] = i32(count); }   // a full table only loses dedup
        g_awant[1 + 3 * count] = name; g_awant[2 + 3 * count] = prio; g_awant[3 + 3 * count] = kind; g_adist[count] = dist;
        ++count;
    };
    {
        const u32 T = u32(T_MESH), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            const i32 pr = wants_prio(e);
            if (pr < 0) continue;
            const auto* mr = static_cast<const MeshRendererState*>(g_comps.instance_state(T, i));
            // how far, in the mesh's own units: the page divides by its radius (the index's), so the nearest in radii,
            // the biggest on screen, is fetched first (2026-12-18)
            const Transform& w = g_entities.world(e);
            const float dx = w.pos.x.to_float_presentation_only() - eye[0], dy = w.pos.y.to_float_presentation_only() - eye[1],
                        dz = w.pos.z.to_float_presentation_only() - eye[2];
            const float sx = float(mr->scale_x) / 1000.f, sy = float(mr->scale_y) / 1000.f, sz = float(mr->scale_z) / 1000.f;
            const float sc = w.scale.to_float_presentation_only() * std::fmax(std::fabs(sx), std::fmax(std::fabs(sy), std::fabs(sz)));
            put(mr->mesh_idx, pr, 1, std::sqrt(dx * dx + dy * dy + dz * dz) / (sc > 1e-3f ? sc : 1e-3f));
            put(str_named(mr->rt_material) ? mr->rt_material : mr->mesh_idx, pr, 0);
        }
    }
    if (game::TYPES.decal >= 0) {
        const u32 T = u32(game::TYPES.decal), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            const i32 pr = wants_prio(e);
            if (pr < 0) continue;
            put(static_cast<const game::DecalState*>(g_comps.instance_state(T, i))->material, pr, 0);
        }
    }
    if (T_AUDIO >= 0) {
        const u32 T = u32(T_AUDIO), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            const i32 pr = wants_prio(e);
            if (pr < 0) continue;
            const auto* as = static_cast<const AudioSourceState*>(g_comps.instance_state(T, i));
            if (audio_dormant(e) && !(as->playing > 500)) continue;     // dormant: not fetched, not kept warm
            put(as->clip_idx, pr, 2);
        }
    }
    mat_prefetch_each([&](i32 n) { put(n, 0, 0); });            // asked for ahead (world_material_prefetch): its .bmat
    if (!g_awant) { g_awant = static_cast<i32*>(std::malloc(sizeof(i32) * 4)); g_adist = static_cast<float*>(std::malloc(sizeof(float))); g_awant_cap = 1; }
    g_awant[0] = i32(count);
    return g_awant;
}
// The last asset list's distances, one per entry, in its order (see above): a mesh's nearest use in its own units.
BLISS_EXPORT float* bliss_render_asset_dist() { return g_adist; }
// One object: 0 drawn, 1 one portal away, -1 neither (the audio shell's clip prewarm asks this).
BLISS_EXPORT int bliss_render_region_wanted(int e) {
    if (!g_entities.is_object(e)) return -1;
    if (g_engine.current_tick() == 0) wants_compose();
    wants_begin();
    return wants_prio(e);
}

// ---- FOR TOOLS: which room each asset is used in, and which rooms touch (2026-11-28) ---------
// tools/export_static.js packs a bundle room by room, nearest the start first, so a host's Range
// reads fetch one room's files together. Out:
//   bliss_render_asset_regions(): [count, name_idx, kind, room, ...]: every MeshRenderer's mesh and
//     material, Decal material and AudioSource clip (kinds as above), with the outermost Region
//     it is under (-1: none), active or not (a room's hidden props are still its own);
//   bliss_render_region_links(): [count, room_a, room_b, ...]: the Region pairs an enabled Portal
//     joins; bliss_render_region_will_wake(r): the boundary's prediction for one room (1/0).
static i32* g_arooms = nullptr;
static u32 g_arooms_cap = 0;
static i32 outer_room(i32 e) {
    i32 out = -1;
    for (i32 r = region_of(e); r >= 0; r = region_of(g_entities.parent(r))) {
        out = r;
        if (g_entities.parent(r) == EntityPool::ROOT) break;
    }
    return out;
}
BLISS_EXPORT int* bliss_render_asset_regions() {
    wants_compose();
    u32 count = 0;
    auto put = [&](i32 name, i32 kind, i32 room) {
        if (name <= 0) return;
        if (count + 1 >= g_arooms_cap) {
            const u32 cap = g_arooms_cap ? g_arooms_cap * 2 : 1024;
            i32* nb = static_cast<i32*>(std::malloc(sizeof(i32) * (1 + 3 * cap)));
            if (g_arooms) { std::memcpy(nb, g_arooms, sizeof(i32) * (1 + 3 * count)); std::free(g_arooms); }
            g_arooms = nb; g_arooms_cap = cap;
        }
        g_arooms[1 + 3 * count] = name; g_arooms[2 + 3 * count] = kind; g_arooms[3 + 3 * count] = room;
        ++count;
    };
    {
        const u32 T = u32(T_MESH), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            const auto* mr = static_cast<const MeshRendererState*>(g_comps.instance_state(T, i));
            const i32 room = outer_room(e);
            put(mr->mesh_idx, 1, room);
            put(str_named(mr->material) ? mr->material : mr->mesh_idx, 0, room);
        }
    }
    if (game::TYPES.decal >= 0) {
        const u32 T = u32(game::TYPES.decal), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i)
            put(static_cast<const game::DecalState*>(g_comps.instance_state(T, i))->material, 0,
                outer_room(g_comps.instance_entity(T, i)));
    }
    if (T_AUDIO >= 0) {
        const u32 T = u32(T_AUDIO), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i)
            put(static_cast<const AudioSourceState*>(g_comps.instance_state(T, i))->clip_idx, 2,
                outer_room(g_comps.instance_entity(T, i)));
    }
    if (!g_arooms) { g_arooms = static_cast<i32*>(std::malloc(sizeof(i32) * 4)); g_arooms_cap = 1; }
    g_arooms[0] = i32(count);
    return g_arooms;
}
static i32 g_rlinks[1 + 2 * 1024];
BLISS_EXPORT int* bliss_render_region_links() {
    wants_compose();
    u32 count = 0;
    if (T_PORTAL >= 0) {
        const u32 T = u32(T_PORTAL), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n && count < 1024; ++i) {
            const i32 p = g_comps.instance_entity(T, i);
            const auto* P = static_cast<const PortalState*>(g_comps.instance_state(T, i));
            if (!g_entities.is_object(p) || P->enabled <= 500 || !g_entities.is_object(P->target)) continue;
            const i32 oa = outer_room(p), ob = outer_room(P->target);
            const i32 ra = oa >= 0 ? oa : region_containing(p), rb = ob >= 0 ? ob : region_containing(P->target);
            if (ra < 0 || rb < 0 || ra == rb) continue;
            g_rlinks[1 + 2 * count] = ra; g_rlinks[2 + 2 * count] = rb; ++count;
        }
    }
    g_rlinks[0] = i32(count);
    return g_rlinks;
}
BLISS_EXPORT int bliss_render_region_will_wake(int r) {
    if (T_REGION < 0 || !g_entities.is_object(r) || !g_comps.has(u32(T_REGION), r)) return 0;
    wants_compose();
    return region_will_wake(r) ? 1 : 0;
}

// ---- BOOT ORDER: what the start scene's awake rooms draw (2026-11-26) --------------------------
// The player shell loads the start scene, then fetches the project's .bmesh and .bmat files
// through a bounded queue — these first. Called BEFORE the first tick, when no region boundary
// has run, so which rooms WILL wake is predicted here by the boundary's own rule (held awake /
// held dormant / auto: an enabled, active RegionOccupant inside the box or under the Region),
// without writing anything. Presentation only.
//
// Out: [count, name_idx0, prio0, kind0, …]: kind 0 a material (MeshRenderer.material, else the
// mesh's own .bmat; Decal.material), kind 1 a mesh; prio 0 = in a room that will be awake or under
// no Region, 2 = anywhere else.
static i32* g_bwant = nullptr;
static u32 g_bwant_cap = 0;
static bool region_will_wake(i32 re) {
    const auto* R = static_cast<const RegionState*>(g_comps.state(u32(T_REGION), re));
    if (!R) return true;
    if (R->control > 1500) return false;
    if (R->control > 500) return true;
    if (T_OCCUPANT < 0) return false;
    const u32 TO = u32(T_OCCUPANT), no = g_comps.instance_count(TO);
    const Transform& rw = g_entities.world(re);
    const Vec3fp c = { fp::from_ratio(R->cx, 1000), fp::from_ratio(R->cy, 1000), fp::from_ratio(R->cz, 1000) };
    const Vec3fp h = { fp::from_ratio(R->hx, 1000), fp::from_ratio(R->hy, 1000), fp::from_ratio(R->hz, 1000) };
    for (u32 k = 0; k < no; ++k) {
        const i32 oe = g_comps.instance_entity(TO, k);
        if (static_cast<const RegionOccupantState*>(g_comps.instance_state(TO, k))->enabled <= 500 ||
            !g_entities.active_world(oe)) continue;
        if (entity_under(oe, re) || region_box_contains(rw, c, h, g_entities.world(oe).pos)) return true;
    }
    return false;
}
BLISS_EXPORT int* bliss_render_boot_wants() {
    wants_compose();                                             // the loaded scene's world poses
    static i32 rid[512]; static u8 rawake[512]; int nr = 0;      // predicted per Region, cached
    auto awake_room = [&](i32 r) -> bool {
        for (int k = 0; k < nr; ++k) if (rid[k] == r) return rawake[k] != 0;
        const bool a = region_will_wake(r);
        if (nr < 512) { rid[nr] = r; rawake[nr] = a ? 1 : 0; ++nr; }
        return a;
    };
    auto prio_of = [&](i32 e) -> i32 {
        if (T_REGION >= 0 && g_comps.game_ticks())
            for (i32 r = region_of(e); r >= 0; r = region_of(g_entities.parent(r))) {
                if (!awake_room(r)) return 2;
                if (g_entities.parent(r) == EntityPool::ROOT) break;
            }
        return 0;
    };
    u32 count = 0;
    auto put = [&](i32 name, i32 prio, i32 kind) {
        if (name <= 0) return;
        for (u32 k = 0; k < count; ++k)                           // a few hundred names: a scan is fine
            if (g_bwant[1 + 3 * k] == name && g_bwant[3 + 3 * k] == kind) {
                if (prio < g_bwant[2 + 3 * k]) g_bwant[2 + 3 * k] = prio;
                return;
            }
        if (count + 1 >= g_bwant_cap) {
            const u32 cap = g_bwant_cap ? g_bwant_cap * 2 : 512;
            i32* nb = static_cast<i32*>(std::malloc(sizeof(i32) * (1 + 3 * cap)));
            if (g_bwant) { std::memcpy(nb, g_bwant, sizeof(i32) * (1 + 3 * count)); std::free(g_bwant); }
            g_bwant = nb; g_bwant_cap = cap;
        }
        g_bwant[1 + 3 * count] = name; g_bwant[2 + 3 * count] = prio; g_bwant[3 + 3 * count] = kind;
        ++count;
    };
    {
        const u32 T = u32(T_MESH), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            if (!g_entities.active_world(e)) continue;
            const i32 pr = prio_of(e);
            const auto* mr = static_cast<const MeshRendererState*>(g_comps.instance_state(T, i));
            put(mr->mesh_idx, pr, 1);
            put(str_named(mr->rt_material) ? mr->rt_material : mr->mesh_idx, pr, 0);
        }
    }
    if (game::TYPES.decal >= 0) {
        const u32 T = u32(game::TYPES.decal), n = g_comps.instance_count(T);
        for (u32 i = 0; i < n; ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            if (!g_entities.active_world(e)) continue;
            put(static_cast<const game::DecalState*>(g_comps.instance_state(T, i))->material, prio_of(e), 0);
        }
    }
    if (!g_bwant) { g_bwant = static_cast<i32*>(std::malloc(sizeof(i32) * 4)); g_bwant_cap = 1; }
    g_bwant[0] = i32(count);
    return g_bwant;
}

// Would an object be drawn once the loaded scene's first boundary runs: under no Region that
// will sleep (the boundary's rule, predicted; always 1 while authoring). The audio shell orders
// its clip fetches by it (bliss_audio.js), before the first tick has decided anything.
BLISS_EXPORT int bliss_render_predicted_drawn(int e) {
    if (T_REGION < 0 || !g_comps.game_ticks() || !g_entities.is_object(e)) return 1;
    wants_compose();
    for (i32 r = region_of(e); r >= 0; r = region_of(g_entities.parent(r))) {
        if (!region_will_wake(r)) return 0;
        if (g_entities.parent(r) == EntityPool::ROOT) break;
    }
    return 1;
}
