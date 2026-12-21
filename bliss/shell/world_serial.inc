// Bliss Engine shell — SERIALIZATION OF A WORLD (engine/scene/serialize.h, game/world_api.h).
// Included by main.cpp after the object exports; part of that translation unit.
//
// WHAT IS WRITTEN: what a session CHANGED in the world its scenes built, and nothing the build
// can give back:
//   - every scene object has a STABLE ID (its uid) from its place in the scene — the path of
//     names from the scene's root, with a count for same-named siblings — so the same object
//     in a later build is found again even if everything around it moved in the file;
//   - REMOVED: the scene objects (and the parts of copies) no longer there;
//   - SPAWNED: the copies made since (world_instantiate) — what each was copied from, so a load
//     makes the same copy, and the parts it has (its manifest), since a load copies the source
//     as BUILT — and objects made bare. A copy's parts carry ids from the built parts they
//     ultimately copy, so a copy of a copy, or a part that outlived its copy (an ORPHAN, made
//     again on its own), comes back under the same ids;
//   - PLACED: objects whose parent, transform, active flag or name differ from how they were
//     built (a copy's root always: it was not built at all);
//   - COMPONENTS: per type, its SERIALIZED fields by name, for every instance whose serialized
//     fields differ from how its scene (or its copy) built them, and every instance attached
//     since; and which built instances were DETACHED. Object ids in SERIALIZED_REF fields are
//     written as stable ids, SERIALIZED_STR strings as text.
// The presentation band (UI) is never written: it is the running build's, untouched by a load.
//
// LOADING (world_deserialize) lays the data over a world FRESHLY BUILT from the same scenes: the
// game loads the scenes first (world_scene_go), then asks for the data to be applied. A field the
// data lacks keeps what the build made; one the build no longer has is dropped.

static constexpr u32 SER_MAGIC = 0x52455342u;    // 'BSER'
static constexpr u16 SER_FORMAT = 2;
// FORMAT 2: the ids may be a game's keys (world_set_uid_key_fn). A world saved while a key function is set is written as
// 2; one saved without (every save before the keys, and a game that never keys) stays 1, so an older build still reads
// it. Only a format-1 save gets the legacy ids (uid_map_add_legacy): in a keyed save an unkeyed object's old-style id
// is its own, and entering the keyed objects' old-style ids too would hand its record to whichever keyed sibling now
// sits at that count (a reorder between save and load)
static constexpr u16 SER_FORMAT_KEYED = 2;
// A SAVE'S ZERO RUNS PACKED (2026-12-04, the lead: the re-cut house's quick saves were 11.8-13.7 MB). A body
// the solver has stepped differs from the house as built in its last pose (has_last, lp*, lq*) and so is
// written whole, 532 bytes of which those 60 are all that is not zero: 29,580 bodies, 16 MB. The file is the
// save's bytes with every run of zeros packed (the residency records' packing, res_pack): 'BSVZ', the
// unpacked size, the packed bytes. A save written before this (no 'BSVZ') reads as it always did.
static constexpr u32 SER_PACKED_MAGIC = 0x5A565342u;  // 'BSVZ'
static constexpr u64 UID_RUNTIME = 1ull << 63;   // uids handed out in play (copies' roots, bare objects)
static u64 g_uid_next = 1;                       // the next runtime uid (saved with the world)

// What the scenes built, for "removed" and "detached": every built object and instance, keyed by
// its OWNER — the scene that built it (a key from its id) or the copy it is part of (that copy's
// root uid). An owner no longer there (a scene unloaded, a copy destroyed) takes its entries with it.
struct BaseObject { u64 uid, owner; };
struct BaseMember { u64 uid, owner; u32 type; };
static std::vector<BaseObject> g_base_objects;
static std::vector<BaseMember> g_base_members;
// built object uid -> its owner (the same as g_base_objects, indexed: kept in step with it)
static std::unordered_map<u64, u64> g_owner_of;
static void base_add(u64 uid, u64 owner) { g_base_objects.push_back({ uid, owner }); g_owner_of[uid] = owner; }
static void owner_index_rebuild() {
    g_owner_of.clear();
    g_owner_of.reserve(g_base_objects.size() + 64);
    for (const BaseObject& b : g_base_objects) g_owner_of[b.uid] = b.owner;
}

static u64 fnv_bytes(u64 h, const void* p, usize n) {
    const u8* b = static_cast<const u8*>(p);
    for (usize i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ULL; }
    return h;
}
static u64 fnv_u64(u64 h, u64 v) { return fnv_bytes(h, &v, sizeof(v)); }
static u64 uid_mix(u64 a, u64 b) {
    u64 h = fnv_u64(fnv_u64(1469598103934665603ULL, a), b) & ~UID_RUNTIME;   // built ids keep the top bit clear
    return h ? h : 1;
}
static u64 scene_key(const char* id) {
    u64 h = fnv_bytes(1469598103934665603ULL, id, std::strlen(id));
    return (h & ~UID_RUNTIME) | 1;
}
// an object's own placement: transform, active flag, name (not where it hangs)
static u64 content_hash(i32 e) {
    u64 h = 1469598103934665603ULL;
    h = fnv_u64(h, g_entities.active_self(e) ? 1 : 0);
    const char* nm = g_table.get_str(g_entities.name_idx(e));
    h = fnv_bytes(h, nm, std::strlen(nm));
    const Transform& t = g_entities.local(e);
    const i64 raw[8] = { t.pos.x.raw, t.pos.y.raw, t.pos.z.raw, t.rot.x.raw, t.rot.y.raw, t.rot.z.raw, t.rot.w.raw, t.scale.raw };
    return fnv_bytes(h, raw, sizeof(raw));
}
// ... and with the stable id of what it hangs from
static u64 placement_of(u64 parent_uid, u64 content) { const u64 h = fnv_u64(content, parent_uid); return h ? h : 1; }
static u64 placement_hash(i32 e) {
    const i32 p = g_entities.parent(e);
    return placement_of(p == EntityPool::ROOT ? 0 : g_entities.uid(p), content_hash(e));
}

