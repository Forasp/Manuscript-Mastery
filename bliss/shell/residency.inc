// ---- PHYSICS RESIDENCY (design ruling, 2026-11-30; docs/residency.md) ---------------------------------------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp in BOTH builds, after the region boundary. Only rooms with a player in
// them keep their physics: when the LAST player leaves a room it goes dormant (region_boundary, as
// always), and after `grace` ticks outside the occupied set its physics is STORED — every Collider,
// ColliderOffset, ConvexHull, RigidBody and Joint in the room's subtree taken out of its pool into one
// canonical record, the objects themselves left alive and PARKED (physics 0083b10: a parked id reads
// frozen in every contact, touch and joint). When a player enters a stored room its physics is LOADED
// on the tick it wakes, at the boundary, before physics runs: every instance put back with the bytes,
// lifecycle memos and baseline it left with. A player who steps back inside the grace costs nothing.
//
// DECIDED FROM SIM STATE ONLY, at one point in the tick (after region_boundary, before physics), in
// the Regions' attach order: every peer stores and loads the same rooms on the same tick. OFF by
// default (world_residency_set): a project that does not ask for it runs exactly as before.
//
// THE RECORD: "BRS1", version, count, then per entry (sorted by entity, then type): entity i32, type
// u16, started u8, was_active u8, baseline u64, size u32, the state's bytes. Its digest: FNV-1a over
// those bytes. Natively the bytes stay in the process (off the sim heap). ON THE WEB they leave the
// wasm heap: a stored record is packed (zero runs) and handed to the page (a Map of ArrayBuffers),
// and comes back only while something needs its bytes — the room's load, a snapshot or a save
// writing it, a save being laid over it — one room at a time. What stays in wasm per stored room is
// its digest and its (entity, type) keys, which is all the hash, the region gate and the serializer's
// "is this instance stored?" ever ask.

struct ResidencyRegion {
    i32 region = -1;
    bool stored = false;
    u32 outside = 0;                    // ticks dormant and not stored (the grace's count)
    std::vector<u8> rec;                // the record while stored
    u64 digest = 0;
    u32 entries = 0, objects = 0;
    u32 store_count = 0;                // how many times this room was stored
    std::vector<u64> keys;              // (entity << 16 | type) of its entries, sorted: kept in wasm
    std::vector<u32> at;                // ...and each one's offset in the bytes they were keyed from (keys' order)
    bool off = false;                   // its bytes are out of the wasm heap (the page holds them)
    u32 off_raw = 0, off_packed = 0;    // their sizes then
    u64 off_seq = 0;                    // which send-out its bytes out are (a peek cache's key: new on every send)
};
static bool g_res_on = false;
static u32 g_res_grace = 90;
static std::vector<ResidencyRegion> g_res_regions;      // one per Region, found by its entity
static bool g_res_verify = false;                   // a test's check: every load re-recorded and compared
struct ResidencyStats { u64 stores = 0, loads = 0, bytes = 0, verify_fail = 0, refused = 0, transfers = 0, takes = 0; double last_load_ms = 0, last_store_ms = 0; };
static ResidencyStats g_res_stat;
// STORED-RECORD UNPACKS (2026-12-07, the lead after round 41's tick growth: a world_rb_* look at a stored room's
// body unpacked the whole room, every call). Counted by what asked: the world_rb_* look, or a save/snapshot
// ("other"). `now` counts since the physics pass began this tick; the pass moves it to `last`.
// BLISS_TRACE_UNPACK=1: every unpack on stderr, its tick, entity, room and caller.
enum { RES_WHY_VELOCITY, RES_WHY_ANGULAR, RES_WHY_KINEMATIC, RES_WHY_FROZEN, RES_WHY_ASLEEP, RES_WHY_OTHER, RES_WHY_N };
static const char* const g_res_why_name[RES_WHY_N] = { "world_rb_velocity", "world_rb_angular_velocity", "world_rb_kinematic",
                                                       "world_rb_frozen", "world_rb_asleep", "other" };
struct ResPeekStats { u64 now[RES_WHY_N] = {}, last[RES_WHY_N] = {}, total[RES_WHY_N] = {}; u64 reads = 0, cached = 0; };
static ResPeekStats g_res_peek;
static void residency_peek_tick() {
    for (int i = 0; i < RES_WHY_N; ++i) { g_res_peek.last[i] = g_res_peek.now[i]; g_res_peek.now[i] = 0; }
}
static void residency_peek_count(int why, i32 e, i32 region) {
    ++g_res_peek.now[why]; ++g_res_peek.total[why];
#ifdef __EMSCRIPTEN__
    static const bool trace = false;   // never getenv on the web: emscripten's global `var ENV` breaks game.html's `const ENV`
#else
    static const bool trace = std::getenv("BLISS_TRACE_UNPACK") != nullptr;
#endif
    if (trace) std::fprintf(stderr, "[bliss] unpack: tick %llu, entity %d, region %d, by %s\n", (unsigned long long)g_engine.current_tick(), e, region, g_res_why_name[why]);
}

