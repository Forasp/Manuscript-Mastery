// THE CRAFTING MENU'S DATA (src/mm_menu_data.h): pairs of words remembered as tried, recipes as learned, what they take and what is
// missing. Included by test_slice.cpp; alone: MM_SLICE_CRAFT_ONLY=1
#include "../src/mm_menu_data.h"
static void craft_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    const SpellBook& b = catalog().spellbook;
    // ---- pairs: unknown until both words are, untried until tried, and then failed or found ----
    const auto all = [&](int* n) {
        n[0] = n[1] = n[2] = n[3] = 0;
        for (int v = 0; v < b.part_count; ++v)
            for (int o = 0; o < b.part_count; ++o) if (b.parts[v].kind == PART_VERB && b.parts[o].kind == PART_OBJECT) ++n[pair_state(P(g_pl), v, o)];
    };
    int n[4];
    all(n);
    CHECK(n[PAIR_UNTRIED] == 0 && n[PAIR_FAILED] == 0 && n[PAIR_FOUND] == 0);
    for (int k = 0; k < b.part_count; ++k) learn(b.parts[k].id, 2);
    all(n);
    const int pairs = n[PAIR_UNTRIED];
    CHECK(pairs >= 40 && n[PAIR_UNKNOWN] == 0 && n[PAIR_FAILED] == 0 && n[PAIR_FOUND] == 0);      // (nothing says which of them work)
    int works = 0;
    for (int v = 0; v < b.part_count; ++v)
        for (int o = 0; o < b.part_count; ++o) {
            if (b.parts[v].kind != PART_VERB || b.parts[o].kind != PART_OBJECT) continue;
            for (int twice = 0; twice < 2; ++twice) { game::world_cmd_game(OP_COMPOSE, g_pl, int(b.parts[v].hash), int(b.parts[o].hash), 0, 0); ticks(1); }
            bool is = false;
            for (int i = 0; i < b.spell_count; ++i) is = is || (b.spells[i].verb == v && b.spells[i].object == o);
            works += is;
            CHECK_EQ(pair_state(P(g_pl), v, o), is ? int(PAIR_FOUND) : int(PAIR_FAILED));
        }
    all(n);
    std::printf("craft: %d pairs of words, %d found, %d failed\n", pairs, n[PAIR_FOUND], n[PAIR_FAILED]);
    CHECK(n[PAIR_FOUND] == works && n[PAIR_FAILED] == pairs - works && works > 0);
    {   // kept by a save; and none in one from before
        const int len = bliss_serialize();
        const std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + (len > 0 ? len : 0));
        CHECK(load_scene() && bliss_deserialize_now(save.data(), int(save.size())) != 0);
        g_pl = E("Librarian");
        save_after_load(5);
        int m[4];
        all(m);
        CHECK(m[PAIR_FOUND] == n[PAIR_FOUND] && m[PAIR_FAILED] == n[PAIR_FAILED]);
        const std::vector<unsigned char> old = stuck_file(MM_PROJECT_DIR "/../tests/fixtures/saves/v018_marked_case.sav");
        CHECK(old.size() > 1000 && load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
        g_pl = E("Librarian");
        save_after_load(5);
        all(m);
        CHECK(m[PAIR_FAILED] == 0);
    }
    // ---- recipes: none learned at first, only counted; each as its knowledge comes ----
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    RecipeRow r[16];
    int left = 0;
    CHECK_EQ(recipe_rows(P(g_pl), g_pl, r, 16, &left), 0);
    const int total = left;
    CHECK(total >= 4);                                       // (the copy-key, the lens, the mend, the satchel: no findable thing is made, 2026-12-26)
    learn("recipe-mended-book", 0);
    CHECK_EQ(recipe_rows(P(g_pl), g_pl, r, 16, &left), 1);
    CHECK_EQ(left, total - 1);
    const auto shown = [&](const RecipeRow& x) {
        std::printf("craft: %s, at %s in %s%s%s:", x.name, x.station, x.room >= 0 ? catalog().rooms[x.room].name : "?", x.ready ? ", ready" : "", x.done ? ", done" : "");
        for (int k = 0; k < x.need_count; ++k) std::printf(" %s %d of %d;", x.needs[k].name, x.needs[k].have, x.needs[k].need);
        std::printf(" %s\n", x.waits);
    };
    shown(r[0]);
    CHECK(!std::strcmp(r[0].name, "A torn book, mended") && r[0].station[0] && r[0].room == catalog().find_room("bindery"));
    CHECK(r[0].need_count >= 2 && !r[0].ready && !r[0].done);
    Amounts give;
    give.add(ledger_key(catalog().ledger, "paste"), 3);
    ledger_grant(give);
    recipe_rows(P(g_pl), g_pl, r, 16, &left);
    for (int k = 0; k < r[0].need_count; ++k) if (!std::strcmp(r[0].needs[k].name, material_name(ledger_key(catalog().ledger, "paste")))) CHECK(r[0].needs[k].have >= 3 && r[0].needs[k].need == 1);
    // every recipe, learned: named, placed, its needs said
    for (int a = 0; a < catalog().action_count; ++a) CHECK(catalog().actions[a].kind != ACT_RECIPE || catalog().actions[a].name[0]);
    auto& comps = game::W_comps();
    for (u32 i = 0, m = comps.instance_count(u32(T.item)); i < m; ++i) {
        auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
        it->flags |= IF_READ | IF_FOUND;
    }
    for (const char* f : { "recipe-stratum-lens", "recipe-mended-book" }) learn(f, 0);
    const int k = recipe_rows(P(g_pl), g_pl, r, 16, &left);
    CHECK(k == total && left == 0);
    for (int i = 0; i < k; ++i) {
        shown(r[i]);
        CHECK(r[i].name[0] && r[i].station[0] && r[i].room >= 0 && r[i].need_count > 0 && !r[i].done);
        for (int q = 0; q < r[i].need_count; ++q) CHECK(r[i].needs[q].name[0] && r[i].needs[q].need > 0);
    }
    for (int i = 0; i < k; ++i) CHECK(!std::strstr(r[i].station, "Station"));
    int keys[16];
    const int mats = material_keys(keys, 16);
    CHECK_EQ(mats, 11);                                      // (12 keys, chalk's left unnamed: cut, 2026-12-26)
    for (int i = 0; i < mats; ++i) { std::printf("craft: %s %d\n", material_name(keys[i]), int(ledger_balance(keys[i]))); CHECK(!std::strchr(material_name(keys[i]), '_')); }
    library_set_flag("press-open");                          // (the key copied: that one made)
    recipe_rows(P(g_pl), g_pl, r, 16, &left);
    int done = 0;
    for (int i = 0; i < k; ++i) done += r[i].done && !r[i].ready && !r[i].waits[0];
    CHECK_EQ(done, 1);
    // ---- the satchel, mended at the press and used up: made, not missing (it asks for no flag of its own) ----
    const auto satchel = [&]() -> const RecipeRow* {
        const int m = recipe_rows(P(g_pl), g_pl, r, 16, &left);
        for (int i = 0; i < m; ++i) if (!std::strcmp(catalog().actions[r[i].action].id, "bindery.satchel-mend")) return &r[i];
        return nullptr;
    };
    CHECK(satchel() && !satchel()->done && satchel()->needs[0].have == 1);
    const int bag = item_named("bindery.satchel");
    CHECK(bag >= 0);
    I(bag)->flags |= IF_SPENT;
    CHECK(satchel() && satchel()->done && !satchel()->ready);
}
