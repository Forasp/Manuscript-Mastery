// ---- INPUT SETTINGS AND THE D-PAD DRIVER (bliss_smoke --input-settings; 2026-11-28) ----------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). What it proves, through the world API a game calls:
//   1. THE D-PAD DRIVER (world_ui_nav_drive): a 2 x 2 grid of buttons; with the UI holding the
//      controller, focus lands on the first button with no press, the D-pad snaps it right,
//      down, left; Accept (PadA) activates the focused one (its click event); wrap comes round;
//      with the UI NOT holding the controller nothing moves and nothing is clicked; LB/RB are
//      the nav layer's tabs, left to the game.
//   2. SETTINGS ARE NEVER SIM STATE: a scene with bodies falling is run 40 frames from a
//      snapshot; restored, the player's pad tuning, an axis setting and a key rebinding are all
//      changed, and the same 40 frames give the same tick hash every frame — and a snapshot
//      taken with the new settings is the same bytes as one taken with the old.
//   3. THE SHELL REQUESTS: world_input_set_stick_tuning / _trigger_tuning ask the shell to keep
//      the tuning (REQ_PAD_TUNING), world_input_bind_code asks it to rebind ("Name\tCode",
//      REQ_BIND), and a code too long or an unknown action asks nothing.

static int input_settings() {
    using namespace game;
    if (!bliss_init()) { std::fprintf(stderr, "input settings: init failed\n"); return 1; }
    auto fail = [](const char* w) { std::fprintf(stderr, "input settings: FAILED: %s\n", w); return 1; };
    InputSystem& in = g_engine.input();

    // ---- 1. the D-pad driver ----
    scene_new("Input settings");
    scene_finish();
    const int cv = g_uisys.add(-1, UI_CANVAS);
    g_uisys.set(cv, UIF_SCALE_MODE, 0);
    int b[4];
    for (int i = 0; i < 4; ++i) {
        b[i] = g_uisys.add(cv, UI_BUTTON);
        const float x = 100.f + float(i % 2) * 140.f, y = 100.f + float(i / 2) * 90.f;
        g_uisys.set(b[i], UIF_OFFSET_L, x); g_uisys.set(b[i], UIF_OFFSET_T, y);
        g_uisys.set(b[i], UIF_OFFSET_R, -(x + 120.f)); g_uisys.set(b[i], UIF_OFFSET_B, -(y + 60.f));
        char ev[16]; std::snprintf(ev, sizeof(ev), "btn.%d", i);
        g_uisys.set_event(b[i], ev);
    }
    g_entities.update_world();
    g_uisys.solve(1000, 600);
    bliss_nav_defaults();
    in.feed_pad_connected(0, true, 0);
    const int roots[1] = { cv };
    double t = 1000.0;
    char ev[32];
    auto drain = [&]() { while (g_uisys.poll_event(ev, sizeof(ev))) {} };
    // one display frame: the pad's buttons as given, the frame published, the driver run
    auto frame = [&](int button, bool wrap) {
        for (int k = 12; k <= 15; ++k) in.feed_pad_button(0, k, k == button ? 1.f : 0.f);
        in.feed_pad_button(0, 0, button == 0 ? 1.f : 0.f);
        in.feed_pad_button(0, 5, button == 5 ? 1.f : 0.f);
        t += 16.0;
        in.swap_frame(t);
        return world_ui_nav_drive(roots, 1, wrap);
    };
    auto tap = [&](int button, bool wrap = false) { const int h = frame(button, wrap); frame(-1, wrap); return h; };
    drain();
    world_nav_set_active(true);
    if (frame(-1, false) != b[0]) return fail("the driver did not put the focus on the first button");
    if (world_ui_nav_hovered() != b[0]) return fail("the first button is not the hover");
    if (tap(15) != b[1]) return fail("D-pad right did not reach the second button");
    if (tap(13) != b[3]) return fail("D-pad down did not reach the fourth button");
    if (tap(14) != b[2]) return fail("D-pad left did not reach the third button");
    if (tap(14) != b[2]) return fail("D-pad left at the edge without wrap moved the focus");
    if (tap(14, true) != b[3]) return fail("D-pad left at the edge with wrap did not come round");
    drain();
    tap(0);
    if (!g_uisys.poll_event(ev, sizeof(ev)) || std::strcmp(ev, "btn.3") != 0) return fail("Accept did not click the focused button");
    tap(5);                                            // RB: a tab, the game's; no click, no move
    if (g_uisys.poll_event(ev, sizeof(ev)) || world_ui_nav_hovered() != b[3]) return fail("RB moved the focus or clicked");
    world_nav_set_active(false);
    tap(12); tap(0);
    if (world_ui_nav_hovered() != b[3] || g_uisys.poll_event(ev, sizeof(ev))) return fail("with the UI not holding the controller, the driver acted");
    // a focus outside the scope is brought in
    world_nav_set_active(true);
    world_ui_nav_hover(-1);
    if (frame(-1, false) != b[0]) return fail("a lost focus did not come back to the first button");
    world_nav_set_active(false);
    for (int k = 0; k < 16; ++k) in.feed_pad_button(0, k, 0.f);
    in.swap_frame(t += 16.0);
    std::printf("input settings: the D-pad driver focuses, snaps, wraps and clicks; idle when the UI does not hold the controller\n");

    // ---- 3. the shell requests (before the scene, which drains nothing) ----
    bliss_shell_req_clear();
    bliss_actions_mirror_clear();
    bliss_actions_mirror_add("Interact", "Interact", "KeyF", "PadA");
    world_input_set_stick_tuning(1, 0.15f, 0.95f, 1.5f, 1.4f, false, true);
    world_input_set_trigger_tuning(0.05f, 0.4f);
    world_input_bind_code(0, "KeyE");
    world_input_bind_code(0, "Key_a_name_far_too_long_to_be_any_device_code");
    world_input_bind_code(7, "KeyE");
    if (bliss_shell_req_count() != 3 || bliss_shell_req_kind(0) != REQ_PAD_TUNING || bliss_shell_req_kind(1) != REQ_PAD_TUNING ||
        bliss_shell_req_kind(2) != REQ_BIND || std::strcmp(bliss_shell_req_text(2), "Interact\tKeyE") != 0)
        return fail("the tuning and rebind requests are not what the shell is asked");
    {
        float dz, outer, curve, sens; bool ix, iy;
        world_input_stick_tuning(1, &dz, &outer, &curve, &sens, &ix, &iy);
        float tdz, tp; world_input_trigger_tuning(&tdz, &tp);
        if (dz != 0.15f || outer != 0.95f || curve != 1.5f || sens != 1.4f || ix || !iy || tdz != 0.05f || tp != 0.4f)
            return fail("the tuning did not read back as set");
    }
    bliss_shell_req_clear();
    bliss_input_pad_tuning_reset();

    // ---- 2. settings are never sim state ----
    bliss_set_physics_model(1);                       // rigid bodies that fall and settle
    scene_new("Falling");
    for (int k = 0; k < 12; ++k) {
        const i32 e = g_entities.create(EntityPool::ROOT);
        g_entities.local(e).pos = { fp::from_ratio(k * 700 - 4000, 1000), fp::from_int(2 + k % 3), fp_zero };
        g_comps.attach(u32(T_COLLIDER), e);
        g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), e, 3, 250); g_comps.set_field(u32(T_COLLIDER), e, 4, 250); g_comps.set_field(u32(T_COLLIDER), e, 5, 250);
        g_comps.attach(u32(T_RIGIDBODY), e);
    }
    const i32 floor_e = g_entities.create(EntityPool::ROOT);
    g_entities.local(floor_e).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
    g_comps.attach(u32(T_COLLIDER), floor_e);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 3, 20000); g_comps.set_field(u32(T_COLLIDER), floor_e, 4, 50); g_comps.set_field(u32(T_COLLIDER), floor_e, 5, 20000);
    scene_finish();
    g_engine.reset_sim();
    const u16 look = in.register_action("SettingsLookY"), use = in.register_action("SettingsUse");
    in.bind(input_hash("PadRStickY"), look); in.bind(input_hash("PadA"), use);
    const int n0 = bliss_snapshot_write();
    std::vector<u8> snap(g_bsav, g_bsav + n0);
    auto run = [&](std::vector<u64>& out) {
        for (int f = 0; f < 40; ++f) {
            in.feed_pad_axes(0, 0.f, 0.f, 0.3f * float(f % 5), 0.7f);   // a pad in use throughout
            in.feed_pad_button(0, 0, (f / 4) % 2 ? 1.f : 0.f);
            in.feed_pad_button(0, 7, float(f % 10) / 10.f);
            bliss_frame(100.0);
            out.push_back((u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo());
        }
    };
    std::vector<u64> a, c;
    run(a);
    std::memcpy(g_bsav, snap.data(), snap.size());
    if (!bliss_snapshot_restore(n0)) return fail("the snapshot did not restore");
    // every setting the player has, changed
    InputSystem::PadTuning pt;
    pt.stick[0] = InputSystem::StickTuning{ 0.4f, 0.8f, 2.f, 3.f, true, true };
    pt.stick[1] = InputSystem::StickTuning{ 0.05f, 0.9f, 0.5f, 0.2f, true, false };
    pt.trigger_deadzone = 0.3f; pt.trigger_press = 0.9f;
    in.pad_set_tuning(pt);
    in.axis_set_player(look, 5.f, true);
    in.bind(input_hash("PadB"), use);                  // and a rebind
    const int n1 = bliss_snapshot_write();
    if (n1 != n0 || std::memcmp(g_bsav, snap.data(), snap.size()) != 0) return fail("a snapshot with the new settings differs from the old");
    run(c);
    for (int f = 0; f < 40; ++f)
        if (a[usize(f)] != c[usize(f)]) { char m[96]; std::snprintf(m, sizeof(m), "frame %d: the tick hash moved with the settings", f); return fail(m); }
    if (a.front() == a.back()) return fail("the scene did not move (the hash comparison would prove nothing)");
    in.pad_reset_tuning();
    std::printf("input settings: pad tuning, axis settings and rebinds changed mid-run: 40 frames hash-identical, snapshot bytes identical\n");
    std::printf("input settings OK\n");
    return 0;
}
