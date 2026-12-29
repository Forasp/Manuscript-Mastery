// bliss_smoke --uid-keys: STABLE KEYS (world_set_uid_key_fn; 2026-12-11). Included by main.cpp, after the
// serializer (world_serial.inc).
//   1. same-named siblings with keys, one moved and saved; the scene rebuilt with the siblings in the REVERSE order; the
//      save loaded: the moved one is the one with its key, the others as built;
//   2. a save written with NO keys (the path of names and the count), loaded into the same scene built WITH keys: the
//      legacy ids find the moved one (uid_map_add_legacy);
//   3. a key two siblings share: both fall back to name and count (a save round-trips as without keys).

namespace {
std::unordered_map<int, std::string> g_test_keys;      // entity -> its key, for the build under way
const char* test_key_of(int e) { const auto it = g_test_keys.find(e); return it == g_test_keys.end() ? nullptr : it->second.c_str(); }
// the renames: "Book <n>" was "Book" #n-1
const char* test_alias_of(int e, int* k) {
    const char* nm = g_table.get_str(g_entities.name_idx(e));
    if (std::strncmp(nm, "Body ", 5) || !nm[5]) return nullptr;
    *k = std::atoi(nm + 5) - 1;
    return "Body";
}
// the takeover: "Hall" carries what "Hall Marker" had
const char* test_takeover_of(int e, int* k) {
    if (std::strcmp(g_table.get_str(g_entities.name_idx(e)), "Hall")) return nullptr;
    *k = 0;
    return "Hall Marker";
}
}  // namespace

