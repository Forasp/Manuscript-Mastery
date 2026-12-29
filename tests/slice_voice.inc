// THE NARRATION IN THE HOUSE (src/mm_voice.cpp, docs/narration.md; the rules alone: tests/test_narration.cpp). A native build has
// no speakers, so the test is the shell: it takes the engine's sound requests and says how each line stands. The letter set
// down, a book closed and one shelved, a menu and a book over a line, the key, the switch, what a save keeps, and the
// Turning waiting for an ending's line. Included by test_slice.cpp; alone: MM_SLICE_VOICE_ONLY=1
extern "C" {
int bliss_audio_event_count();
const float* bliss_audio_events();
int bliss_audio_event_stride();
const char* bliss_audio_event_name(int k);
void bliss_audio_events_clear();
void bliss_audio_shot_note(int handle, int state, int ms);
int bliss_captions_count();
const char* bliss_caption_text(int i);
}
struct VoiceShell {                                          // the speakers: what is asked of them, and how each line stands
    int handle = 0, started = 0, stopped = 0, ducks = 0, overlaps = 0;
    bool paused = false;
    float ms = 0.f;
    std::string line;
    std::vector<std::string> said;
    void drain() {
        const float* F = bliss_audio_events();
        const int st = bliss_audio_event_stride();
        for (int k = 0, n = bliss_audio_event_count(); k < n; ++k) {
            const float* o = F + k * st;
            const int op = int(o[8]), h = int(-1.f - o[0]);
            if (op == 6) { overlaps += handle != 0; handle = h; ms = 0.f; paused = false; line = bliss_audio_event_name(k); said.push_back(line); ++started; }
            if (op == 7 && h == handle) paused = true;
            if (op == 8 && h == handle) { paused = false; if (o[11] >= 0.f) ms = o[11] * 1000.f; }
            if (op == 1 && h == handle && handle) { handle = 0; ++stopped; }
            if (op == 4 && int(o[4]) == game::BUS_MUSIC && o[2] < 0.4f) ++ducks;
        }
        bliss_audio_events_clear();
    }
    void run(float seconds, bool notes = true) {
        for (int i = 0, n = int(seconds * 10.f + 0.5f); i < n; ++i) {
            ticks(1);
            drain();
            if (!handle || !notes) continue;
            if (!paused) ms += 100.f;
            const int l = catalog().voice.find_line(line.c_str());
            if (l >= 0 && ms >= float(catalog().voice.lines[size_t(l)].ms)) { bliss_audio_shot_note(handle, 0, 0); handle = 0; }
            else bliss_audio_shot_note(handle, paused ? 3 : 2, int(ms));
        }
    }
    void finish() { for (int i = 0; i < 1200 && handle; ++i) run(0.1f); run(0.3f); }
};
static int voice_heard_n() { int n = 0; for (i32 h : P(g_pl)->voice_heard) n += h != 0; return n; }
static int voice_item(const char* work, int nth) {            // a volume of a work, that stands somewhere in this room
    const VoiceData& d = catalog().voice;
    const int g = d.find_group(work);
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (g >= 0 && d.group_of_item(it->cat) == g && nth-- == 0) return comps.instance_entity(u32(T.item), i);
    }
    return -1;
}
// a book read in the hand, and shut
static void voice_read(VoiceShell& sh, int item, float seconds) {
    hands_take(g_pl, item);
    sh.run(0.2f);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    sh.run(seconds);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    sh.run(0.2f);
}
static void voice_put_down(VoiceShell& sh) { if (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); sh.run(0.3f); } }