// THE GAME'S KEYS (world_set_uid_key_fn): an object's own identity, when its game names one
static const char* (*g_uid_key_fn)(int) = nullptr;
static const char* uid_key_of(i32 e) {
    if (!g_uid_key_fn) return nullptr;
    const char* k = g_uid_key_fn(int(e));
    return (k && *k) ? k : nullptr;
}
static u64 uid_keyed(u64 parent_uid, const char* key) {
    u64 h = fnv_bytes(fnv_u64(1469598103934665603ULL ^ 0x6b65793aULL, parent_uid), key, std::strlen(key));   // ("key:")
    h &= ~UID_RUNTIME;
    return h ? h : 1;
}
static u64 uid_named(u64 parent_uid, const char* name, u32 k) {
    u64 h = fnv_bytes(fnv_u64(1469598103934665603ULL, parent_uid), name, std::strlen(name));
    h = fnv_u64(h, k);
    h &= ~UID_RUNTIME;
    return h ? h : 1;
}
// STABLE IDS for a scene's objects: from the path of names (root first), a same-named sibling
// counted in order — so "Haven/Haven Outpost/Bed#2" is the same object in every build whose
// scene still has it there, whatever else was added, removed or reordered around it.
static void uid_children(i32 parent, u64 parent_uid, std::vector<std::pair<u32, u32>>& seen) {
    // seen: (name_idx, count) among this parent's children; a small linear table, reset per parent
    const usize mark = seen.size();
    // the game's keys among these children, a key two of them share dropped for both (world_set_uid_key_fn)
    std::unordered_map<std::string, int> keys;
    if (g_uid_key_fn)
        for (i32 c = g_entities.first_child(parent); c != ENTITY_NONE; c = g_entities.next_sibling(c))
            if (!g_entities.is_ui(c)) if (const char* key = uid_key_of(c)) ++keys[key];
    for (i32 c = g_entities.first_child(parent); c != ENTITY_NONE; c = g_entities.next_sibling(c)) {
        if (g_entities.is_ui(c)) continue;
        const u32 nm = g_entities.name_idx(c);
        u32 k = 0;
        for (usize i = mark; i < seen.size(); ++i) if (seen[i].first == nm) { k = ++seen[i].second; break; }
        if (k == 0) seen.push_back({ nm, 0 });
        const char* key = keys.empty() ? nullptr : uid_key_of(c);
        const u64 uid = (key && keys[key] == 1) ? uid_keyed(parent_uid, key) : uid_named(parent_uid, g_table.get_str(nm), k);
        g_entities.set_uid(c, uid);
        g_entities.set_origin(c, 0);
    }
    for (i32 c = g_entities.first_child(parent); c != ENTITY_NONE; c = g_entities.next_sibling(c))
        if (!g_entities.is_ui(c)) uid_children(c, g_entities.uid(c), seen);
    seen.resize(mark);
}
// Every world object under `roots` (the root list of one loaded scene): stable ids, then the
// baseline the serializer compares against.
static void ll_lap(const char* name);   // (main.cpp: the scene load's parts)
static void serial_scene_built(const i32* roots, i32 nroots, const char* scene_id) {
    ll_lap("before_serial");
    const u64 key = scene_key(scene_id);
    std::vector<std::pair<u32, u32>> seen;
    // the roots: counted among themselves, under the scene's key
    for (i32 r = 0; r < nroots; ++r) {
        const i32 e = roots[r];
        if (!g_entities.is_object(e) || g_entities.is_ui(e)) continue;
        const u32 nm = g_entities.name_idx(e);
        u32 k = 0;
        for (auto& s : seen) if (s.first == nm) { k = ++s.second; break; }
        if (k == 0) seen.push_back({ nm, 0 });
        const char* s = g_table.get_str(nm);
        u64 h = fnv_u64(fnv_bytes(fnv_u64(1469598103934665603ULL, key), s, std::strlen(s)), k);
        g_entities.set_uid(e, (h & ~UID_RUNTIME) ? (h & ~UID_RUNTIME) : 1);
        g_entities.set_origin(e, 0);
    }
    seen.clear();
    for (i32 r = 0; r < nroots; ++r)
        if (g_entities.is_object(roots[r]) && !g_entities.is_ui(roots[r])) uid_children(roots[r], g_entities.uid(roots[r]), seen);
    ll_lap("serial.uids");
    // the baseline: every object's placement, every instance's serialized fields
    std::vector<i32> objs;
    for (i32 r = 0; r < nroots; ++r) {
        if (!g_entities.is_object(roots[r]) || g_entities.is_ui(roots[r])) continue;
        const usize from = objs.size();
        objs.push_back(roots[r]);
        for (usize i = from; i < objs.size(); ++i)
            for (i32 c = g_entities.first_child(objs[i]); c != ENTITY_NONE; c = g_entities.next_sibling(c))
                if (!g_entities.is_ui(c)) objs.push_back(c);
    }
    ll_lap("serial.walk");
    // (each object's content hashed once: placement_hash(e) is placement_of(its parent's uid, content_hash(e)), and
    // content_hash was worked out twice per object; the owner index sized once -- fp-engine's native load, 2026-12-11)
    g_owner_of.reserve(g_owner_of.size() + objs.size());
    for (i32 e : objs) {
        const u64 content = content_hash(e);
        const i32 p = g_entities.parent(e);
        g_entities.set_cbase(e, content);
        g_entities.set_base(e, placement_of(p == EntityPool::ROOT ? 0 : g_entities.uid(p), content));
        base_add(g_entities.uid(e), key);
    }
    ll_lap("serial.hashes");
    // EVERY OBJECT'S TYPES, ascending (a live instance, or a stored room's entry): from each type's instance list and the
    // stored rooms' keys, one bit each, then read off in the old order -- not a has() and a residency hash lookup for every
    // (object, type) pair (fp-tests' boot runs on 709b7aa, 2026-12-11: that loop was 396-420 ms of a ~1000 ms start-scene
    // load). The same members in the same order as the pair loop
    {
        const u32 T = g_comps.type_count();
        const usize W = (usize(T) + 63) / 64;
        i32 hi = 0;
        for (i32 e : objs) if (e > hi) hi = e;
        std::vector<i32> slot(usize(hi) + 1, -1);
        for (usize j = 0; j < objs.size(); ++j) slot[usize(objs[j])] = i32(j);
        std::vector<u64> bits(objs.size() * W, 0);
        auto mark = [&](i32 e, u32 t) {
            if (e < 0 || e > hi || t >= T) return;
            const i32 j = slot[usize(e)];
            if (j >= 0) bits[usize(j) * W + t / 64] |= 1ull << (t % 64);
        };
        for (u32 t = 0; t < T; ++t)
            for (u32 i = 0, n = g_comps.instance_count(t); i < n; ++i) mark(g_comps.instance_entity(t, i), t);
        for (const ResidencyRoom& R : g_res_rooms)
            if (R.stored) for (u64 k : R.keys) mark(i32(u32(k >> 16)), u32(k & 0xffffu));
        for (usize j = 0; j < objs.size(); ++j)
            for (usize w = 0; w < W; ++w)
                for (u64 m = bits[j * W + w]; m; m &= m - 1)
                    g_base_members.push_back({ g_entities.uid(objs[j]), key, u32(w * 64 + usize(__builtin_ctzll(m))) });
    }
    ll_lap("serial.members");
    g_comps.capture_bases(objs.data(), u32(objs.size()));
    ll_lap("serial.capture");
    if (T_RIGIDBODY >= 0)                               // a body's baseline with its last pose predicted (ser_state_hash)
        for (i32 e : objs) {
            const i32 i = g_comps.instance_index(u32(T_RIGIDBODY), e);
            if (i >= 0) g_comps.set_instance_base(u32(T_RIGIDBODY), u32(i), ser_state_hash(u32(T_RIGIDBODY), e, g_comps.instance_state_c(u32(T_RIGIDBODY), u32(i))));
        }
}
// The whole world is one scene that just finished building (scene_finish).
static std::unordered_map<u64, u64> g_origin_of;      // copy root uid -> what it copies (serial_copy_made)
static void serial_world_built() {
    g_base_objects.clear();
    g_base_members.clear();
    g_owner_of.clear();
    g_origin_of.clear();
    g_uid_next = 1;
    for (int s = 0; s < g_loaded_count; ++s)
        serial_scene_built(g_loaded[s].roots, g_loaded[s].root_count, g_loaded[s].id);
}