static ResidencyRegion* residency_region(i32 region, bool make) {
    for (ResidencyRegion& r : g_res_regions) if (r.region == region) return &r;
    if (!make) return nullptr;
    g_res_regions.push_back(ResidencyRegion{});
    g_res_regions.back().region = region;
    return &g_res_regions.back();
}
static void residency_index_dirty();
// ---- OUT OF THE WASM HEAP (the web), or a stand-in for it (a native test: bliss_residency_offload_test) ----
#ifdef __EMSCRIPTEN__
EM_JS(void, res_js_put, (int key, const u8* p, int n), { (Module.__res || (Module.__res = new Map())).set(key, HEAPU8.slice(p, p + n)); });
EM_JS(int, res_js_len, (int key), { const b = Module.__res && Module.__res.get(key); return b ? b.length : 0; });
EM_JS(void, res_js_take, (int key, u8* p), { const b = Module.__res.get(key); HEAPU8.set(b, p); Module.__res.delete(key); });
EM_JS(void, res_js_clear, (), { if (Module.__res) Module.__res.clear(); });
EM_JS(void, res_js_peek, (int key, u8* p), { const b = Module.__res.get(key); HEAPU8.set(b, p); });
static bool residency_offloads() { return true; }
#else
static bool g_res_offload_test = false;
static std::unordered_map<i32, std::vector<u8>> g_res_sim_store;
static bool residency_offloads() { return g_res_offload_test; }
#endif
// zero runs packed: a 0 byte is followed by how many zeros (1..255) it stands for
static void res_pack(const std::vector<u8>& in, std::vector<u8>& out) {
    out.clear(); out.reserve(in.size() / 3 + 16);
    for (usize i = 0; i < in.size();) {
        if (in[i]) { out.push_back(in[i++]); continue; }
        usize n = 0;
        while (i < in.size() && !in[i] && n < 255) { ++i; ++n; }
        out.push_back(0); out.push_back(u8(n));
    }
}
static bool res_unpack(const u8* p, usize n, std::vector<u8>& out, usize raw) {
    out.clear(); out.reserve(raw);
    for (usize i = 0; i < n;) {
        if (p[i]) { out.push_back(p[i++]); continue; }
        if (i + 1 >= n) return false;
        out.insert(out.end(), p[i + 1], 0);
        i += 2;
    }
    return out.size() == raw;
}
// bytes out of wasm (a stored room's: after a store, a boot staging, a snapshot restore, a save)
static void residency_off(ResidencyRegion& R) {
    if (!residency_offloads() || !R.stored || R.off || R.rec.empty()) return;
    std::vector<u8> packed;
    res_pack(R.rec, packed);
#ifdef __EMSCRIPTEN__
    res_js_put(R.region, packed.data(), int(packed.size()));
#else
    g_res_sim_store[R.region] = packed;
#endif
    R.off_raw = u32(R.rec.size()); R.off_packed = u32(packed.size());
    R.rec.clear(); R.rec.shrink_to_fit();
    R.off = true;
    static u64 seq = 0;                 // process-wide, never reset: a cache keyed by it can not be fooled
    R.off_seq = ++seq;
}
// ...and back into wasm while something needs them
static void residency_mat(ResidencyRegion& R) {
    if (!R.off) return;
    ++g_res_stat.takes;
    std::vector<u8> packed;
#ifdef __EMSCRIPTEN__
    packed.resize(usize(res_js_len(R.region)));
    res_js_take(R.region, packed.data());
#else
    packed = std::move(g_res_sim_store[R.region]);
    g_res_sim_store.erase(R.region);
#endif
    if (!res_unpack(packed.data(), packed.size(), R.rec, R.off_raw))
        std::printf("[bliss] residency: a stored region's record came back damaged (%u bytes, %u packed)\n", R.off_raw, R.off_packed);
    R.off = false;
}
// A READ-ONLY LOOK at a stored room's bytes (a save or a snapshot writing them): the record as it is in
// wasm, or a copy unpacked into `tmp` — the page keeps its packed bytes, nothing is packed again
// (2026-12-03: a save took every stored room back and re-packed it once per component type: 3 s solo,
// 19.5 s 15 minutes into a 4-peer session)
static const std::vector<u8>& residency_peek(const ResidencyRegion& R, std::vector<u8>& tmp, int why = RES_WHY_OTHER, i32 e = -1) {
    if (!R.off) return R.rec;
    residency_peek_count(why, e, R.region);
    std::vector<u8> packed(R.off_packed);
#ifdef __EMSCRIPTEN__
    res_js_peek(R.region, packed.data());
#else
    packed = g_res_sim_store[R.region];
#endif
    res_unpack(packed.data(), packed.size(), tmp, R.off_raw);
    return tmp;
}
// a stored room's (entity, type) keys, from its bytes (which must be in wasm)
// (2026-12-07: with each entry's offset, so one entry is found by a binary search, not a walk of the room)
static void residency_rekey(ResidencyRegion& R) {
    R.keys.clear(); R.at.clear();
    if (R.rec.size() < 12) return;
    u32 count; std::memcpy(&count, R.rec.data() + 8, 4);
    usize q = 12;
    std::vector<std::pair<u64, u32>> ka;
    ka.reserve(count);
    for (u32 k = 0; k < count && q + 20 <= R.rec.size(); ++k) {
        i32 e; u16 t16; u32 size;
        std::memcpy(&e, R.rec.data() + q, 4); std::memcpy(&t16, R.rec.data() + q + 4, 2); std::memcpy(&size, R.rec.data() + q + 16, 4);
        ka.push_back({ (u64(u32(e)) << 16) | t16, u32(q) });
        q += 20 + size;
    }
    std::sort(ka.begin(), ka.end());
    R.keys.reserve(ka.size()); R.at.reserve(ka.size());
    for (const auto& [k, a] : ka) { R.keys.push_back(k); R.at.push_back(a); }
}
static u64 g_res_struct_seen = ~0ull;   // (residency_transfers: the tree's structure last checked)
static void residency_clear() {
    g_res_regions.clear();
    g_res_struct_seen = ~0ull;
#ifdef __EMSCRIPTEN__
    res_js_clear();
#else
    g_res_sim_store.clear();
#endif
    residency_index_dirty();
}
// the types residency stores, in type-id order
static int residency_types(u32 out[8]) {
    int n = 0;
    const int ts[5] = { T_COLLIDER, T_RIGIDBODY, T_JOINT, T_CONVEXHULL, T_COLLIDEROFFSET };
    for (int t : ts) if (t >= 0) out[n++] = u32(t);
    std::sort(out, out + n);
    return n;
}
static u64 fnv_bytes(const u8* p, usize n) {
    u64 h = HASH_SEED;
    for (usize i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ULL;
    return h;
}
// THE ROOM'S ENTRIES, live: (entity, type) of every stored-type instance under the region, sorted
static void residency_entries(i32 region, std::vector<std::pair<i32, u32>>& out) {
    out.clear();
    u32 ts[8];
    const int nt = residency_types(ts);
    std::vector<i32> stack{ region };
    while (!stack.empty()) {
        const i32 e = stack.back(); stack.pop_back();
        for (int k = 0; k < nt; ++k) if (g_comps.has(ts[k], e)) out.push_back({ e, ts[k] });
        for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c)) stack.push_back(c);
    }
    std::sort(out.begin(), out.end());
}
// write the live entries' record (the same writer for a store and for a verify)
static void residency_write(const std::vector<std::pair<i32, u32>>& ent, std::vector<u8>& rec) {
    rec.clear();
    auto put = [&rec](const void* p, usize n) { const u8* b = static_cast<const u8*>(p); rec.insert(rec.end(), b, b + n); };
    const u32 magic = 0x31535242u /* "BRS1" */, version = 1, count = u32(ent.size());
    put(&magic, 4); put(&version, 4); put(&count, 4);
    for (const auto& [e, t] : ent) {
        const i32 i = g_comps.instance_index(t, e);
        const ComponentTypeDef& d = g_comps.type(t);
        const u16 t16 = u16(t);
        const u8 st = g_comps.instance_started(t, u32(i)), wa = g_comps.instance_was_active(t, u32(i));
        const u64 base = g_comps.instance_base(t, u32(i));
        const u32 size = d.state_size;
        put(&e, 4); put(&t16, 2); put(&st, 1); put(&wa, 1); put(&base, 8); put(&size, 4);
        put(g_comps.state_c(t, e), size);
    }
}

