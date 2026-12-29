// THE WAKING LINES ARE THE BEDROOM'S (fp-tests 2026-12-26: "You wake to rain on the window" in Reaction Mass, which has no window):
// the hours moved on in Reaction Mass, no waking line; in the Keeper's Bedroom, one. Included by test_slice.cpp; alone:
// MM_SLICE_WAKE_ONLY=1
static bool wake_in(const char* room) {
    const int ri = room_idx_at(world_pos(g_pl));
    return ri >= 0 && !std::strcmp(catalog().rooms[ri].id, room);
}
static void wake_check() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    int kind = 0;
    const int rm = E("Room: Reaction Mass"), bed = E("Room: Keeper's Bedroom");
    CHECK(rm >= 0 && bed >= 0);
    if (rm < 0 || bed < 0) return;
    put_player3(X(rm, 0), 0.f, X(rm, 2));
    ticks(3);
    CHECK(wake_in("reaction-mass"));
    sleep_hours(2);
    ticks(1);
    std::printf("wake: in Reaction Mass the newest line is \"%s\"\n", message_text(0, &kind));
    CHECK(!std::strstr(message_text(0, &kind), "You wake"));
    CHECK(std::strstr(message_text(0, &kind), "You sleep") != nullptr);
    put_player3(X(bed, 0), 0.f, X(bed, 2));
    ticks(3);
    CHECK(wake_in("keepers-bedroom"));
    sleep_hours(2);
    ticks(1);
    std::printf("wake: in the Keeper's Bedroom the newest line is \"%s\"\n", message_text(0, &kind));
    CHECK(std::strstr(message_text(0, &kind), "You wake") != nullptr);
}
