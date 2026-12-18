// MARK SHELF, STEP BY STEP (mm_hands.cpp mark_next): a shelf, again its bookcase (with the upgrade), again nothing; what the hover line
// offers is what the cast does; an older save's mark stays as wide as it was. Included by test_slice.cpp; alone: MM_SLICE_MARK_ONLY=1
static void mark_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    auto& comps = game::W_comps();
    const u32 mark = fact_hash("mark");
    learn("mark", 3);
    PlayerState* p = P(g_pl);
    const i32 up = i32(fact_hash("mark.case"));
    const auto has_up = [&](bool on) {
        for (i32& u : P(g_pl)->upgrades) if (u == up) u = 0;
        if (on) for (i32& u : P(g_pl)->upgrades) if (!u) { u = up; break; }
        CHECK_EQ(int(knows_mark_case(P(g_pl))), int(on));
    };
    // a shelf, another of its bookcase, and one of another bookcase, free places all, in the Vestibule
    int a = -1, b = -1, c = -1;
    const int here = catalog().find_room("vestibule");
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        const SlotRule* r = slot_rule(S(e)->rule_idx);
        if (!r || r->kind != RULE_SHELF || S(e)->occupant >= 0 || S(e)->room_idx != here || X(e, 1) > 2.2f) continue;
        if (a < 0) a = e;
        else if (b < 0 && same_bookcase(a, e) && !same_shelf_row(a, e)) b = e;
        else if (c < 0 && !same_bookcase(a, e)) c = e;
    }
    CHECK(a >= 0 && b >= 0 && c >= 0);
    if (a < 0 || b < 0 || c < 0) return;
    const std::vector<i32> had(library()->ledger, library()->ledger + MM_LEDGER_KEYS);
    const auto cast = [&](int slot, int then, int want) {                  // `then`: what the hover line offers first
        go_to(slot);
        ticks(1);
        CHECK_EQ(mark_next(P(g_pl), slot), then);
        game::world_cmd_game(OP_CAST, g_pl, int(mark), slot, 0, 0);
        ticks(2);
        p = P(g_pl);
        CHECK_EQ(p->mark_slot >= 0 ? int(p->mark_what) : int(MARK_OFF), want);
        if (want != MARK_OFF) CHECK(same_shelf_row(p->mark_slot, slot));
    };
    // ---- without the upgrade: on, off; another shelf of the case takes it over ----
    has_up(false);
    cast(a, MARK_SHELF, MARK_SHELF);
    cast(a, MARK_OFF, MARK_OFF);
    cast(a, MARK_SHELF, MARK_SHELF);
    cast(b, MARK_SHELF, MARK_SHELF);
    cast(b, MARK_OFF, MARK_OFF);
    // ---- with it: the shelf, the case, nothing ----
    has_up(true);
    cast(a, MARK_SHELF, MARK_SHELF);
    cast(a, MARK_CASE, MARK_CASE);
    cast(a, MARK_OFF, MARK_OFF);
    // ---- a marked case: any shelf of it takes the mark off; one elsewhere starts there ----
    cast(a, MARK_SHELF, MARK_SHELF);
    cast(a, MARK_CASE, MARK_CASE);
    cast(b, MARK_OFF, MARK_OFF);
    cast(a, MARK_SHELF, MARK_SHELF);
    cast(b, MARK_SHELF, MARK_SHELF);                                       // (one shelf marked: another of the same case is marked instead)
    cast(b, MARK_CASE, MARK_CASE);
    cast(c, MARK_SHELF, MARK_SHELF);
    CHECK(std::equal(had.begin(), had.end(), library()->ledger));          // nothing is paid at any step
    // ---- an older save, its mark as wide as it was; and this build's, kept as it is ----
    for (const bool with : { false, true }) {
        for (const int what : { int(MARK_OLD), int(MARK_SHELF), int(MARK_CASE) }) {
            if (what == MARK_CASE && !with) continue;
            has_up(with);
            P(g_pl)->mark_slot = a;
            P(g_pl)->mark_what = what;
            const int n = bliss_serialize();
            const std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
            CHECK(load_scene() && bliss_deserialize_now(save.data(), int(save.size())) != 0);
            g_pl = E("Librarian");
            save_after_load(5);
            CHECK(same_shelf_row(P(g_pl)->mark_slot, a));
            CHECK_EQ(int(P(g_pl)->mark_what), what != MARK_OLD ? what : with ? int(MARK_CASE) : int(MARK_SHELF));
        }
    }
    // ---- a save v0.1.8 itself made, a shelf marked by a keeper who has the upgrade: its whole case was marked, and still is ----
    const std::vector<unsigned char> old = stuck_file(MM_PROJECT_DIR "/../tests/fixtures/saves/v018_marked_case.sav");
    CHECK(old.size() > 1000);
    for (const bool with : { true, false }) {
        CHECK(load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
        g_pl = E("Librarian");
        CHECK(P(g_pl)->mark_slot >= 0 && knows_mark_case(P(g_pl)));
        CHECK_EQ(int(P(g_pl)->mark_what), int(MARK_OLD));                  // (it says nothing of how much: this build always does)
        if (!with) has_up(false);
        save_after_load(5);
        CHECK_EQ(int(P(g_pl)->mark_what), with ? int(MARK_CASE) : int(MARK_SHELF));
        CHECK_EQ(mark_next(P(g_pl), P(g_pl)->mark_slot), int(MARK_OFF));
    }
    // ---- what keeps the prompt clear of the counters when it stands level with them (mm_hud.cpp) holds: its box is 36 of the canvas's 900
    //      high and centred in its parent, and its width is known ----
    {
        bliss_set_viewport(1280.f, 720.f, 1.f);
        go_to(a); ticks(6);
        const auto* H = state_of<HudState>(T.hud, comps.instance_entity(u32(T.hud), 0));
        float q[4], s[4], r[4];
        CHECK(game::world_ui_rect(H->target, q) && game::world_ui_rect(int(game::W_entities().parent(H->target)), s) && game::world_ui_rect(E("HUD Resource 0"), r));
        game::world_ui_set_text(H->target, "Shelf      [LMB] shelve it here   [RMB] mark its bookcase");
        const float w = game::world_ui_text_width(H->target) * q[3] / 36.f;
        std::printf("mark shelf: the prompt's box %.0f high about %.0f (its parent %.0f), the line %.0f wide, the counters from %.0f\n", q[3], q[0] + q[2] / 2.f, s[0] + s[2] / 2.f, w, r[0]);
        CHECK(std::fabs(q[3] - 28.8f) < 0.5f);
        CHECK(std::fabs(q[0] + q[2] / 2.f - (s[0] + s[2] / 2.f)) < 1.f);
        CHECK(w > 200.f && w < 560.f && r[0] > 700.f);
    }
    std::printf("mark shelf: shelf, case and off, with the upgrade and without; older saves keep what was marked\n");
}