// STORE: the room's physics out of the pools, its objects parked
static bool residency_store(ResidencyRegion& R) {
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<std::pair<i32, u32>> ent;
    residency_entries(R.region, ent);
    residency_write(ent, R.rec);
    R.digest = fnv_bytes(R.rec.data(), R.rec.size());
    R.entries = u32(ent.size());
    i32 last = -1;
    R.objects = 0;
    for (const auto& [e, t] : ent) {
        g_comps.detach_stored(t, e);
        if (e != last) { entity_park(e, true); ++R.objects; last = e; }
    }
    R.stored = true;
    ++R.store_count;
    residency_rekey(R);
    ++g_res_stat.stores;
    g_res_stat.bytes += R.rec.size();
    residency_off(R);
    residency_index_dirty();
    region_gate_dirty();
    g_res_stat.last_store_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return true;
}

// LOAD: every instance back as it left, its objects unparked. A load that does not fit (a pool full:
// more rooms occupied than the caps were sized for) is refused whole, on every peer alike: the room
// stays stored and dormant this tick, and the console says which pool.
static bool residency_store(ResidencyRegion& R);
// would this room's entries fit the pools now? (its bytes in wasm)
static bool residency_fits(const ResidencyRegion& R, u32* bad_type = nullptr, u32* bad_need = nullptr) {
    const u8* p = R.rec.data();
    const usize n = R.rec.size();
    if (n < 12) return true;
    u32 count; std::memcpy(&count, p + 8, 4);
    u32 need[64] = {};
    usize q = 12;
    for (u32 k = 0; k < count && q + 20 <= n; ++k) {
        u16 t16; u32 size;
        std::memcpy(&t16, p + q + 4, 2); std::memcpy(&size, p + q + 16, 4);
        if (t16 < 64) ++need[t16];
        q += 20 + size;
    }
    for (u32 t = 0; t < 64 && t < g_comps.type_count(); ++t)
        if (need[t] && g_comps.instance_count(t) + need[t] > g_comps.type(t).capacity) {
            if (bad_type) *bad_type = t;
            if (bad_need) *bad_need = need[t];
            return false;
        }
    return true;
}
static bool residency_load(ResidencyRegion& R) {
    const auto t0 = std::chrono::steady_clock::now();
    residency_mat(R);
    // A LOAD THAT DOES NOT FIT first stores the rooms still in their grace (dormant, nobody in them), in
    // the Regions' attach order, until it fits: a room someone is in outranks one somebody just left.
    if (!residency_fits(R)) {
        for (ResidencyRegion& G : g_res_regions) {
            if (&G == &R || G.stored) continue;
            const auto* RS = static_cast<const RegionState*>(g_comps.state_c(u32(T_REGION), G.region));
            if (!RS || RS->awake) continue;
            residency_store(G);
            if (residency_fits(R)) break;
        }
    }
    const u8* p = R.rec.data();
    const usize n = R.rec.size();
    if (n < 12) return false;
    u32 magic, version, count;
    std::memcpy(&magic, p, 4); std::memcpy(&version, p + 4, 4); std::memcpy(&count, p + 8, 4);
    if (magic != 0x31535242u || version != 1) return false;
    // STILL NOT? refused whole, on every peer alike: the room stays stored and dormant this tick (the
    // game reads world_region_resident false, and holds a body that arrived there: game-core's transit
    // hold), the console says which pool; it is tried again every tick it is awake
    {
        u32 bt = 0, bn = 0;
        if (!residency_fits(R, &bt, &bn)) {
            static bool said = false;
            if (!said) {
                said = true;
                std::printf("[bliss] residency: a region's %s (%u) does not fit its pool (%u of %u used) with every region in "
                            "its grace stored - it stays stored; raise project.json \"caps\" for the regions occupied at once\n",
                            g_comps.type(bt).name, bn, g_comps.instance_count(bt), g_comps.type(bt).capacity);
            }
            ++g_res_stat.refused;
            residency_off(R);
            return false;
        }
    }
    usize q = 12;
    i32 last = -1;
    for (u32 k = 0; k < count && q + 20 <= n; ++k) {
        i32 e; u16 t16; u8 st, wa; u64 base; u32 size;
        std::memcpy(&e, p + q, 4); std::memcpy(&t16, p + q + 4, 2); st = p[q + 6]; wa = p[q + 7];
        std::memcpy(&base, p + q + 8, 8); std::memcpy(&size, p + q + 16, 4);
        q += 20;
        if (e != last) { entity_park(e, false); last = e; }
        if (size == g_comps.type(t16).state_size) g_comps.attach_restored(t16, e, p + q, st, wa, base);
        q += size;
    }
    if (g_res_verify) {
        std::vector<std::pair<i32, u32>> ent;
        residency_entries(R.region, ent);
        std::vector<u8> again;
        residency_write(ent, again);
        if (again != R.rec) ++g_res_stat.verify_fail;
    }
    R.stored = false;
    R.rec.clear(); R.rec.shrink_to_fit();
    R.keys.clear(); R.keys.shrink_to_fit();
    R.at.clear(); R.at.shrink_to_fit();
    R.outside = 0;
    residency_index_dirty();
    region_gate_dirty();
    ++g_res_stat.loads;
    g_res_stat.last_load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return true;
}