// A COPY was made (world_instantiate): its root gets a runtime uid and remembers what it copies;
// every part under it a uid from its parent's and the part it copies — the same ids a load's copy
// gets, and the same ids a copy of just that part gets (a part that outlives its copy is made
// again on its own; see "orphans" in serialize_world). A part remembers the part it copies too.
// Its STRUCTURE as made is its baseline (parts moved or removed since, components attached or
// detached since, owned by its root); its serialized FIELDS have none and are always written.
// A load makes the copy from its source AS BUILT, so what the source had gained or lost by the
// time it was copied must be said: a source part that was itself made in play (a crewman hired
// aboard the ship being copied) makes a copy of ITS OWN here — made again on its own by a load —
// and the save lists every part a copy has (its manifest), so a load takes off what it never had.
static void serial_copy_made(i32 root, i32 src, u64 forced_uid) {
    const u64 ruid = forced_uid ? forced_uid : (UID_RUNTIME | g_uid_next++);
    g_entities.set_uid(root, ruid);
    g_entities.set_origin(root, g_entities.uid(src) ? g_entities.uid(src) : 0);
    g_entities.set_base(root, 0);                       // the root is placed by the data, always
    g_entities.set_cbase(root, g_entities.cbase(src) ? g_entities.cbase(src) : content_hash(src));
    if (g_entities.origin(root)) g_origin_of[ruid] = g_entities.origin(root);
    // walk source and copy together (instantiate_subtree keeps child order)
    // what OWNS a source part as built: a root or a bare object owns its parts; a built part has
    // its owner on record (a scene, or the copy it is part of)
    auto owner_of = [](i32 x) -> u64 {
        if (g_entities.base(x) == 0) return g_entities.uid(x);
        const auto it = g_owner_of.find(g_entities.uid(x));
        return it == g_owner_of.end() ? 0 : it->second;
    };
    struct Pair { i32 s, d; u64 owner, src_owner; };
    std::vector<Pair> st;
    std::vector<std::pair<i32, u64>> parts;             // (part, the copy it belongs to)
    const u64 src_owner = owner_of(src);
    for (i32 sc = g_entities.first_child(src), dc = g_entities.first_child(root);
         sc != ENTITY_NONE && dc != ENTITY_NONE; sc = g_entities.next_sibling(sc), dc = g_entities.next_sibling(dc))
        st.push_back({ sc, dc, ruid, src_owner });
    while (!st.empty()) {
        const Pair p = st.back(); st.pop_back();
        u64 owner = p.owner, child_src_owner = p.src_owner;
        // a part the source's BUILD did not give it — made in play (base 0), or another copy's part
        // that came aboard — is not made by a load's copy of the source: it is a copy of its own
        // (or a built part of the same scene now hanging somewhere it was not built: its baseline
        // names the parent it was built under)
        const bool built_here = g_entities.base(p.s) != 0 && owner_of(p.s) == p.src_owner &&
            placement_of(g_entities.uid(g_entities.parent(p.s)), g_entities.cbase(p.s)) == g_entities.base(p.s);
        if (g_entities.uid(p.s) && !built_here) {
            child_src_owner = g_entities.base(p.s) == 0 ? g_entities.uid(p.s) : owner_of(p.s);
            const u64 nuid = UID_RUNTIME | g_uid_next++;
            g_entities.set_uid(p.d, nuid);
            g_entities.set_origin(p.d, g_entities.uid(p.s));
            g_entities.set_base(p.d, 0);
            g_entities.set_cbase(p.d, content_hash(p.s));
            g_origin_of[nuid] = g_entities.uid(p.s);
            owner = nuid;
            for (u32 t = 0; t < g_comps.type_count(); ++t)
                if (g_comps.has(t, p.d)) g_base_members.push_back({ nuid, nuid, t });
        } else {
            // the BUILT part this one ultimately copies (a part of a copy names its own): so a copy of a
            // copy has the ids a copy of the original would, and either can be made again from it
            const u64 key = (g_entities.base(p.s) != 0 && g_entities.origin(p.s)) ? g_entities.origin(p.s) : g_entities.uid(p.s);
            g_entities.set_uid(p.d, uid_mix(g_entities.uid(g_entities.parent(p.d)), key));
            g_entities.set_origin(p.d, key);
            // a part starts as its source part was BUILT (what a load's copy of the source, made
            // from the build, will give it), not as the source happens to be now
            g_entities.set_cbase(p.d, g_entities.cbase(p.s) ? g_entities.cbase(p.s) : content_hash(p.s));
            parts.push_back({ p.d, owner });
        }
        for (i32 sc = g_entities.first_child(p.s), dc = g_entities.first_child(p.d);
             sc != ENTITY_NONE && dc != ENTITY_NONE; sc = g_entities.next_sibling(sc), dc = g_entities.next_sibling(dc))
            st.push_back({ sc, dc, owner, child_src_owner });
    }
    for (const auto& pr : parts) {
        const i32 e = pr.first;
        const i32 par = g_entities.parent(e);
        g_entities.set_base(e, placement_of(g_entities.uid(par), g_entities.cbase(e)));
        base_add(g_entities.uid(e), pr.second);
    }
    parts.push_back({ root, ruid });
    for (const auto& pr : parts)
        for (u32 t = 0; t < g_comps.type_count(); ++t)
            if (g_comps.has(t, pr.first)) g_base_members.push_back({ g_entities.uid(pr.first), pr.second, t });
}
// An object made bare at runtime (world_create_object): a runtime uid, no baseline.
static void serial_object_made(i32 e) {
    g_entities.set_uid(e, UID_RUNTIME | g_uid_next++);
    g_entities.set_origin(e, 0);
    g_entities.set_base(e, 0);
}

// ---- the uid -> object map (built when serializing or deserializing) ----
static std::unordered_map<u64, i32> g_by_uid;
// A SAVE FROM BEFORE THE KEYS (world_set_uid_key_fn): every object's id as the path of names and the count alone would
// have made it, walked from the roots; where that differs from its id now (a keyed object, and everything under one), the
// old id is entered too, so the save's records and references find it. Only while a save is applied
// THE RENAMES (world_set_uid_alias_fn): an object's old name and count, when its game renamed it
static const char* (*g_uid_alias_fn)(int, int*) = nullptr;
static int uid_map_add_aliases() {
    if (!g_uid_alias_fn) return 0;
    int added = 0;
    for (u32 e = 1; e < g_entities.high_index(); ++e) {
        const i32 x = i32(e);
        if (!g_entities.is_object(x) || g_entities.is_ui(x) || (g_entities.uid(x) & UID_RUNTIME)) continue;
        const i32 p = g_entities.parent(x);
        if (p == EntityPool::ROOT) continue;            // (a root is never renamed: its id is its scene's)
        int k = 0;
        const char* old = g_uid_alias_fn(int(x), &k);
        if (!old || !*old || k < 0) continue;
        const u64 id = uid_named(g_entities.uid(p), old, u32(k));
        if (!g_by_uid.count(id)) { g_by_uid[id] = x; ++added; }
    }
    return added;
}
// A TAKEOVER (world_set_uid_takeover_fn): an object that carries what a GONE object's components held. Not a rename: the old id was another
// object, so it never goes into g_by_uid, where a removal, a copy, a detached type or a placement saved for that object would be done to
// this one. Kept apart, by old id and in entity order, and read in two places only: a saved reference to the gone object finds this one
// (links_entity_of), and the gone object's component records are laid on it (deserialize_world, 3a)
static const char* (*g_uid_takeover_fn)(int, int*) = nullptr;
static std::unordered_map<u64, i32> g_took_over;
static std::vector<std::pair<u64, i32>> g_took_over_order;
static void uid_takeovers_build() {
    g_took_over.clear();
    g_took_over_order.clear();
    if (!g_uid_takeover_fn) return;
    for (u32 e = 1; e < g_entities.high_index(); ++e) {
        const i32 x = i32(e);
        if (!g_entities.is_object(x) || g_entities.is_ui(x) || (g_entities.uid(x) & UID_RUNTIME)) continue;
        int k = 0;
        const char* old = g_uid_takeover_fn(int(x), &k);
        if (!old || !*old || k < 0) continue;
        const i32 p = g_entities.parent(x);
        u64 under = 0;                                    // a sibling's id: under the parent's id, or a root's under its scene's key
        if (p != EntityPool::ROOT) under = g_entities.uid(p);
        else { const auto o = g_owner_of.find(g_entities.uid(x)); if (o == g_owner_of.end()) continue; under = o->second; }
        const u64 id = uid_named(under, old, u32(k));
        if (g_by_uid.count(id) || g_owner_of.count(id)) continue;   // (that object is still in the build: nothing was taken over)
        if (g_took_over.emplace(id, x).second) g_took_over_order.push_back({ id, x });   // (two that claim one id: the first)
    }
}
static int uid_map_add_legacy() {
    if (!g_uid_key_fn) return 0;
    int added = 0;
    std::vector<std::pair<i32, u64>> st;             // (object, its old id)
    for (u32 e = 1; e < g_entities.high_index(); ++e)
        if (g_entities.is_object(i32(e)) && !g_entities.is_ui(i32(e)) && g_entities.parent(i32(e)) == EntityPool::ROOT)
            st.push_back({ i32(e), g_entities.uid(i32(e)) });   // (a root's id is made by name and count: unchanged)
    std::vector<std::pair<u32, u32>> seen;
    while (!st.empty()) {
        const auto [p, puid] = st.back();
        st.pop_back();
        seen.clear();
        for (i32 c = g_entities.first_child(p); c != ENTITY_NONE; c = g_entities.next_sibling(c)) {
            if (g_entities.is_ui(c) || (g_entities.uid(c) & UID_RUNTIME)) continue;   // (a copy made in play: its own ids)
            const u32 nm = g_entities.name_idx(c);
            u32 k = 0;
            for (auto& s : seen) if (s.first == nm) { k = ++s.second; break; }
            if (k == 0) seen.push_back({ nm, 0 });
            const u64 old = uid_named(puid, g_table.get_str(nm), k);
            if (old != g_entities.uid(c) && !g_by_uid.count(old)) { g_by_uid[old] = c; ++added; }
            st.push_back({ c, old });
        }
    }
    return added;
}
static void uid_map_build() {
    g_by_uid.clear();
    g_by_uid.reserve(usize(g_entities.object_count()) + 64);
    for (u32 e = 1; e < g_entities.high_index(); ++e)
        if (g_entities.is_object(i32(e)) && g_entities.uid(i32(e))) g_by_uid[g_entities.uid(i32(e))] = i32(e);
}
static void uid_map_add_subtree(i32 root) {
    std::vector<i32> st{ root };
    while (!st.empty()) {
        const i32 e = st.back(); st.pop_back();
        if (g_entities.uid(e)) g_by_uid[g_entities.uid(e)] = e;
        for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c)) st.push_back(c);
    }
}
static void uid_map_drop_subtree(i32 root) {
    std::vector<i32> st{ root };
    while (!st.empty()) {
        const i32 e = st.back(); st.pop_back();
        g_by_uid.erase(g_entities.uid(e));
        for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c)) st.push_back(c);
    }
}