static void voice_check() {
    // ---- every place the rules name is in this scene ----
    const char* missing = nullptr;
    const int found = voice_places_found(&missing);
    std::printf("narration: %d places found%s%s\n", found, missing ? ", missing " : "", missing ? missing : "");
    // (the counts from the rules themselves, voice_rules.json: a new place or entrance needs no edit here -- #324's Reaction Mass
    //  entrance failed GitHub's run on the old 45 / 28)
    int places_in_rules = 0, entrances_in_rules = 0;
    for (const VoiceGroup& G : catalog().voice.groups) { places_in_rules += G.kind == VOICE_PLACE; entrances_in_rules += G.kind == VOICE_PLACE && G.entrance; }
    std::printf("narration: the rules name %d places, %d of them entrances\n", places_in_rules, entrances_in_rules);
    CHECK_EQ(found, places_in_rules);
    CHECK(places_in_rules >= 46 && entrances_in_rules >= 29);    // (a floor: none lost; 46 and 29 since Reaction Mass's, 2026-12-26)
    CHECK(!missing);
    VoiceShell sh;
    CHECK(load_scene());
    g_pl = E("Librarian");
    // ---- and every NAME of them, one by one (a place may have several), in its own room; a thing used can be used ----
    {
        const VoiceData& d = catalog().voice;
        std::multimap<std::string, int> all;
        auto& ents = game::W_entities();
        for (int e = 1, hi = int(ents.high_index()); e < hi; ++e) if (ents.is_object(e)) all.emplace(object_name(e), e);
        int names = 0, bad = 0;
        const auto check = [&](const VoiceGroup& G, const std::string& name, int room, bool used) {
            ++names;
            bool there = false, here = false;
            const auto r = all.equal_range(name);
            for (auto i = r.first; i != r.second; ++i) {
                there = true;
                here = here || (room_idx_at(world_pos(i->second)) == room && (!used || U(i->second)));
            }
            if (here) return;
            ++bad;
            std::printf("narration: \"%s\" (%s) is %s\n", name.c_str(), G.id.c_str(), !there ? "not in the scene" : used ? "not a thing used in its room" : "not in its room");
        };
        for (const VoiceGroup& G : d.groups) {
            for (const std::string& n : G.near_) check(G, n, G.room, false);
            if (G.use_of.empty()) continue;
            std::string id = d.lines[size_t(G.uses[0].line)].id;     // (its room is its line's: vo_flett_<room>_<n>)
            id = id.substr(9, id.rfind('_') - 9);
            std::replace(id.begin(), id.end(), '_', '-');
            const int room = catalog().find_room(id.c_str());
            CHECK(room >= 0);
            check(G, G.use_of, room, true);
        }
        std::printf("narration: %d names, %d not where they should be\n", names, bad);
        CHECK_EQ(names, 21);
        CHECK_EQ(bad, 0);
    }
    voice_set_enabled(true);
    voice_set_on(true);
    game::world_persist_set("mm.narration.next", "1");
    bliss_audio_events_clear();
    // ---- THE LETTER: nothing while it is held or read; its line once it is set down ----
    sh.run(2);
    const int letter = item_named("letter-of-appointment");
    CHECK(letter >= 0 && P(g_pl)->held == letter);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    sh.run(5);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    sh.run(5);
    CHECK_EQ(sh.started, 0);
    voice_put_down(sh);
    sh.run(4);
    std::printf("narration: after the letter: %s\n", voice_state_text());
    CHECK_EQ(sh.started, 1);
    CHECK(sh.line == "vo_flett_opening_1");
    CHECK(sh.ducks > 0 && bliss_captions_count() >= 1);
    put_player3(0.f, 0.f, 2.f);                                     // (away from the outer doors: their own line is theirs to say)
    // ---- A BOOK OPENED OVER IT: held, no caption; and on again when it is shut ----
    sh.run(5);
    const int reg = voice_item("keepers-registers", 0), reg2 = voice_item("keepers-registers", 1);
    CHECK(reg >= 0 && reg2 >= 0);
    hands_take(g_pl, reg);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    sh.run(4);
    CHECK(sh.handle && sh.paused && P(g_pl)->reading == reg);
    const float held_at = sh.ms;
    sh.run(5);
    CHECK(sh.ms == held_at);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);               // (its own line is offered now, and waits its turn)
    sh.run(3);
    CHECK(sh.handle && !sh.paused && sh.started == 1);
    CHECK_EQ(voice_heard_n(), 0);
    sh.finish();
    CHECK_EQ(voice_heard_n(), 1);
    CHECK_EQ(int(P(g_pl)->voice_version), 1);
    sh.run(5);
    CHECK_EQ(sh.started, 1);                                        // a short pause between two ...
    sh.run(4);
    CHECK_EQ(sh.started, 2);                                        // ... and the book shut over the first has its turn
    CHECK(sh.line.find("vo_flett_vestibule_") == 0);
    std::printf("narration: the register's: %s\n", sh.line.c_str());
    // ---- A MENU over it holds it too ----
    sh.run(3);
    journal_set_open(true);
    sh.run(1);
    CHECK(sh.paused);
    journal_set_open(false);
    sh.run(3);
    CHECK(!sh.paused && sh.handle);
    sh.finish();
    CHECK_EQ(voice_heard_n(), 2);
    // ---- WHAT A SAVE KEEPS: the heard lines and the run's version come back; what was heard after it does not ----
    voice_put_down(sh);
    sh.run(10);
    const int n = game::world_serialize();
    const std::vector<unsigned char> save(game::world_serialized(), game::world_serialized() + (n > 0 ? n : 0));
    const std::vector<i32> was(P(g_pl)->voice_heard, P(g_pl)->voice_heard + MM_VOICE_CAP);
    voice_debug_clock(300000.f, 300000.f);
    voice_read(sh, reg2, 4);
    sh.run(3);
    CHECK_EQ(sh.started, 3);
    const std::string third = sh.line;
    sh.finish();
    CHECK_EQ(voice_heard_n(), 3);
    CHECK(load_scene() && bliss_deserialize_now(save.data(), int(save.size())) != 0);
    const SaveLoadReport rep = save_after_load(0);
    g_pl = E("Librarian");
    put_player3(0.f, 0.f, 2.f);
    sh.run(1);
    CHECK_EQ(rep.from, MM_SAVE_VERSION);
    CHECK(!std::memcmp(was.data(), P(g_pl)->voice_heard, sizeof(i32) * MM_VOICE_CAP));
    CHECK_EQ(int(P(g_pl)->voice_version), 1);
    voice_debug_clock(300000.f, 300000.f);
    voice_put_down(sh);
    voice_read(sh, voice_item("keepers-registers", 1), 4);
    sh.run(3);
    std::printf("narration: after the load: %s (was %s)\n", sh.line.c_str(), third.c_str());
    CHECK(sh.started == 4 && sh.line == third);                     // (that one again: the save had not heard it)
    // ---- THE KEY's way out, and THE SWITCH ----
    voice_set_on(false);
    sh.run(1);
    CHECK(!sh.handle && sh.stopped == 1);
    CHECK_EQ(voice_heard_n(), 2);                                   // (switched off is not heard)
    voice_put_down(sh);
    voice_debug_clock(900000.f, 900000.f);
    voice_read(sh, voice_item("keepers-registers", 1), 4);
    sh.run(20);
    CHECK_EQ(sh.started, 4);
    voice_set_on(true);
    // ---- SHELVED after ten quiet minutes, unread ----
    voice_put_down(sh);
    {
        const int b = voice_item("things-found", 0);
        const int home = b >= 0 ? shelf_home_slot(b) : -1;
        CHECK(b >= 0 && home >= 0);
        const auto shelve = [&](bool quiet) {
            voice_debug_clock(900000.f, quiet ? 600000.f : 100000.f);
            hands_take(g_pl, b);
            sh.run(0.3f);
            const int oc = S(home)->occupant;
            if (oc >= 0 && oc != b) return false;
            // (stood in front of the home, on the floor under that spot: #250 spread this set over the Vestibule's cases,
            //  galleries too, and the first volume's home is 4.4 m up -- a body on the ground under it cannot reach it)
            const float x = X(home, 0), y = X(home, 1), z = X(home, 2);
            put_player3(x, 0.f, z, 0);
            sh.run(0.3f);
            bool stood = false;
            for (int k = 0; k < 8 && !stood; ++k)
                for (float out : { 0.7f, 1.0f }) {
                    const float a = float(k) * 0.785398f, px = x + std::sin(a) * out, pz = z + std::cos(a) * out;
                    game::WorldPhysHit h{};
                    if (!game::world_phys_raycast(Vec3fp{ milli_fp(mu(px)), milli_fp(mu(y + 0.3f)), milli_fp(mu(pz)) },
                                                  Vec3fp{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) }, milli_fp(mu(6.f)), 1u, &h, -1)) continue;
                    const float fy = y + 0.3f - fp_milli(h.t) / 1000.f / float(UNITS_PER_METRE);
                    if (y - fy < 0.2f || y - fy > 2.2f) continue;
                    if (physics().overlaps_static(Vec3fp{ milli_fp(mu(px)), milli_fp(mu(fy + 1.0f)), milli_fp(mu(pz)) }, milli_fp(mu(0.28f)))) continue;
                    put_player3(px, fy, pz, 0);
                    stood = true;
                    break;
                }
            CHECK(stood);
            game::world_cmd_game(OP_PLACE, g_pl, home, 0, 0, 0);
            sh.run(4);
            return true;
        };
        const int before = sh.started;
        if (shelve(false)) {
            CHECK_EQ(sh.started, before);
            shelve(true);
            std::printf("narration: shelved after a long quiet: %s\n", voice_state_text());
            CHECK_EQ(sh.started, before + 1);
        }
        sh.finish();
    }
    // ---- THREE VOLUMES OF ONE SET, read and shut one after another: their three lines, one at a time, and how long that is ----
    {
        voice_put_down(sh);
        std::fill(P(g_pl)->voice_heard, P(g_pl)->voice_heard + MM_VOICE_CAP, 0);
        voice_scene_reset();                                        // (and what it remembers itself of this world)
        sh.run(10);
        const int before = sh.started;
        for (int k = 0; k < 3; ++k) { voice_read(sh, voice_item("things-found", k), 3.2f); voice_put_down(sh); }
        int tenths = 0, sounding = 0;
        for (int quiet = 0; quiet < 120 && tenths < 4000; ++tenths) { sh.run(0.1f); quiet = sh.handle ? 0 : quiet + 1; sounding += sh.handle != 0; }
        std::printf("narration: three volumes shut within ten seconds: %d lines, %.0f s of voice, the last word %.0f s after the third was shut\n",
                    sh.started - before, sounding / 10.0, (tenths - 120) / 10.0);
        CHECK_EQ(sh.started, before + 3);
        CHECK(tenths > 1000 && tenths < 1600);
    }
    // ---- THE TURNING WAITS for an ending's line, behind one already begun, and no longer ----
    {
        LibraryState* lib = library();
        voice_put_down(sh);
        voice_debug_clock(900000.f, 0.f);
        voice_read(sh, voice_item("keepers-registers", 1), 4);
        voice_put_down(sh);
        sh.run(4);
        CHECK(sh.handle != 0 && sh.line.find("vo_flett_vestibule_") == 0);
        const int before = sh.started;
        lib->wheel_ready = 1;
        library_set_flag("laid-last-page");
        ending_try("the narration's check", "write-back");
        CHECK(lib->turning == 1);
        sh.run(15);
        CHECK(sh.started == before && sh.handle != 0);               // what was being said is finished first
        CHECK(!run_ngplus_pending());                               // (its beat is 9 s: without the lines it would have begun)
        sh.finish();
        sh.run(10);
        CHECK(sh.started == before + 1 && sh.line == "vo_flett_write_back_1");
        CHECK(!run_ngplus_pending());
        sh.finish();
        sh.run(1);
        CHECK(run_ngplus_pending());
        run_pending_drop();
        lib->turning = 0;
    }
    sh.finish();
    // ---- EVERY PLACE CAN BE STOOD AT: somewhere by one of its objects a keeper comes to rest, and is there ----
    for (const VoiceGroup& G : catalog().voice.groups) {
        if (G.kind != VOICE_PLACE || G.entrance) continue;
        bool at = false;
        for (const std::string& name : G.near_) {
            const int e = E(name.c_str());
            for (int k = 0; k < 24 && !at && e >= 0; ++k) {
                const float a = float(k % 8) * 0.785398f, r = float(G.radius_mm) / 1000.f * (0.35f + 0.25f * float(k / 8));
                put_player3(X(e, 0) + std::sin(a) * r, X(e, 1) + 0.2f, X(e, 2) + std::cos(a) * r, 0);
                ticks(12);                                          // (it falls to the floor it finds)
                const float y0 = X(g_pl, 1);
                ticks(3);
                at = std::fabs(X(g_pl, 1) - y0) < 0.02f && voice_at_place(G.id.c_str());
            }
            if (at) break;
        }
        if (!at) std::printf("narration: nowhere to stand at %s\n", G.id.c_str());
        CHECK(at);
    }
    bliss_audio_events_clear();
    // ---- EVERY ROOM WITH AN ENTRANCE: walked into in a new game; and by a keeper who has long known it, in a save from before
    //      the narration: there already when the game is continued, and coming in ----
    const std::vector<unsigned char> before_it = stuck_file(MM_PROJECT_DIR "/../tests/fixtures/saves/v015_ngplus_thrown.sav");
    CHECK(!before_it.empty());
    int rooms = 0;
    for (const VoiceGroup& G : catalog().voice.groups) {
        if (!G.entrance) continue;
        ++rooms;
        int re = -1;                                                    // (its room object, by its id)
        for (u32 i = 0, k = game::W_comps().instance_count(u32(T.room)); i < k && re < 0; ++i) {
            const auto* rs = static_cast<const RoomState*>(game::W_comps().instance_state(u32(T.room), i));
            if (!std::strcmp(game::W_table().get_str(u32(rs->room_id)), catalog().rooms[G.room].id)) re = game::W_comps().instance_entity(u32(T.room), i);
        }
        CHECK(re >= 0);
        const auto go = [&](bool in) { const int e = in ? re : E("Room: Vestibule"); put_player3(X(e, 0), X(e, 1) + 0.2f, X(e, 2) + 2.f, 0); };
        const auto its_line = [&](int since) { return sh.started == since + 1 && sh.line == catalog().voice.lines[size_t(G.uses[0].line)].id; };
        for (int way = 0; way < 3; ++way) {                             // 0 a new game; 1 the older save, walking in; 2 continued there
            CHECK(load_scene());
            if (way) { CHECK(bliss_deserialize_now(before_it.data(), int(before_it.size())) != 0); save_after_load(0); }
            g_pl = E("Librarian");
            sh.handle = 0;
            game::world_persist_set("mm.narration.next", "1");
            game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
            sh.run(1);                                                  // (a new game's letter comes to the hand; while it is there nothing else speaks)
            voice_put_down(sh);
            go(false);
            voice_scene_reset();
            sh.run(8);
            if (sh.handle) { bliss_audio_shot_note(sh.handle, 0, 0); sh.handle = 0; sh.run(0.3f); }     // (the letter's own line)
            voice_debug_clock(900000.f, 0.f);
            go(true);
            if (way == 2) {                                             // saved standing there, and taken up again
                ticks(10);
                const int n = game::world_serialize();
                const std::vector<unsigned char> save(game::world_serialized(), game::world_serialized() + (n > 0 ? n : 0));
                CHECK(load_scene() && bliss_deserialize_now(save.data(), int(save.size())) != 0);
                save_after_load(0);
                g_pl = E("Librarian");
                CHECK(room_seen(G.room));
                voice_debug_clock(900000.f, 0.f);
            }
            const int since = sh.started;
            sh.run(1);
            CHECK(sh.started == since);                                 // not at once
            sh.run(24);                                                 // (the messages that come with a room go first: 20 s at the most)
            if (!its_line(since)) std::printf("narration: into %s (%d): %s, %s\n", G.id.c_str(), way, sh.line.c_str(), voice_state_text());
            CHECK(its_line(since));
            if (sh.handle) { bliss_audio_shot_note(sh.handle, 0, 0); sh.handle = 0; }
            sh.run(0.3f);
        }
    }
    std::printf("narration: %d rooms with an entrance\n", rooms);
    CHECK_EQ(rooms, entrances_in_rules);
    bliss_audio_events_clear();
    // ---- A SAVE FROM BEFORE THE NARRATION: nothing heard, no version settled, and no book, place or event speaks because it was loaded ----
    for (const char* f : { "v015_ngplus_thrown.sav", "c30031db-78-after-ending.sav" }) {
        const std::vector<unsigned char> old = stuck_file((std::string(MM_PROJECT_DIR) + "/../tests/fixtures/saves/" + f).c_str());
        CHECK(!old.empty() && load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
        const SaveLoadReport r = save_after_load(0);
        g_pl = E("Librarian");
        std::printf("narration: %s is version %d\n", f, r.from);
        CHECK(r.from < 5);
        CHECK(voice_heard_n() == 0 && P(g_pl)->voice_version == 0);
        const int before = sh.started;
        voice_debug_clock(900000.f, 0.f);
        game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
        sh.run(25);
        // (but for the speech of the room it was saved in, never heard: that one comes)
        std::string room_line;
        for (const VoiceGroup& G : catalog().voice.groups) if (G.entrance && G.room == room_idx_at(world_pos(g_pl))) room_line = catalog().voice.lines[size_t(G.uses[0].line)].id;
        std::printf("narration: %s, continued: %s\n", f, sh.started != before ? sh.line.c_str() : "nothing said");
        CHECK(sh.started - before == (room_line.empty() ? 0 : 1) && (room_line.empty() || sh.line == room_line));
        if (sh.handle) { bliss_audio_shot_note(sh.handle, 0, 0); sh.handle = 0; }
    }
    CHECK_EQ(sh.overlaps, 0);                                       // never two at once, in all of this
    voice_set_enabled(false);
    CHECK(load_scene());
    g_pl = E("Librarian");
}