// A STORED ROOM'S RECORD CHANGED (an object came in or went out through a portal): its keys, its digest,
// the Region's digest (sim state, hashed every tick in the room's place) and its bytes out again
static void residency_rewrote(ResidencyRegion& R) {
    R.digest = fnv_bytes(R.rec.data(), R.rec.size());
    residency_rekey(R);
    if (T_REGION >= 0)
        if (auto* RS = static_cast<RegionState*>(g_comps.state(u32(T_REGION), R.region))) RS->digest = i64(region_digest(R.region));
    residency_off(R);
    residency_index_dirty();
}
// a record's entries as (entity, type, the entry's bytes)
struct ResEntry { i32 e; u32 t; std::vector<u8> bytes; };
static void residency_parse(const ResidencyRegion& R, std::vector<ResEntry>& out) {
    out.clear();
    if (R.rec.size() < 12) return;
    u32 count; std::memcpy(&count, R.rec.data() + 8, 4);
    usize q = 12;
    for (u32 k = 0; k < count && q + 20 <= R.rec.size(); ++k) {
        i32 e; u16 t16; u32 size;
        std::memcpy(&e, R.rec.data() + q, 4); std::memcpy(&t16, R.rec.data() + q + 4, 2); std::memcpy(&size, R.rec.data() + q + 16, 4);
        out.push_back({ e, t16, std::vector<u8>(R.rec.data() + q, R.rec.data() + q + 20 + size) });
        q += 20 + size;
    }
}
static void residency_unparse(ResidencyRegion& R, std::vector<ResEntry>& ent) {
    std::stable_sort(ent.begin(), ent.end(), [](const ResEntry& a, const ResEntry& b) { return a.e != b.e ? a.e < b.e : a.t < b.t; });
    R.rec.clear();
    const u32 magic = 0x31535242u, version = 1, count = u32(ent.size());
    auto put = [&R](const void* p, usize n) { const u8* b = static_cast<const u8*>(p); R.rec.insert(R.rec.end(), b, b + n); };
    put(&magic, 4); put(&version, 4); put(&count, 4);
    for (const ResEntry& x : ent) put(x.bytes.data(), x.bytes.size());
    R.entries = count;
    R.objects = 0;
    i32 last = -1;
    for (const ResEntry& x : ent) if (x.e != last) { ++R.objects; last = x.e; }
}
// PORTAL TRANSFERS (design ruling: rooms never touch; things change rooms only through a portal — a carried,
// bagged or thrown book, Novel, a player mid-portal). Checked once a tick at the boundary, only when the
// tree's structure changed since the last check, from sim state alone, so every peer moves the same
// entries on the same tick:
//   IN: a live physics instance now under a STORED room joins that room's record (detached, parked);
//   OUT: a stored entry whose object is no longer under its room leaves the record: into its new room's
//        record if that one is stored, else back into the pools (unparked), as a load would put it.
static void residency_transfers() {
    const u64 sv = g_entities.structure_version();
    if (sv == g_res_struct_seen) return;
    g_res_struct_seen = sv;
    bool any_stored = false;
    for (const ResidencyRegion& R : g_res_regions) any_stored = any_stored || R.stored;
    if (!any_stored) return;
    auto stored_region = [](i32 region) -> ResidencyRegion* {
        if (region < 0) return nullptr;
        ResidencyRegion* X = residency_region(region, false);
        return X && X->stored ? X : nullptr;
    };
    std::vector<std::pair<ResidencyRegion*, std::vector<ResEntry>>> touched;
    auto entries_of = [&](ResidencyRegion* X) -> std::vector<ResEntry>& {
        for (auto& tr : touched) if (tr.first == X) return tr.second;
        residency_mat(*X);
        touched.push_back({ X, {} });
        residency_parse(*X, touched.back().second);
        return touched.back().second;
    };
    // OUT first (an object can only be in one place): every stored entry whose object left its room
    for (ResidencyRegion& R : g_res_regions) {
        if (!R.stored) continue;
        bool moved = false;
        for (u64 k : R.keys) { const i32 e = i32(k >> 16); if (region_of(e) != R.region) { moved = true; break; } }
        if (!moved) continue;
        std::vector<ResEntry>& mine = entries_of(&R);
        std::vector<ResEntry> keep, leave;
        for (ResEntry& x : mine) (region_of(x.e) == R.region ? keep : leave).push_back(std::move(x));
        mine = std::move(keep);
        for (ResEntry& x : leave) {
            if (ResidencyRegion* to = stored_region(region_of(x.e))) { entries_of(to).push_back(std::move(x)); continue; }
            u8 st = x.bytes[6], wa = x.bytes[7]; u64 base; u32 size;
            std::memcpy(&base, x.bytes.data() + 8, 8); std::memcpy(&size, x.bytes.data() + 16, 4);
            entity_park(x.e, false);
            if (g_comps.attach_restored(x.t, x.e, x.bytes.data() + 20, st, wa, base) < 0)
                std::printf("[bliss] residency: an object left a stored region and its %s did not fit its pool\n", g_comps.type(x.t).name);
        }
    }
    // IN: every live instance of a stored type now under a stored room
    u32 ts[8];
    const int nt = residency_types(ts);
    for (int k = 0; k < nt; ++k) {
        const u32 t = ts[k];
        std::vector<i32> in;
        for (u32 i = 0, n = g_comps.instance_count(t); i < n; ++i) {
            const i32 e = g_comps.instance_entity(t, i);
            if (stored_region(region_of(e))) in.push_back(e);
        }
        std::sort(in.begin(), in.end());
        for (i32 e : in) {
            ResidencyRegion* to = stored_region(region_of(e));
            const i32 i = g_comps.instance_index(t, e);
            const ComponentTypeDef& d = g_comps.type(t);
            std::vector<u8> b(20 + d.state_size);
            const u16 t16 = u16(t);
            const u8 st = g_comps.instance_started(t, u32(i)), wa = g_comps.instance_was_active(t, u32(i));
            const u64 base = g_comps.instance_base(t, u32(i));
            const u32 size = d.state_size;
            std::memcpy(b.data(), &e, 4); std::memcpy(b.data() + 4, &t16, 2); b[6] = st; b[7] = wa;
            std::memcpy(b.data() + 8, &base, 8); std::memcpy(b.data() + 16, &size, 4);
            std::memcpy(b.data() + 20, g_comps.state_c(t, e), size);
            entries_of(to).push_back({ e, t, std::move(b) });
            g_comps.detach_stored(t, e);
            entity_park(e, true);
        }
    }
    for (auto& tr : touched) { residency_unparse(*tr.first, tr.second); residency_rewrote(*tr.first); ++g_res_stat.transfers; }
    if (!touched.empty()) region_gate_dirty();
}