static int uid_keys_test() {
    using namespace game;
    if (!bliss_init_config(8, 64, 8, 4, 1) || !bliss_init()) { std::fprintf(stderr, "uid-keys: init failed\n"); return 1; }
    auto fail = [](const char* w) { std::fprintf(stderr, "uid-keys: FAILED: %s\n", w); return 1; };
    // the scene "Keys": a room with three "Book"s, built in the given order of keys, each at x = its built place (a=1, b=2,
    // c=3); returns the entity of each key
    auto build = [&](const char* const* order, const char* const* keys_for_order, bool keyed) {
        g_test_keys.clear();
        scene_new("Keys");
        const i32 region = g_entities.create(EntityPool::ROOT);
        g_entities.set_name_idx(region, g_table.add_str("Region"));
        std::unordered_map<std::string, i32> by_key;
        for (int k = 0; k < 3; ++k) {
            const i32 e = g_entities.create(region);
            g_entities.set_name_idx(e, g_table.add_str("Body"));
            const int x = order[k][0] - 'a' + 1;
            g_entities.local(e).pos = { fp::from_int(x), fp_zero, fp_zero };
            if (keyed && keys_for_order[k]) g_test_keys[int(e)] = keys_for_order[k];
            by_key[order[k]] = e;
        }
        g_entities.update_world();
        world_set_uid_key_fn(keyed ? &test_key_of : nullptr);
        scene_finish();
        g_engine.reset_sim();
        return by_key;
    };
    auto ser = [&]() { const int n = serialize_world(); return std::vector<u8>(g_ser.begin(), g_ser.begin() + n); };
    auto x_of = [&](i32 e) { return int(g_entities.local(e).pos.x.raw / fp::ONE_RAW); };
    auto load = [&](const std::vector<u8>& s) { return deserialize_world(s.data(), u32(s.size())); };
    const char* abc[3] = { "a", "b", "c" };
    const char* cba[3] = { "c", "b", "a" };
    const char* kabc[3] = { "item:a", "item:b", "item:c" };
    const char* kcba[3] = { "item:c", "item:b", "item:a" };

    // ---- 1. keyed, reordered between the save and the load ----
    {
        auto w = build(abc, kabc, true);
        g_entities.local(w["b"]).pos.x = fp::from_int(20);          // "b" (the 2nd Book) moved
        g_entities.update_world();
        const std::vector<u8> s = ser();
        auto w2 = build(abc, kabc, true);
        g_entities.local(w2["a"]).pos.x = fp::from_int(30);         // "a" (the 1st Book) moved
        g_entities.update_world();
        const std::vector<u8> s2 = ser();
        auto r2 = build(cba, kcba, true);                           // rebuilt reversed: "a" is now the 3rd Book
        if (!load(s2)) return fail("a keyed save did not load into the reordered scene");
        if (x_of(r2["a"]) != 30 || x_of(r2["b"]) != 2 || x_of(r2["c"]) != 3)
            return fail("reordered same-named siblings: the moved one is not the one with its key");
        auto r3 = build(cba, kcba, true);
        if (!load(s)) return fail("the first keyed save did not load");
        if (x_of(r3["b"]) != 20 || x_of(r3["a"]) != 1 || x_of(r3["c"]) != 3) return fail("the first keyed save: the wrong Body moved");
    }
    std::printf("uid-keys: same-named siblings reordered between a save and its load keep their own state, by key\n");

    // ---- 2. a save from before the keys, into a keyed build ----
    {
        auto w = build(abc, kabc, false);                           // no keys: ids by name and count
        g_entities.local(w["b"]).pos.x = fp::from_int(40);
        g_entities.update_world();
        const std::vector<u8> s = ser();
        auto r = build(abc, kabc, true);                            // the same order, keyed now
        if (!load(s)) return fail("a save from before the keys did not load into a keyed build");
        if (x_of(r["b"]) != 40 || x_of(r["a"]) != 1 || x_of(r["c"]) != 3)
            return fail("a save from before the keys: the legacy ids did not find the moved Body");
    }
    std::printf("uid-keys: a save written before the keys still finds its objects in a keyed build (the legacy ids)\n");

    // ---- 3. a key two siblings share: both by name and count ----
    {
        const char* dup[3] = { "item:x", "item:x", "item:c" };
        auto w = build(abc, dup, true);
        g_entities.local(w["b"]).pos.x = fp::from_int(50);
        g_entities.update_world();
        const std::vector<u8> s = ser();
        auto r = build(abc, dup, true);
        if (!load(s)) return fail("a save with a shared key did not load");
        if (x_of(r["b"]) != 50 || x_of(r["a"]) != 1) return fail("a key two siblings share: not counted by name as before");
    }
    std::printf("uid-keys: a key two siblings share falls back to name and count for both\n");
    // ---- 4. a rename: two "Book"s saved, built again as "Book 1" and "Book 2"; the alias function knows the old names ----
    {
        auto w = build(abc, kabc, false);
        g_entities.local(w["b"]).pos.x = fp::from_int(60);          // the 2nd "Book"
        g_entities.update_world();
        const std::vector<u8> s = ser();
        // built again, renamed: "Book <n>", unkeyed
        g_test_keys.clear();
        scene_new("Keys");
        const i32 region = g_entities.create(EntityPool::ROOT);
        g_entities.set_name_idx(region, g_table.add_str("Region"));
        i32 renamed[3];
        for (int k = 0; k < 3; ++k) {
            renamed[k] = g_entities.create(region);
            char nm[16];
            std::snprintf(nm, sizeof(nm), "Body %d", k + 1);
            g_entities.set_name_idx(renamed[k], g_table.add_str(nm));
            g_entities.local(renamed[k]).pos = { fp::from_int(k + 1), fp_zero, fp_zero };
        }
        g_entities.update_world();
        world_set_uid_key_fn(nullptr);
        scene_finish();
        g_engine.reset_sim();
        world_set_uid_alias_fn(&test_alias_of);
        const bool ok = load(s);
        world_set_uid_alias_fn(nullptr);
        if (!ok) return fail("a save from before a rename did not load");
        if (x_of(renamed[1]) != 60 || x_of(renamed[0]) != 1 || x_of(renamed[2]) != 3) return fail("a rename: the old id did not find \"Body 2\"");
    }
    std::printf("uid-keys: a save from before a rename finds the renamed object through its old name and count (the alias)\n");
    // ---- 5. a TAKEOVER: roots "Hall" and "Hall Marker" saved; built again, "Hall" carries the marker's RigidBody and the marker is gone ----
    {
        struct Two { i32 hall = -1, kid = -1, marker = -1; };
        auto make = [&](bool marker, bool body_on_hall) {
            Two t;
            g_test_keys.clear();
            scene_new("Keys");
            auto root = [&](const char* nm, int x) {
                const i32 r = g_entities.create(EntityPool::ROOT);
                g_entities.set_name_idx(r, g_table.add_str(nm));
                g_entities.local(r).pos = { fp::from_int(x), fp_zero, fp_zero };
                g_comps.attach(u32(T_COLLIDER), r);
                return r;
            };
            t.hall = root("Hall", 1);
            t.kid = g_entities.create(t.hall);
            g_entities.set_name_idx(t.kid, g_table.add_str("Lectern"));
            if (body_on_hall) g_comps.attach(u32(T_RIGIDBODY), t.hall);
            if (marker) { t.marker = root("Hall Marker", 5); g_comps.attach(u32(T_RIGIDBODY), t.marker); }
            g_entities.update_world();
            world_set_uid_key_fn(nullptr);
            scene_finish();
            g_engine.reset_sim();
            return t;
        };
        auto col = [&](i32 e) { return static_cast<ColliderState*>(g_comps.state(u32(T_COLLIDER), e)); };
        auto rb = [&](i32 e) { return static_cast<RigidBodyState*>(g_comps.state(u32(T_RIGIDBODY), e)); };
        auto name_of = [&](i32 e) { return std::string(g_table.get_str(g_entities.name_idx(e))); };
        auto load_as = [&](const std::vector<u8>& s, bool hook) {
            world_set_uid_takeover_fn(hook ? &test_takeover_of : nullptr);
            const bool ok = load(s);
            world_set_uid_takeover_fn(nullptr);
            return ok;
        };
        // the old save: both changed, the marker moved, switched off and renamed too; Hall names it in a saved reference
        Two w = make(true, false);
        col(w.hall)->allow_overlap = 500;
        col(w.hall)->contacts[0] = w.marker;
        col(w.hall)->contact_count = 1;
        col(w.marker)->allow_overlap = 1000;
        rb(w.marker)->settle_wait = 77;
        g_entities.local(w.marker).pos.x = fp::from_int(70);
        g_entities.set_active(w.marker, false);
        g_entities.update_world();
        const std::vector<u8> both = ser();
        w = make(true, false);
        rb(w.marker)->settle_wait = 77;
        bliss_object_destroy(w.marker);
        const std::vector<u8> removed = ser();
        // (without the hook the component's state is lost: what the hook is for)
        Two n = make(false, true);
        if (!load_as(both, false) || rb(n.hall)->settle_wait == 77) return fail("a takeover: the state came with no hook set");
        n = make(false, true);
        if (!load_as(both, true)) return fail("a takeover: the save did not load");
        if (rb(n.hall)->settle_wait != 77) return fail("a takeover: the moved component's state did not arrive");
        if (col(n.hall)->allow_overlap != 500) return fail("a takeover: the survivor's own record did not win");
        if (col(n.hall)->contact_count != 1 || col(n.hall)->contacts[0] != n.hall) return fail("a takeover: a saved reference to the gone object did not find the survivor");
        if (x_of(n.hall) != 1 || !g_entities.active_self(n.hall) || name_of(n.hall) != "Hall" || g_entities.parent(n.hall) != EntityPool::ROOT)
            return fail("a takeover: the gone object's placement was laid on the survivor");
        n = make(false, false);                               // a type the survivor does not have: not attached
        if (!load_as(both, true) || g_comps.has(u32(T_RIGIDBODY), n.hall)) return fail("a takeover: attached a type the survivor does not have");
        n = make(false, true);                                // the gone object removed in the save: the survivor and its child stay
        if (!load_as(removed, true) || !g_entities.is_object(n.hall) || !g_entities.is_object(n.kid) || x_of(n.hall) != 1)
            return fail("a takeover: the gone object's removal was done to the survivor");
        n = make(true, false);                                // the object still in the build: nothing is taken over
        if (!load_as(both, true) || rb(n.marker)->settle_wait != 77 || x_of(n.marker) != 70 || g_comps.has(u32(T_RIGIDBODY), n.hall))
            return fail("a takeover: taken from an object still in the build");
    }
    std::printf("uid-keys: a takeover lays a gone sibling's component state on its survivor, and nothing else of it\n");
    world_set_uid_key_fn(nullptr);
    std::printf("uid-keys OK\n");
    return 0;
}
