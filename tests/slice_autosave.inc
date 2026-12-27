// THE AUTOSAVE'S FOUR MOMENTS (the director, 2026-12-26): a room changed, the upgrade tree closed after a step was bought, Save and
// quit, a milestone -- each writes the quick save; the room's is spaced (one in 20 s), a milestone's never waits.
// Included by test_slice.cpp; alone: MM_SLICE_AUTOSAVE_ONLY=1 (the rest of the slice runs with the autosave off)
static void autosave_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    autosave_enable(true);
    const int vest = E("Room: Vestibule"), reading = E("Room: Reading Room");
    CHECK(vest >= 0 && reading >= 0);
    put_player3(X(vest, 0), 0.f, X(vest, 2));
    ticks(250);                                              // (past any first gap; the keeper settled in the Vestibule)
    // ---- 1. a room changed: one save; straight back again: none until the gap is over, then one ----
    int s0 = autosave_count(), m0 = g_saves_made;
    put_player3(X(reading, 0), 0.f, X(reading, 2));
    ticks(3);
    std::printf("autosave: into the Reading Room, %d saved\n", autosave_count() - s0);
    CHECK_EQ(autosave_count(), s0 + 1);
    CHECK_EQ(g_saves_made, m0 + 1);                          // (the quick save itself was written)
    put_player3(X(vest, 0), 0.f, X(vest, 2));
    ticks(3);
    CHECK_EQ(autosave_count(), s0 + 1);                      // (a fast change: not yet)
    ticks(200);
    std::printf("autosave: back in the Vestibule, %d saved after the gap\n", autosave_count() - s0 - 1);
    CHECK_EQ(autosave_count(), s0 + 2);
    // ---- 4. a milestone saves at once, even inside the room's gap: a room shelved through ----
    ticks(210);
    put_player3(X(reading, 0), 0.f, X(reading, 2));
    ticks(3);
    CHECK_EQ(autosave_count(), s0 + 3);                      // (the room's; the gap starts again)
    const int before = autosave_count();
    CHECK(shelve_room("reading-room") >= 0);
    ticks(3);
    std::printf("autosave: the Reading Room shelved, %d saved inside the gap\n", autosave_count() - before);
    CHECK(autosave_count() >= before + 1);
    // ---- 2. the upgrade tree: opened and closed with nothing bought, no save; with a step bought, one as it closes ----
    ticks(250);
    int b0 = autosave_count();
    upgrade_panel_set_open(true); ticks(3); upgrade_panel_set_open(false); ticks(3);
    CHECK_EQ(autosave_count(), b0);
    grant("teja", 2000); grant("pamor", 200);
    ticks(3);
    b0 = autosave_count();                                   // (a purse changed is no milestone, but be sure)
    const SpellBook& sb = catalog().spellbook;
    int spell = -1, step = -1;
    {
        SpellView sv = spell_view(P(g_pl));
        for (int i = 0; i < sb.spell_count && spell < 0; ++i)
            for (int u = 0; u < sb.spells[i].upgrade_count; ++u)
                if (spells_can_upgrade(sb.spells[i], sv, u) == UP_OK && ledger_can_afford(*reinterpret_cast<const Ledger*>(library()->ledger), sb.spells[i].upgrades[u].cost)) {
                    spell = i; step = u; break;
                }
    }
    CHECK(spell >= 0);
    if (spell >= 0) {
        const int bought = g_upgrades_bought;
        upgrade_panel_set_open(true); ticks(3);
        game::world_cmd_game(OP_UPGRADE, g_pl, int(sb.spells[spell].hash), step, 0, 0); ticks(3);
        CHECK_EQ(g_upgrades_bought, bought + 1);
        CHECK_EQ(autosave_count(), b0);                      // (not while it is open)
        upgrade_panel_set_open(false); ticks(3);
        std::printf("autosave: the tree closed after %s's step %d, %d saved\n", sb.spells[spell].id, step, autosave_count() - b0);
        CHECK_EQ(autosave_count(), b0 + 1);
    }
    // ---- 3. Save and quit writes the save (natively it stays in the game) ----
    const int q0 = g_saves_made;
    save_and_quit(g_pl);
    ticks(2);
    CHECK_EQ(g_saves_made, q0 + 1);
    // ---- a world taken up (Continue) saves nothing by itself: fp-tests' e2e_save_asked on 827f134f, the save changed 6 s after a
    //      Continue. The keeper is put in another room first, so the load sets it down in a different one from the frame before ----
    {
        put_player3(X(vest, 0), 0.f, X(vest, 2));
        ticks(250);
        const int len = bliss_serialize();
        const std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + (len > 0 ? len : 0));
        put_player3(X(reading, 0), 0.f, X(reading, 2));
        ticks(250);                                          // (its own room change saved, and the gap over)
        const int l0 = g_saves_made;
        CHECK(bliss_deserialize_now(save.data(), int(save.size())) != 0);
        g_pl = E("Librarian");
        save_after_load(MM_SAVE_VERSION);
        ticks(80);                                           // (8 s of play after the load)
        std::printf("autosave: a world taken up, %d saved in the 8 s after\n", g_saves_made - l0);
        CHECK_EQ(g_saves_made, l0);
        std::printf("autosave: after the load: %s; the keeper in room %d\n", autosave_state(), room_idx_at(world_pos(g_pl)));
        put_player3(X(reading, 0), 0.f, X(reading, 2));      // (and once settled, a room changed saves as ever: at once, or when
        ticks(3);                                            //  the 20 s since the last save are up)
        std::printf("autosave: moved: %s; the keeper in room %d\n", autosave_state(), room_idx_at(world_pos(g_pl)));
        for (int k = 0; k < 220 && g_saves_made == l0; ++k) ticks(1);
        CHECK_EQ(g_saves_made, l0 + 1);
    }
    // ---- A FORMER JOINER'S PAGE (the multiplayer session, 2026-12-27): the host's world taken as a joiner takes it, the session then
    //      gone -- "host" again, but the world is the librarian's: no autosave, no "Could not save", and a save says why. The engine's
    //      own smoke test's way (bliss_net_package_write / load), in one process ----
    {
        ticks(250);
        CHECK(bliss_net_host(0) != 0);
        int n = 0;
        for (int i = 0; i < 3 && n <= 0; ++i) { n = bliss_net_package_write(1, 0); if (n <= 0) ticks(1); }
        CHECK(n > 0);
        const std::vector<unsigned char> pkg(bliss_net_package_ptr(), bliss_net_package_ptr() + (n > 0 ? n : 0));
        bliss_net_stop();
        if (n > 0) {
            std::memcpy(bliss_net_package_reserve(n), pkg.data(), size_t(n));
            bliss_net_package_load(n);
        }
        bliss_net_stop();
        CHECK_EQ(bliss_net_foreign_world(), 1);
        g_pl = E("Librarian");
        ticks(80);                                           // (settled)
        const int f0 = g_saves_made;
        int kind = 0;
        put_player3(X(vest, 0), 0.f, X(vest, 2));
        ticks(220);
        put_player3(X(reading, 0), 0.f, X(reading, 2));
        ticks(220);
        std::printf("autosave: a former joiner's page, %d saved; the newest line \"%s\"\n", g_saves_made - f0, message_text(0, &kind));
        CHECK_EQ(g_saves_made, f0);
        CHECK(!std::strstr(message_text(0, &kind), "Could not save"));
        quick_save_now();
        ticks(1);
        std::printf("autosave: a save asked there says \"%s\"\n", message_text(0, &kind));
        CHECK(std::strstr(message_text(0, &kind), "Only the librarian keeps the save.") != nullptr);
        CHECK_EQ(g_saves_made, f0);
        CHECK(load_scene());                                 // (a house of its own again: a scene load clears it)
        g_pl = E("Librarian");
        ticks(3);
        CHECK_EQ(bliss_net_foreign_world(), 0);
        quick_save_now();
        CHECK_EQ(g_saves_made, f0 + 1);
    }
    // ---- and never with it off (the rest of the slice): a room changed, nothing written ----
    autosave_enable(false);
    ticks(250);
    const int off0 = g_saves_made;
    put_player3(X(vest, 0), 0.f, X(vest, 2));
    ticks(3);
    CHECK_EQ(g_saves_made, off0);
}