// THE CANONICAL ORDER (2026-12-03, game core's gate: a quick save loaded diverged a tick later): with
// residency on, the stored types' pools are kept in ENTITY order, so the order the solver gathers in
// depends only on which instances are in the pools, not on the history of stores, loads and attaches
// that put them there — a world loaded from a save has the same order as the run that never saved.
static void residency_canonical() {
    u32 ts[8];
    const int nt = residency_types(ts);
    for (int k = 0; k < nt; ++k) g_comps.sort_by_entity(ts[k]);
}

// ONCE A TICK, right after region_boundary (rooms awake are decided) and before physics: an awake
// room that is stored is loaded; a dormant one counts its grace and is stored at its end.
static void residency_boundary(u64) {
    if (!g_res_on || T_REGION < 0) return;
    BLISS_PROF_SCOPE("sim.residency");
    residency_transfers();
    const u32 T = u32(T_REGION), n = g_comps.instance_count(T);
    for (u32 i = 0; i < n; ++i) {
        const i32 re = g_comps.instance_entity(T, i);
        const auto* RS = static_cast<const RegionState*>(g_comps.instance_state_c(T, i));
        ResidencyRegion* R = residency_region(re, true);
        if (RS->awake) {
            R->outside = 0;
            if (R->stored) residency_load(*R);
            continue;
        }
        if (R->stored) continue;
        if (++R->outside >= g_res_grace) residency_store(*R);
    }
    residency_canonical();
}

// A STORED ROOM'S DIGEST for region_digest: the record's, so the room's physics is in the hash whether
// it is live (hashed with the room at dormancy) or stored (this)
static u64 residency_region_digest(i32 region) {
    if (!g_res_on) return 0;
    const ResidencyRegion* R = residency_region(region, false);
    return R && R->stored ? R->digest : 0;
}
// a stored room's objects parked again (a snapshot restored: scene_new cleared the marks)
static void residency_repark(const ResidencyRegion& R) {
    if (!R.stored || R.rec.size() < 12) return;
    const u8* p = R.rec.data();
    u32 count; std::memcpy(&count, p + 8, 4);
    usize q = 12;
    for (u32 k = 0; k < count && q + 20 <= R.rec.size(); ++k) {
        i32 e; u32 size;
        std::memcpy(&e, p + q, 4); std::memcpy(&size, p + q + 16, 4);
        entity_park(e, true);
        q += 20 + size;
    }
}

// ---- BOOT WITHOUT THE WHOLE HOUSE: the .bsb loader builds a room's physics into its record ----
// With residency on, every component of a stored type under a Region is built as attach would build
// it (zeroes, defaults, on_attach, each field set with its clamp) into a staging buffer, never a pool;
// its entity references are fixed up with the loader's own; at the end of the load each room's
// staged entries become its record (the same writer and format as a store), the room is STORED and
// its objects parked. A room comes into the pools on its first occupied tick, like any stored room.
// THE STAGED STATES, ONE ARENA (fp-engine's native load of slice.bsb, 2026-12-11: a vector per entry was ~83 ms of the object
// loop for 79502 entries): each entry an offset into g_res_bytes. A pointer into it is good only until the next entry is staged
struct ResidencyStaged { i32 region, e; u32 t; u32 size; usize off; };
static std::vector<ResidencyStaged> g_res_staged;
static std::vector<u8> g_res_bytes;
static u8* res_st(const ResidencyStaged& s) { return g_res_bytes.data() + s.off; }
struct ResidencyFix { u32 t; i32 e; u32 f, serial; };
static std::vector<ResidencyFix> g_res_fix;
static bool residency_staged_type(u32 t) {
    u32 ts[8];
    const int n = residency_types(ts);
    for (int k = 0; k < n; ++k) if (ts[k] == t) return true;
    return false;
}
static void* residency_stage(u32 t, i32 e) {
    if (!g_res_on || !residency_staged_type(t)) return nullptr;
    const i32 region = region_of(e);
    if (region < 0) return nullptr;                       // under no Region: always resident
    const u32 size = g_comps.type(t).state_size;
    const usize off = g_res_bytes.size();
    g_res_bytes.resize(off + size);
    g_res_staged.push_back(ResidencyStaged{ region, e, t, size, off });
    g_comps.build_state(t, e, res_st(g_res_staged.back()));
    return res_st(g_res_staged.back());
}
static void residency_stage_fixup(u32 t, i32 e, u32 f, u32 serial) { g_res_fix.push_back({ t, e, f, serial }); }
static void residency_stage_finish(const i32* by_serial) {
    if (g_res_staged.empty()) { g_res_fix.clear(); g_res_bytes.clear(); return; }
    for (const ResidencyFix& x : g_res_fix)
        for (ResidencyStaged& s : g_res_staged)
            if (s.e == x.e && s.t == x.t) { g_comps.set_field_in(x.t, x.e, res_st(s), x.f, by_serial[x.serial - 1]); break; }
    g_res_fix.clear();
    // a body as built is its own last pose (physics 616d9b4, rb_stamp_built): stamped here, in the record,
    // before its baseline is taken
    if (T_RIGIDBODY >= 0)
        for (ResidencyStaged& s : g_res_staged) if (s.t == u32(T_RIGIDBODY)) rb_stamp_state(s.e, res_st(s));
    // ROOM BY ROOM, EACH ROOM'S ENTRIES BY OBJECT AND TYPE (fp-engine's native load of slice.bsb, 2026-12-11: 79502 entries;
    // a stable_sort of the entries themselves was ~55 ms and the records, written a few bytes at a time, ~105): an index
    // sorted instead (ties in staging order, as the stable sort kept them), and each room's record sized once and written
    // in place. The same bytes in the same order
    std::vector<u32> order(g_res_staged.size());
    for (u32 i = 0; i < u32(order.size()); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [](u32 x, u32 y) {
        const ResidencyStaged& a = g_res_staged[x]; const ResidencyStaged& b = g_res_staged[y];
        if (a.region != b.region) return a.region < b.region;
        if (a.e != b.e) return a.e < b.e;
        if (a.t != b.t) return a.t < b.t;
        return x < y;
    });
    usize k = 0;
    while (k < order.size()) {
        const i32 region = g_res_staged[order[k]].region;
        ResidencyRegion* R = residency_region(region, true);
        usize m = k, total = 12;
        while (m < order.size() && g_res_staged[order[m]].region == region) { total += 20 + g_res_staged[order[m]].size; ++m; }
        R->rec.assign(total, 0);
        u8* w = R->rec.data();
        auto put = [&w](const void* p, usize n) { std::memcpy(w, p, n); w += n; };
        const u32 magic = 0x31535242u, version = 1, count = u32(m - k);
        put(&magic, 4); put(&version, 4); put(&count, 4);
        i32 last = -1;
        R->objects = 0;
        for (usize i = k; i < m; ++i) {
            const ResidencyStaged& s = g_res_staged[order[i]];
            const u16 t16 = u16(s.t);
            const u8 zero = 0;
            const u64 base = ser_state_hash(s.t, s.e, res_st(s));
            const u32 size = s.size;
            put(&s.e, 4); put(&t16, 2); put(&zero, 1); put(&zero, 1); put(&base, 8); put(&size, 4);
            if (size) put(res_st(s), size);
            if (s.e != last) { entity_park(s.e, true); ++R->objects; last = s.e; }
        }
        R->entries = count;
        R->digest = fnv_bytes(R->rec.data(), R->rec.size());
        R->stored = true;
        R->outside = 0;
        residency_rekey(*R);
        residency_off(*R);
        k = m;
    }
    g_res_staged.clear();
    g_res_bytes.clear(); g_res_bytes.shrink_to_fit();
    residency_index_dirty();
    region_gate_dirty();
}