// A THING THAT HAS GIVEN ALL IT GIVES OFFERS NO MORE (mm_hands.cpp use_spent): every one in the house with a limit, used up, says only
// what it is and "[F] examine"; before that it offers its use
static void spent_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    while (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }
    auto& comps = game::W_comps();
    const int hud = int(comps.instance_count(u32(T.hud))) > 0 ? comps.instance_entity(u32(T.hud), 0) : -1;
    const auto* H = state_of<HudState>(T.hud, hud);
    CHECK(H && H->target >= 0);
    if (!H) return;
    int seen = 0, limited = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.use)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.use), i);
        UseState* u = U(e);
        if (u->kind != UK_USE || u->act < 0 || catalog().actions[u->act].limit <= 0) continue;
        ++limited;
        CHECK(!use_spent(u));
        go_to(e);
        ticks(2);
        const float ex = X(g_pl, 0), ey = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez = X(g_pl, 2);
        const float dx = X(e, 0) - ex, dy = X(e, 1) + 0.05f - ey, dz = X(e, 2) - ez;
        look_set(int(std::atan2(dx, dz) * 1000.f), int(std::atan2(-dy, std::sqrt(dx * dx + dz * dz)) * 1000.f));
        ticks(3);
        if (frame_view().target != e || frame_view().what != Q_USE) continue;   // (something before it, or a lamp, whose own line it is)
        const std::string before = game::world_ui_text(H->target);
        u->count = catalog().actions[u->act].limit;
        ticks(2);
        const std::string after = game::world_ui_text(H->target);
        ++seen;
        if (before.find("[LMB]") == std::string::npos || after.find("[LMB]") != std::string::npos || after.empty())
            std::printf("  (%s: \"%s\", then \"%s\")\n", object_name(e), before.c_str(), after.c_str());
        CHECK(before.find("[LMB]") != std::string::npos);
        CHECK(!after.empty() && after.find("[LMB]") == std::string::npos);
    }
    std::printf("spent: %d things that give so many times, %d of them looked at, full and spent\n", limited, seen);
    CHECK(seen >= 10);
}
