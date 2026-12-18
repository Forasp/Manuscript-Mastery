// EVERY THING THE KEEPER CAN PICK UP THAT IS NO BOOK, in the hands (src/logic/hold.h; a key once lay across two palms as an octavo would).
// Included by test_slice.cpp; alone: MM_SLICE_HOLD_ONLY=1
#include "../src/logic/hold.h"
static void hold_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    while (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }
    auto& comps = game::W_comps();
    u32 f_mesh = 0;
    const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
    for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "mesh")) f_mesh = i;
    std::map<std::string, std::vector<int>> by_mesh;
    std::set<std::string> placed;
    int kinds[HOLD_KINDS] = {}, blocks = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        if (I(e)->cat < 0) continue;
        const ItemDef& d = catalog().items[I(e)->cat];
        const char* m = comps.has(u32(T.mesh), e) ? game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, f_mesh))) : "";
        // ---- nothing that can be held is still a graybox block ----
        if (!m || !*m || !std::strncmp(m, "gb_", 3)) { ++blocks; std::printf("  (%s is still held as the block \"%s\")\n", d.id, m ? m : ""); }
        const int kind = hold_kind(e);
        if (d.is_book) { if (kind) { std::printf("  (the book %s has a thing's hold)\n", d.id); CHECK(false); } continue; }
        // ---- no thing has a book's hold ----
        if (!kind) std::printf("  (%s has a book's hold)\n", d.id);
        CHECK(kind != HOLD_AUTO);
        ++kinds[kind];
        placed.insert(d.id);
        by_mesh[m ? m : ""].push_back(e);
    }
    CHECK_EQ(blocks, 0);
    for (int k = 1; k < HOLD_KINDS; ++k) std::printf("hold: %s, %d things%s\n", HOLD_NAMES[k], kinds[k], hold_ready(k) ? "" : " -- the hands have no such hold yet: a book's");
    // (two open hands apart come later: until then the wide ones are the known exception)
    for (int k = 1; k < HOLD_KINDS; ++k) if (k != HOLD_WIDE) CHECK(hold_ready(k));
    CHECK(placed.size() > 100);
    // ---- one of each mesh taken up: never on a book's socket, its pill offers only what it can do ----
    int taken = 0;
    for (const auto& kv : by_mesh) {
        int e = -1;
        for (int x : kv.second) if (I(x)->mode == IM_LOOSE || I(x)->mode == IM_FALLING) { e = x; break; }
        static int skipped = 0;
        if (e < 0) { if (skipped++ < 8) std::printf("  (none loose: %s, %d of them, the first's mode %d)\n", kv.first.c_str(), int(kv.second.size()), I(kv.second[0])->mode); continue; }
        go_to(e);                                               // (its room woken: a thing asleep has no body to take up)
        ticks(4);
        if (!in_world(e)) { if (skipped++ < 8) std::printf("  (not in the world: %s, %s)\n", kv.first.c_str(), catalog().items[I(e)->cat].id); continue; }
        game::world_cmd_game(OP_GRAB, g_pl, e, 0, 0, 0);
        ticks(20);                                              // (past the pickup)
        if (P(g_pl)->held != e) {
            static int said = 0;
            if (said++ < 6) std::printf("  (not taken: %s, %s, %.2f m off, mode %d, held %d, in the world %d)\n", kv.first.c_str(), catalog().items[I(e)->cat].id,
                                        std::hypot(X(e, 0) - X(g_pl, 0), X(e, 2) - X(g_pl, 2)), I(e)->mode, P(g_pl)->held, int(in_world(e)));
            for (int k = 0; k < 5 && P(g_pl)->held >= 0; ++k) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }
            continue;
        }
        ++taken;
        const std::string hands = hands_debug_line(), pill = play::debug_text();
        const bool book = hands.find("SOCKET_Stack") != std::string::npos || hands.find("SOCKET_Scroll") != std::string::npos;
        if (book && hold_ready(hold_kind(e))) std::printf("  (%s: %s)\n", kv.first.c_str(), hands.c_str());
        if (hold_ready(hold_kind(e)) && kv.first != "SM_Book_Scroll") CHECK(!book);      // (the log is a roll)
        if (!(pill.find("[LMB] set down") != std::string::npos && pill.find("[G] drop") != std::string::npos && pill.find("] turn") == std::string::npos))
            std::printf("  (the pill for %s, %s: \"%s\")\n", kv.first.c_str(), catalog().items[I(e)->cat].id, pill.c_str());
        CHECK(pill.find("[LMB] set down") != std::string::npos && pill.find("[G] drop") != std::string::npos && pill.find("] turn") == std::string::npos);
        const ItemDef& d = catalog().items[I(e)->cat];
        const Catalog::Look* L = catalog().look_of(1, I(e)->cat);
        if (!(L && L->examine[0]) && d.text < 0) CHECK(pill.find("[F]") == std::string::npos);
        CHECK_EQ(int(stacks_in_hands(e)), int(hold_kind(e) == HOLD_FLAT && d.text >= 0));
        for (int k = 0; k < 5 && P(g_pl)->held >= 0; ++k) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }
    }
    std::printf("hold: %d of them taken up and set down\n", taken);
    CHECK(taken > 30);
}