// ---- STORED ENTRIES, for the serializer (world_serial.inc) ----
// Saves see a stored room's physics through these: which (object, type) instances are in a record
// (the keys: no bytes needed), their state bytes (a pointer INTO the record, its room's bytes brought
// back into wasm for it: a save's fields are laid over them in place) and their baselines.
static std::unordered_map<u64, u32> g_res_index;   // (e << 16 | t) -> room
static bool g_res_index_ok = false;
static void residency_index_dirty() { g_res_index_ok = false; }
static void residency_index() {
    if (g_res_index_ok) return;
    g_res_index.clear();
    for (u32 ri = 0; ri < g_res_regions.size(); ++ri)
        if (g_res_regions[ri].stored) for (u64 k : g_res_regions[ri].keys) g_res_index[k] = ri;
    g_res_index_ok = true;
}
static bool residency_has_stored(i32 e, u32 t) {
    if (g_res_regions.empty() || e < 0) return false;
    residency_index();
    return g_res_index.count((u64(u32(e)) << 16) | t) > 0;
}
// the offset of (e, t)'s entry in a room's bytes `b` (the record, or a copy of it unpacked), or 0. The keys'
// offsets first (a binary search, its entry's header checked against e and t); the walk only if they are
// stale (bytes changed since the room was keyed: never on any path today, kept as the safety net)
static u64 g_res_entry_walks = 0;
static usize residency_entry_in(const ResidencyRegion& R, const std::vector<u8>& b, i32 e, u32 t) {
    if (b.size() < 12) return 0;
    const u64 key = (u64(u32(e)) << 16) | t;
    const auto k = std::lower_bound(R.keys.begin(), R.keys.end(), key);
    if (k != R.keys.end() && *k == key && R.at.size() == R.keys.size()) {
        const usize q = R.at[usize(k - R.keys.begin())];
        if (q + 20 <= b.size()) {
            i32 xe; u16 t16; u32 size;
            std::memcpy(&xe, b.data() + q, 4); std::memcpy(&t16, b.data() + q + 4, 2); std::memcpy(&size, b.data() + q + 16, 4);
            if (xe == e && t16 == t && q + 20 + size <= b.size()) return q;
        }
    }
    ++g_res_entry_walks;
    u32 count; std::memcpy(&count, b.data() + 8, 4);
    usize q = 12;
    for (u32 n = 0; n < count && q + 20 <= b.size(); ++n) {
        i32 xe; u16 t16; u32 size;
        std::memcpy(&xe, b.data() + q, 4); std::memcpy(&t16, b.data() + q + 4, 2); std::memcpy(&size, b.data() + q + 16, 4);
        if (xe == e && t16 == t) return q;
        q += 20 + size;
    }
    return 0;
}
static usize residency_entry_at(const ResidencyRegion& R, i32 e, u32 t) { return residency_entry_in(R, R.rec, e, t); }
// (the room's bytes stay in wasm until residency_redigest: a save being laid over the records)
static u8* residency_stored_state(i32 e, u32 t) {
    if (g_res_regions.empty() || e < 0) return nullptr;
    residency_index();
    const auto it = g_res_index.find((u64(u32(e)) << 16) | t);
    if (it == g_res_index.end()) return nullptr;
    ResidencyRegion& R = g_res_regions[it->second];
    residency_mat(R);
    const usize q = residency_entry_at(R, e, t);
    return q ? R.rec.data() + q + 20 : nullptr;
}
// A GAME VERB ON A STORED ROOM'S BODY (2026-12-03, late-join's quick-load drift: 242 books in rooms nobody
// stood in): world_rb_freeze, teleport, set_velocity, impulse... found no instance in the pools and did
// nothing, so a book shelved into a stored room (Recall, a joiner's GOTO-and-shelve) stayed where it was,
// its game record said "in the slot". A verb does what it does with residency off: into the record.
// residency_stored_edit: f(state) on an aligned copy of (e, t)'s stored state, written back, the room's
// digest and Region digest taken again (sim state: every peer runs the same verb on the same tick) and its
// bytes out again. False: (e, t) is not stored. residency_stored_read: a copy, nothing taken back.
static void residency_rewrote(ResidencyRegion& R);
template <typename F> static bool residency_stored_edit(i32 e, u32 t, usize size, F f) {
    if (g_res_regions.empty() || e < 0) return false;
    residency_index();
    const auto it = g_res_index.find((u64(u32(e)) << 16) | t);
    if (it == g_res_index.end()) return false;
    ResidencyRegion& R = g_res_regions[it->second];
    residency_mat(R);
    const usize q = residency_entry_at(R, e, t);
    if (!q) { residency_off(R); return false; }
    std::vector<u64> tmp((size + 7) / 8 + 1, 0);
    std::memcpy(tmp.data(), R.rec.data() + q + 20, size);
    f(reinterpret_cast<void*>(tmp.data()));
    std::memcpy(R.rec.data() + q + 20, tmp.data(), size);
    residency_rewrote(R);
    return true;
}
// A LOOK, NOT A TAKE (2026-12-07): a room whose bytes are out is unpacked once into a one-room cache and
// read from it until its bytes are sent out again (any edit, store or staging sends them out anew, with a new
// off_seq: the cache can not serve old bytes); its entry is found by the keys' offsets. Before: the whole room
// unpacked and walked for every call. g_res_peek_nocache (a test): the old way, to compare against.
static struct { u64 seq = 0; std::vector<u8> bytes; } g_res_peek_cache;
static bool g_res_peek_nocache = false;
static bool residency_stored_read(i32 e, u32 t, void* out, usize size, int why = RES_WHY_OTHER) {
    if (g_res_regions.empty() || e < 0) return false;
    residency_index();
    const auto it = g_res_index.find((u64(u32(e)) << 16) | t);
    if (it == g_res_index.end()) return false;
    const ResidencyRegion& R = g_res_regions[it->second];
    ++g_res_peek.reads;
    std::vector<u8> tmp;
    const std::vector<u8>* bp = &R.rec;
    if (R.off) {
        if (g_res_peek_nocache) bp = &residency_peek(R, tmp, why, e);
        else {
            if (g_res_peek_cache.seq != R.off_seq) {
                g_res_peek_cache.seq = 0;                      // (unpack failing leaves no stale key)
                residency_peek(R, g_res_peek_cache.bytes, why, e);
                g_res_peek_cache.seq = R.off_seq;
            } else ++g_res_peek.cached;
            bp = &g_res_peek_cache.bytes;
        }
    }
    const std::vector<u8>& b = *bp;
    const usize q = residency_entry_in(R, b, e, t);
    if (!q) return false;
    u32 sz; std::memcpy(&sz, b.data() + q + 16, 4);
    std::memcpy(out, b.data() + q + 20, size < sz ? size : sz);
    return true;
}
// every stored entry of type t: f(entity, state, baseline), rooms in attach order, entries in record
// order, read from a copy (nothing taken back or packed again). keep: only the rooms whose bytes are in
// wasm already (a save being laid over them), written in place; residency_redigest sends them out
static bool residency_staged_type(u32 t);
template <typename F> static void residency_each_stored(u32 t, F f, bool keep = false) {
    if (g_res_regions.empty() || !residency_staged_type(t)) return;   // only the stored types have entries
    std::vector<u8> tmp;
    for (ResidencyRegion& R : g_res_regions) {
        if (!R.stored) continue;
        bool has = false;                                // a room with no entry of this type is not looked at
        for (u64 k : R.keys) if ((k & 0xFFFF) == t) { has = true; break; }
        if (!has) continue;
        if (keep && R.off) continue;                     // keep: only rooms already in wasm (a save wrote into them)
        std::vector<u8>& b = keep ? R.rec : const_cast<std::vector<u8>&>(residency_peek(R, tmp));
        if (b.size() >= 12) {
            u32 count; std::memcpy(&count, b.data() + 8, 4);
            usize q = 12;
            for (u32 k = 0; k < count && q + 20 <= b.size(); ++k) {
                i32 e; u16 t16; u64 base; u32 size;
                std::memcpy(&e, b.data() + q, 4); std::memcpy(&t16, b.data() + q + 4, 2);
                std::memcpy(&base, b.data() + q + 8, 8); std::memcpy(&size, b.data() + q + 16, 4);
                if (t16 == t) f(e, b.data() + q + 20, base);
                q += 20 + size;
            }
        }
    }
}
// an entry taken out of its record (a save says the instance was detached since it was built)
static bool residency_drop_entry(i32 e, u32 t) {
    if (!residency_has_stored(e, t)) return false;
    ResidencyRegion& R = g_res_regions[g_res_index[(u64(u32(e)) << 16) | t]];
    residency_mat(R);
    const usize q = residency_entry_at(R, e, t);
    if (!q) return false;
    u32 size; std::memcpy(&size, R.rec.data() + q + 16, 4);
    R.rec.erase(R.rec.begin() + q, R.rec.begin() + q + 20 + size);
    u32 count; std::memcpy(&count, R.rec.data() + 8, 4); --count; std::memcpy(R.rec.data() + 8, &count, 4);
    R.entries = count;
    residency_rekey(R);
    residency_index_dirty();
    bool any = false;
    u32 ts[8]; const int nt = residency_types(ts);
    for (int k = 0; k < nt; ++k) any = any || residency_has_stored(e, ts[k]);
    if (!any) entity_park(e, false);
    return true;
}
// after a save is laid over the records: the digest of every stored room whose bytes came back into
// wasm for it, from its bytes now; then its bytes out again
static void residency_redigest() {
    for (ResidencyRegion& R : g_res_regions)
        if (R.stored && !R.off) { R.digest = fnv_bytes(R.rec.data(), R.rec.size()); residency_off(R); }
}

