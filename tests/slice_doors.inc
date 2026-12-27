// A LOCKED DOOR SAYS SO, AND WHY (the Reading Room's offered "go through" and answered "Locked."). Included by test_slice.cpp; alone:
// MM_SLICE_DOORS_ONLY=1
static void doors_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    while (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }
    auto& comps = game::W_comps();
    // ---- every door in the house: a locked one has a reason to give ----
    int locked = 0, priced = 0, open = 0, mute = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.door), i);
        const auto* d = state_of<DoorState>(T.door, e);
        if (d->def < 0) continue;
        const DoorShut s = door_shut(e);
        char why[480];
        ++(s == DOOR_LOCKED ? locked : s == DOOR_PRICED ? priced : open);
        if (s != DOOR_LOCKED) continue;
        CHECK(*door_reason(e, why, sizeof(why)) != 0);
        CHECK(!std::strcmp(examine_text(e), why));
        if (!std::strcmp(why, "Locked.")) { ++mute; std::printf("  (%s, %s: only \"Locked.\")\n", catalog().doors[d->def].id, object_name(e)); }
    }
    std::printf("doors: %d locked, %d that open for a price, %d open; %d locked ones have no line of their own\n", locked, priced, open, mute);
    CHECK(locked > 10 && open >= 1);                            // (a new game: nearly all are still shut)
    // ---- A RENOWN DOOR SAYS WHAT IT WANTS (the director, 2026-12-26): "Need [X] more Renown to open.", the renown still needed ----
    {
        static const struct { const char* door; int renown; } RD[] = { { "Hearth Hall Door", 5 }, { "Scriptorium Door", 2 } };
        for (const auto& rd : RD) {
            char why[480], want[64];
            std::snprintf(want, sizeof(want), "Need %d more Renown to open.", rd.renown - int(ledger_balance(LK_RENOWN)));
            door_reason(E(rd.door), why, sizeof(why));
            std::printf("doors: %s says \"%s\"\n", rd.door, why);
            CHECK(!std::strcmp(why, want));
            CHECK(!std::strstr(why, "know you"));
        }
    }
    // ---- the Reading Room's: the hover, and the count going down ----
    const int door = E("Reading Room Doors");
    const auto hover = [&]() {
        go_to(door);
        ticks(1);
        {   // (from 1.8 m: within the door's pick sphere, 0.9 m round its middle, the ray starts inside it and finds only its far side)
            const float ax = X(g_pl, 0) - X(door, 0), az = X(g_pl, 2) - X(door, 2), al = std::max(0.01f, std::hypot(ax, az));
            put_player3(X(door, 0) + ax / al * 1.8f, X(g_pl, 1), X(door, 2) + az / al * 1.8f);
            ticks(2);
        }
        const float ex = X(g_pl, 0), ey = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez = X(g_pl, 2);
        const float dx = X(door, 0) - ex, dy = X(door, 1) + 1.2f - ey, dz = X(door, 2) - ez;
        look_set(int(std::atan2(dx, dz) * 1000.f), int(std::atan2(-dy, std::sqrt(dx * dx + dz * dz)) * 1000.f));
        ticks(3);
        const int t = frame_view().target, l = frame_view().looked_at;   // (a door is aimed at as the thing looked at, as the prompt takes it)
        if (t != door && l != door) std::printf("  (aimed at %s, looking at %s, from %.2f %.2f %.2f; the door at %.2f %.2f %.2f)\n", t >= 0 ? object_name(t) : "nothing", l >= 0 ? object_name(l) : "nothing", ex, ey, ez, X(door, 0), X(door, 1), X(door, 2));
        return t == door || l == door;
    };
    const auto why_now = [&]() { static char why[480]; return std::string(door_reason(door, why, sizeof(why))); };
    CHECK_EQ(int(door_shut(door)), int(DOOR_LOCKED));
    CHECK(hover());
    // ---- RIGHT UP AT IT: 0.3, 0.6 and 0.9 m from its middle (inside its pick sphere), the door is aimed at when faced, and never when
    //      the player has turned aside or away ----
    {
        const float ax = X(g_pl, 0) - X(door, 0), az = X(g_pl, 2) - X(door, 2), al = std::max(0.01f, std::hypot(ax, az));
        int faced = 0, aside = 0;
        for (const float dist : { 0.3f, 0.6f, 0.9f }) {
            put_player3(X(door, 0) + ax / al * dist, X(g_pl, 1), X(door, 2) + az / al * dist);
            ticks(2);
            const float ex = X(g_pl, 0), ey = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez = X(g_pl, 2);
            const float dx = X(door, 0) - ex, dy = X(door, 1) + 1.2f - ey, dz = X(door, 2) - ez;
            const int yaw = int(std::atan2(dx, dz) * 1000.f), pitch = int(std::atan2(-dy, std::sqrt(dx * dx + dz * dz)) * 1000.f);
            look_set(yaw, pitch);
            ticks(3);
            const bool at = frame_view().target == door;
            faced += at;
            std::printf("  (%.1f m from the door's middle, %.2f m from it as the body stands: faced, %s)\n", dist, std::hypot(X(g_pl, 0) - X(door, 0), X(g_pl, 2) - X(door, 2)), at ? "aimed at" : "NOT aimed at");
            for (const int turn : { 1571, 3142, -1571 }) {           // (a quarter turn each way, and away)
                look_set(yaw + turn, 0);
                ticks(3);
                aside += frame_view().target == door;
            }
        }
        CHECK_EQ(faced, 3);
        CHECK_EQ(aside, 0);
        CHECK(hover());                                         // (and from 1.8 m, as before)
    }
    const std::string line = play::debug_text();
    if (line.find("(locked)") == std::string::npos) std::printf("  (the hover: \"%s\")\n", line.c_str());
    CHECK(line.find("(locked)") != std::string::npos && line.find("[F] examine") != std::string::npos && line.find("go through") == std::string::npos);
    std::vector<int> vols = volumes_of("a-short-key-to-the-order");
    CHECK(vols.size() == 8);
    const int diff = library()->difficulty;
    library()->difficulty = DIFF_EASY;
    CHECK(why_now().find("8 volumes of A Short Key are not home yet") != std::string::npos);
    for (size_t k = 0; k + 1 < vols.size(); ++k) { place_in_slot_now(g_pl, vols[k], shelf_home_slot(vols[k])); ticks(1); }
    CHECK(why_now().find("1 volume of A Short Key is not home yet") != std::string::npos);
    library()->difficulty = DIFF_HARD;
    CHECK(why_now().find("not home yet") == std::string::npos);
    library()->difficulty = diff;
    // ---- one shelved, then taken out again, still counts, for the lock and for the line; and through a save ----
    game::world_cmd_game(OP_GRAB, g_pl, vols[0], 0, 0, 0);
    ticks(2);
    place_in_slot_now(g_pl, vols.back(), shelf_home_slot(vols.back()));
    if (P(g_pl)->held != vols[0]) { go_to(vols[0]); game::world_cmd_game(OP_GRAB, g_pl, vols[0], 0, 0, 0); }
    ticks(2);
    CHECK(I(vols[0])->mode != IM_SLOTTED);
    CHECK(why_now().find("not home yet") == std::string::npos);
    const int n = bliss_serialize();
    const std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
    CHECK(load_scene() && bliss_deserialize_now(save.data(), int(save.size())) != 0);
    g_pl = E("Librarian");
    ticks(3);
    char after[480];
    CHECK(std::strstr(door_reason(E("Reading Room Doors"), after, sizeof(after)), "not home yet") == nullptr);
    // ---- the hall a quarter right: the doors open, though that volume is not on its shelf ----
    const int hall = catalog().find_room("vestibule");
    std::vector<int> books;
    for (u32 i = 0, m = comps.instance_count(u32(T.item)); i < m; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        if (I(e)->mode == IM_LOOSE && I(e)->cat >= 0 && catalog().items[I(e)->cat].is_book && catalog().items[I(e)->cat].home_room == hall && in_world(e)) books.push_back(e);
    }
    for (int e : books) {
        const int h = shelf_home_slot(e);
        if (h < 0 || S(h)->occupant >= 0) continue;
        place_in_slot_now(g_pl, e, h);
        if (catalog().items[I(e)->cat].book_hash != fact_hash("a-short-key-to-the-order") && state_of<RoomState>(T.room, room_of(g_pl))->restoration >= 26) break;
    }
    ticks(5);
    CHECK_EQ(int(door_shut(E("Reading Room Doors"))), int(DOOR_OPEN));
}
