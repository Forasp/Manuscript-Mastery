// THE JOURNAL'S CONTENTS (src/mm_journal.cpp): pages, the keeper's own words, what is new, the leads, and all of it with the save.
// Included by test_slice.cpp; alone: MM_SLICE_JOURNAL_ONLY=1
static void journal_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    journal_unpack("");
    ticks(20);
    while (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3); }
    const Catalog& cat = catalog();
    const int here = cat.find_room("vestibule"), far_room = cat.find_room("orrery");
    int rooms[64];
    CHECK(journal_rooms(rooms, 64) == 1 && rooms[0] == here);
    JournalLine l[128];
    const int n0 = journal_page(g_pl, here, l, 128);
    CHECK(n0 > 0 && l[0].kind == JL_DETAIL && l[0].text[0]);
    CHECK_EQ(journal_page(g_pl, far_room, l, 128), 0);                  // (not entered: nothing of it)
    // ---- new until looked at, and new again when something is added ----
    CHECK(journal_new(g_pl, here) && !journal_new(g_pl, far_room));
    journal_seen(g_pl, here);
    CHECK(!journal_new(g_pl, here));
    int fact = -1;
    for (int f = 0; f < cat.fact_count && fact < 0; ++f) if (cat.facts[f].needed_in == here && cat.facts[f].hint[0]) fact = f;
    CHECK(fact >= 0);
    learn(cat.facts[fact].id, 0);
    KnowledgeView kv = knowledge_view(g_pl);
    knowledge_pin(kv, cat.facts[fact].hash);
    const int n1 = journal_page(g_pl, here, l, 128);
    CHECK_EQ(n1, n0 + 1);
    CHECK(l[n1 - 1].kind == JL_READ && l[n1 - 1].text[0]);
    CHECK(journal_new(g_pl, here));
    journal_seen(g_pl, here);
    // ---- the keeper's own words: not news, cut to the limit by characters ----
    CHECK(!*journal_note(here));
    journal_note_set(here, "The lamp by the door\nis the one she meant. \xC3\x86 \\ /");
    CHECK(!std::strcmp(journal_note(here), "The lamp by the door\nis the one she meant. \xC3\x86 \\ /") && !journal_new(g_pl, here));
    std::string many;
    for (int i = 0; i < 1500; ++i) many += "\xC3\xA9";
    journal_note_set(far_room, many.c_str());
    CHECK_EQ(int(std::strlen(journal_note(far_room))), journal_note_max() * 2);
    // ---- leads: a puzzle under the eye for a second, or tried; never one only walked past, a secret one, or one with no name passed ----
    JournalLead L[64];
    CHECK_EQ(journal_leads(g_pl, L, 64), 0);
    int named = 0, secret = 0;
    for (int pi = 0; pi < cat.puzzle_count; ++pi) {
        char key[64];
        std::snprintf(key, sizeof(key), "lead.%s", cat.puzzles[pi].id);
        named += cat.message_text(key, nullptr) != nullptr;
        secret += cat.puzzles[pi].tier == TIER_SILENT;
        journal_met(pi);
    }
    const int all = journal_leads(g_pl, L, 64);
    CHECK(all > 0);
    for (int i = 0; i < all; ++i) CHECK(L[i].room == here && L[i].name[0]);      // (only of the rooms entered)
    {   // every room entered: each under the room its thing stands in, in order, none secret
        const std::vector<i32> had(library()->rooms_seen, library()->rooms_seen + 4);
        for (i32& w : library()->rooms_seen) w = -1;
        static JournalLead M[128];
        const int m = journal_leads(g_pl, M, 128);
        const auto under = [&](const char* name) { for (int i = 0; i < m; ++i) if (!std::strcmp(M[i].name, name)) return M[i].room; return -1; };
        for (int i = 1; i < m; ++i) CHECK(M[i].room >= M[i - 1].room);
        for (const auto& [id, room] : { std::pair<const char*, const char*>{ "lodestone-stack.filings-door", "tablet-vault" }, { "returns.register-lock", "vestibule" } }) {
            const char* nm = cat.message_text((std::string("lead.") + id).c_str(), nullptr);
            CHECK(nm != nullptr);
            if (nm) { std::printf("journal: \"%s\" under %s\n", nm, under(nm) >= 0 ? cat.rooms[under(nm)].name : "(not listed)"); CHECK_EQ(under(nm), cat.find_room(room)); }
        }
        std::printf("journal: %d leads with every room entered\n", m);
        CHECK(m >= 40);
        std::copy(had.begin(), had.end(), library()->rooms_seen);
    }
    std::printf("journal: the Vestibule's page %d lines; %d puzzles, %d secret, %d with a name for the leads, %d listed when all are met\n", n1, cat.puzzle_count, secret, named, all);
    CHECK(all <= named);
    const int diff = library()->difficulty;
    library()->difficulty = DIFF_HARD;
    CHECK(!journal_leads_shown() && journal_leads(g_pl, L, 64) == 0);
    const int hard = journal_page(g_pl, here, l, 128);
    CHECK(hard == 1 && l[0].kind == JL_READ);                            // (on Hard: what was pinned, and nothing noted for you)
    library()->difficulty = diff;
    // ---- with the save, as text ----
    const std::string packed = journal_pack();
    journal_unpack("");
    CHECK(!*journal_note(here) && journal_new(g_pl, here));
    journal_unpack(packed);
    CHECK(journal_pack() == packed && !journal_new(g_pl, here) && !std::strncmp(journal_note(here), "The lamp by the door\n", 21));
    CHECK_EQ(journal_leads(g_pl, L, 64), all);
    journal_unpack("no such book");
    CHECK(!*journal_note(here));
    // ---- come across by looking: a prompt under the eye a moment is none, a second is one ----
    journal_unpack("");
    int door = -1, pz = -1;
    for (int pi = 0; pi < cat.puzzle_count && pz < 0; ++pi) {
        const PuzzleDef& z = cat.puzzles[pi];
        if (z.tier == TIER_SILENT || z.prompt_object < 0 || !z.prompt[0]) continue;
        const int e = find_object(cat.names.at(z.prompt_object));
        if (e < 0 || !in_world(e) || room_idx_at(world_pos(e)) != here) continue;
        go_to(e);
        const float ex = X(g_pl, 0), ey = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez = X(g_pl, 2);
        const float dx = X(e, 0) - ex, dy = X(e, 1) + 1.f - ey, dz = X(e, 2) - ez;
        look_set(int(std::atan2(dx, dz) * 1000.f), int(std::atan2(-dy, std::sqrt(dx * dx + dz * dz)) * 1000.f));
        ticks(3);
        if (hud_prompt_puzzle() >= 0) { door = e; pz = hud_prompt_puzzle(); }
    }
    CHECK(pz >= 0);
    if (pz >= 0) {
        const std::string line = std::string("met ") + cat.puzzles[pz].id + "\n";
        CHECK(journal_pack().find(line) == std::string::npos);
        ticks(12);
        CHECK(journal_pack().find(line) != std::string::npos);
        std::printf("journal: %s, come across at %s\n", cat.puzzles[pz].id, object_name(door));
    }
}