// A SAVE CARRIES THE RESIDENT SET: every room's stable id (uid), stored or not, and its grace count. A load
// (the scene built afresh, every room stored, the save laid over it) puts back into the pools the rooms
// that were resident at the save and their grace counts, then the canonical order: the world after the
// load is the one that never saved.
struct ResSaveRegion { u64 uid; u8 stored; u32 outside; };
static std::vector<ResSaveRegion> residency_save_regions() {
    std::vector<ResSaveRegion> v;
    if (!g_res_on || T_REGION < 0) return v;
    for (u32 i = 0, n = g_comps.instance_count(u32(T_REGION)); i < n; ++i) {
        const i32 re = g_comps.instance_entity(u32(T_REGION), i);
        const ResidencyRegion* R = residency_region(re, false);
        v.push_back({ g_entities.uid(re), u8(R && R->stored ? 1 : 0), R ? R->outside : 0u });
    }
    return v;
}
static void residency_save_apply(const std::vector<ResSaveRegion>& v) {
    if (!g_res_on || T_REGION < 0 || v.empty()) return;
    for (u32 i = 0, n = g_comps.instance_count(u32(T_REGION)); i < n; ++i) {
        const i32 re = g_comps.instance_entity(u32(T_REGION), i);
        const u64 uid = g_entities.uid(re);
        for (const ResSaveRegion& s : v) {
            if (s.uid != uid) continue;
            ResidencyRegion* R = residency_region(re, true);
            if (!s.stored && R->stored) residency_load(*R);
            R->outside = s.outside;
            break;
        }
    }
    residency_canonical();
}

