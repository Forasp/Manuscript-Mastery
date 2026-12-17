// WHAT THE HOVER CALLS THINGS: words for a player, never an authoring id ("chronicle-stacks.chair-drawer [LMB] use"), for every
// thing that can be used, lit, gone through or put something in. And the reading chair's drawer, which slides out when it is
// opened; and a painted board let go on its edge, which falls flat. Included by test_slice.cpp
namespace mm { const char* display_name(int); const char* place_name(int, char*, size_t); bool is_authoring_id(const char*); int whole_of(int); }
static void names_check() {
    auto& comps = game::W_comps();
    CHECK(is_authoring_id("chronicle-stacks.chair-drawer") && is_authoring_id("cellar-archive.chest-117 (note)"));
    CHECK(!is_authoring_id("Chair Drawer") && !is_authoring_id("Dr. Rochat") && !is_authoring_id("The Keeper's Bed"));
    int looked = 0, bad = 0;
    auto look = [&](const char* kind, int e, const char* nm) {
        ++looked;
        const bool ugly = is_authoring_id(nm) || !nm[0] || nm[0] == '~' || std::strchr(nm, '_') || (nm[0] >= 'a' && nm[0] <= 'z');
        if (ugly) { std::printf("  (a %s is called \"%s\": %s)\n", kind, nm, object_name(e)); ++bad; }
    };
    const std::pair<const char*, int> kinds[] = { { "use", T.use }, { "door", T.door }, { "lamp", T.lamp } };
    for (const auto& [kind, t] : kinds)
        for (u32 i = 0, n = t >= 0 ? comps.instance_count(u32(t)) : 0; i < n; ++i) {
            const int e = comps.instance_entity(u32(t), i);
            if (std::strncmp(kind, "door", 4) == 0 && !std::strncmp(object_name(e), "Portal Threshold", 16)) continue;
            look(kind, e, display_name(e));
        }
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        const SlotRule* r = slot_rule(S(e)->rule_idx);
        char b[200];
        if (r && r->kind != RULE_SHELF) look("place", e, place_name(e, b, sizeof(b)));   // (a shelf's is "Shelf")
    }
    for (int i = 0; i < catalog().puzzle_count; ++i) {
        const PuzzleDef& z = catalog().puzzles[i];
        if (z.tier == TIER_SILENT || z.prompt_object < 0 || !z.prompt[0]) continue;
        if (const int e = find_object(catalog().names.at(z.prompt_object)); e >= 0) {
            char b[200];
            look("puzzle's object", e, state_of<SlotState>(T.slot, e) ? place_name(e, b, sizeof(b)) : display_name(e));
        }
    }
    std::printf("names: %d things that can be pointed at, %d with no name for a player\n", looked, bad);
    CHECK(looked > 400);
    CHECK_EQ(bad, 0);
    CHECK(!std::strcmp(display_name(E("chronicle-stacks.chair-drawer")), "Chair Drawer"));
    CHECK(!std::strcmp(display_name(E("Salt Crock")), "Salt Crock"));
    // the Glass Case's lid is the Glass Case, to look at
    const int lid = E("Glass Case Lid"), glass = E("The Glass Case");
    CHECK_EQ(whole_of(lid), glass);
    for (int c = game::W_entities().first_child(lid); c >= 0 && game::W_entities().is_object(c); c = game::W_entities().next_sibling(c)) CHECK_EQ(whole_of(c), glass);
    CHECK_EQ(whole_of(g_pl), g_pl);
}
static void chair_drawer_check() {
    const int drawer = E("chronicle-stacks.chair-drawer"), out = E("Chair Drawer (out)"), chair = E("Reading Chair");
    put_player(X(chair, 0), X(chair, 2) + 1.5f);
    ticks(10);
    const float x0 = X(drawer, 0), z0 = X(drawer, 2);
    for (int k = 0; k < 8 && P(g_pl)->held >= 0; ++k) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(10); }
    CHECK(P(g_pl)->held < 0);
    CHECK(std::hypot(X(drawer, 0) - x0, X(drawer, 2) - z0) < 0.001f);     // (shut until it is opened)
    use(drawer);
    ticks(4);
    CHECK(flag("chair-drawer"));
    const float part = std::hypot(X(drawer, 0) - x0, X(drawer, 2) - z0);
    std::printf("  (the chair's drawer: %.3f m out after half a second)\n", part);
    CHECK(part > 0.005f && part < 0.13f);                                   // (on its way)
    ticks(40);
    CHECK(std::hypot(X(drawer, 0) - X(out, 0), X(drawer, 2) - X(out, 2)) < 0.001f);
    CHECK(std::fabs(std::hypot(X(drawer, 0) - x0, X(drawer, 2) - z0) - 0.14f) < 0.005f);
    const int n = bliss_serialize();
    const std::vector<unsigned char> d(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
    CHECK(load_scene() && bliss_deserialize_now(d.data(), int(d.size())) != 0);
    save_after_load(4);
    g_pl = E("Librarian");
    ticks(60);
    CHECK(std::hypot(X(E("chronicle-stacks.chair-drawer"), 0) - X(E("Chair Drawer (out)"), 0), X(E("chronicle-stacks.chair-drawer"), 2) - X(E("Chair Drawer (out)"), 2)) < 0.001f);
}
// a board's lean: the height of its face's direction (1 flat on its back or its face, 0 on an edge)
static float lies_flat(int e) {
    const Vec3fp f = bliss::q_rotate(game::W_entities().world(e).rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) });
    return std::fabs(stuck_f(f.y));
}
static void board_check() {
    const int mt = E("Room: Memory Theatre");
    put_player(X(mt, 0) + 3.f, X(mt, 2) + 3.f);
    ticks(60);
    for (int k = 0; k < 8 && P(g_pl)->held >= 0; ++k) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(10); }
    for (const char* k : { "lamp", "key", "ship", "bell", "thread", "gate", "hand" }) {
        char id[48];
        std::snprintf(id, sizeof(id), "memory-theatre.image-%s", k);
        CHECK(lies_flat(item_named(id)) > 0.99f);
    }
    for (const char* id : { "memory-theatre.image-lamp", "memory-theatre.image-hand", "memory-theatre.image-gate" }) {     // taken up and put down
        const int e = item_named(id);
        put_player(X(e, 0) + 0.8f, X(e, 2));
        game::world_cmd_game(OP_GRAB, g_pl, e, 0, 0, 0);
        ticks(20);
        CHECK_EQ(P(g_pl)->held, e);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(120);
        std::printf("  (%s put down: %.2f flat, at %.3f up)\n", id, lies_flat(e), X(e, 1));
        CHECK(lies_flat(e) > 0.9f);
    }
}