// ---- the writer ----
struct VecW {
    std::vector<u8>& v;
    void bytes(const void* p, usize n) { const u8* b = static_cast<const u8*>(p); v.insert(v.end(), b, b + n); }
    void w8(u8 x) { v.push_back(x); }
    void w16(u16 x) { u8 b[2] = { u8(x), u8(x >> 8) }; bytes(b, 2); }
    void w32(u32 x) { u8 b[4] = { u8(x), u8(x >> 8), u8(x >> 16), u8(x >> 24) }; bytes(b, 4); }
    void w64(u64 x) { w32(u32(x)); w32(u32(x >> 32)); }
    void wstr(const char* s) { u32 n = u32(std::strlen(s)); if (n > 0xFFFF) n = 0xFFFF; w16(u16(n)); bytes(s, n); }
};
static std::vector<u8> g_ser;
static char g_ser_error[192] = "";
static void ser_fail(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    std::vsnprintf(g_ser_error, sizeof(g_ser_error), fmt, ap);
    va_end(ap);
}

struct SerStrings {
    std::vector<std::string> list;
    std::unordered_map<std::string, u32> index;
    u32 add(const char* s) {
        auto it = index.find(s);
        if (it != index.end()) return it->second;
        const u32 i = u32(list.size());
        list.emplace_back(s); index.emplace(list.back(), i);
        return i;
    }
};
static u64 links_uid_of(i32 e, void*) { return g_entities.is_object(e) ? g_entities.uid(e) : 0; }
static u32 links_str_out(i32 idx, void* ctx) { return static_cast<SerStrings*>(ctx)->add(g_table.get_str(u32(idx))); }