namespace game {
void world_residency_set(bool on, int grace_ticks) {
    g_res_on = on;
    g_res_grace = grace_ticks < 1 ? 1 : u32(grace_ticks);
}
bool world_residency_on() { return g_res_on; }
// a room's physics is in the pools (true for a room that is not a Region's, or with residency off)
bool world_region_resident(int region) {
    const ResidencyRegion* R = residency_region(region, false);
    return !R || !R->stored;
}
}

BLISS_EXPORT void bliss_residency_set(int on, int grace_ticks) { game::world_residency_set(on != 0, grace_ticks); }
BLISS_EXPORT int bliss_region_resident(int region) { return game::world_region_resident(region) ? 1 : 0; }
// rooms whose physics is resident now (every Region not stored); the co-op soak fails above 4
BLISS_EXPORT int bliss_physics_live_regions() {
    if (T_REGION < 0) return 0;
    int n = 0;
    const u32 T = u32(T_REGION), c = g_comps.instance_count(T);
    for (u32 i = 0; i < c; ++i) if (game::world_region_resident(g_comps.instance_entity(T, i))) ++n;
    return n;
}
// ...of which, rooms nobody is in, inside their grace (resident until it runs out: the design rule keeps a room a
// player just left, so four players splitting from one room into four hold five for the grace's length).
// The steady state is live - grace <= 4.
BLISS_EXPORT int bliss_physics_grace_regions() {
    if (T_REGION < 0 || !g_res_on) return 0;
    int n = 0;
    const u32 T = u32(T_REGION), c = g_comps.instance_count(T);
    for (u32 i = 0; i < c; ++i) {
        const auto* RS = static_cast<const RegionState*>(g_comps.instance_state_c(T, i));
        if (!RS->awake && game::world_region_resident(g_comps.instance_entity(T, i))) ++n;
    }
    return n;
}
BLISS_EXPORT int bliss_physics_stored_regions() {
    int n = 0;
    for (const ResidencyRegion& r : g_res_regions) if (r.stored) ++n;
    return n;
}
// 0 stores, 1 loads, 2 bytes stored (all time), 3 record bytes held in wasm now, 4 verify failures,
// 5 refused loads, 6 the last load's ms, 7 the last store's ms, 8 bytes out of wasm (packed), 9 the
// same unpacked
BLISS_EXPORT double bliss_residency_stat(int k) {
    double held = 0, off_p = 0, off_r = 0;
    for (const ResidencyRegion& r : g_res_regions) { held += double(r.rec.size()); if (r.off) { off_p += r.off_packed; off_r += r.off_raw; } }
    if (k == 8) return off_p;
    if (k == 9) return off_r;
    if (k == 10) return double(g_res_stat.transfers);
    if (k == 11) return double(g_res_stat.takes);            // records taken back into wasm (loads, saves laid over)
    switch (k) {
    case 0: return double(g_res_stat.stores);
    case 1: return double(g_res_stat.loads);
    case 2: return double(g_res_stat.bytes);
    case 3: return held;
    case 4: return double(g_res_stat.verify_fail);
    case 5: return double(g_res_stat.refused);
    case 6: return g_res_stat.last_load_ms;
    case 7: return g_res_stat.last_store_ms;
    default: return 0;
    }
}
BLISS_EXPORT int bliss_region_store_count(int region) {
    const ResidencyRegion* R = residency_region(region, false);
    return R ? int(R->store_count) : 0;
}
BLISS_EXPORT void bliss_residency_verify(int on) { g_res_verify = on != 0; }
// a native test: the web's out-of-wasm store, simulated in the process, so the same paths run
BLISS_EXPORT void bliss_residency_offload_test(int on) {
#ifndef __EMSCRIPTEN__
    g_res_offload_test = on != 0;
#else
    (void)on;
#endif
}
// STORED-RECORD UNPACKS (see g_res_peek): 0-5 the last tick's by caller (bliss_residency_unpack_name), 6 the
// last tick's total; 7-12 all of them by caller, 13 their total; 14 stored reads (world_rb_* looks at a stored
// body), 15 of them served from the unpacked room kept; 16 entries found by walking (the keys' offsets stale)
BLISS_EXPORT double bliss_residency_unpacks(int i) {
    u64 s = 0;
    if (i >= 0 && i < RES_WHY_N) return double(g_res_peek.last[i]);
    if (i == RES_WHY_N) { for (u64 v : g_res_peek.last) s += v; return double(s); }
    if (i > RES_WHY_N && i <= 2 * RES_WHY_N) return double(g_res_peek.total[i - RES_WHY_N - 1]);
    if (i == 2 * RES_WHY_N + 1) { for (u64 v : g_res_peek.total) s += v; return double(s); }
    if (i == 2 * RES_WHY_N + 2) return double(g_res_peek.reads);
    if (i == 2 * RES_WHY_N + 3) return double(g_res_peek.cached);
    if (i == 2 * RES_WHY_N + 4) return double(g_res_entry_walks);
    return 0;
}
BLISS_EXPORT const char* bliss_residency_unpack_name(int i) { return i >= 0 && i < RES_WHY_N ? g_res_why_name[i] : ""; }
// a test's comparison: stored reads the old way (every one unpacks its room, no cache)
BLISS_EXPORT void bliss_residency_peek_nocache(int on) { g_res_peek_nocache = on != 0; }
// a stored room's record digest (0 when resident)
BLISS_EXPORT double bliss_region_record_digest(int region) {
    const ResidencyRegion* R = residency_region(region, false);
    return R && R->stored ? double(R->digest & 0xFFFFFFFFFFFFull) : 0.0;
}
