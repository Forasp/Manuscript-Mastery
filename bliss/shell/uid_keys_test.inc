// bliss_smoke --uid-keys: STABLE KEYS (world_set_uid_key_fn; game core, 2026-12-11). Included by main.cpp, after the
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
    if (std::strncmp(nm, "Book ", 5) || !nm[5]) return nullptr;
    *k = std::atoi(nm + 5) - 1;
    return "Book";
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
        const i32 room = g_entities.create(EntityPool::ROOT);
        g_entities.set_name_idx(room, g_table.add_str("Room"));
        std::unordered_map<std::string, i32> by_key;
        for (int k = 0; k < 3; ++k) {
            const i32 e = g_entities.create(room);
            g_entities.set_name_idx(e, g_table.add_str("Book"));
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
        if (x_of(r3["b"]) != 20 || x_of(r3["a"]) != 1 || x_of(r3["c"]) != 3) return fail("the first keyed save: the wrong Book moved");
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
            return fail("a save from before the keys: the legacy ids did not find the moved Book");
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
        const i32 room = g_entities.create(EntityPool::ROOT);
        g_entities.set_name_idx(room, g_table.add_str("Room"));
        i32 renamed[3];
        for (int k = 0; k < 3; ++k) {
            renamed[k] = g_entities.create(room);
            char nm[16];
            std::snprintf(nm, sizeof(nm), "Book %d", k + 1);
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
        if (x_of(renamed[1]) != 60 || x_of(renamed[0]) != 1 || x_of(renamed[2]) != 3) return fail("a rename: the old id did not find \"Book 2\"");
    }
    std::printf("uid-keys: a save from before a rename finds the renamed object through its old name and count (the alias)\n");
    world_set_uid_key_fn(nullptr);
    std::printf("uid-keys OK\n");
    return 0;
}