static int serialize_world() {
    g_ser.clear();
    g_ser_error[0] = 0;
    SerStrings strs;
    std::vector<u8> body;
    VecW w{ body };
    // which owners are still there: the loaded scenes, and every live object (copy roots)
    std::unordered_set<u64> owners, live;
    for (int s = 0; s < g_loaded_count; ++s) owners.insert(scene_key(g_loaded[s].id));
    std::vector<i32> objs;                          // the world band, DFS order
    {
        const u32 n = g_entities.traverse(g_dfs, ENTITY_CAP);
        for (u32 i = 0; i < n; ++i) if (!g_entities.is_ui(g_dfs[i])) objs.push_back(g_dfs[i]);
    }
    // an object made without the engine's calls (EntityPool::create directly) has no stable id:
    // it is a bare object, made in play
    for (i32 e : objs) if (!g_entities.uid(e)) serial_object_made(e);
    // (sized up front: at 120k objects the rehashing of these sets was a third of a save; docs/scale.md)
    live.reserve(objs.size() + 16); owners.reserve(objs.size() + usize(g_loaded_count) + 16);
    for (i32 e : objs) { live.insert(g_entities.uid(e)); owners.insert(g_entities.uid(e)); }
    uid_map_build();
    // ORPHANS: a part of a copy whose copy is gone (a crate out of a ship since destroyed) cannot be
    // made again with its copy. The topmost such part is made on its own from here on — a copy of
    // the part it copies, which gives it and everything under it the ids they have now — and what
    // its copy built of it is owned by it instead. Ordered by its old copy's making.
    std::unordered_map<i32, u64> orphan_order;
    // only a PART OF A COPY can be an orphan (dead_owner below is 0 for anything else): a world with
    // none (every object a scene's, a copy's root or bare) skips the pass and its maps entirely
    bool any_part = false;
    for (i32 e : objs) if (g_entities.base(e) != 0 && g_entities.origin(e)) { any_part = true; break; }
    if (any_part) {
        std::unordered_map<u64, u64> owner_of;
        owner_of.reserve(g_base_objects.size() + 16);
        for (const BaseObject& b : g_base_objects) owner_of[b.uid] = b.owner;
        auto dead_owner = [&](i32 e) -> u64 {
            if (g_entities.base(e) == 0 || !g_entities.origin(e)) return 0;   // a root, a bare or a scene object
            const auto o = owner_of.find(g_entities.uid(e));
            return (o != owner_of.end() && (o->second & UID_RUNTIME) && !live.count(o->second)) ? o->second : 0;
        };
        std::unordered_map<u64, u64> new_owner;                       // part uid -> its orphan top
        for (i32 e : objs) {
            const u64 dead = dead_owner(e);
            if (!dead) continue;
            const i32 p = g_entities.parent(e);
            if (p != EntityPool::ROOT && dead_owner(p) == dead) continue;   // under an orphan of the same copy: comes with it
            orphan_order[e] = dead;
            const u64 top = g_entities.uid(e);
            std::vector<i32> st{ e };
            while (!st.empty()) {
                const i32 x = st.back(); st.pop_back();
                if (x != e) new_owner[g_entities.uid(x)] = top;
                for (i32 c = g_entities.first_child(x); c != ENTITY_NONE; c = g_entities.next_sibling(c)) st.push_back(c);
            }
        }
        for (const auto& o : orphan_order) {
            g_entities.set_base(o.first, 0);                          // a copy of its own from here on
            g_origin_of[g_entities.uid(o.first)] = g_entities.origin(o.first);
            owners.insert(g_entities.uid(o.first));
        }
        for (BaseObject& b : g_base_objects) { const auto n = new_owner.find(b.uid); if (n != new_owner.end()) { b.owner = n->second; g_owner_of[b.uid] = b.owner; } }
        for (BaseMember& b : g_base_members) {
            const auto n = new_owner.find(b.uid);
            if (n != new_owner.end()) b.owner = n->second;
            else if (orphan_order.count(g_by_uid.count(b.uid) ? g_by_uid[b.uid] : -1)) b.owner = b.uid;   // the orphan's own components
        }
    }
#ifndef __EMSCRIPTEN__   // (a native debugging aid: getenv in the web build pulls in Emscripten's ENV, which the shells define)
    if (const char* dbg = std::getenv("BLISS_SERIAL_DEBUG")) {          // a uid (hex): what the serializer knows of it
        const u64 want = std::strtoull(dbg, nullptr, 16);
        for (const BaseObject& b : g_base_objects) if (b.uid == want) std::printf("[serial] %016llx built, owner %016llx (%s)\n", (unsigned long long)b.uid, (unsigned long long)b.owner, live.count(b.owner) ? "live" : "gone");
        const auto it = g_by_uid.find(want);
        if (it != g_by_uid.end()) std::printf("[serial] %016llx is %s, base %016llx origin %016llx\n", (unsigned long long)want, g_table.get_str(g_entities.name_idx(it->second)), (unsigned long long)g_entities.base(it->second), (unsigned long long)g_entities.origin(it->second));
    }
#endif
    // prune what no owner holds any more (destroyed copies, unloaded scenes)
    g_base_objects.erase(std::remove_if(g_base_objects.begin(), g_base_objects.end(),
        [&](const BaseObject& b) { return !owners.count(b.owner); }), g_base_objects.end());
    g_base_members.erase(std::remove_if(g_base_members.begin(), g_base_members.end(),
        [&](const BaseMember& b) { return !owners.count(b.owner); }), g_base_members.end());
    owner_index_rebuild();

    // removed
    std::vector<u64> removed;
    for (const BaseObject& b : g_base_objects) if (!live.count(b.uid)) removed.push_back(b.uid);
    w.w32(u32(removed.size()));
    for (u64 u : removed) w.w64(u);
    // A COPY OF A COPY whose source has been destroyed since: made, on a load, from what that
    // source was a copy of (and so on up), the nearest thing a fresh world will have
    {
        std::unordered_set<u64> built;                  // filled the first time a copy's root needs it
        bool built_ready = false;
        std::unordered_map<u64, u64> keep;
        for (i32 e : objs) {
            u64 o = g_entities.origin(e);
            if (!o || g_entities.base(e) != 0) continue;  // roots (and orphans) only: a part is made with its copy
            if (!built_ready) {
                built.reserve(g_base_objects.size() + 16);
                for (const BaseObject& b : g_base_objects) built.insert(b.uid);
                built_ready = true;
            }
            for (int guard = 0; guard < 64 && o && !live.count(o) && !built.count(o); ++guard) {
                const auto it = g_origin_of.find(o);
                o = it == g_origin_of.end() ? 0 : it->second;
            }
            if (o) g_entities.set_origin(e, o);
            keep[g_entities.uid(e)] = g_entities.origin(e);
        }
        g_origin_of.swap(keep);                          // only the live copies' are needed from here on
    }
    // spawned: copies' roots and bare objects, in the order they were made (their runtime uids)
    std::vector<i32> spawned;
    for (i32 e : objs) if (g_entities.base(e) == 0) spawned.push_back(e);   // copies' roots, orphans, bare objects
    auto made = [&](i32 e) { const auto o = orphan_order.find(e); return o != orphan_order.end() ? o->second : g_entities.uid(e); };
    std::stable_sort(spawned.begin(), spawned.end(), [&](i32 a, i32 b) { return made(a) < made(b); });
    // each with its MANIFEST: the parts it has (a load's copy, made from the source as built, takes
    // off the rest)
    std::unordered_map<u64, std::vector<u64>> manifest;
    for (const BaseObject& b : g_base_objects) manifest[b.owner].push_back(b.uid);   // (a scene's key is never a spawned uid)
    w.w32(u32(spawned.size()));
    for (i32 e : spawned) {
        w.w64(g_entities.uid(e)); w.w64(g_entities.origin(e));
        const auto m = manifest.find(g_entities.uid(e));
        const u32 n = m == manifest.end() ? 0 : u32(m->second.size());
        w.w32(n);
        for (u32 k = 0; k < n; ++k) w.w64(m->second[k]);
    }
    // placed
    std::vector<i32> placed;
    for (i32 e : objs) if (g_entities.base(e) == 0 || placement_hash(e) != g_entities.base(e)) placed.push_back(e);
    w.w32(u32(placed.size()));
    for (i32 e : placed) {
        const i32 p = g_entities.parent(e);
        w.w64(g_entities.uid(e));
        w.w64(p == EntityPool::ROOT ? 0 : g_entities.uid(p));
        w.w8(g_entities.active_self(e) ? 1 : 0);
        w.w32(strs.add(g_table.get_str(g_entities.name_idx(e))));
        const Transform& t = g_entities.local(e);
        const i64 raw[8] = { t.pos.x.raw, t.pos.y.raw, t.pos.z.raw, t.rot.x.raw, t.rot.y.raw, t.rot.z.raw, t.rot.w.raw, t.scale.raw };
        for (i64 r : raw) w.w64(u64(r));
    }
    // components
    SerialLinks links;
    links.uid_of = &links_uid_of;
    links.str_out = &links_str_out;
    links.ctx = &strs;
    std::vector<u8> rec;
    // the built members BY TYPE, in their order (one pass; scanning every member once a type was
    // types x members, 8M steps at 120k objects)
    std::vector<std::vector<u32>> members_of(g_comps.type_count());
    for (u32 k = 0; k < u32(g_base_members.size()); ++k)
        if (g_base_members[k].type < members_of.size()) members_of[g_base_members[k].type].push_back(k);
    u16 ntypes = 0;
    const usize ntypes_at = body.size();
    w.w16(0);
    for (u32 t = 0; t < g_comps.type_count(); ++t) {
        const ComponentTypeDef& d = g_comps.type(t);
        const SerialDescription* sd = d.serial;
        std::vector<u32> keep;                        // instance indices to write
        const bool fields = sd && sd->kept_count() > 0;
        std::unordered_set<u64> built_here;           // (a type with no fields) the uids built with one
        if (!fields) {
            built_here.reserve(members_of[t].size() + 16);
            for (u32 k : members_of[t]) built_here.insert(g_base_members[k].uid);
        }
        for (u32 i = 0; i < g_comps.instance_count(t); ++i) {
            const i32 e = g_comps.instance_entity(t, i);
            if (g_entities.is_ui(e)) continue;
            // nothing serialized in it: written only if it was attached since its object was built
            if (!fields) { if (!built_here.count(g_entities.uid(e))) keep.push_back(i); continue; }
            const u64 base = g_comps.instance_base(t, i);
            const u64 now = sd ? ser_state_hash(t, e, g_comps.instance_state_c(t, i)) : 1;
            if (base == 0 || base != now) keep.push_back(i);
        }
        // ...and a STORED room's (physics residency): written from its record, as the pools' are
        std::vector<std::pair<i32, std::vector<u8>>> keep_stored;     // (copied: a room's bytes leave wasm again)
        residency_each_stored(t, [&](i32 e, const u8* st, u64 base) {
            if (g_entities.is_ui(e)) return;
            const usize ss = d.state_size;
            if (!fields) { if (!built_here.count(g_entities.uid(e))) keep_stored.push_back({ e, std::vector<u8>(st, st + ss) }); return; }
            const u64 now = sd ? ser_state_hash(t, e, st) : 1;
            if (base == 0 || base != now) keep_stored.push_back({ e, std::vector<u8>(st, st + ss) });
        });
        // DETACHED: built instances whose object is still there and no longer has one (in a pool or
        // in its room's record)
        std::vector<u64> detached;
        for (u32 k : members_of[t]) {
            const BaseMember& b = g_base_members[k];
            const auto m = g_by_uid.find(b.uid);
            if (m != g_by_uid.end() && !g_comps.has(t, m->second) && !residency_has_stored(m->second, t)) detached.push_back(b.uid);
        }
        if (keep.empty() && keep_stored.empty() && detached.empty()) continue;
        ++ntypes;
        w.wstr(d.name);
        w.w32(sd ? sd->version : 0);
        const u32 nf = sd ? sd->kept_count() : 0;
        w.w16(u16(nf));
        if (sd) for (u32 f = 0; f < sd->field_count; ++f) {
            const SerialField& sf = sd->fields[f];
            if (!(sf.flags & SER_KEEP)) continue;
            w.wstr(sf.name);
            w.w32(serial_packed_size(sf));
            w.w8(sf.flags);
        }
        const u32 rsize = sd ? sd->packed_size() : 0;
        w.w32(rsize);
        w.w32(u32(detached.size()));
        for (u64 u : detached) w.w64(u);
        w.w32(u32(keep.size() + keep_stored.size()));
        rec.assign(rsize, 0);
        for (u32 i : keep) {
            w.w64(g_entities.uid(g_comps.instance_entity(t, i)));
            if (sd && rsize) serial_pack(rec.data(), static_cast<const u8*>(g_comps.instance_state(t, i)), *sd, links);
            w.bytes(rec.data(), rsize);
        }
        for (const auto& ks : keep_stored) {
            w.w64(g_entities.uid(ks.first));
            if (sd && rsize) serial_pack(rec.data(), ks.second.data(), *sd, links);
            w.bytes(rec.data(), rsize);
        }
    }
    body[ntypes_at] = u8(ntypes); body[ntypes_at + 1] = u8(ntypes >> 8);
    // the file: header, scenes, strings, then the body (whose string indices the list resolves)
    VecW o{ g_ser };
    o.w32(SER_MAGIC); o.w16(g_uid_key_fn ? SER_FORMAT_KEYED : u16(1));
    o.w64(g_engine.current_tick());
    o.w64(g_uid_next);
    o.w16(u16(g_loaded_count));
    for (int s = 0; s < g_loaded_count; ++s) o.wstr(g_loaded[s].id);
    o.w32(u32(strs.list.size()));
    for (const std::string& s : strs.list) o.wstr(s.c_str());
    o.bytes(body.data(), body.size());
    // PHYSICS RESIDENCY (only when on: a save without it is what it was): the resident set and the grace counts
    {
        const auto rr = residency_save_rooms();
        if (!rr.empty()) {
            o.w32(0x44535252u);                         // 'RRSD'
            o.w32(u32(rr.size()));
            for (const auto& x : rr) { o.w64(x.uid); o.w8(x.stored); o.w32(x.outside); }
        }
    }
    // the zero runs packed (SER_PACKED_MAGIC)
    {
        std::vector<u8> packed;
        res_pack(g_ser, packed);
        const u32 raw = u32(g_ser.size()), magic = SER_PACKED_MAGIC;
        g_ser.resize(8 + packed.size());
        std::memcpy(g_ser.data(), &magic, 4); std::memcpy(g_ser.data() + 4, &raw, 4);
        std::memcpy(g_ser.data() + 8, packed.data(), packed.size());
    }
    return int(g_ser.size());
}

