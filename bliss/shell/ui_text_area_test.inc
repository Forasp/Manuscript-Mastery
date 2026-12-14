// ---- THE TEXT AREA, PROVED THROUGH THE WORLD API (bliss_smoke --ui-text-area; 2026-11-28) -----
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). The UiTextArea's editing is proved in bliss_tests
// (test_ui_text_area); this proves what the shell adds, through the calls a game makes:
//   1. world_ui_add(parent, UI_TEXTAREA), world_ui_set_text / world_ui_text past 255 bytes;
//   2. FOCUS SUSPENDS THE GAME'S KEYS: a key held when a field takes focus lets go, a key pressed
//      while it is focused reaches no binding, and after Esc (world_ui_key) they work again;
//   3. THE PAD (world_ui_nav_drive): Accept focuses the field; the D-pad then moves its caret,
//      not the focus; Back gives the field up AND is used up that frame, so the screen behind
//      does not see it; the next Back is the screen's;
//   4. a player's typing pushes the field's `change` event once a frame (world_ui_poll_event), and
//      leaving the field pushes its `commit`; world_ui_text_copy copies the whole value;
//   5. none of it is sim state: the tick hash is the same with the typing as without.

static int ui_text_area_test() {
    using namespace game;
    if (!bliss_init()) { std::fprintf(stderr, "ui text area: init failed\n"); return 1; }
    auto fail = [](const std::string& w) { std::fprintf(stderr, "ui text area: FAILED: %s\n", w.c_str()); return 1; };
    scene_new("TextArea");
    const int cv = world_ui_add(-1, UI_CANVAS);
    const int ta = world_ui_add(cv, UI_TEXTAREA);
    const int ok_btn = world_ui_add(cv, UI_BUTTON);
    if (cv < 0 || ta < 0 || ok_btn < 0) return fail("world_ui_add");
    world_ui_set(ta, UIF_OFFSET_L, 40); world_ui_set(ta, UIF_OFFSET_T, 40);
    world_ui_set(ta, UIF_OFFSET_R, -400); world_ui_set(ta, UIF_OFFSET_B, -240);
    world_ui_set(ok_btn, UIF_OFFSET_L, 40); world_ui_set(ok_btn, UIF_OFFSET_T, 300);
    world_ui_set(ok_btn, UIF_OFFSET_R, -200); world_ui_set(ok_btn, UIF_OFFSET_B, -340);
    g_comps.set_field(u32(g_uisys.type_text_area()), ta, 1, i32(g_table.add_str_side("journal.notes")));
    g_comps.set_field(u32(g_uisys.type_text_area()), ta, 8, i32(g_table.add_str_side("journal.commit")));
    scene_finish();
    g_engine.reset_sim();
    player_set_viewport(1280, 720, 1);
    bliss_frame(16.0);

    // ---- 1. the value ----
    std::string note;
    for (int i = 0; i < 30; ++i) note += "The note on the desk names room " + std::to_string(i) + ".\n";
    world_ui_set_text(ta, note.c_str());
    if (note != world_ui_text(ta) || note.size() < 1000) return fail("the value did not round-trip whole");
    {   // ...and copied into the caller's buffer: whole when it fits, cut on a code point when not
        std::vector<char> big(note.size() + 1);
        if (world_ui_text_copy(ta, big.data(), int(big.size())) != int(note.size()) || note != big.data())
            return fail("world_ui_text_copy did not copy the whole value");
        world_ui_set_text(ta, "\xE2\x98\x83\xE2\x98\x83");          // two 3-byte snowmen
        char small[5];
        if (world_ui_text_copy(ta, small, 5) != 6 || std::strcmp(small, "\xE2\x98\x83") != 0)
            return fail("world_ui_text_copy cut a code point in half");
        world_ui_set_text(ta, note.c_str());
    }
    bliss_frame(16.0);
    char ev[64];
    while (world_ui_poll_event(ev, int(sizeof ev))) if (!std::strcmp(ev, "journal.notes")) return fail("a game's set_text sent a change event");

    // ---- 2. focus suspends the game's keys ----
    InputSystem& in = g_engine.input();
    const u16 walk = in.register_action("WalkFwd"), jump = in.register_action("Jump");
    in.bind(input_hash("KeyW"), walk);
    in.bind(input_hash("Space"), jump);
    bliss_input_key(input_hash("KeyW"), 1);
    bliss_frame(16.0);
    if (!in.held(walk)) return fail("W does not walk with no field focused");
    world_ui_set_focus(ta);
    if (world_ui_focus() != ta) return fail("world_ui_set_focus refused a text area");
    bliss_frame(16.0);
    if (in.held(walk)) return fail("W held when the field took focus is still walking");
    bliss_input_key(input_hash("Space"), 1);
    bliss_frame(16.0);
    if (in.held(jump)) return fail("a key pressed while typing reached its binding");
    bliss_input_key(input_hash("Space"), 0);
    bliss_input_key(input_hash("KeyW"), 0);
    if (!world_ui_key(UIK_ESCAPE) || world_ui_focus() != -1) return fail("Esc did not give the keyboard back");
    bliss_input_key(input_hash("Space"), 1);
    bliss_frame(16.0);
    if (!in.held(jump)) return fail("keys did not come back after the field let go");
    bliss_input_key(input_hash("Space"), 0);
    bliss_frame(16.0);

    // ---- 3. the pad ----
    in.nav_bind_defaults();
    world_nav_set_active(true);
    bliss_input_pad_connected(0, 1, 0);
    const int scope[1] = { cv };
    auto pad = [&](int button) {                        // one press and release, a frame each
        bliss_input_pad_button(0, button, 1.f); bliss_frame(16.0);
        const int f = world_ui_nav_drive(scope, 1, false);
        bliss_input_pad_button(0, button, 0.f);
        return f;
    };
    bliss_frame(16.0);
    int foc = world_ui_nav_drive(scope, 1, false);       // focus lands on the screen's first stop
    if (foc != ta) return fail("the nav driver did not start on the text area (got " + std::to_string(foc) + ")");
    pad(0);                                             // A: Accept
    if (world_ui_focus() != ta) return fail("Accept did not focus the text area");
    g_uisys.set_caret(ta, 0, false);                   // to the very start: Up/Down, then, by line
    bliss_frame(16.0);
    pad(13);                                            // D-pad down: the caret, not the focus
    const int after = g_uisys.caret_of(ta);
    if (g_uisys.nav_hovered() != ta || world_ui_focus() != ta) return fail("D-pad down moved the focus off the field");
    if (after <= 0 || note[usize(after) - 1] != '\n') return fail("D-pad down did not move the caret a line (caret " + std::to_string(after) + ")");
    // Back: the field lets go, and the screen behind does not also see the press
    while (world_ui_poll_event(ev, int(sizeof ev))) {}
    bliss_input_pad_button(0, 1, 1.f); bliss_frame(16.0);
    world_ui_nav_drive(scope, 1, false);
    if (world_ui_focus() != -1) return fail("Back did not give the field up");
    if (world_nav_pressed(NAV_BACK_V)) return fail("the Back that left the field also reached the game");
    bliss_frame(16.0);
    {
        int commits = 0;
        while (world_ui_poll_event(ev, int(sizeof ev))) commits += !std::strcmp(ev, "journal.commit");
        if (commits != 1) return fail("leaving the field with Back sent " + std::to_string(commits) + " commit events, want 1");
    }
    bliss_input_pad_button(0, 1, 0.f); bliss_frame(16.0);
    bliss_input_pad_button(0, 1, 1.f); bliss_frame(16.0);
    world_ui_nav_drive(scope, 1, false);
    if (!world_nav_pressed(NAV_BACK_V)) return fail("the next Back was not the game's");
    bliss_input_pad_button(0, 1, 0.f); bliss_frame(16.0);
    world_nav_set_active(false);

    // ---- 4. a player's typing: one change event a frame ----
    world_ui_set_focus(ta);
    world_ui_insert_text("Note: ");
    world_ui_insert_text("the clock stopped at six.");
    bliss_frame(16.0);
    int changes = 0;
    while (world_ui_poll_event(ev, int(sizeof ev))) changes += !std::strcmp(ev, "journal.notes");
    if (changes != 1) return fail("typing sent " + std::to_string(changes) + " change events in a frame, want 1");
    if (!std::strstr(world_ui_text(ta), "Note: the clock stopped at six.")) return fail("the typing is not in the value");
    world_ui_set_focus(-1);

    // ---- 5. presentation only ----
    auto run = [&](bool type) {
        g_engine.reset_sim();
        u64 last = 0;
        for (int k = 0; k < 40; ++k) {
            if (type && k % 4 == 0) { world_ui_set_focus(ta); world_ui_insert_text("tick "); world_ui_key(UIK_UP); }
            bliss_frame(16.0);
            last = (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
        }
        world_ui_set_focus(-1);
        return last;
    };
    const u64 a = run(false), b = run(true);
    if (!a || a != b) return fail("typing moved the tick hash");
    std::printf("ui text area OK: value %d bytes, keys suspended while typing, pad caret and Back, one change a frame, hash %016llx\n",
                int(std::strlen(world_ui_text(ta))), (unsigned long long)a);
    return 0;
}