// ---- the reader: one parse, checked; then applied ----
struct SerType {
    std::string name;
    int cur = -1;                                 // this build's type, -1 = gone
    u32 version = 0, rsize = 0;
    std::vector<SavedField> fields;
    std::vector<u64> detached;
    std::vector<std::pair<u64, u32>> recs;        // (uid, offset of the record in the data)
};
struct SerPlace { u64 uid, parent; u8 active; u32 name; Transform t; };
struct SerData {
    u16 format = 1;                                   // (SER_FORMAT_KEYED: its ids may be the game's keys)
    u64 tick = 0, uid_next = 1;
    std::vector<std::string> scenes, strs;
    std::vector<u64> removed;
    std::vector<std::pair<u64, u64>> spawned;     // (uid, origin)
    std::vector<std::vector<u64>> manifests;      // per spawned: the parts it has
    std::vector<SerPlace> placed;
    std::vector<SerType> types;
    std::vector<ResSaveRoom> residency;              // (a residency section at the end, when the save has one)
    std::vector<u8> unpacked;                         // a packed save's bytes, unpacked ('BSVZ')
    const u8* base = nullptr;                         // the bytes the records' offsets are into (the data, or unpacked)
};
static bool ser_parse(const u8* data, u32 len, SerData& out) {
    g_ser_error[0] = 0;
    out.base = data;
    if (len >= 8) {
        u32 magic, raw; std::memcpy(&magic, data, 4); std::memcpy(&raw, data + 4, 4);
        if (magic == SER_PACKED_MAGIC) {
            if (raw > 512u * 1024 * 1024 || !res_unpack(data + 8, len - 8, out.unpacked, raw) || out.unpacked.size() != raw) {
                ser_fail("truncated (packed)"); return false;
            }
            data = out.unpacked.data(); len = raw; out.base = data;
        }
    }
    ByteR r(data, len);
    auto rs = [&](std::string& s) { const u32 n = r.r16(); if (!r.avail(n)) { s.clear(); return; } s.assign(reinterpret_cast<const char*>(r.p + r.pos), n); r.pos += n; };
    if (r.r32() != SER_MAGIC) { ser_fail("not a serialized world"); return false; }
    const u16 fmt = r.r16();
    if (fmt > SER_FORMAT) { ser_fail("made by a newer build (format %u)", unsigned(fmt)); return false; }
    out.format = fmt;
    out.tick = r.r64(); out.uid_next = r.r64();
    const u16 ns = r.r16();
    out.scenes.resize(ns);
    for (auto& s : out.scenes) rs(s);
    const u32 nstr = r.r32();
    if (!r.ok || nstr > len) { ser_fail("truncated (strings)"); return false; }
    out.strs.resize(nstr);
    for (auto& s : out.strs) rs(s);
    const u32 nrem = r.r32();
    if (!r.ok || !r.avail(nrem * 8)) { ser_fail("truncated (removed)"); return false; }
    out.removed.resize(nrem);
    for (auto& u : out.removed) u = r.r64();
    const u32 nsp = r.r32();
    if (!r.ok || !r.avail(nsp * 20)) { ser_fail("truncated (spawned)"); return false; }
    out.spawned.resize(nsp);
    out.manifests.resize(nsp);
    for (u32 i = 0; i < nsp; ++i) {
        out.spawned[i].first = r.r64(); out.spawned[i].second = r.r64();
        const u32 n = r.r32();
        if (!r.ok || !r.avail(n * 8)) { ser_fail("truncated (a manifest)"); return false; }
        out.manifests[i].resize(n);
        for (auto& u : out.manifests[i]) u = r.r64();
    }
    const u32 npl = r.r32();
    if (!r.ok || !r.avail(npl * (8 + 8 + 1 + 4 + 64))) { ser_fail("truncated (placements)"); return false; }
    out.placed.resize(npl);
    for (auto& p : out.placed) {
        p.uid = r.r64(); p.parent = r.r64(); p.active = r.r8(); p.name = r.r32();
        p.t.pos.x.raw = r.ri64(); p.t.pos.y.raw = r.ri64(); p.t.pos.z.raw = r.ri64();
        p.t.rot.x.raw = r.ri64(); p.t.rot.y.raw = r.ri64(); p.t.rot.z.raw = r.ri64(); p.t.rot.w.raw = r.ri64();
        p.t.scale.raw = r.ri64();
        if (p.name >= nstr) { ser_fail("a name outside the string list"); return false; }
    }
    const u16 nt = r.r16();
    out.types.resize(nt);
    for (SerType& T : out.types) {
        rs(T.name);
        T.version = r.r32();
        const u16 nf = r.r16();
        u32 at = 0;
        for (u16 f = 0; f < nf; ++f) {
            std::string fname; rs(fname);
            SavedField sf{};
            std::snprintf(sf.name, sizeof(sf.name), "%s", fname.c_str());
            sf.size = r.r32(); sf.flags = r.r8(); sf.at = at;
            at += sf.size;
            T.fields.push_back(sf);
        }
        T.rsize = r.r32();
        if (!r.ok || at != T.rsize) { ser_fail("type %s: its fields and its records disagree", T.name.c_str()); return false; }
        const u32 nd = r.r32();
        if (!r.ok || !r.avail(nd * 8)) { ser_fail("truncated (%s detached)", T.name.c_str()); return false; }
        T.detached.resize(nd);
        for (auto& u : T.detached) u = r.r64();
        const u32 nr = r.r32();
        if (!r.ok || !r.avail(u32(u64(nr) * (8 + T.rsize) > len ? len + 1 : nr * (8 + T.rsize)))) { ser_fail("truncated (%s)", T.name.c_str()); return false; }
        T.recs.resize(nr);
        for (auto& rc : T.recs) { rc.first = r.r64(); rc.second = r.pos; r.pos += T.rsize; }
        T.cur = g_comps.find_type(T.name.c_str());
    }
    if (!r.ok) { ser_fail("truncated"); return false; }
    if (r.pos + 8 <= r.len && r.r32() == 0x44535252u) {
        const u32 nr = r.r32();
        if (!r.ok || !r.avail(u32(u64(nr) * 13 > len ? len + 1 : nr * 13))) { ser_fail("truncated (residency)"); return false; }
        for (u32 k = 0; k < nr; ++k) { ResSaveRoom x; x.uid = r.r64(); x.stored = r.r8(); x.outside = r.r32(); out.residency.push_back(x); }
    }
    return true;
}

struct LoadLinks { const SerData* d; };
static i32 links_entity_of(u64 uid, void*) {
    if (const auto it = g_by_uid.find(uid); it != g_by_uid.end()) return it->second;
    const auto to = g_took_over.find(uid);                // (a reference to an object another took over)
    return to == g_took_over.end() ? -1 : to->second;
}
static i32 links_str_in(u32 li, void* ctx) {
    const SerData* d = static_cast<const SerData*>(ctx);
    return li < d->strs.size() ? i32(g_table.add_str(d->strs[li].c_str())) : 0;
}

// Lay `data` over the world (freshly built from the scenes it names). False: g_ser_error says why.
static bool deserialize_world(const u8* data, u32 len) {
    SerData D;
    if (!ser_parse(data, len, D)) return false;
    data = D.base;                                      // (a packed save: its bytes unpacked, which the offsets are into)
    for (const std::string& s : D.scenes)
        if (loaded_find(s.c_str()) < 0) { ser_fail("made in a world with the scene \"%s\", which is not loaded", s.c_str()); return false; }
    uid_map_build();
    g_took_over.clear();
    g_took_over_order.clear();
    if (D.format < SER_FORMAT_KEYED) uid_map_add_legacy();   // (a save from before the game's keys: its ids found too)
    uid_map_add_aliases();                                    // (a save from before a rename: the old ids, every format)
    // the records by object, for applying a copy's as soon as it exists
    struct Rec { u32 type; u32 at; };
    std::unordered_map<u64, std::vector<Rec>> recs_of;
    for (u32 k = 0; k < D.types.size(); ++k)
        for (const auto& rc : D.types[k].recs) recs_of[rc.first].push_back({ k, rc.second });
    SerialLinks links;
    links.entity_of = &links_entity_of;
    links.str_in = &links_str_in;
    links.ctx = &D;
    struct Mig { u32 t; i32 e; u32 k; u32 at; };
    std::vector<Mig> migs;
    // apply one object's records: attach what it lacks, lay the fields over the build's
    // (of: the types a takeover lays, or null for all)
    auto apply_object = [&](u64 uid, i32 e, const std::unordered_set<u32>* of) {
        const auto it = recs_of.find(uid);
        if (it == recs_of.end()) return;
        for (const Rec& rc : it->second) {
            const SerType& T = D.types[rc.type];
            if (T.cur < 0) continue;                                      // a type this build no longer has
            const u32 t = u32(T.cur);
            if (of && !of->count(t)) continue;
            if (!g_comps.has(t, e)) {
                if (u8* rs = residency_stored_state(e, t)) {             // its room is stored: into the record
                    const SerialDescription* sdr = g_comps.type(t).serial;
                    if (sdr && T.rsize) serial_unpack(rs, *sdr, data + rc.at, T.rsize, T.fields.data(), u32(T.fields.size()), links);
                    if (sdr && sdr->migrate && T.version != sdr->version)
                        std::printf("[bliss] deserialize: a stored room's %s needs a migration - it is applied when the room loads\n", T.name.c_str());
                    continue;
                }
            }
            if (!g_comps.has(t, e) && g_comps.attach(t, e) < 0) {
                std::printf("[bliss] deserialize: %s could not be attached again (pool full?)\n", T.name.c_str());
                continue;
            }
            const SerialDescription* sd = g_comps.type(t).serial;
            u8* st = static_cast<u8*>(g_comps.state(t, e));
            if (sd && st && T.rsize)
                serial_unpack(st, *sd, data + rc.at, T.rsize, T.fields.data(), u32(T.fields.size()), links);
            if (sd && sd->migrate && T.version != sd->version) migs.push_back({ t, e, rc.type, rc.at });
        }
    };
    // 1. the copies and bare objects, in the order they were made (a later copy may be a copy of
    //    an earlier one), each made from its source as the build has it
    for (size_t si = 0; si < D.spawned.size(); ++si) {
        const auto& sp = D.spawned[si];
        if (!sp.first) continue;
        i32 e = -1;
        if (sp.second) {
            const auto src = g_by_uid.find(sp.second);
            if (src == g_by_uid.end()) {                 // its source is gone from the build: it cannot be made
                std::printf("[bliss] deserialize: a copy of %016llx, which this build no longer has, is left out\n", (unsigned long long)sp.second);
                continue;
            }
            e = instantiate_subtree(src->second, EntityPool::ROOT);
            if (e < 0) { ser_fail("the world is full (a copy could not be made)"); return false; }
            serial_copy_made(e, src->second, sp.first);
            // the manifest: a part the source AS BUILT gives that this copy never had comes off
            std::unordered_set<u64> has(D.manifests[si].begin(), D.manifests[si].end());
            std::unordered_set<u64> gone;
            std::vector<i32> walk;
            for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c)) walk.push_back(c);
            while (!walk.empty()) {
                const i32 x = walk.back(); walk.pop_back();
                if (!has.count(g_entities.uid(x))) {
                    std::vector<i32> sub{ x };
                    while (!sub.empty()) { const i32 y = sub.back(); sub.pop_back(); gone.insert(g_entities.uid(y));
                        for (i32 c = g_entities.first_child(y); c != ENTITY_NONE; c = g_entities.next_sibling(c)) sub.push_back(c); }
                    bliss_object_destroy(x);
                    continue;
                }
                for (i32 c = g_entities.first_child(x); c != ENTITY_NONE; c = g_entities.next_sibling(c)) walk.push_back(c);
            }
            if (!gone.empty()) {
                g_base_objects.erase(std::remove_if(g_base_objects.begin(), g_base_objects.end(), [&](const BaseObject& b) { return gone.count(b.uid) > 0; }), g_base_objects.end());
                for (u64 u : gone) g_owner_of.erase(u);
                g_base_members.erase(std::remove_if(g_base_members.begin(), g_base_members.end(), [&](const BaseMember& b) { return gone.count(b.uid) > 0; }), g_base_members.end());
            }
        } else {
            e = g_entities.create(EntityPool::ROOT);
            if (e < 0) { ser_fail("the world is full (an object could not be made)"); return false; }
            g_entities.set_uid(e, sp.first);
            g_entities.set_base(e, 0);
        }
        uid_map_add_subtree(e);
    }
    // 2. what was taken off since it was built — by the scenes, or as a copy — and what was removed
    //    (after the copies: a copy's source may be something removed since)
    for (const SerType& T : D.types) {
        if (T.cur < 0) continue;
        for (u64 u : T.detached) { const auto it = g_by_uid.find(u);
            if (it != g_by_uid.end() && !residency_drop_entry(it->second, u32(T.cur))) g_comps.detach(u32(T.cur), it->second); }
    }
    for (u64 u : D.removed) {
        const auto it = g_by_uid.find(u);
        if (it == g_by_uid.end() || !g_entities.is_object(it->second)) continue;
        const i32 e = it->second;
        uid_map_drop_subtree(e);
        bliss_object_destroy(e);
    }
    // 3a. what was taken over: a gone object's component records on the object that carries them now -- never a type the save has under
    //     one of that object's own ids (its own wins), nor one it does not have (nothing is attached). After 1 and 2, so an object the
    //     save removed takes nothing over; before 3, whose references may name the gone object
    uid_takeovers_build();
    std::unordered_set<u64> took_body;                    // (whose RigidBody came this way: 5c leaves its last pose)
    if (!g_took_over_order.empty()) {
        std::unordered_map<i32, std::unordered_set<u32>> own;
        for (const auto& r : recs_of)
            if (const auto b = g_by_uid.find(r.first); b != g_by_uid.end())
                for (const Rec& rc : r.second) if (D.types[rc.type].cur >= 0) own[b->second].insert(u32(D.types[rc.type].cur));
        for (const auto& [old, e] : g_took_over_order) {
            const auto it = recs_of.find(old);
            if (it == recs_of.end()) continue;
            std::unordered_set<u32> lay;
            for (const Rec& rc : it->second) {
                const i32 cur = D.types[rc.type].cur;
                if (cur < 0 || own[e].count(u32(cur))) continue;
                if (!g_comps.has(u32(cur), e) && !residency_has_stored(e, u32(cur))) continue;
                lay.insert(u32(cur));
                if (cur == T_RIGIDBODY) took_body.insert(g_entities.uid(e));
            }
            apply_object(old, e, &lay);
        }
    }
    // 3. every object there now: the fields laid over, object ids resolving to objects that exist
    {
        std::vector<std::pair<u64, i32>> all(g_by_uid.begin(), g_by_uid.end());
        std::sort(all.begin(), all.end(), [](const auto& x, const auto& y) { return x.second != y.second ? x.second < y.second : x.first < y.first; });   // a deterministic order
        for (const auto& b : all) apply_object(b.first, b.second, nullptr);
    }
    // 4. placements: parent first (the data is in tree order), then transform, flag, name
    for (const SerPlace& p : D.placed) {
        if (!p.uid) continue;
        const auto it = g_by_uid.find(p.uid);
        if (it == g_by_uid.end()) continue;
        const i32 e = it->second;
        i32 parent = EntityPool::ROOT;
        if (p.parent) { const auto pi = g_by_uid.find(p.parent); if (pi != g_by_uid.end()) parent = pi->second; else parent = g_entities.parent(e); }
        if (g_entities.parent(e) != parent) g_entities.reparent(e, parent);
        g_entities.local(e) = p.t;
        g_entities.set_active(e, p.active != 0);
        g_entities.set_name_idx(e, g_table.add_str(D.strs[p.name].c_str()));
    }
    // 5. migrations, with the whole world back
    for (const Mig& m : migs) {
        const SerType& T = D.types[m.k];
        SavedState old;
        old.version = T.version; old.bytes = data + m.at; old.size = T.rsize;
        old.fields = T.fields.data(); old.field_count = u32(T.fields.size());
        if (void* st = g_comps.state(m.t, m.e)) g_comps.type(m.t).serial->migrate(m.e, st, old);
    }
    // 5b. contact lists (Collider.contacts, saved since 2026-11-26) in their canonical form: a
    //     contact with an object that did not come back is gone, and an empty slot is 0 (an
    //     id the save wrote as "none" reads back as -1)
    if (T_COLLIDER >= 0)
        for (u32 i = 0; i < g_comps.instance_count(u32(T_COLLIDER)); ++i) {
            auto* c = static_cast<ColliderState*>(g_comps.instance_state(u32(T_COLLIDER), i));
            i32 kept = 0;
            for (i32 k = 0; k < c->contact_count && k < i32(COLLIDER_MAX_CONTACTS); ++k)
                if (c->contacts[k] > 0) c->contacts[kept++] = c->contacts[k];
            for (i32 k = kept; k < i32(COLLIDER_MAX_CONTACTS); ++k) c->contacts[k] = 0;
            c->contact_count = kept;
        }
    if (T_COLLIDER >= 0)                                 // ...and a stored room's, in its record
        residency_each_stored(u32(T_COLLIDER), [](i32, u8* st, u64) {
            auto* c = reinterpret_cast<ColliderState*>(st);
            ColliderState tmp; std::memcpy(&tmp, c, sizeof tmp);
            i32 kept = 0;
            for (i32 k = 0; k < tmp.contact_count && k < i32(COLLIDER_MAX_CONTACTS); ++k)
                if (tmp.contacts[k] > 0) tmp.contacts[kept++] = tmp.contacts[k];
            for (i32 k = kept; k < i32(COLLIDER_MAX_CONTACTS); ++k) tmp.contacts[k] = 0;
            tmp.contact_count = kept;
            std::memcpy(c, &tmp, sizeof tmp);
        }, true);                                        // (kept in wasm: residency_redigest takes their digests and sends them out)
    // 5c. a resting body's last pose, predicted (ser_state_hash): every body the save wrote no record for
    //     takes its last pose from its pose (in the pools, and in a stored room's record)
    if (T_RIGIDBODY >= 0) {
        std::unordered_set<u64> written;
        for (const SerType& T : D.types) if (T.cur == T_RIGIDBODY) for (const auto& rc : T.recs) written.insert(rc.first);
        written.insert(took_body.begin(), took_body.end());
        const u32 TR = u32(T_RIGIDBODY);
        for (u32 i = 0, n = g_comps.instance_count(TR); i < n; ++i) {
            const i32 e = g_comps.instance_entity(TR, i);
            if (written.count(g_entities.uid(e))) continue;
            auto* r = static_cast<RigidBodyState*>(g_comps.instance_state(TR, i));
            RigidBodyState c; std::memcpy(&c, r, sizeof c);
            if (rb_last_from_pose(e, &c)) std::memcpy(r, &c, sizeof c);
        }
        std::vector<i32> fix;                            // a stored room's: found from copies, written only where needed
        residency_each_stored(TR, [&](i32 e, const u8* st, u64) {
            if (written.count(g_entities.uid(e))) return;
            RigidBodyState c; std::memcpy(&c, st, sizeof c);
            if (rb_last_from_pose(e, &c)) fix.push_back(e);
        });
        for (i32 e : fix)
            residency_stored_edit(e, TR, sizeof(RigidBodyState), [&](void* p) { rb_last_from_pose(e, static_cast<RigidBodyState*>(p)); });
    }
    residency_redigest();                               // the stored rooms' digests from their bytes now
    residency_save_apply(D.residency);                  // the rooms resident at the save, back in the pools, in canonical order
    if (D.uid_next > g_uid_next) g_uid_next = D.uid_next;
    g_entities.update_world();
    cache_world_floats(true);
    render_lists_clear();
    g_engine.set_sim_tick(D.tick);
    return true;
}

// ---- a deserialize waits for the start of the next frame (bliss_frame), like a snapshot restore:
// the world cannot be rebuilt from inside one of its own hooks ----
static std::vector<u8> g_deser;
static bool g_deser_pending = false;
static int g_deser_status = 0;            // 0 none / pending, 1 applied, -1 refused
static void deserialize_pending() {
    if (!g_deser_pending) return;
    // A LOAD WAITS FOR ITS SCENE (2026-11-28, the co-op soak: a quick load gave the house as
    // built). A game loads by world_scene_go then world_deserialize, in one frame; a shell that
    // fetches the scene builds it frames later, so the bytes were laid over the OLD world at the
    // next frame and the new build then replaced them. Requests made before it — still pending,
    // or taken and not yet settled — are performed first.
    if (scene_requests_outstanding()) return;
    g_deser_pending = false;
    // A SAVE IS LAID ONLY OVER A WORLD BUILT AFRESH (2026-12-04, late-join's soak A: 21 books moved after a
    // quick save came back where they had been moved). A save holds only what differs from the world AS
    // BUILT; laid over a world that has run since, everything changed since the save that the save does not
    // name (a book untouched at the save, dropped after it) keeps its change, silently. That happens when the
    // load's world_scene_go did not build (the shell's fetch or build failed, or no scene was asked). Refused,
    // loudly: the game says the load failed, the world is as it was.
    if (g_world_ran) {
        g_deser_status = -1;
        ser_fail("the world was not built again for the load (its scene failed to load?): nothing loaded");
        std::printf("[bliss] deserialize refused: %s\n", g_ser_error);
        g_deser.clear(); g_deser.shrink_to_fit();
        return;
    }
    g_deser_status = deserialize_world(g_deser.data(), u32(g_deser.size())) ? 1 : -1;
    ++g_view_epoch;
    if (g_deser_status < 0) std::printf("[bliss] deserialize refused: %s\n", g_ser_error);
    g_deser.clear(); g_deser.shrink_to_fit();
}

BLISS_EXPORT int bliss_serialize() { return serialize_world(); }
BLISS_EXPORT const u8* bliss_serialized() { return g_ser.data(); }
BLISS_EXPORT int bliss_deserialize_now(const u8* data, int len) { return (data && len > 0 && deserialize_world(data, u32(len))) ? 1 : 0; }
BLISS_EXPORT const char* bliss_serial_error() { return g_ser_error; }

// WHAT FILLS A SAVE (2026-12-04, the lead: the re-cut house's quick saves are 11.8-13.7 MB): a save's
// sections and, per component type, its records' bytes and, per field, how many records hold something
// other than zero there. Printed (a page sees it on the console). data == null: the last save written.
// Returns the bytes the save would be with its zero runs packed (the residency records' packing).
BLISS_EXPORT int bliss_serial_breakdown(const u8* data, int len) {
    if (!data) { data = g_ser.data(); len = int(g_ser.size()); }
    SerData D;
    if (len <= 0 || !ser_parse(data, u32(len), D)) { std::printf("[bliss] save breakdown: not a save (%s)\n", g_ser_error); return -1; }
    const int file_len = len;
    if (!D.unpacked.empty()) { data = D.unpacked.data(); len = int(D.unpacked.size()); }
    usize strb = 0; for (const auto& s : D.strs) strb += 2 + s.size();
    usize manb = 0; for (const auto& m : D.manifests) manb += 4 + m.size() * 8;
    std::printf("[bliss] save breakdown: %d bytes; strings %zu (%zu B); removed %zu (%zu B); spawned %zu (%zu B + manifests %zu B); "
                "placed %zu (%zu B)\n", len, D.strs.size(), strb, D.removed.size(), D.removed.size() * 8,
                D.spawned.size(), D.spawned.size() * 16, manb, D.placed.size(), D.placed.size() * usize(8 + 8 + 1 + 4 + 64));
    std::vector<std::pair<usize, u32>> order;
    for (u32 k = 0; k < D.types.size(); ++k) order.push_back({ D.types[k].recs.size() * (8 + usize(D.types[k].rsize)) + D.types[k].detached.size() * 8, k });
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& o : order) {
        const SerType& T = D.types[o.second];
        std::printf("[bliss]   %-20s %8zu B: %6zu records x (8 + %u B), %zu taken off\n", T.name.c_str(), o.first, T.recs.size(), T.rsize, T.detached.size());
        if (o.first < usize(len) / 50 || T.recs.empty()) continue;       // fields of the types worth 2%+ of the save
        for (const SavedField& f : T.fields) {
            usize nz = 0;
            for (const auto& rc : T.recs) {
                const u8* p = data + rc.second + f.at;
                for (u32 b = 0; b < f.size; ++b) if (p[b]) { ++nz; break; }
            }
            std::printf("[bliss]       %-28s %4u B  non-zero in %5.1f%%\n", f.name, f.size, 100.0 * double(nz) / double(T.recs.size()));
        }
    }
    std::printf("[bliss] save breakdown: the file %d bytes (%.0f%% of the %d unpacked)\n", file_len, 100.0 * double(file_len) / double(len), len);
    return file_len;
}

// ---- what a snapshot carries of the serializer's bookkeeping (bliss_snapshot_*) ----
static u64 g_uid_next_snap() { return g_uid_next; }
static void g_uid_next_restore(u64 v) { g_uid_next = v; }
static void snapshot_write_bases(ByteW& w) {
    w.w32(u32(g_origin_of.size()));
    for (const auto& o : g_origin_of) { w.w64(o.first); w.w64(o.second); }
    w.w32(u32(g_base_objects.size()));
    for (const BaseObject& b : g_base_objects) { w.w64(b.uid); w.w64(b.owner); }
    w.w32(u32(g_base_members.size()));
    for (const BaseMember& b : g_base_members) { w.w64(b.uid); w.w64(b.owner); w.w32(b.type); }
}
static bool snapshot_read_bases(ByteR& r, bool apply) {
    const u32 nor = r.r32();
    if (!r.ok || !r.avail(nor * 16)) return false;
    if (apply) g_origin_of.clear();
    for (u32 i = 0; i < nor; ++i) { const u64 k = r.r64(), v = r.r64(); if (apply) g_origin_of[k] = v; }
    const u32 no = r.r32();
    if (!r.ok || !r.avail(no * 16)) return false;
    if (apply) g_base_objects.resize(no);
    for (u32 i = 0; i < no; ++i) { const u64 u = r.r64(), o = r.r64(); if (apply) g_base_objects[i] = { u, o }; }
    if (apply) owner_index_rebuild();
    const u32 nm = r.r32();
    if (!r.ok || !r.avail(nm * 20)) return false;
    if (apply) g_base_members.resize(nm);
    for (u32 i = 0; i < nm; ++i) { const u64 u = r.r64(), o = r.r64(); const u32 t = r.r32(); if (apply) g_base_members[i] = { u, o, t }; }
    return r.ok;
}
