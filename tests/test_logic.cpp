// Native unit tests for the game's deterministic logic (src/logic/): the Keeper's Order,
// slot rules, the condition graph and puzzles, the ledger, curses (incl. the simulacra
// split/merge rules), rooms and Forbidden handling — and every shipped data file loads.
//
//   build/native/mm_tests        exit code = number of failures
#include <new>
#include <algorithm>
#include "no_dialogs.h"     // never a dialog: a failure prints and exits
#include "logic/catalog.h"
#include "logic/conditions.h"
#include "logic/curses.h"
#include "logic/gain_note.h"
#include "logic/keepers_book.h"
#include "logic/hold.h"
#include "logic/json.h"
#include "logic/keepers_order.h"
#include "logic/ledger.h"
#include "logic/next_rooms.h"
#include "logic/markup.h"
#include "logic/spells.h"
#include "logic/calendar.h"
#include "logic/save_version.h"
#include "logic/slot_rules.h"
#include "logic/spine_art.h"
#include "logic/title_hold.h"
#include "logic/passage_fade.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace mm;

static int g_fail = 0, g_checks = 0;
int test_audio_rules(int* checks);   // tests/test_audio.cpp
int test_note_lengths(int* checks, const mm::Catalog& cat);   // tests/test_notes.cpp
int test_narration(int* checks, const mm::Catalog& cat);   // tests/test_narration.cpp
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { ++g_checks; auto _a = (a); auto _b = (b); if (!(_a == _b)) { ++g_fail; \
    std::printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, (long long)_a, (long long)_b); } } while (0)
#define CHECK_STR(a, b) do { ++g_checks; if (std::strcmp((a), (b))) { ++g_fail; \
    std::printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); } } while (0)

static Catalog g_cat;   // big: static

// ---- JSON ---------------------------------------------------------------------------------
static void test_keepers_book() {
    KeepersBook b;
    b.pages["bindery"].note = KeepersBook::fit("two\nlines \\ and a slash\t\x01 \xE2\x80\x94");
    b.pages["bindery"].seen = 0xDEADBEEFu;
    b.pages["orrery"].seen = 7;
    b.met = { "bindery.five-threads", "orrery.push" };
    CHECK(b.pages["bindery"].note == "two\nlines \\ and a slash \xE2\x80\x94");        // (no tab, no control character)
    KeepersBook c;
    CHECK(c.unpack(b.pack()) && c.pack() == b.pack() && c.pages["bindery"].note == b.pages["bindery"].note && c.met.size() == 2);
    CHECK(c.unpack("MMBOOK 1\nlater something new\nmet x\n") && c.met.count("x") == 1);      // (a line from a later build is passed over)
    CHECK(!c.unpack("") && c.empty() && !c.unpack("MMBOOK 9\nmet x\n") && c.empty());
    CHECK(KeepersBook::fit("ab\xC3").size() == 2 && KeepersBook::fit("\xFF\xFEok") == "ok");     // (half a character is none)
    // in an exported save's header: what this build and an older one read of it
    char head[256];
    const int hn = save_pack_header(head, int(sizeof(head)), 5, "slice", "3|Autumn");
    std::string h(head, size_t(hn));
    KeepersBook::into_header(h, b.pack());
    const std::string file = h + "WORLD";
    const auto* f = reinterpret_cast<const unsigned char*>(file.data());
    int ver = 0;
    char scene[32], note[32];
    const int at = save_unpack(f, int(file.size()), &ver, scene, 32, note, 32);
    CHECK(at > 0 && file.substr(size_t(at)) == "WORLD" && ver == 5 && !std::strcmp(scene, "slice") && !std::strcmp(note, "3|Autumn"));
    CHECK(KeepersBook::from_header(f, at) == b.pack());
    CHECK(KeepersBook::from_header(reinterpret_cast<const unsigned char*>(head), hn).empty());
}
// a thing's hold by its size, in mm, and where it sits (logic/hold.h)
static void test_hold() {
    const auto is = [](int x, int y, int z, HoldKind k) { return hold_of_size(x, y, z, false) == k; };
    CHECK(is(100, 30, 40, HOLD_THIN) && is(40, 20, 300, HOLD_THIN));       // a key, a quill
    CHECK(is(120, 140, 120, HOLD_SMALL) && is(70, 60, 70, HOLD_SMALL));    // a cup, an ink
    CHECK(is(60, 240, 60, HOLD_FIST) && is(120, 200, 120, HOLD_FIST));     // a candle, a bottle
    CHECK(is(126, 76, 8, HOLD_FLAT) && is(290, 8, 220, HOLD_FLAT) && is(260, 20, 260, HOLD_FLAT));   // a card, a letter, a record
    CHECK(is(700, 150, 440, HOLD_WIDE) && is(200, 40, 720, HOLD_WIDE) && hold_of_size(100, 30, 40, true) == HOLD_WIDE);
    uint8_t k = 9;
    CHECK(hold_parse("flat", &k) && k == HOLD_FLAT && hold_parse("", &k) && k == HOLD_AUTO && !hold_parse("book", &k));
    const Seat cup = hold_seat(HOLD_SMALL, 0.12f, 0.14f, 0.12f), quill = hold_seat(HOLD_THIN, 0.04f, 0.02f, 0.30f), candle = hold_seat(HOLD_FIST, 0.06f, 0.24f, 0.06f),
               card = hold_seat(HOLD_FLAT, 0.126f, 0.076f, 0.008f);
    CHECK(cup.y == 0 && cup.rx == 0);
    CHECK(quill.z < -0.14f && quill.ry == 0);
    CHECK(candle.y < -0.14f && candle.y > -0.15f);
    CHECK(card.rx == 90 && card.z < -0.037f);                             // (its face to the eye, its top up)
}
static void test_next_rooms() {
    NextRooms was;
    DoorAhead d[4] = { { 1, false, 2.f }, { 2, true, 20.f }, { 3, true, 4.f }, { 4, false, 7.f } };
    NextRooms r = next_rooms(d, 4, was);
    CHECK_EQ(r.n, 3);
    CHECK(r.room[0] == 3 && r.room[1] == 2 && r.room[2] == 1);   // those that open, the nearer first; then the shut one close by
    DoorAhead shut[1] = { { 4, false, 7.f } };
    was = NextRooms{}; was.room[was.n++] = 4;
    CHECK_EQ(next_rooms(shut, 1, was).n, 1);                      // (kept a little further out than it was taken)
    shut[0].dist = 8.5f;
    CHECK_EQ(next_rooms(shut, 1, was).n, 0);
    DoorAhead two[3] = { { 5, false, 1.f }, { 5, true, 9.f }, { -1, true, 0.f } };
    r = next_rooms(two, 3, NextRooms{});
    CHECK(r.n == 1 && r.room[0] == 5);                            // two doors to one room: once; a door to nowhere: not
    DoorAhead many[12];
    for (int k = 0; k < 12; ++k) many[k] = { k, true, float(12 - k) };
    r = next_rooms(many, 12, NextRooms{});
    CHECK(r.n == NextRooms::CAP && r.room[0] == 11);
    CHECK(r.same(r) && !r.same(was));
}

static void test_gain_note() {
    GainNote g;
    g.step(40, 16.f);
    CHECK_EQ(g.sum, 0);                                       // (the first balance seen is no gain)
    int have = 40;
    for (int k = 1; k <= 10; ++k) {                           // ten in ten seconds add up in place
        g.step(++have, 16.f);
        CHECK_EQ(g.sum, k);
        CHECK(g.alpha() == 1.f && g.drift() == 0.f);          // (each starts the fade again)
        for (int t = 0; t < 59; ++t) g.step(have, 16.f);
        CHECK(g.sum == k && g.alpha() < 1.f && g.drift() > 0.f);
    }
    for (int t = 0; t < 100; ++t) g.step(have, 16.f);
    CHECK(g.sum == 0 && g.alpha() == 0.f);
    g.step(have += 2, 16.f);
    g.step(have -= 5, 16.f);
    CHECK_EQ(g.sum, -5);                                      // (the other way: a new sum)
    g.step(have -= 1, 16.f);
    CHECK_EQ(g.sum, -6);
    g.forget();
    g.step(900, 16.f);
    CHECK_EQ(g.sum, 0);
}
static void test_json() {
    static JVal vals[256];
    static char strs[4096];
    JDoc d; d.vals = vals; d.cap = 256; d.strs = strs; d.str_cap = 4096;
    const char* src = "{ \"a\": 12.5, \"b\": [1, 2, 3,], // comment\n \"s\": \"x\\u00b7y\\n\", \"t\": true, \"n\": null, \"neg\": -0.25, \"e\": 2e3 }";
    CHECK(json_parse(d, src, int32_t(std::strlen(src))));
    const JVal* r = d.at(d.root);
    CHECK_EQ(d.milli(r, "a"), 12500);
    CHECK_EQ(d.num(r, "a"), 12);
    CHECK_EQ(d.get(r, "b")->count, 3);
    CHECK_EQ(jint(d.child(d.get(r, "b"), 2)), 3);
    CHECK_STR(d.str(r, "s"), "x\xC2\xB7y\n");
    CHECK(d.flag(r, "t"));
    CHECK_EQ(d.milli(r, "neg"), -250);
    CHECK_EQ(d.num(r, "e"), 2000);
    CHECK(d.get(r, "n")->type == J_NULL);
    const char* badsrc = "{\"a\": [1, 2}";
    CHECK(!json_parse(d, badsrc, int32_t(std::strlen(badsrc))));
    CHECK(d.error[0] != 0);
}

// ---- call numbers -------------------------------------------------------------------------
static CallNumber cn(const char* s) {
    CallNumber c;
    const char* err = nullptr;
    if (!call_parse(s, &c, &err)) std::printf("  (parse failed: %s: %s)\n", s, err ? err : "?");
    return c;
}

static void test_call_numbers() {
    CallNumber c;
    CHECK(call_parse("II \xC2\xB7 6.42 \xC2\xB7 ALX \xC2\xB7 f", &c));
    CHECK_EQ(c.stratum, 2); CHECK_EQ(c.klass, 6); CHECK_EQ(c.division, 42);
    CHECK_STR(c.mark, "ALX"); CHECK_EQ(c.form, 'f');
    char buf[64];
    call_format(c, buf, sizeof(buf));
    CHECK_STR(buf, "II \xC2\xB7 6.42 \xC2\xB7 ALX \xC2\xB7 f");
    call_format_ascii(c, buf, sizeof(buf));
    CHECK_STR(buf, "II | 6.42 | ALX | f");

    // separators and case are forgiving; octavo has no form
    CHECK(call_parse("0 3.1 mor", &c));
    CHECK_EQ(c.stratum, 0); CHECK_EQ(c.klass, 3); CHECK_EQ(c.division, 10); CHECK_STR(c.mark, "MOR"); CHECK_EQ(c.form, 0);
    call_format(c, buf, sizeof(buf));
    CHECK_STR(buf, "0 \xC2\xB7 3.10 \xC2\xB7 MOR");
    CHECK(call_parse("iv|9|ZED|s", &c));
    CHECK_EQ(c.stratum, 4); CHECK_EQ(c.division, 0); CHECK_EQ(c.form, 's');
    CHECK(call_parse("III/5.07/KEP", &c));
    CHECK_EQ(c.division, 7);

    // the round trip holds for every legal shape
    const char* rt[] = { "0 \xC2\xB7 0.00 \xC2\xB7 AAA", "I \xC2\xB7 2.10 \xC2\xB7 HOM \xC2\xB7 q", "III \xC2\xB7 9.99 \xC2\xB7 ZZZ \xC2\xB7 c",
                         "IV \xC2\xB7 4.50 \xC2\xB7 VEX \xC2\xB7 t" };
    for (const char* s : rt) {
        CallNumber a;
        CHECK(call_parse(s, &a));
        call_format(a, buf, sizeof(buf));
        CHECK_STR(buf, s);
    }

    // malformed
    const char* bad[] = { "", "II", "V 6.42 ALX", "II 6.42", "II 64 ALX", "II 6.423 ALX", "II 6.42 AL", "II 6.42 AL1",
                          "II 6.42 ALX x", "II 6.42 ALX f extra", "II x.42 ALX" };
    for (const char* s : bad) {
        const char* err = nullptr;
        CHECK(!call_parse(s, &c, &err));
        CHECK(err != nullptr);
    }
    CHECK_STR(stratum_name(3), "Projected");
    CHECK_STR(class_name(6), "Arts of Making");
}

static ShelfKey key(const char* s, bool has_div = false, int year = 0) {
    ShelfKey k; k.call = cn(s); k.has_div = has_div; k.div_year = year; return k;
}

static void test_shelf_order() {
    // rule 5: division, then divergence year (II/III), then mark
    CHECK(shelf_order_cmp(key("II 6.41 ZZZ"), key("II 6.42 AAA")) < 0);
    CHECK(shelf_order_cmp(key("II 6.42 AAA", true, 1700), key("II 6.42 ZZZ", true, 1453)) > 0);   // year beats mark
    CHECK(shelf_order_cmp(key("II 6.42 ZZZ", true, 1453), key("II 6.42 AAA", true, 1700)) < 0);
    CHECK(shelf_order_cmp(key("II 6.42 BBB", true, 1453), key("II 6.42 AAA", true, 1453)) > 0);   // same year: mark
    CHECK(shelf_order_cmp(key("II 6.42 ZZZ"), key("II 6.42 AAA", true, 100)) < 0);                 // no year sorts first
    CHECK(shelf_order_cmp(key("0 6.42 BBB", true, 1453), key("0 6.42 AAA", true, 100)) > 0);       // stratum 0: year ignored
    CHECK_EQ(shelf_order_cmp(key("I 2.10 HOM"), key("I 2.10 HOM")), 0);
    CHECK(shelf_order_cmp(key("I 2.10 HOM"), key("I 3.00 AAA")) < 0);                              // class breaks first

    // runs
    ShelfKey k[4] = { key("0 6.10 AAA"), key("0 6.20 BBB"), key("0 6.30 CCC"), key("0 6.40 DDD") };
    bool present[4] = { true, true, true, true };
    bool ok[4] = { true, true, true, true };
    CHECK_EQ(run_state(k, present, ok, 4), RUN_ORDERED | RUN_FULL | RUN_COMPLETE);
    present[1] = false;
    CHECK_EQ(run_state(k, present, ok, 4), RUN_ORDERED);                  // a gap is still ordered
    present[1] = true; ok[2] = false;
    CHECK_EQ(run_state(k, present, ok, 4), RUN_ORDERED | RUN_FULL);       // a wrong-section book spoils complete
    ok[2] = true;
    ShelfKey sw = k[1]; k[1] = k[2]; k[2] = sw;                           // swap two
    CHECK_EQ(run_state(k, present, ok, 4), RUN_FULL);
    CHECK(run_slot_in_order(k, present, 4, 0));
    CHECK(!run_slot_in_order(k, present, 4, 1));
    CHECK(!run_slot_in_order(k, present, 4, 2));
    CHECK(run_slot_in_order(k, present, 4, 3));
    present[0] = false;
    CHECK(!run_slot_in_order(k, present, 4, 0));                          // empty is never "in order"
}

static void test_destination() {
    // a small library: one Forbidden room, a making room (5, 6), a letters room (8)
    LayoutRoom rooms[3];
    rooms[0].room = 0; rooms[0].ranges[0] = ShelfRange{ 5, 0, 99 }; rooms[0].ranges[1] = ShelfRange{ 6, 0, 99 }; rooms[0].nranges = 2;
    rooms[1].room = 1; rooms[1].ranges[0] = ShelfRange{ 8, 0, 99 }; rooms[1].nranges = 1;
    rooms[2].room = 2; rooms[2].forbidden = true;
    Destination d = call_destination(cn("II 6.42 ALX f"), rooms, 3);
    CHECK(d.kind == DEST_OVERSIZE); CHECK_EQ(d.room, 0); CHECK_EQ(d.bay, BAY_OVERSIZE);      // rule 2 beats rule 4
    d = call_destination(cn("II 6.42 ALX"), rooms, 3);
    CHECK(d.kind == DEST_SHELF); CHECK_EQ(d.room, 0); CHECK_EQ(d.bay, 2);                    // rules 3, 4
    d = call_destination(cn("III 8.10 POE q"), rooms, 3);
    CHECK(d.kind == DEST_SHELF); CHECK_EQ(d.room, 1); CHECK_EQ(d.bay, 3);                    // quarto is not oversize
    d = call_destination(cn("IV 8.10 POE f"), rooms, 3);
    CHECK(d.kind == DEST_FORBIDDEN); CHECK_EQ(d.room, 2);                                    // rule 1 beats everything
    d = call_destination(cn("0 2.10 GOD"), rooms, 3);
    CHECK(d.kind == DEST_UNKNOWN); CHECK_EQ(d.room, -1);                                     // no room shelves class 2
    int8_t b;
    CHECK(bay_parse("III", &b) && b == 3);
    CHECK(bay_parse("oversize", &b) && b == BAY_OVERSIZE);
    CHECK(!bay_parse("V", &b));
}

// ---- a catalogue in memory ------------------------------------------------------------------
static const char* TEST_DATA = R"JSON({
  "economy": { "aspects": ["wahyu", "sasmita"], "consumables": ["candle", "lamp_oil", "ink"] },
  "curses": [
    { "id": "flees", "kind": "flee", "trigger": "always", "remedy": "shelve", "radius": 2.5, "magnitude": 1.5 },
    { "id": "leaden", "kind": "heavy", "trigger": "carry", "magnitude": 0.4 },
    { "id": "dusk", "kind": "darken", "trigger": "open", "duration_ticks": 300 }
  ],
  "items": [ { "id": "key.hours", "kind": "key", "name": "Key of Hours" } ],
  "books": [
    { "id": "bk.a", "title": "A", "call": "0 6.10 AAA", "shelve_yield": {"wahyu": 4}, "read_yield": {"sasmita": 1, "ink": 1} },
    { "id": "bk.b", "title": "B", "call": "II 6.42 ALX f", "divergence": 1453, "curse": "flees" },
    { "id": "bk.c", "title": "C", "call": "IV 8.10 POE", "forbidden": "hot" },
    { "id": "bk.d", "title": "D", "call": "IV 8.20 POE" }
  ],
  "rooms": [
    { "id": "hall", "name": "Hall", "roles": ["catalogue", "story"], "classes": [5, 6] },
    { "id": "annex", "name": "Annex", "roles": ["storage"], "classes": [8],
      "unlock": { "all": [ {"puzzle": "pz.door"}, {"ledger": "renown", "at_least": 2} ] }, "unlock_cost": {"wahyu": 3} },
    { "id": "vault", "roles": ["forbidden"], "unlock": false }
  ],
  "puzzles": [
    { "id": "pz.door", "tier": "explicit", "room": "hall", "prompt_object": "Brass Door", "prompt": "Locked.",
      "when": { "item": "key.hours", "in": "Keyhole" }, "effects": [ {"deactivate": "Brass Door"}, {"grant": {"wahyu": 2, "renown": 1}} ] },
    { "id": "pz.gap", "tier": "hinted", "prompt_object": "Note", "prompt": "A gap.", "when": { "slot": "Gap", "is": "correct" },
      "effects": [ {"flag": "gap.filled"} ] },
    { "id": "pz.run", "tier": "silent", "when": { "all": [ {"run": "shelf.a", "is": "complete"}, {"light": "Lamp"} ] },
      "effects": [ {"activate": "Niche"} ] },
    { "id": "pz.chain", "tier": "silent", "when": { "all": [ {"puzzle": "pz.run"}, {"flag": "gap.filled"} ] },
      "effects": [ {"light": "Lamp", "on": false} ] }
  ]
})JSON";

// A world made of plain arrays, answering by name (its own few names: NameTable::CAP is 65,536 now, too big for a stack)
static constexpr int FAKE_NAMES = 8192;
struct FakeFacts : Facts {
    const NameTable* names = nullptr;
    int slot_states[FAKE_NAMES] = {};
    int slot_item[FAKE_NAMES];
    int runs[FAKE_NAMES] = {};
    bool lights[FAKE_NAMES] = {};
    int restored[FAKE_NAMES] = {};
    bool unlocked[FAKE_NAMES] = {};
    bool flags[FAKE_NAMES] = {};
    bool held[FAKE_NAMES] = {};
    bool read[FAKE_NAMES] = {};
    const uint32_t* solved = nullptr;
    const Catalog* cat = nullptr;
    Ledger led;
    FakeFacts() { for (int& i : slot_item) i = -1; }
    int n(const char* s) const { return names->find(s); }
    int slot_state(int s) const override { return s >= 0 ? slot_states[s] : -1; }
    bool item_in_slot(int it, int s) const override { return s >= 0 && slot_item[s] == it; }
    int run_state(int r) const override { return r >= 0 ? runs[r] : 0; }
    bool light_on(int l) const override { return l >= 0 && lights[l]; }
    int room_restoration(int r) const override { return r >= 0 ? restored[r] : 0; }
    bool room_unlocked(int r) const override { return r >= 0 && unlocked[r]; }
    bool puzzle_solved(int p) const override {
        const int i = cat->find_puzzle_name(p);
        return i >= 0 && solved && bit_get(solved, i);
    }
    bool flag(int f) const override { return f >= 0 && flags[f]; }
    int32_t ledger(int k) const override { return ledger_get(led, k); }
    bool holding(int it) const override { return it >= 0 && held[it]; }
    bool item_read(int it) const override { return it >= 0 && read[it]; }
    // (the objectives' counts and places)
    int found_n = 0, shelved_n = 0;
    bool seen[FAKE_NAMES] = {};
    bool door_is_open[FAKE_NAMES] = {};
    int books_found() const override { return found_n; }
    int books_shelved() const override { return shelved_n; }
    bool room_seen(int r) const override { return r >= 0 && seen[r]; }
    bool door_open(int d) const override { return d >= 0 && door_is_open[d]; }
};

// THE OBJECTIVES (design ruling, 2026-12-13): one at a time, in the data's order; the first not done is current, done when its
// condition holds; a chain already met completes in one step; its effects parse as a puzzle's; bad data is refused
static const char* OBJECTIVE_DATA = R"JSON({
  "spells": [ { "id": "mark", "name": "Mark Shelf", "effect": "mark", "range": 6, "count": 0.9,
                "upgrades": [ { "id": "mark.five", "set": { "count": 1.5 } },
                              { "id": "mark.room", "requires": ["mark.five"], "set": { "major": true } } ] } ],
  "objectives": [
    { "id": "t.first-book", "tutorial": true, "text": "Pick up your first book.", "when": { "books_found": 1 } },
    { "id": "t.first-home", "tutorial": true, "text": "Shelve the book where it belongs.", "when": { "books_shelved": 1 } },
    { "id": "t.ten-home", "tutorial": true, "text": "Shelve ten books where they belong.", "progress": "books_shelved", "goal": 10,
      "when": { "books_shelved": 10 }, "done_text": "Ten books home.", "effects": [ { "learn": "mark" } ] },
    { "id": "door.x", "text": "Unlock the door to the X.", "when": { "door": "front-x", "is": "open" } },
    { "id": "room.x", "text": "Enter the X.", "when": { "room": "x", "is": "seen" } }
  ]
})JSON";
static void test_objectives() {
    Catalog& cat = g_cat;
    cat.clear();
    char err[256];
    DataFile f{ "objectives", OBJECTIVE_DATA, int32_t(std::strlen(OBJECTIVE_DATA)) };
    const bool ok = catalog_load_all(cat, &f, 1, err);
    CHECK(ok);
    if (!ok) std::printf("  objectives: %s\n", err);
    CHECK_EQ(cat.objective_count, 5);
    const ObjectiveDef& ten = cat.objectives[2];
    CHECK_STR(ten.id, "t.ten-home");
    CHECK(ten.tutorial && ten.progress == OP_BOOKS_SHELVED && ten.goal == 10);
    CHECK(ten.effect_count == 1 && ten.effects[0].kind == FX_LEARN && uint32_t(ten.effects[0].target) == fact_hash("mark"));
    CHECK(!cat.objectives[3].tutorial && cat.find_objective_hash(fact_hash("room.x")) == 4);
    const int mi = cat.spellbook.find_spell("mark");
    CHECK(mi >= 0 && cat.spellbook.spells[mi].effect == SE_MARK && cat.spellbook.spells[mi].verb < 0);   // an ability: taught
    CHECK(mi >= 0 && cat.spellbook.spells[mi].base.count == 900);                                       // 3 ft, in milli-metres
    // the walk through them
    auto* facts = new FakeFacts;
    facts->names = &cat.names;
    int32_t done[8] = {};
    int out[8];
    CHECK_EQ(objective_first_open(cat, done, 8), 0);
    CHECK_EQ(objectives_advance(cat, *facts, done, 8, out, 8), 0);          // nothing done yet
    facts->found_n = 1;
    CHECK_EQ(objectives_advance(cat, *facts, done, 8, out, 8), 1);
    CHECK_EQ(out[0], 0);
    CHECK_EQ(objective_first_open(cat, done, 8), 1);
    facts->shelved_n = 9;
    CHECK_EQ(objectives_advance(cat, *facts, done, 8, out, 8), 1);          // the first home; nine are not ten
    CHECK_EQ(objective_first_open(cat, done, 8), 2);
    facts->shelved_n = 10;
    facts->seen[cat.names.find("x")] = true;                                 // the room is seen before its door counts:
    CHECK_EQ(objectives_advance(cat, *facts, done, 8, out, 8), 1);          // one at a time, in order (the door waits)
    CHECK_EQ(out[0], 2);
    CHECK_EQ(objective_first_open(cat, done, 8), 3);
    facts->door_is_open[cat.names.find("front-x")] = true;
    CHECK_EQ(objectives_advance(cat, *facts, done, 8, out, 8), 2);          // the door, then the room already seen: a chain
    CHECK(out[0] == 3 && out[1] == 4);
    CHECK_EQ(objective_first_open(cat, done, 8), -1);
    CHECK_EQ(objectives_advance(cat, *facts, done, 8, out, 8), 0);
    // a save from before them, every condition met: caught up in one step, in order; or `max` at a time
    int32_t fresh[8] = {};
    CHECK_EQ(objectives_advance(cat, *facts, fresh, 8, out, 2), 2);
    CHECK(out[0] == 0 && out[1] == 1);
    CHECK_EQ(objectives_advance(cat, *facts, fresh, 8, out, 8), 3);
    // reordered data keeps what was done (by id), and a full record records no more
    int32_t full[2] = {};
    CHECK_EQ(objectives_advance(cat, *facts, full, 2, out, 8), 2);
    CHECK_EQ(objective_first_open(cat, full, 2), 2);
    delete facts;
    // bad data is refused, with its reason
    const char* bad[] = {
        R"({"objectives": [ { "id": "a", "when": { "books_found": 1 } } ]})",                                  // no text
        R"({"objectives": [ { "id": "a", "text": "A." } ]})",                                                 // no when
        R"({"objectives": [ { "id": "a", "text": "A.", "progress": "books_shelved", "when": true } ]})",      // no goal
        R"({"objectives": [ { "id": "a", "text": "A.", "when": { "door": "d" } } ]})",                       // door without is:open
        R"({"objectives": [ { "id": "a", "text": "A.", "when": true }, { "id": "a", "text": "B.", "when": true } ]})",   // twice
    };
    for (const char* b : bad) {
        Catalog& c2 = cat;
        c2.clear();
        DataFile bf{ "bad", b, int32_t(std::strlen(b)) };
        char e2[256];
        CHECK(!catalog_load_all(c2, &bf, 1, e2));
    }
    cat.clear();
}

// A ROOM FILE OF MEGABYTES (2026-11-28: the 18k-volume re-cut's room files overflowed the parse
// arenas at ~650 KB and the import loaded no items). json_measure's bounds hold, and a 5 MB books
// file of 2,000 volumes loads whole beside the test data.
static void test_big_room_file() {
    std::string big = "{\n  \"_doc\": \"a generated room of 2000 volumes\",\n  \"books\": [\n";
    const std::string para = "The ledger of the lower stacks, kept in a clerk's hand: "
        "each shelf counted, each gap named, the binder's marks copied out beside the call. ";
    for (int i = 0; i < 2000; ++i) {
        std::string text;
        while (text.size() < 2400) text += para;
        big += std::string(i ? ",\n" : "") + "    { \"id\": \"bk.big." + std::to_string(i) + "\", \"title\": \"Ledger of the Stacks, " +
               std::to_string(i + 1) + "\", \"call\": \"0 6." + std::to_string(10 + i % 80) + " LED\", \"weight\": 0.25, " +
               "\"read_yield\": {\"sasmita\": 1}, \"text\": \"" + text + " \\u00a7" + std::to_string(i) + "\" }";
    }
    big += "\n  ]\n}\n";
    CHECK(big.size() > 5u * 1000 * 1000);
    // the bounds: never below what the parse uses
    int32_t nv = 0, ns = 0;
    json_measure(big.c_str(), int32_t(big.size()), &nv, &ns);
    std::vector<JVal> vals(size_t(nv) + 0);
    std::vector<char> strs(size_t(ns) + 0);
    JDoc d;
    d.vals = vals.data(); d.cap = nv; d.strs = strs.data(); d.str_cap = ns;
    CHECK(json_parse(d, big.c_str(), int32_t(big.size())));
    CHECK(d.count <= nv && d.str_used <= ns);
    CHECK(d.str_used > 4 * 1000 * 1000);
    // and the catalogue reads the whole of it
    Catalog& cat = g_cat;
    cat.clear();
    char err[256] = {};
    DataFile fs[2] = { { "test", TEST_DATA, int32_t(std::strlen(TEST_DATA)) },
                       { "big-room", big.c_str(), int32_t(big.size()) } };
    const bool ok = catalog_load_all(cat, fs, 2, err);
    if (!ok) std::printf("  big room file: %s\n", err);
    CHECK(ok);
    CHECK_EQ(cat.item_count, 5 + 2000);
    const int last = cat.find_item("bk.big.1999");
    CHECK(last >= 0 && !std::strcmp(cat.items[last].name, "Ledger of the Stacks, 2000"));
    std::printf("  big room file: %.1f MB, %d values, %.1f MB of strings, %d items\n", double(big.size()) / 1e6, int(d.count),
                double(d.str_used) / 1e6, cat.item_count);
}

static void test_catalog_and_puzzles() {
    Catalog& cat = g_cat;
    cat.clear();
    char err[256];
    DataFile f{ "test", TEST_DATA, int32_t(std::strlen(TEST_DATA)) };
    CHECK(catalog_load_all(cat, &f, 1, err));
    if (err[0]) std::printf("  load error: %s\n", err);
    CHECK_EQ(cat.item_count, 5);
    CHECK_EQ(cat.curse_count, 3);
    CHECK_EQ(cat.room_count, 3);
    CHECK_EQ(cat.puzzle_count, 4);
    CHECK_EQ(ledger_key(cat.ledger, "sasmita"), 1);
    CHECK_EQ(ledger_key(cat.ledger, "ink"), LK_CONSUMABLE0 + 2);
    CHECK_EQ(ledger_key(cat.ledger, "salt"), LK_NONE);      // renamed away by the data
    const ItemDef& b = cat.items[cat.find_item("bk.b")];
    CHECK(b.is_book); CHECK(b.has_div); CHECK_EQ(b.div_year, 1453);
    CHECK_EQ(b.curse, cat.find_curse("flees"));
    CHECK_EQ(cat.items[cat.find_item("bk.c")].forbidden, FB_HOT);
    CHECK_EQ(cat.items[cat.find_item("bk.d")].forbidden, FB_RECURSIVE);   // Severed books resist by default
    CHECK_EQ(cat.items[cat.find_item("bk.a")].shelve_yield.amount[0], 4);
    CHECK_EQ(cat.items[cat.find_item("bk.b")].shelve_yield.amount[0], 1); // default yield

    // slot rules against the catalogue's layout
    SlotRule r;
    CHECK(slot_rule_parse("shelf:hall/oversize", cat, &r, err));
    CHECK(slot_rule_accepts(r, cat, b));
    CHECK(!slot_rule_accepts(r, cat, cat.items[cat.find_item("bk.a")]));
    CHECK(slot_rule_parse("shelf:hall/0", cat, &r, err));
    CHECK(slot_rule_accepts(r, cat, cat.items[cat.find_item("bk.a")]));
    CHECK(slot_rule_parse("shelf:vault/forbidden", cat, &r, err));
    CHECK(slot_rule_accepts(r, cat, cat.items[cat.find_item("bk.c")]));
    // a row cut for one form (the art kit's bookcase rows)
    CHECK(slot_rule_parse("shelf:hall/oversize/f", cat, &r, err));
    CHECK(slot_rule_accepts(r, cat, b));
    CHECK(slot_rule_parse("shelf:hall/oversize/t", cat, &r, err));
    CHECK(!slot_rule_accepts(r, cat, b));                                // a folio on a tablet row
    CHECK(slot_rule_parse("shelf:hall/0/o", cat, &r, err));
    CHECK(slot_rule_accepts(r, cat, cat.items[cat.find_item("bk.a")]));  // octavo row, octavo book
    CHECK(slot_rule_parse("shelf:hall/0/q", cat, &r, err));
    CHECK(!slot_rule_accepts(r, cat, cat.items[cat.find_item("bk.a")]));
    CHECK(!slot_rule_parse("shelf:hall/0/x", cat, &r, err));
    CHECK(slot_rule_parse("call:II 6.* * f", cat, &r, err));
    CHECK(slot_rule_accepts(r, cat, b));
    CHECK(slot_rule_parse("call:II 6.42 ALX -", cat, &r, err));
    CHECK(!slot_rule_accepts(r, cat, b));                                // octavo wanted, folio given
    CHECK(slot_rule_parse("id:key.hours", cat, &r, err));
    CHECK(slot_rule_accepts(r, cat, cat.items[cat.find_item("key.hours")]));
    CHECK(slot_rule_parse("kind:key", cat, &r, err));
    CHECK(!slot_rule_accepts(r, cat, b));
    CHECK(!slot_rule_parse("shelf:nowhere/I", cat, &r, err));
    CHECK(!slot_rule_parse("id:no.such", cat, &r, err));
    CHECK(!slot_rule_parse("frobnicate", cat, &r, err));
    CHECK(slot_rule_parse("any", cat, &r, err) && slot_rule_accepts(r, cat, b));

    // puzzles: the three tiers and a chain, evaluated against a fake world
    FakeFacts w;
    w.names = &cat.names; w.cat = &cat;
    uint32_t solved[2] = {};
    w.solved = solved;
    int out[8];
    CHECK_EQ(puzzles_step(cat, w, solved, 2, out, 8), 0);
    // explicit: the key goes in the keyhole
    w.slot_item[w.n("Keyhole")] = w.n("key.hours");
    CHECK_EQ(puzzles_step(cat, w, solved, 2, out, 8), 1);
    CHECK_EQ(out[0], 0);
    // latched: taking the key out does not unsolve it
    w.slot_item[w.n("Keyhole")] = -1;
    CHECK_EQ(puzzles_step(cat, w, solved, 2, out, 8), 0);
    CHECK(bit_get(solved, 0));
    // silent: the run complete AND the lamp lit; then the chained one solves in the same pass
    w.runs[w.n("shelf.a")] = RUN_ORDERED | RUN_FULL;         // full but not complete
    w.lights[w.n("Lamp")] = true;
    CHECK_EQ(puzzles_step(cat, w, solved, 2, out, 8), 0);
    w.runs[w.n("shelf.a")] = RUN_ORDERED | RUN_FULL | RUN_COMPLETE;
    w.flags[w.n("gap.filled")] = true;
    CHECK_EQ(puzzles_step(cat, w, solved, 2, out, 8), 2);    // pz.run then pz.chain
    CHECK(bit_get(solved, 2) && bit_get(solved, 3));
    // hinted
    w.slot_states[w.n("Gap")] = SLOT_WRONG;
    CHECK_EQ(puzzles_step(cat, w, solved, 2, out, 8), 0);
    w.slot_states[w.n("Gap")] = SLOT_CORRECT;
    CHECK_EQ(puzzles_step(cat, w, solved, 2, out, 8), 1);
    // effects compiled
    const PuzzleDef& door = cat.puzzles[0];
    CHECK_EQ(door.effect_count, 3);
    CHECK(door.effects[0].kind == FX_DEACTIVATE);
    CHECK(door.effects[1].kind == FX_GRANT && door.effects[1].target == LK_ASPECT0 && door.effects[1].amount == 2);
    CHECK(door.effects[2].kind == FX_GRANT && door.effects[2].target == LK_RENOWN);
    // a room unlock condition: puzzle AND renown
    const RoomDef& annex = cat.rooms[cat.find_room("annex")];
    CHECK(!cond_eval(cat.conds, annex.unlock, w));
    w.led.v[LK_RENOWN] = 2;
    CHECK(cond_eval(cat.conds, annex.unlock, w));
    CHECK(!cond_eval(cat.conds, cat.rooms[cat.find_room("vault")].unlock, w));
    CHECK_EQ(annex.unlock_cost.n, 1);
    CHECK(annex.roles == ROLE_STORAGE);

    // the loader refuses bad data with a reason
    const char* bad[] = {
        "{\"books\": [{\"id\": \"x\", \"call\": \"II 6.42\"}]}",
        "{\"books\": [{\"id\": \"x\", \"call\": \"0 6.42 AAA\", \"divergence\": 1200}]}",
        "{\"books\": [{\"id\": \"x\", \"call\": \"0 6.42 AAA\", \"curse\": \"nope\"}]}",
        "{\"puzzles\": [{\"id\": \"p\", \"tier\": \"silent\", \"prompt\": \"no\", \"when\": true}]}",
        "{\"puzzles\": [{\"id\": \"p\", \"tier\": \"hinted\", \"when\": true}]}",
        "{\"puzzles\": [{\"id\": \"p\", \"when\": {\"slot\": \"x\", \"is\": \"maybe\"}}]}",
        "{\"puzzles\": [{\"id\": \"p\", \"when\": {\"wibble\": 1}}]}",
        "{\"rooms\": [{\"id\": \"r\", \"classes\": [12]}]}",
        "{\"books\": [{\"id\": \"x\", \"call\": \"0 6.42 AAA\", \"boon\": \"flees\"}]}",
    };
    for (const char* s : bad) {
        Catalog& c2 = g_cat;
        c2.clear();
        DataFile f0{ "base", TEST_DATA, int32_t(std::strlen(TEST_DATA)) };
        DataFile f1{ "bad", s, int32_t(std::strlen(s)) };
        DataFile fs[2] = { f0, f1 };
        char e2[256];
        CHECK(!catalog_load_all(c2, fs, 2, e2));
        CHECK(e2[0] != 0);
    }
}

// ---- ledger -------------------------------------------------------------------------------
static void test_ledger() {
    Ledger l;
    LedgerNames n;
    ledger_default_names(n);
    CHECK_EQ(ledger_key(n, "wahyu"), 0);
    CHECK_EQ(ledger_key(n, "chalk"), LK_NONE);                   // (cut, 2026-12-26: its key is left unnamed)
    CHECK_EQ(ledger_key(n, "paste"), LK_CONSUMABLE0 + 7);         // ...and the keys after it keep their places
    CHECK_EQ(ledger_key(n, "renown"), LK_RENOWN);
    ledger_earn(l, 0, 10);
    ledger_earn(l, LK_CONSUMABLE0, 2);
    ledger_earn(l, 0, -5);                         // negative earn is ignored
    CHECK_EQ(ledger_get(l, 0), 10);
    Amounts cost;
    CHECK(cost.add(0, 4));
    CHECK(cost.add(LK_CONSUMABLE0, 3));
    CHECK(!ledger_can_afford(l, cost));
    CHECK(!ledger_spend(l, cost));                 // all or nothing
    CHECK_EQ(ledger_get(l, 0), 10);
    CHECK_EQ(ledger_get(l, LK_CONSUMABLE0), 2);
    cost.add(LK_CONSUMABLE0, -1);                  // merge: now 2 candles
    CHECK(ledger_spend(l, cost));
    CHECK_EQ(ledger_get(l, 0), 6);
    CHECK_EQ(ledger_get(l, LK_CONSUMABLE0), 0);
    ledger_earn(l, LK_RENOWN, LEDGER_MAX);
    ledger_earn(l, LK_RENOWN, 5);
    CHECK_EQ(ledger_get(l, LK_RENOWN), LEDGER_MAX); // saturates
    CHECK_EQ(ledger_scaled(4, 250), 1);
    CHECK_EQ(ledger_scaled(3, 250), 0);
    CHECK_EQ(ledger_scaled(7, 1000), 7);
    CHECK(!cost.add(99, 1));
}

// ---- curses -------------------------------------------------------------------------------
static void test_curses() {
    CurseDef defs[4];
    curse_kind_parse("heavy", &defs[0].kind); defs[0].magnitude = 400;
    curse_kind_parse("darken", &defs[1].kind);
    CHECK(!curse_kind_parse("lighten", &defs[2].kind));   // cut (design ruling, 2026-11-27): it does not parse
    defs[2].kind = CK_FLEE;
    curse_kind_parse("flee", &defs[3].kind);
    int32_t d[CURSE_SLOTS] = {}, s[CURSE_SLOTS], t[CURSE_SLOTS] = {};
    for (int32_t& v : s) v = -1;
    CurseView host{ d, s, t };
    CHECK_EQ(curse_count(host), 0);
    CHECK_EQ(curse_speed_milli(host, defs, 4), 1000);
    CHECK(curse_add(host, 0, 17, 0));              // heavy while carrying book 17
    CHECK_EQ(curse_speed_milli(host, defs, 4), 400);
    CHECK(curse_add(host, 0, 18, 0));              // a second heavy book multiplies
    CHECK_EQ(curse_speed_milli(host, defs, 4), 160);
    CHECK(curse_add(host, 0, 18, 0));              // re-adding refreshes, does not duplicate
    CHECK_EQ(curse_count(host), 2);
    CHECK(curse_add(host, 1, 20, 3));              // darkens for 3 ticks
    CHECK(curse_has_kind(host, defs, 4, CK_DARKEN));
    CHECK(curse_add(host, 1, 20, 2));              // a shorter refresh keeps the longer remainder
    CHECK_EQ(curse_tick(host), 0);
    CHECK_EQ(curse_tick(host), 0);
    CHECK_EQ(curse_tick(host), 1);                 // expired after 3
    CHECK(!curse_has_kind(host, defs, 4, CK_DARKEN));
    CHECK_EQ(curse_remove_source(host, 17), 1);
    CHECK_EQ(curse_speed_milli(host, defs, 4), 400);
    for (int i = 0; i < 7; ++i) curse_add(host, 0, 100 + i, 0);
    CHECK(!curse_add(host, 0, 200, 0));            // full at CURSE_SLOTS
    for (int i = 0; i < 7; ++i) curse_remove_source(host, 100 + i);
    // the floor: curses slow, never stop
    for (int i = 0; i < 5; ++i) curse_add(host, 0, 300 + i, 0);
    CHECK_EQ(curse_speed_milli(host, defs, 4), 100);
    for (int i = 0; i < 5; ++i) curse_remove_source(host, 300 + i);

    // SIMULACRA (PLAN §4.9): a join copies the host's curses into the new body ...
    CHECK_EQ(curse_count(host), 1);                // book 18's heavy
    curse_add(host, 1, 40, 50);
    int32_t d2[CURSE_SLOTS] = {}, s2[CURSE_SLOTS], t2[CURSE_SLOTS] = {};
    CurseView sim{ d2, s2, t2 };
    curse_split(host, sim);
    CHECK_EQ(curse_count(sim), 2);
    CHECK_EQ(curse_count(host), 2);                // the host keeps its own
    // ... the simulacrum picks up a curse of its own, and its darken runs down a bit
    curse_add(sim, 3, 41, 0);
    for (int i = 0; i < 10; ++i) curse_tick(sim);
    // ... and when it leaves, everything flows back, without duplicating what the host has
    curse_merge(host, sim);
    CHECK_EQ(curse_count(sim), 0);
    CHECK_EQ(curse_count(host), 3);                // heavy(18), darken(40) not doubled, flee(41) new
    int darken_ticks = -1;
    for (int i = 0; i < CURSE_SLOTS; ++i) if (d[i] == 2 && s[i] == 40) darken_ticks = t[i];
    CHECK_EQ(darken_ticks, 50);                    // the host's longer remainder survives the merge

    CurseTrigger tr; CurseRemedy rm;
    CHECK(curse_trigger_parse("misshelve", &tr) && tr == TR_MISSHELVE);
    CHECK(curse_remedy_parse("shelve", &rm) && rm == RM_SHELVE);
    CHECK(!curse_kind_parse("explodes", &defs[0].kind));
}

// ---- rooms and Forbidden --------------------------------------------------------------------
static void test_rooms_forbidden() {
    CHECK_EQ(room_restoration_pct(0, 0), 100);
    CHECK_EQ(room_restoration_pct(1, 3), 33);
    CHECK_EQ(room_restoration_pct(3, 3), 100);
    CHECK_EQ(room_restoration_pct(5, 3), 100);
    CHECK_EQ(room_milestones_reached(0, 24), 0u);
    CHECK_EQ(room_milestones_reached(0, 50), 3u);
    CHECK_EQ(room_milestones_reached(3, 80), 4u);
    CHECK_EQ(room_milestones_reached(15, 100), 0u);   // nothing twice
    RoomDef r;
    CHECK_EQ(room_milestone_renown(r, 15), 8);

    CHECK(forbidden_grab(FB_HEAVY, false) == GRAB_REFUSED_HEAVY);
    CHECK(forbidden_grab(FB_HEAVY, true) == GRAB_OK);
    CHECK(forbidden_grab(FB_HOT, false) == GRAB_OK);
    CHECK(!forbidden_hot_drops(FB_HOT, false, 14, 10));
    CHECK(forbidden_hot_drops(FB_HOT, false, 15, 10));
    CHECK(!forbidden_hot_drops(FB_HOT, true, 1000, 10));
    CHECK(forbidden_hot_drops(FB_HOT, false, 30, 20));
    CHECK(!forbidden_hot_drops(FB_RECURSIVE, false, 1000, 10));
    CHECK(forbidden_returns(FB_RECURSIVE, false, false));
    CHECK(!forbidden_returns(FB_RECURSIVE, false, true));
    CHECK(!forbidden_returns(FB_RECURSIVE, true, false));
    CHECK(!forbidden_returns(FB_HOT, false, false));
}

// ---- the edge hint (design ruling, playtest 2026-11-27b): Easy and Medium only, the nearest edge, none in view ----
static void test_edge_hint() {
    CHECK_EQ(edge_hint(0, 0, DIFF_EASY), EDGE_NONE);              // in view
    CHECK_EQ(edge_hint(20, -10, DIFF_NORMAL), EDGE_NONE);
    CHECK_EQ(edge_hint(90, 0, DIFF_EASY), EDGE_RIGHT);
    CHECK_EQ(edge_hint(-90, 0, DIFF_NORMAL), EDGE_LEFT);
    CHECK_EQ(edge_hint(170, 0, DIFF_NORMAL), EDGE_RIGHT);          // behind: the nearer side
    CHECK_EQ(edge_hint(-170, 0, DIFF_NORMAL), EDGE_LEFT);
    CHECK_EQ(edge_hint(10, 50, DIFF_EASY), EDGE_UP);               // a gallery shelf overhead
    CHECK_EQ(edge_hint(10, -50, DIFF_EASY), EDGE_DOWN);
    CHECK_EQ(edge_hint(90, 0, DIFF_HARD), EDGE_NONE);              // never on Hard
    CHECK_EQ(edge_hint(10, 50, DIFF_HARD), EDGE_NONE);
    // the house so far (design ruling, 2026-11-27: later doors gate on the library's overall completion): {"library": N}
    Catalog& cat = g_cat;
    cat.clear();
    char err[256];
    const char* good = R"JSON({ "puzzles": [ { "id": "p", "tier": "silent", "when": { "library": 40 } } ] })JSON";
    CHECK(catalog_load_json(cat, good, int32_t(std::strlen(good)), err));
    cat.clear();
    const char* bad = R"JSON({ "puzzles": [ { "id": "p", "tier": "silent", "when": { "library": 140 } } ] })JSON";
    CHECK(!catalog_load_json(cat, bad, int32_t(std::strlen(bad)), err));
    cat.clear();
}

// ---- the shipped data -------------------------------------------------------------------------
// THE SHIPPED OBJECTIVES (project/data/objectives.json, over the shipped catalogue test_shipped_data loads): the tutorial
// first, in the director's order, the tenth book teaching Mark Shelf; every door and room an objective names is the house's
static void test_shipped_objectives() {
    const Catalog& cat = g_cat;
    CHECK(cat.objective_count >= 3);
    if (cat.objective_count < 3) return;
    CHECK_STR(cat.objectives[0].id, "tutorial.first-book");
    CHECK_STR(cat.objectives[1].id, "tutorial.first-home");
    CHECK_STR(cat.objectives[2].id, "tutorial.ten-home");
    CHECK(cat.objective_count > 3 && !std::strcmp(cat.objectives[3].id, "tutorial.mark-shelf"));   // (design ruling: right after it)
    for (int i = 0; i < 4 && i < cat.objective_count; ++i) CHECK(cat.objectives[i].tutorial);
    const ObjectiveDef& ten = cat.objectives[2];
    CHECK(ten.progress == OP_BOOKS_SHELVED && ten.goal == 10);
    bool teaches_mark = false;
    for (int k = 0; k < ten.effect_count; ++k) teaches_mark = teaches_mark || (ten.effects[k].kind == FX_LEARN && uint32_t(ten.effects[k].target) == fact_hash("mark"));
    CHECK(teaches_mark);
    const int mi = cat.spellbook.find_spell("mark");
    CHECK(mi >= 0);
    if (mi >= 0) {
        const SpellDef& m = cat.spellbook.spells[mi];
        CHECK(m.effect == SE_MARK && m.verb < 0 && m.object < 0);           // an ability, never composed
        CHECK(m.base.count == 1370 && m.base.cost.n == 0);                  // 4.5 ft, free to cast
        // the reach: 7.5 ft, 15 ft, the whole room, then (very dear) the whole bookcase, each after the last (the director's prices:
        // 8 and 15 teja, 2 pamor; the bookcase 6 pamor, game core's proposal)
        CHECK_EQ(m.upgrade_count, 4);
        if (m.upgrade_count == 4) {
            CHECK(m.upgrades[0].count == 2290 && m.upgrades[1].count == 4570 && m.upgrades[2].major == 1);
            CHECK(m.upgrades[1].needs[0] == 0 && m.upgrades[2].needs[0] == 1 && m.upgrades[3].needs[0] == 2);
            CHECK(!std::strcmp(m.upgrades[3].id, "mark.case"));
            CHECK(m.upgrades[0].cost.n == 1 && m.upgrades[0].cost.amount[0] == 8 && m.upgrades[1].cost.amount[0] == 15);
            CHECK(m.upgrades[2].cost.n == 1 && m.upgrades[2].cost.amount[0] == 2 && m.upgrades[3].cost.amount[0] == 6);
        }
    }
    // every door and room named is one the house has, and every objective's text is short (the HUD's one line)
    int doors = 0, rooms = 0;
    for (int i = 0; i < cat.objective_count; ++i) {
        const ObjectiveDef& o = cat.objectives[i];
        CHECK(std::strlen(o.text) <= 60);
        std::vector<int> stack{ o.when };
        while (!stack.empty()) {
            const int ni = stack.back();
            stack.pop_back();
            if (ni < 0 || ni >= cat.conds.node_count) continue;
            const CondNode& n = cat.conds.nodes[ni];
            if (n.op == C_ALL || n.op == C_ANY || n.op == C_NOT || n.op == C_COUNT)
                for (int k = 0; k < n.kid_count; ++k) stack.push_back(cat.conds.kids[n.first_kid + k]);
            if (n.op == C_DOOR_OPEN) {
                ++doors;
                const bool known = cat.find_door_hash(fact_hash(cat.names.at(n.a))) >= 0;
                if (!known) std::printf("  objective %s: no door %s\n", o.id, cat.names.at(n.a));
                CHECK(known);
            }
            if (n.op == C_ROOM_SEEN) {
                ++rooms;
                const bool known = cat.find_room_name(n.a) >= 0;
                if (!known) std::printf("  objective %s: no room %s\n", o.id, cat.names.at(n.a));
                CHECK(known);
            }
        }
    }
    std::printf("  shipped objectives: %d (%d doors, %d rooms named)\n", cat.objective_count, doors, rooms);
    CHECK(rooms >= 25 && doors == 1);                              // (design ruling: room entries only; the outer door is the finale's)
}

// EVERY HELD BOOK'S SPINE UPRIGHT (design ruling, 2026-12-13): each book art ships -- the authored books of cover_variants.json, the
// volumes of binding_variants.json -- has a held turn in logic/spine_art.h's table (a new mesh or material family fails
// here until its spine art's direction is entered); and the table's own known cases
static void test_spine_turns() {
    // (one seating for every book: front cover up, spine to the player, head left -- fp-art-ui, the lead 2026-12-13)
    // (one seating, from the shelf's known-good pose: head to the player's left, front cover up -- the lead, fp-art-ui)
    CHECK(spine_turn("SM_Book_Quarto", "SM_Book_Quarto_covers_vestibule_hero") == SPINE_ACROSS);   // the Register
    CHECK(spine_turn("SM_Book_Octavo", "SM_Book_Octavo_covers_vestibule") == SPINE_ACROSS);        // a Short Key
    CHECK(spine_turn("SM_Vol_Octavo_28", "bind_reading-room") == SPINE_ACROSS);
    CHECK(spine_turn("SM_Doc_LetterOfAppointment", "") == SPINE_FLAT);
    CHECK(spine_turn("SM_Chair", "x") == SPINE_UNKNOWN);
    const std::string assets = std::string(MM_DATA_DIR) + "/../assets/";
    auto read = [](const std::string& p) { std::string s; if (FILE* f = std::fopen(p.c_str(), "rb")) { char b[65536]; size_t k; while ((k = std::fread(b, 1, sizeof(b), f)) > 0) s.append(b, k); std::fclose(f); } return s; };
    int books = 0, unknown = 0;
    {
        const std::string text = read(assets + "cover_variants.json");
        int32_t nv = 0, ns = 0;
        json_measure(text.c_str(), int32_t(text.size()), &nv, &ns);
        std::vector<JVal> vals(size_t(nv > 0 ? nv : 1)); std::vector<char> strs(size_t(ns > 0 ? ns : 1));
        JDoc d; d.vals = vals.data(); d.cap = nv; d.strs = strs.data(); d.str_cap = ns;
        CHECK(!text.empty() && json_parse(d, text.c_str(), int32_t(text.size())));
        for (const JVal* b = d.first(d.get(d.at(d.root), "books")); b; b = d.next(b)) {
            ++books;
            if (spine_turn(d.str(b, "mesh"), d.str(b, "material")) == SPINE_UNKNOWN && unknown++ < 5)
                std::printf("  spine: %s (%s, %s) has no held turn\n", b->key, d.str(b, "mesh"), d.str(b, "material"));
        }
    }
    {
        const std::string text = read(assets + "binding_variants.json");
        int32_t nv = 0, ns = 0;
        json_measure(text.c_str(), int32_t(text.size()), &nv, &ns);
        std::vector<JVal> vals(size_t(nv > 0 ? nv : 1)); std::vector<char> strs(size_t(ns > 0 ? ns : 1));
        JDoc d; d.vals = vals.data(); d.cap = nv; d.strs = strs.data(); d.str_cap = ns;
        CHECK(!text.empty() && json_parse(d, text.c_str(), int32_t(text.size())));
        for (const JVal* w = d.first(d.get(d.at(d.root), "works")); w; w = d.next(w))
            for (const JVal* v = d.first(d.get(w, "volumes")); v; v = d.next(v)) {
                ++books;
                if (spine_turn(d.str(v, "mesh"), d.str(w, "material")) == SPINE_UNKNOWN && unknown++ < 5)
                    std::printf("  spine: %s (%s, %s) has no held turn\n", d.str(v, "id"), d.str(v, "mesh"), d.str(w, "material"));
            }
    }
    std::printf("  spine turns: %d books walked, %d with no held turn\n", books, unknown);
    CHECK(books > 30000);
    CHECK_EQ(unknown, 0);
}

static void test_shipped_data() {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<std::string> names, texts, dirs = { MM_DATA_DIR, MM_WRITING_DATA_DIR };
    if (const char* extra = std::getenv("MM_EXTRA_DATA")) dirs.push_back(extra);   // e.g. an unmerged branch's import
    for (const std::string& dir : dirs)
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != ".json") continue;
        FILE* f = std::fopen(it->path().string().c_str(), "rb");
        if (!f) continue;
        std::string t;
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) t.append(buf, n);
        std::fclose(f);
        names.push_back(it->path().filename().string());
        texts.push_back(std::move(t));
    }
    CHECK(!names.empty());
    std::vector<DataFile> files;
    for (size_t i = 0; i < names.size(); ++i) files.push_back({ names[i].c_str(), texts[i].c_str(), int32_t(texts[i].size()) });
    g_cat.clear();
    char err[256];
    const int cut_before = catalog_truncations(nullptr);
    const bool ok = catalog_load_all(g_cat, files.data(), int(files.size()), err);
    CHECK(ok);
    if (!ok) std::printf("  shipped data: %s\n", err);
    // THE CATALOGUE'S FINGERPRINT (the lead, 2026-12-10: catalog_load_all's passes changed, the catalogue must not): every
    // count, and one hash of what was loaded -- the Catalog's bytes but for the items (hashed with their strings' text in
    // place of the pointers), the two text vectors (their contents) and the lazy item indexes. Compared across builds
    {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&h](const void* p, size_t n) { const auto* b = static_cast<const unsigned char*>(p); for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; } };
        auto mixs = [&](const char* s) { const size_t n = s ? std::strlen(s) : 0; mix(&n, sizeof(n)); if (n) mix(s, n); };
        const char* base = reinterpret_cast<const char*>(&g_cat);
        struct Skip { const char* a; size_t n; };
        Skip skip[] = { { reinterpret_cast<const char*>(&g_cat.items[0]), sizeof(g_cat.items) },
                        { reinterpret_cast<const char*>(&g_cat.text), sizeof(g_cat.text) },
                        { reinterpret_cast<const char*>(&g_cat.audio.text), sizeof(g_cat.audio.text) },
                        { reinterpret_cast<const char*>(&g_cat.item_by_id[0]), sizeof(g_cat.item_by_id) },
                        { reinterpret_cast<const char*>(&g_cat.item_by_book[0]), sizeof(g_cat.item_by_book) },
                        { reinterpret_cast<const char*>(&g_cat.items_indexed), sizeof(g_cat.items_indexed) } };
        std::sort(std::begin(skip), std::end(skip), [](const Skip& x, const Skip& y) { return x.a < y.a; });
        // PADDING IS NOT DATA (the rooms, the clips: copied from stack temporaries, their padding is whatever was there): a
        // byte the constructor leaves as it found it (a Catalog built over 0x00 and over 0xFF differs there) is not hashed
        std::vector<unsigned char> pad(sizeof(Catalog), 0);
        {
            std::vector<unsigned char> m0(sizeof(Catalog), 0x00), m1(sizeof(Catalog), 0xFF);
            Catalog* c0 = new (m0.data()) Catalog; Catalog* c1 = new (m1.data()) Catalog;
            const auto* b0 = reinterpret_cast<const unsigned char*>(c0); const auto* b1 = reinterpret_cast<const unsigned char*>(c1);
            for (size_t i = 0; i < sizeof(Catalog); ++i) pad[i] = b0[i] != b1[i];
            c0->~Catalog(); c1->~Catalog();
        }
        size_t masked = 0;
        auto mixm = [&](const char* from, const char* to) {
            for (const char* q = from; q < to; ++q) if (!pad[size_t(q - base)]) mix(q, 1); else ++masked;
        };
        const char* at = base;
        for (const Skip& k : skip) { if (k.a > at) mixm(at, k.a); if (k.a + k.n > at) at = k.a + k.n; }
        if (base + sizeof(g_cat) > at) mixm(at, base + sizeof(g_cat));
        // (an item, the same way: its padding by an ItemDef built over 0x00 and 0xFF)
        unsigned char ipad[sizeof(ItemDef)];
        {
            alignas(ItemDef) unsigned char i0[sizeof(ItemDef)], i1[sizeof(ItemDef)];
            std::memset(i0, 0x00, sizeof(i0)); std::memset(i1, 0xFF, sizeof(i1));
            ItemDef* d0 = new (i0) ItemDef; ItemDef* d1 = new (i1) ItemDef;   // (default-init: T() would zero the padding first)
            for (size_t i = 0; i < sizeof(ItemDef); ++i) ipad[i] = i0[i] != i1[i];
            d0->~ItemDef(); d1->~ItemDef();
        }
        for (int i = 0; i < g_cat.item_count; ++i) {
            ItemDef t = g_cat.items[i];
            const char* strs[] = { t.id, t.kind, t.name, t.author, t.era, t.language, t.mystery, t.turned_title, t.handled_by };
            t.id = t.kind = t.name = t.author = t.era = t.language = t.mystery = t.turned_title = t.handled_by = nullptr;
            const auto* tb = reinterpret_cast<const unsigned char*>(&t);
            for (size_t k = 0; k < sizeof(t); ++k) if (!ipad[k]) mix(tb + k, 1);
            for (const char* x : strs) mixs(x);
        }
        mix(g_cat.text.data(), g_cat.text.size());
        mix(g_cat.audio.text.data(), g_cat.audio.text.size());
        std::printf("  shipped data: catalogue fingerprint %016llx -- %d files, items %d, rooms %d, puzzles %d, facts %d, curses %d, "
                    "doors %d, actions %d, notes %d, looks %d, messages %d, endings %d, conds %d, text %zu B (%zu padding bytes not hashed)\n",
                    (unsigned long long)h, int(files.size()), g_cat.item_count, g_cat.room_count, g_cat.puzzle_count, g_cat.fact_count,
                    g_cat.curse_count, g_cat.door_count, g_cat.action_count, g_cat.note_count, g_cat.look_count, g_cat.message_count,
                    g_cat.ending_count, int(g_cat.conds.node_count), g_cat.text.size(), masked);
    }
    // NO NAME CUT TO FIT (the lead, 2026-12-07: a 16-byte clip name, a 48-byte name table and a 56-byte fact id cut
    // read_hold_narrow, 2,088 volume ids and 586 place facts): every string the shipped data puts in a fixed field fits,
    // every name the table interns fits, and every item's id comes back whole from its name id, and back to the item
    {
        const char* first = "";
        const int cut = catalog_truncations(&first) - cut_before;
        if (cut) std::printf("  shipped data: %d strings cut to fit a field, the first: %s\n", cut, first);
        CHECK_EQ(cut, 0);
        if (g_cat.names.truncated) std::printf("  shipped data: %d names cut to fit the name table (%d bytes)\n",
                                               g_cat.names.truncated, NameTable::LEN - 1);
        CHECK_EQ(g_cat.names.truncated, 0);
        int lost = 0;
        for (int i = 0; i < g_cat.item_count; ++i) {
            const ItemDef& it = g_cat.items[i];
            if (std::strcmp(g_cat.names.at(it.name_id), it.id) || g_cat.find_item_name(it.name_id) != i || g_cat.find_item(it.id) != i) {
                if (lost++ < 3) std::printf("  shipped data: item %s does not round-trip (name \"%s\", back to item %d)\n",
                                            it.id, g_cat.names.at(it.name_id), g_cat.find_item_name(it.name_id));
            }
            if (it.place_fact >= 0 && std::strncmp(g_cat.facts[it.place_fact].id, "place:", 6)) ++lost;
        }
        CHECK_EQ(lost, 0);
        int place_ok = 0;                                    // a volume's place fact names its own work: "place:<id up to .v>"
        for (int i = 0; i < g_cat.item_count; ++i) {
            const ItemDef& it = g_cat.items[i];
            if (it.place_fact < 0) continue;
            const char* pid = g_cat.facts[it.place_fact].id + 6;
            const size_t n = std::strlen(pid);
            if (!std::strncmp(it.id, pid, n) && (it.id[n] == 0 || it.id[n] == '.')) ++place_ok;
            else if (lost++ < 6) std::printf("  shipped data: %s asks the place fact %s\n", it.id, g_cat.facts[it.place_fact].id);
        }
        CHECK_EQ(lost, 0);
    }
    std::printf("  shipped data: %d files, %d items, %d curses, %d rooms, %d puzzles, %d facts\n", int(files.size()),
                g_cat.item_count, g_cat.curse_count, g_cat.room_count, g_cat.puzzle_count, g_cat.fact_count);
    // LOOK TEXTS (writing/look-texts.yaml): the hover's name and the examine line, by puzzle and item id
    if (g_cat.look_count) {
        std::printf("  looks: %d (%d ids the data does not have)\n", g_cat.look_count, g_cat.looks_skipped);
        const int nid = g_cat.names.find("vestibule.register-gap");
        const int pz = nid >= 0 ? g_cat.find_puzzle_name(nid) : -1;
        const Catalog::Look* L = pz >= 0 ? g_cat.look_of(0, pz) : nullptr;
        CHECK(L && !std::strcmp(L->name, "Register Case") && L->examine[0] && L->done[0] && !std::strstr(L->examine, "every one empty"));
        const int it = g_cat.find_item("map-gallery.spyglass");
        CHECK(it >= 0 && g_cat.look_of(1, it) && !std::strcmp(g_cat.look_of(1, it)->name, "Spyglass"));
        CHECK(g_cat.look_count > 150);
        // writing's lines for the game's own messages
        // (a note names no book: writing's titles run to 153 bytes, and the note is short -- tests/test_notes.cpp)
        CHECK(g_cat.message_text("bag_refuses_flees", "")[0] && !std::strstr(g_cat.message_text("bag_refuses_flees", ""), "{book}"));
        CHECK(g_cat.message_text("bag_refuses_recursive", "")[0] && !std::strstr(g_cat.message_text("bag_refuses_recursive", ""), "{book}"));
    }
    // THE SATCHEL (GDD §4.4, design ruling 2026-11-28: it grows only from upgrades): it opens at 4 slots, its tree in U is eight steps,
    // each after the last, the last the major (pamor), one slot each to 12 (bag_grow caps at MM_BAG_CAP's 20); no puzzle
    // or action grows it past the 4 it opens with (game core, 2026-12-08: the First Playable list's "8 upgrades, no room slots")
    {
        const int si = g_cat.spellbook.find_spell("satchel");
        CHECK(si >= 0);
        if (si >= 0) {
            const SpellDef& sd = g_cat.spellbook.spells[si];
            CHECK(sd.effect == SE_SATCHEL);
            CHECK_EQ(sd.upgrade_count, 8);
            for (int k = 1; k < sd.upgrade_count; ++k) CHECK_EQ(sd.upgrades[k].needs[0], k - 1);   // each after the last
            CHECK_EQ(sd.upgrades[0].needs[0], -1);
            const SpellUpgrade& last = sd.upgrades[sd.upgrade_count - 1];
            CHECK(last.cost.n == 1 && last.cost.key[0] == ledger_key(g_cat.ledger, "pamor") && last.major == 1);
            for (int k = 0; k + 1 < sd.upgrade_count; ++k)
                CHECK(sd.upgrades[k].cost.n == 1 && sd.upgrades[k].cost.key[0] == ledger_key(g_cat.ledger, "teja"));
        }
        int grows = 0;
        auto bad = [&](const Effect* fx, int n, const char* id) {
            for (int k = 0; k < n; ++k)
                if (fx[k].kind == FX_BAG && (fx[k].target == 1 || fx[k].amount != 4)) {
                    if (grows++ < 4) std::printf("  shipped data: %s grows the satchel (%s %d)\n", id,
                                                 fx[k].target == 1 ? "bag_more" : "bag_slots", int(fx[k].amount));
                }
        };
        for (int i = 0; i < g_cat.puzzle_count; ++i) {
            bad(g_cat.puzzles[i].effects, g_cat.puzzles[i].effect_count, g_cat.puzzles[i].id);
            bad(g_cat.puzzles[i].again, g_cat.puzzles[i].again_count, g_cat.puzzles[i].id);
        }
        for (int i = 0; i < g_cat.action_count; ++i) bad(g_cat.actions[i].effects, g_cat.actions[i].effect_count, g_cat.actions[i].id);
        CHECK_EQ(grows, 0);
        int32_t slots = 0;                                        // 4, then eight steps of one: 12
        int32_t items[20];
        for (int32_t& x : items) x = -1;
        BagView bv{ items, 20, &slots };
        bag_grow(bv, 4);
        for (int k = 0; k < 8; ++k) bag_grow(bv, slots + 1);
        CHECK_EQ(slots, 12);
    }
    // THE COVERAGE RULE (GDD §4.12) over everything the game ships
    char rep[16][160];
    const int problems = coverage_check(g_cat, rep, 16);
    for (int i = 0; i < problems && i < 16; ++i) std::printf("  coverage: %s\n", rep[i]);
    CHECK_EQ(problems, 0);
    // every tier is represented, and every book is placeable somewhere in the layout
    bool tiers[3] = {};
    for (int i = 0; i < g_cat.puzzle_count; ++i) tiers[g_cat.puzzles[i].tier] = true;
    CHECK(tiers[0] && tiers[1] && tiers[2]);
    LayoutRoom rooms[Catalog::ROOM_CAP];
    const int nr = g_cat.layout(rooms, Catalog::ROOM_CAP);
    for (int i = 0; i < g_cat.item_count; ++i) {
        if (!g_cat.items[i].is_book) continue;
        const ItemDef& it = g_cat.items[i];
        const Destination d = item_destination(g_cat, it);
        if (d.kind == DEST_UNKNOWN) std::printf("  book %s has nowhere to go\n", it.id);
        CHECK(d.kind != DEST_UNKNOWN);
        // a book that names its home room: the Keeper's Order ranges agree (the writing validator's rule 2),
        // a special storage keeping the scrolls and tablets of the rooms it serves
        if (it.home_room >= 0 && it.call.stratum != STRATUM_IV) {
            const bool kept = room_keeps(rooms, nr, it.home_room, it.call);
            if (!kept) std::printf("  book %s: %s does not hold its call number\n", it.id, g_cat.rooms[it.home_room].id);
            CHECK(kept);
        }
    }
}

// ---- room ranges (writing/rooms.md: "6.70-6.79") and volume order -------------------------------
static void test_ranges() {
    ShelfRange r;
    CHECK(shelf_range_parse("6.70-6.79", &r) && r.klass == 6 && r.div_lo == 70 && r.div_hi == 79);
    CHECK(shelf_range_parse("0.00-0.19", &r) && r.klass == 0 && r.div_lo == 0 && r.div_hi == 19);
    CHECK(shelf_range_parse("8", &r) && r.klass == 8 && r.div_lo == 0 && r.div_hi == 99);
    CHECK(shelf_range_parse("6.4", &r) && r.div_lo == 40 && r.div_hi == 40);
    CHECK(!shelf_range_parse("6.70-7.10", &r));      // one class per range
    {
        ShelfRange rs[16];
        CHECK_EQ(shelf_ranges_parse("6.70-7.10", rs, 16), 2);
        CHECK(rs[0].klass == 6 && rs[0].div_lo == 70 && rs[0].div_hi == 99 && rs[1].klass == 7 && rs[1].div_lo == 0 && rs[1].div_hi == 10);
        CHECK_EQ(shelf_ranges_parse("0.00-9.99", rs, 16), 10);          // the epilogue wing: a whole stratum
        CHECK_EQ(shelf_ranges_parse("6.70-6.79", rs, 16), 1);
        CHECK_EQ(shelf_ranges_parse("7.10-6.70", rs, 16), 0);
        CHECK_EQ(shelf_ranges_parse("0.00-9.99", rs, 4), 0);            // no room
    }
    CHECK(!shelf_range_parse("6.79-6.70", &r));
    CHECK(!shelf_range_parse("66.1", &r));
    // class 6 split across rooms: the bindery holds 6.70-6.79, the workshop the rest of 6
    LayoutRoom rooms[3];
    rooms[0].room = 10; rooms[0].ranges[0] = ShelfRange{ 6, 70, 79 }; rooms[0].nranges = 1;
    rooms[1].room = 11; rooms[1].ranges[0] = ShelfRange{ 6, 0, 99 }; rooms[1].nranges = 1; rooms[1].strata_mask = 0x03;
    rooms[2].room = 12; rooms[2].ranges[0] = ShelfRange{ 6, 0, 99 }; rooms[2].nranges = 1; rooms[2].strata_mask = 0x0C;
    CHECK_EQ(call_destination(cn("0 6.72 WEN"), rooms, 3).room, 10);
    CHECK_EQ(call_destination(cn("III 6.72 WEN"), rooms, 3).room, 10);
    CHECK_EQ(call_destination(cn("0 6.42 ALX"), rooms, 3).room, 11);
    CHECK_EQ(call_destination(cn("II 6.42 ALX"), rooms, 3).room, 12);   // strata pick between rooms holding the same range
    // special storage (the Tablet Vault): the workshop's scrolls and tablets go there, its folios stay
    rooms[1].special_store = 24;
    CHECK_EQ(call_destination(cn("0 6.42 ALX t"), rooms, 3).room, 24);
    CHECK_EQ(call_destination(cn("0 6.42 ALX s"), rooms, 3).room, 24);
    CHECK(call_destination(cn("0 6.42 ALX s"), rooms, 3).bay == BAY_OVERSIZE);
    CHECK_EQ(call_destination(cn("0 6.42 ALX f"), rooms, 3).room, 11);
    CHECK_EQ(call_destination(cn("0 6.72 WEN t"), rooms, 3).room, 10);   // the bindery keeps its own
    // ... and the vault keeps them, though its own ranges hold nothing; not the workshop's octavos or folios
    LayoutRoom with_vault[4] = { rooms[0], rooms[1], rooms[2], LayoutRoom{} };
    with_vault[3].room = 24;
    CHECK(room_keeps(with_vault, 4, 24, cn("0 6.42 ALX t")));
    CHECK(!room_keeps(with_vault, 4, 24, cn("0 6.42 ALX")));
    CHECK(!room_keeps(with_vault, 4, 24, cn("0 6.42 ALX f")));
    CHECK(!room_keeps(with_vault, 4, 24, cn("III 6.42 ALX t")));           // Stratum III: the served workshop does not hold it
    CHECK(!room_keeps(with_vault, 4, 24, cn("0 7.10 ALX t")));             // nobody served holds class 7
    CHECK(room_keeps(with_vault, 4, 11, cn("0 6.42 ALX t")));               // the workshop's ranges still hold it
    rooms[1].special_store = -1;
    // volumes of a set shelve in index order after the mark
    ShelfKey a = key("0 6.70 WEN"), b = key("0 6.70 WEN");
    a.set_index = 3; b.set_index = 1;
    CHECK(shelf_order_cmp(a, b) > 0);
}

// ---- knowledge and difficulty (GDD §4.12) --------------------------------------------------------
static void test_knowledge() {
    int32_t known[8] = {}, journal[8] = {};
    KnowledgeView k{ known, 8, journal, 8 };
    const uint32_t tell = fact_hash("order:tell-divergent"), place = fact_hash("place:gb.ada.notes"),
                   step = fact_hash("vestibule:seventh-is-blank");
    CHECK(fact_hash("") != 0);
    const uint32_t hints[2] = { step, tell };
    // nothing read yet
    CHECK_EQ(hint_pick(k, hints, 2, DIFF_EASY), 0);          // Easy: every hint, always
    CHECK_EQ(hint_pick(k, hints, 2, DIFF_NORMAL), -1);       // Normal: only what was read
    CHECK_EQ(hint_pick(k, hints, 2, DIFF_HARD), -1);         // Hard: never
    // reading on Normal: known AND written into the Commonplace Book
    const uint32_t taught[2] = { tell, place };
    CHECK_EQ(knowledge_read(k, taught, 2, DIFF_NORMAL), 2);
    CHECK(knowledge_knows(k, tell) && knowledge_in_journal(k, tell));
    CHECK_EQ(hint_pick(k, hints, 2, DIFF_NORMAL), 1);        // the second hint fact is the known one
    CHECK_EQ(hint_pick(k, hints, 2, DIFF_HARD), -1);
    CHECK_EQ(knowledge_read(k, taught, 2, DIFF_NORMAL), 0);  // reading twice teaches nothing new
    // reading on HARD: known (Normal's hints count it), but the journal stays the player's own
    const uint32_t hard_read[1] = { step };
    CHECK_EQ(knowledge_read(k, hard_read, 1, DIFF_HARD), 1);
    CHECK(knowledge_knows(k, step));
    CHECK(!knowledge_in_journal(k, step));
    CHECK(knowledge_pin(k, step));                           // pinned by hand
    CHECK(knowledge_in_journal(k, step));
    CHECK_EQ(knowledge_count(known, 8), 3);
    CHECK_EQ(knowledge_count(journal, 8), 3);
    // full sets refuse quietly
    for (uint32_t i = 0; i < 10; ++i) { const uint32_t f = 1000 + i; knowledge_read(k, &f, 1, DIFF_EASY); }
    CHECK_EQ(knowledge_count(known, 8), 8);
    // switching: free, both ways; the save keeps the lowest ever used
    DifficultyState ds;
    CHECK_EQ(ds.current, DIFF_NORMAL); CHECK_EQ(ds.lowest, DIFF_NORMAL);
    difficulty_set(ds, DIFF_HARD);
    CHECK_EQ(ds.current, DIFF_HARD); CHECK_EQ(ds.lowest, DIFF_NORMAL);
    difficulty_set(ds, DIFF_EASY);
    difficulty_set(ds, DIFF_HARD);
    CHECK_EQ(ds.current, DIFF_HARD); CHECK_EQ(ds.lowest, DIFF_EASY);
    difficulty_set(ds, 7);                                   // nonsense is ignored
    CHECK_EQ(ds.current, DIFF_HARD);
    CHECK(!std::strcmp(difficulty_name(DIFF_NORMAL), "Normal"));
}

// ---- runs: NG+ carry, timer and splits, the seeded mess ------------------------------------------
static void test_runs() {
    int32_t k1[4] = { 11, 12, 0, 0 }, j1[4] = { 11, 0, 0, 0 }, a1[2] = { 77, 0 }, bag1 = 1, l1[3] = { 50, 4, 9 };
    int32_t k2[4] = { 5, 5, 5, 5 }, j2[4] = { 5, 5, 5, 5 }, a2[2] = { 5, 5 }, bag2 = 0, l2[3] = { 5, 5, 5 };
    CarryState from{ k1, 4, j1, 4, a1, 2, &bag1, l1, 3 }, to{ k2, 4, j2, 4, a2, 2, &bag2, l2, 3 };
    ngplus_carry(from, to);
    CHECK(k2[0] == 11 && k2[1] == 12 && k2[2] == 0);          // knowledge carries
    CHECK(j2[0] == 11 && j2[1] == 0);                         // the journal (Hard's pinned notes) carries
    CHECK(a2[0] == 77 && bag2 == 1);                          // abilities and the bag carry
    CHECK(l2[0] == 0 && l2[1] == 0 && l2[2] == 0);            // currency and renown do not
    // splits: once per room, by its id hash, at a sim tick
    int32_t sr[3] = {}, st[3] = {};
    SplitView sv{ sr, st, 3 };
    CHECK(split_record(sv, 100, 1234));
    CHECK(!split_record(sv, 100, 2000));                      // the first time only
    CHECK(split_record(sv, 200, 3000));
    CHECK_EQ(split_of(sv, 100), 1234);
    CHECK_EQ(split_of(sv, 300), -1);
    char buf[32];
    run_time_format(1234, 10, buf, sizeof(buf));
    CHECK_STR(buf, "2:03.4");
    run_time_format(36000, 10, buf, sizeof(buf));
    CHECK_STR(buf, "60:00.0");
    // the mess: a seed and a room give one stream, always the same; another seed, another mess
    MessRng a, b, c;
    mess_seed(a, 42, 7); mess_seed(b, 42, 7); mess_seed(c, 43, 7);
    bool same = true, differ = false;
    for (int i = 0; i < 16; ++i) {
        const int32_t x = mess_range(a, -5000, 5000), y = mess_range(b, -5000, 5000), z = mess_range(c, -5000, 5000);
        if (x != y) same = false;
        if (x != z) differ = true;
        CHECK(x >= -5000 && x <= 5000);
    }
    CHECK(same);
    CHECK(differ);
    MessRng other_room;
    mess_seed(other_room, 42, 8);
    mess_seed(a, 42, 7);
    CHECK(mess_next(a) != mess_next(other_room));
}

// ---- facts in data, hints on puzzles and curses, the coverage rule --------------------------------
static const char* FACT_DATA = R"JSON({
  "facts": [
    { "id": "order:tell-divergent", "kind": "stratum-tell", "hint": "Wrong dates mean Divergent.", "needed_in": "vestibule" },
    { "id": "vestibule:seventh-is-blank", "kind": "puzzle", "hint": "The seventh register is blank.", "needed_in": "vestibule" },
    { "id": "curse:flees-remedy", "kind": "curse-remedy", "hint": "Shelve a fleeing book and it settles.", "needed_in": "bindery" }
  ],
  "curses": [ { "id": "w.flees", "kind": "flees", "trigger": "open", "remedy": "shelve", "hints": ["curse:flees-remedy"] },
              { "id": "w.sort", "kind": "auto-sort", "trigger": "shelve", "boon": true } ],
  "rooms": [ { "id": "vestibule", "holds": ["0.00-0.19"], "strata": [0, 1, 2, 3] },
             { "id": "bindery", "holds": ["6.70-6.79"] },
             { "id": "vault", "holds": [], "special_storage_for": ["bindery"] },
             { "id": "closed-stack", "roles": ["forbidden"] } ],
  "books": [
    { "id": "primer", "title": "A Short Key to the Order", "call": "0 0.01 KEY", "room": "vestibule",
      "teaches": ["order:tell-divergent"] },
    { "id": "register-7", "title": "Register VII", "call": "0 0.03 REG", "room": "vestibule", "set": { "index": 7 },
      "teaches": ["vestibule:seventh-is-blank"] },
    { "id": "threads", "title": "Five Threads", "call": "0 6.72 WEN", "room": "bindery", "curse": "w.flees",
      "boon": "w.sort", "teaches": ["curse:flees-remedy"] },
    { "id": "roll", "title": "A Bindery Roll", "call": "0 6.73 ROL s", "room": "bindery", "found_in": "vault" }
  ],
  "puzzles": [ { "id": "vestibule.registers", "tier": "silent", "room": "vestibule", "hints": ["vestibule:seventh-is-blank"],
                 "when": { "flag": "x" } } ]
})JSON";

static void test_facts_and_coverage() {
    Catalog& cat = g_cat;
    cat.clear();
    char err[256];
    DataFile f{ "facts", FACT_DATA, int32_t(std::strlen(FACT_DATA)) };
    CHECK(catalog_load_all(cat, &f, 1, err));
    if (err[0]) std::printf("  load error: %s\n", err);
    CHECK_EQ(cat.fact_count, 7);                              // 3 registered + 4 implicit place:<id>
    const int fp = cat.find_fact("place:register-7");
    CHECK(fp >= 0 && cat.facts[fp].kind == FK_PLACEMENT && cat.facts[fp].needed);
    CHECK_EQ(cat.facts[fp].needed_in, cat.find_room("vestibule"));
    const ItemDef& reg = cat.items[cat.find_item("register-7")];
    CHECK_EQ(reg.implicit_place, fp);
    CHECK_EQ(reg.set_index, 7);
    CHECK_EQ(reg.home_room, cat.find_room("vestibule"));
    CHECK_EQ(reg.teach_count, 1);
    const PuzzleDef& pz = cat.puzzles[0];
    CHECK_EQ(pz.hint_count, 1);
    CHECK(!std::strcmp(cat.facts[pz.hints[0]].id, "vestibule:seventh-is-blank"));
    const CurseDef& fl = cat.curses[cat.find_curse("w.flees")];
    CHECK(fl.kind == CK_FLEE && fl.hint_count == 1);
    const CurseDef& so = cat.curses[cat.find_curse("w.sort")];
    CHECK(so.kind == CK_AUTO_SORT && so.boon && !std::strcmp(so.kind_name, "auto-sort") && so.count == 6);
    // rooms by ranges: the book of class 6.72 goes to the bindery
    LayoutRoom rooms[Catalog::ROOM_CAP];
    const int nr = cat.layout(rooms, Catalog::ROOM_CAP);
    CHECK_EQ(call_destination(cat.items[cat.find_item("threads")].call, rooms, nr).room, cat.find_room("bindery"));
    // special storage: the bindery's scrolls go to the vault (keepers-order rule 2)
    CHECK_EQ(cat.rooms[cat.find_room("bindery")].special_store, cat.find_room("vault"));
    CHECK_EQ(call_destination(cat.items[cat.find_item("roll")].call, rooms, nr).room, cat.find_room("vault"));
    // a book found later than its home: its place is needed where it is first in hand
    CHECK_EQ(cat.facts[cat.find_fact("place:roll")].needed_in, cat.find_room("vault"));
    // the coverage rule holds for this data ...
    char rep[8][160];
    CHECK_EQ(coverage_check(cat, rep, 8), 0);
    // ... and fails when the only teacher of a vestibule fact sits in a later room
    static const char* BAD = R"JSON({
      "facts": [ { "id": "vestibule:late", "kind": "puzzle", "hint": "h", "needed_in": "vestibule" } ],
      "books": [ { "id": "late-teacher", "title": "T", "call": "0 6.71 LAT", "room": "bindery", "teaches": ["vestibule:late"] } ] })JSON";
    DataFile fs[2] = { f, DataFile{ "bad", BAD, int32_t(std::strlen(BAD)) } };
    cat.clear();
    CHECK(catalog_load_all(cat, fs, 2, err));
    const int problems = coverage_check(cat, rep, 8);
    CHECK_EQ(problems, 1);
    if (problems) std::printf("  (coverage, as expected: %s)\n", rep[0]);
    // and a fact nobody registered is refused where it is used
    static const char* UNREG = R"JSON({ "books": [ { "id": "u", "title": "U", "call": "0 0.02 UUU", "teaches": ["order:nope"] } ] })JSON";
    cat.clear();
    DataFile fu{ "unreg", UNREG, int32_t(std::strlen(UNREG)) };
    CHECK(!catalog_load_all(cat, &fu, 1, err));
}

// ---- book markup -> the reader (rich text, or the plain fallback) ------------------------------
static void test_markup() {
    const char* src = "Intro *it* and **bold**\nline two\n\n# Head\n\n> quoted\n\n---\nAfter {cut} x < y & z {illegible} ~~old~~\n";
    char rich[1024], plain[1024];
    markup_to_rich(src, rich, sizeof(rich));
    markup_to_plain(src, plain, sizeof(plain));
    CHECK(std::strstr(rich, "<p=first>Intro <i>it</i> and <b>bold</b>\nline two") != nullptr);   // verse keeps its line
    CHECK(std::strstr(rich, "<p=heading>Head") != nullptr);
    CHECK(std::strstr(rich, "<p=quote>quoted") != nullptr);
    {   // a text that opens on a number takes no drop cap (Rintoul's Catalogue IV: the cap took the "8" of "8. Poems, chiefly...")
        char r2[256];
        markup_to_rich("8. Poems, chiefly in the Scottish dialect\n\n9. Another\n", r2, sizeof(r2));
        CHECK(std::strstr(r2, "<p=plain>8. Poems") != nullptr && !std::strstr(r2, "<p=first>"));
        CHECK(std::strstr(r2, "<p=body>9. Another") != nullptr);
        markup_to_rich("*12* volumes, bound\n", r2, sizeof(r2));
        CHECK(std::strstr(r2, "<p=plain>") != nullptr && !std::strstr(r2, "<p=first>"));
        markup_to_rich("Eight poems\n", r2, sizeof(r2));
        CHECK(std::strstr(r2, "<p=first>Eight") != nullptr);
    }
    CHECK(std::strstr(rich, "<pagebreak>") != nullptr);
    CHECK(std::strstr(rich, "<p=body>After") != nullptr);
    CHECK(std::strstr(rich, "x &lt; y &amp; z") != nullptr);
    CHECK(std::strstr(rich, "{cut}") == nullptr && std::strstr(rich, "{illegible}") == nullptr);
    CHECK(std::strstr(rich, "<color=#7a7064>old</color>") != nullptr);
    CHECK(std::strstr(plain, "Intro it and bold line two") != nullptr);
    CHECK(std::strchr(plain, '*') == nullptr && std::strchr(plain, '#') == nullptr && std::strchr(plain, '<') != nullptr);
    CHECK(std::strstr(plain, "\n\nquoted\n\n") != nullptr);
    // tiny buffers never overrun
    char tiny[8];
    CHECK(markup_to_rich(src, tiny, sizeof(tiny)) == 7 && tiny[7] == 0);
}

// ---- spells: discovered combinations and upgrade trees (GDD §4.4) ----------------------------------
static const char* SPELL_DATA = R"JSON({
  "economy": { "aspects": ["teja", "pamor"], "consumables": ["candle"], "refine": { "from": "teja", "to": "pamor", "rate": 5 } },
  "calendar": { "day_minutes": 10, "days_per_season": 3, "dawn": 0.25 },
  "spell_parts": [ { "id": "draw", "kind": "verb" }, { "id": "lift", "kind": "verb" }, { "id": "send", "kind": "verb" },
                   { "id": "book", "kind": "object" }, { "id": "self", "kind": "aspect" }, { "id": "home", "kind": "object" } ],
  "spells": [
    { "id": "beckon", "name": "Beckon", "parts": ["draw", "book"], "effect": "beckon", "range": 6, "cost": { "teja": 1 },
      "upgrades": [ { "id": "beckon.reach", "cost": { "teja": 5 }, "set": { "range": 9 } },
                    { "id": "beckon.far", "requires": ["beckon.reach"], "cost": { "pamor": 1 }, "set": { "range": 14, "cost": { "teja": 2 } } } ] },
    { "id": "levitate", "name": "Levitate", "parts": ["lift", "self"], "effect": "levitate", "duration_ticks": 300 },
    { "id": "recall", "name": "Recall", "parts": ["send", "home"], "effect": "recall", "range": 30, "cost": { "pamor": 1 } },
    { "id": "novel", "name": "Call Novel", "effect": "novel",
      "upgrades": [ { "id": "novel.fetch", "cost": { "teja": 6 }, "teaches": "novel-fetch" } ] },
    { "id": "novel-fetch", "name": "Fetch", "effect": "fetch", "range": 30, "duration_ticks": 900 }
  ],
  "pet": { "species": [ { "id": "calico-cat", "name": "a calico cat" }, { "id": "hare", "name": "a hare" } ],
           "lines": { "pet": ["one", "two"], "fetch": ["Novel brings {}."] } },
  "curses": [ { "id": "w.grants-kindle", "kind": "grants", "trigger": "read_complete", "ability": "draw" } ],
  "books": [ { "id": "big", "title": "Big Atlas", "call": "0 9.10 ATL f", "bulky": true, "seasons": ["winter"],
               "boon": "w.grants-kindle", "set": { "id": "atlases", "index": 2 }, "secret": true } ]
})JSON";

static void test_spells_and_calendar() {
    Catalog& cat = g_cat;
    cat.clear();
    char err[256];
    DataFile f{ "spells", SPELL_DATA, int32_t(std::strlen(SPELL_DATA)) };
    CHECK(catalog_load_all(cat, &f, 1, err));
    if (err[0]) std::printf("  load error: %s\n", err);
    const SpellBook& b = cat.spellbook;
    CHECK_EQ(b.part_count, 6);
    CHECK_EQ(b.spell_count, 5);
    // NOVEL (GDD §4.15): an ability (no parts) is never composed; an upgrade teaches another; the pet's data
    const SpellDef& call = b.spells[b.find_spell("novel")];
    CHECK(call.verb < 0 && call.object < 0 && call.effect == SE_NOVEL);
    CHECK_EQ(call.upgrades[0].teaches, fact_hash("novel-fetch"));
    CHECK(b.spells[b.find_spell("novel-fetch")].effect == SE_FETCH);
    CHECK_EQ(b.spells[b.find_spell("novel-fetch")].base.duration, 900);
    CHECK_EQ(cat.pet_species_count, 2);
    CHECK(!std::strcmp(cat.pet_species[1].name, "a hare"));
    CHECK(!std::strcmp(cat.pet_line(PL_PET, 3), "two"));                 // taken in turn
    CHECK(!std::strcmp(cat.pet_line(PL_FETCH, 0), "Novel brings {}."));
    CHECK(!*cat.pet_line(PL_NOSE, 0));                                    // a kind with no lines: silent
    CHECK_EQ(cat.items[cat.find_item("big")].set_id, fact_hash("atlases"));
    CHECK_EQ(cat.items[cat.find_item("big")].set_index, 2);
    CHECK(cat.items[cat.find_item("big")].secret);
    {
        Catalog& bad = *new Catalog();                                      // an upgrade that teaches nothing the data has
        const char* text = R"JSON({ "spells": [ { "id": "x", "effect": "novel", "upgrades": [ { "id": "x.y", "teaches": "nope" } ] } ] })JSON";
        DataFile bf{ "bad", text, int32_t(std::strlen(text)) };
        char e2[256];
        CHECK(!catalog_load_all(bad, &bf, 1, e2));
        delete &bad;
    }
    CHECK_EQ(cat.refine_from, ledger_key(cat.ledger, "teja"));
    CHECK_EQ(cat.refine_to, ledger_key(cat.ledger, "pamor"));
    CHECK_EQ(cat.refine_rate, 5);                     // (this test's own data; the game's ruled 10 is test_world's)
    CHECK_EQ(ledger_key(cat.ledger, "$lore"), ledger_key(cat.ledger, "teja"));
    const ItemDef& big = cat.items[cat.find_item("big")];
    CHECK(big.bulky);
    CHECK_EQ(big.seasons, 1u << WINTER);
    CHECK(cat.curses[big.boon].kind == CK_GRANTS && !std::strcmp(cat.curses[big.boon].ability, "draw"));

    int32_t parts[8] = {}, spells[8] = {}, ups[8] = {};
    SpellView v{ parts, 8, spells, 8, ups, 8 };
    const uint32_t draw = fact_hash("draw"), book = fact_hash("book"), lift = fact_hash("lift"), self = fact_hash("self");
    bool fresh = false;
    CHECK_EQ(spells_compose(b, v, draw, book, &fresh), -1);           // parts not learned yet
    CHECK(spells_learn_part(v, draw));
    CHECK(!spells_learn_part(v, draw));                               // once
    CHECK(spells_learn_part(v, book));
    CHECK(spells_learn_part(v, self));
    CHECK_EQ(spells_compose(b, v, draw, self, &fresh), -1);           // a pair the grammar does not name
    const int bk = spells_compose(b, v, draw, book, &fresh);
    CHECK_EQ(bk, b.find_spell("beckon"));
    CHECK(fresh);                                                     // a discovery
    CHECK_EQ(spells_compose(b, v, draw, book, &fresh), bk);
    CHECK(!fresh);
    CHECK(spells_knows(v, b.spells[bk].hash));
    CHECK_EQ(spells_compose(b, v, lift, self, &fresh), -1);           // lift unknown
    // the upgrade tree
    const SpellDef& beckon = b.spells[bk];
    CHECK_EQ(spells_params(beckon, v).range, 6000);
    CHECK(spells_can_upgrade(beckon, v, 1) == UP_NEEDS);               // the far step needs the reach step
    CHECK(spells_can_upgrade(beckon, v, 0) == UP_OK);
    CHECK(spells_record_upgrade(v, beckon.upgrades[0]));
    CHECK_EQ(spells_params(beckon, v).range, 9000);
    CHECK(spells_can_upgrade(beckon, v, 0) == UP_OWNED);
    CHECK(spells_can_upgrade(beckon, v, 1) == UP_OK);
    CHECK(spells_record_upgrade(v, beckon.upgrades[1]));
    const SpellParams pp = spells_params(beckon, v);
    CHECK_EQ(pp.range, 14000);
    CHECK(pp.cost.n == 1 && pp.cost.amount[0] == 2);                  // the step changed the cast cost too
    CHECK(beckon.upgrades[1].cost.key[0] == ledger_key(cat.ledger, "pamor"));
    CHECK(spells_can_upgrade(b.spells[b.find_spell("recall")], v, 0) == UP_NO_SUCH);
    // collation: a fair copy's parts and spells fold into the exemplar's
    int32_t p2[8] = {}, s2[8] = {}, u2[8] = {};
    SpellView copy{ p2, 8, s2, 8, u2, 8 };
    spells_learn_part(copy, lift);
    spells_learn_part(copy, self);
    spells_compose(b, copy, lift, self, &fresh);
    spells_collate(v, copy);
    CHECK(spells_knows_part(v, lift));
    CHECK(spells_knows(v, b.spells[b.find_spell("levitate")].hash));

    // ---- the clock: ticks only; progress jumps to the next dawn ----
    const ClockRules& r = cat.clock;
    CHECK_EQ(r.day_ticks, 6000);
    const int64_t t0 = clock_start(r);
    ClockNow n = clock_now(r, t0);
    CHECK_EQ(n.day, 0); CHECK_EQ(n.season, SPRING); CHECK_EQ(n.hour, 6);
    n = clock_now(r, t0 + r.day_ticks / 2);                           // half a day on: evening
    CHECK_EQ(n.hour, 18);
    const int64_t dawn = clock_next_dawn(r, t0 + 10);
    CHECK_EQ(dawn, t0 + r.day_ticks);
    CHECK_EQ(clock_now(r, dawn).day, 1);
    CHECK_EQ(clock_now(r, dawn).hour, 6);
    // the keeper's bed: eight hours, wherever in the day it starts; a dawn slept through is one
    CHECK_EQ(clock_after_hours(r, t0, 8), t0 + r.day_ticks / 3);
    CHECK_EQ(clock_now(r, clock_after_hours(r, t0, 8)).hour, 14);
    CHECK(!clock_dawn_between(r, t0, clock_after_hours(r, t0, 8)));       // 06:00 to 14:00
    const int64_t eve = t0 + r.day_ticks * 2 / 3;                         // 22:00
    CHECK(clock_dawn_between(r, eve, clock_after_hours(r, eve, 8)));      // to 06:00 the next day
    CHECK_EQ(clock_now(r, clock_after_hours(r, eve, 8)).day, 1);
    CHECK_EQ(clock_now(r, int64_t(r.day_ticks) * 3 + t0).season, SUMMER);   // 3 days a season here
    CHECK_EQ(clock_now(r, int64_t(r.day_ticks) * 12 + t0).year, 1);
    int sn;
    CHECK(season_parse("autumn", &sn) && sn == AUTUMN);
    CHECK(!season_parse("monsoon", &sn));

    // ---- the bag: 4 slots, books and small things ----
    int32_t items[6], slots = 0;
    for (int32_t& i : items) i = -1;
    BagView bag{ items, 6, &slots };
    CHECK(!bag_put(bag, 10));                                         // no bag yet
    bag_grow(bag, 4);
    CHECK(bag_put(bag, 10) && bag_put(bag, 11) && bag_put(bag, 12) && bag_put(bag, 13));
    CHECK(!bag_put(bag, 14));                                         // full at 4
    CHECK(!bag_put(bag, 10) || false);
    CHECK_EQ(bag_last(bag), 13);
    CHECK_EQ(bag_take(bag, 1), 11);
    CHECK_EQ(bag_count(bag), 3);
    CHECK_EQ(items[1], 12);                                           // closes up, keeps order
    bag_grow(bag, 2);
    CHECK_EQ(slots, 4);                                               // never shrinks
    bag_grow(bag, 99);
    CHECK_EQ(slots, 6);                                               // capped by the columns
    int32_t f_items[6], f_slots = 4, over[6];
    for (int32_t& i : f_items) i = -1;
    BagView fb{ f_items, 6, &f_slots };
    bag_put(fb, 20); bag_put(fb, 21); bag_put(fb, 22); bag_put(fb, 23);
    const int n_over = bag_collate(bag, fb, over, 6);                 // 3 in the exemplar's, room for 3 more
    CHECK_EQ(n_over, 1);
    CHECK_EQ(over[0], 23);
    CHECK_EQ(bag_count(fb), 0);
    CHECK_EQ(bag_count(bag), 6);

    // ---- the run record: categories at launch ----
    RunRecord rr;
    CHECK_EQ(run_categories(rr), 0u);
    rr.finished = true; rr.ending = 7; rr.books_total = 10; rr.books_catalogued = 9; rr.rooms_total = 3; rr.rooms_restored = 3;
    CHECK_EQ(run_categories(rr), CAT_ANY | CAT_ALL_ROOMS | CAT_ENDING);
    rr.books_catalogued = 10;
    CHECK(run_categories(rr) & CAT_ALL_BOOKS);
    rr.set_seed = true; rr.lowest_difficulty = DIFF_HARD; rr.ngplus = true;
    char lab[96];
    run_category_label(rr, CAT_ALL_BOOKS, "", lab, sizeof(lab));
    CHECK_STR(lab, "All Books \xC2\xB7 Hard \xC2\xB7 set seed \xC2\xB7 NG+");
    run_category_label(rr, CAT_ENDING, "The Wheel", lab, sizeof(lab));
    CHECK(std::strstr(lab, "Ending: The Wheel") == lab);

    // ---- the calendar in conditions ----
    static const char* COND = R"JSON({ "puzzles": [
        { "id": "dusk", "tier": "silent", "when": { "all": [ { "season": "winter" }, { "hour_between": [17, 20] }, { "day_at_least": 3 } ] } },
        { "id": "night", "tier": "silent", "when": { "hour_between": [22, 4] } } ] })JSON";
    cat.clear();
    DataFile fc{ "cond", COND, int32_t(std::strlen(COND)) };
    CHECK(catalog_load_all(cat, &fc, 1, err));
    struct ClockFacts : FakeFacts {
        int s = 0, d = 0, h = 12;
        int season() const override { return s; }
        int day() const override { return d; }
        int hour() const override { return h; }
    } cf;
    cf.names = &cat.names; cf.cat = &cat;
    CHECK(!cond_eval(cat.conds, cat.puzzles[0].when, cf));
    cf.s = WINTER; cf.h = 18; cf.d = 3;
    CHECK(cond_eval(cat.conds, cat.puzzles[0].when, cf));
    cf.h = 20;
    CHECK(!cond_eval(cat.conds, cat.puzzles[0].when, cf));            // [17, 20)
    cf.h = 23;
    CHECK(cond_eval(cat.conds, cat.puzzles[1].when, cf));             // wraps past midnight
    cf.h = 3;
    CHECK(cond_eval(cat.conds, cat.puzzles[1].when, cf));
    cf.h = 5;
    CHECK(!cond_eval(cat.conds, cat.puzzles[1].when, cf));

    // ---- writing's atoms: hour phases, an ability someone knows, a book shelved; arrivals ----
    static const char* ATOMS = R"JSON({
        "calendar": { "day_minutes": 20, "days_per_season": 7, "steps_per_day": 15 },
        "rooms": [ { "id": "reading-room", "holds": ["6.70-6.79"] } ],
        "items": [ { "id": "seawall", "name": "Goodnight, Seawall", "kind": "document",
                     "arrives_when": { "all": [ { "flag": "drop-awake" }, { "phase": "dusk" } ] } },
                   { "id": "plain", "name": "Plain", "kind": "document" } ],
        "puzzles": [
        { "id": "at-dusk", "tier": "silent", "when": { "phase": "dusk" } },
        { "id": "at-night", "tier": "silent", "when": { "phase": "night" } },
        { "id": "kindler", "tier": "silent", "when": { "knows": "kindle" } },
        { "id": "shelved", "tier": "silent", "when": { "shelved": "plain" } } ] })JSON";
    cat.clear();
    DataFile fa{ "atoms", ATOMS, int32_t(std::strlen(ATOMS)) };
    CHECK(catalog_load_all(cat, &fa, 1, err));
    CHECK_EQ(cat.clock.step_ticks, 12000 / 15);                       // the clock moves with work
    CHECK(cat.items[cat.find_item("seawall")].arrive >= 0);
    CHECK_EQ(cat.items[cat.find_item("plain")].arrive, -1);
    struct AtomFacts : FakeFacts {
        int h = 12; bool kindle = false, shelved = false, drop = false;
        int hour() const override { return h; }
        bool knows(uint32_t x) const override { return kindle && x == fact_hash("kindle"); }
        bool item_shelved(int) const override { return shelved; }
        bool flag(int) const override { return drop; }
    } af;
    af.names = &cat.names; af.cat = &cat;
    const int arrive = cat.items[cat.find_item("seawall")].arrive;
    CHECK(!cond_eval(cat.conds, cat.puzzles[0].when, af));
    af.h = 18;
    CHECK(cond_eval(cat.conds, cat.puzzles[0].when, af));             // dusk 17-20
    CHECK(!cond_eval(cat.conds, arrive, af));                         // dusk, but the drop is asleep
    af.drop = true;
    CHECK(cond_eval(cat.conds, arrive, af));
    af.h = 2;
    CHECK(cond_eval(cat.conds, cat.puzzles[1].when, af));             // night wraps past midnight
    CHECK(!cond_eval(cat.conds, cat.puzzles[2].when, af));
    af.kindle = true;
    CHECK(cond_eval(cat.conds, cat.puzzles[2].when, af));
    CHECK(!cond_eval(cat.conds, cat.puzzles[3].when, af));
    af.shelved = true;
    CHECK(cond_eval(cat.conds, cat.puzzles[3].when, af));
    // ---- the Wheel (GDD §6.1): musings, endings, every room; spells (writing/spells.md); the calendar ----
    static const char* WHEEL = R"JSON({
        "economy": { "aspects": ["teja", "pamor"] },
        "curses": [ { "id": "lodestone", "kind": "possesses", "trigger": "carry", "remedy": "counter:dead-chain" } ],
        "wheel": { "musing_hands": ["pencil"], "hands": { "green": "In green ink", "isbister": { "label": "In pencil", "font": "Pencil Face", "color": "#666666" } },
                   "endings": [ { "id": "write-back", "name": "Write back" }, { "id": "turn-together", "name": "Turn together", "hidden": true } ] },
        "calendar": { "day_minutes": 20, "days_per_season": 6, "start": "autumn", "start_day": 4 },
        "spell_parts": [ { "id": "draw", "kind": "verb" }, { "id": "join", "kind": "verb" }, { "id": "book", "kind": "matter" }, { "id": "name", "kind": "matter" } ],
        "spells": [ { "id": "fasten", "parts": ["join", "book"], "effect": "fasten", "found": true, "reward": { "teja": 3 },
                      "upgrades": [ { "id": "fasten.major", "cost": { "pamor": 1 }, "set": { "major": true } } ] } ],
        "spell_duds": [ { "parts": ["draw", "name"], "text": "Nothing comes." } ],
        "rooms": [ { "id": "hall", "holds": ["0.00-9.99"] } ],
        "items": [ { "id": "page", "name": "A loose page", "kind": "document", "musing": true },
                   { "id": "book", "name": "Book", "kind": "document", "text": "One.\n\nTwo.\n\n---\n\nThree.",
                     "marginalia": [ { "hand": "green", "after_paragraph": 1, "text": "a" },
                                     { "hand": "pencil", "after_paragraph": 3, "text": "b", "clues": ["C-04", "C-11"] },
                                     { "hand": "pencil", "after_paragraph": 2, "text": "c", "appears_when": { "flag": "late" } } ] } ],
        "puzzles": [ { "id": "hidden", "tier": "silent", "when": { "all": [ { "musings": "all" }, { "rooms_restored": "all" } ] },
                       "effects": [ { "end_run": "turn-together" } ] },
                     { "id": "after", "tier": "silent", "when": { "ending": "any" } },
                     { "id": "some", "tier": "silent", "when": { "musings": 2 } } ] })JSON";
    cat.clear();
    DataFile fw{ "wheel", WHEEL, int32_t(std::strlen(WHEEL)) };
    CHECK(catalog_load_all(cat, &fw, 1, err));
    CHECK_EQ(cat.musings_total, 3);                                    // two pencil notes and the loose page
    CHECK_EQ(cat.ending_count, 2);
    CHECK(cat.endings[cat.find_ending_hash(fact_hash("turn-together"))].hidden);
    CHECK_STR(cat.hand_label("green"), "In green ink");
    CHECK(cat.hand_of("isbister") && !std::strcmp(cat.hand_of("isbister")->font, "Pencil Face") && !std::strcmp(cat.hand_of("isbister")->color, "#666666"));
    {
        const CurseDef& lc = cat.curses[cat.find_curse("lodestone")];
        CHECK(lc.kind == CK_POSSESS);
        CHECK(lc.phased);
        CHECK_STR(lc.counter, "dead-chain");
        CHECK_EQ(int(lc.remedy), int(RM_WARD));
        const MarginNote& nb = cat.notes[cat.items[cat.find_item("book")].note_first + 1];
        CHECK(nb.clues[0] >= 0 && !std::strcmp(cat.names.at(nb.clues[0]), "clue:C-04") && !std::strcmp(cat.names.at(nb.clues[1]), "clue:C-11"));
        char rb[256];
        markup_to_rich("{hand:green}A note *in* green.", rb, sizeof(rb));
        CHECK_STR(rb, "<p=hand_green>A note <i>in</i> green.");
        markup_to_plain("{hand:green}A note.", rb, sizeof(rb));
        CHECK_STR(rb, "A note.");
    }
    CHECK_EQ(cat.clock.start_day, 2 * 6 + 3);
    CHECK_EQ(clock_now(cat.clock, clock_start(cat.clock)).season, AUTUMN);
    CHECK_EQ(clock_now(cat.clock, clock_start(cat.clock) + 3 * cat.clock.day_ticks).season, WINTER);   // three days on
    {
        const SpellDef& f = cat.spellbook.spells[cat.spellbook.find_spell("fasten")];
        CHECK(f.found && f.reward.n == 1 && f.fact == fact_hash("spell:fasten") && f.effect == SE_FASTEN);
        CHECK_EQ(cat.spellbook.find_dud(fact_hash("draw"), fact_hash("name")), 0);
        CHECK_STR(cat.spellbook.duds[0].text, "Nothing comes.");
        int32_t pa[8] = {}, sp[8] = {}, up[8] = {};
        SpellView v{ pa, 8, sp, 8, up, 8 };
        bool fresh = false;
        spells_learn_part(v, fact_hash("join"));
        spells_learn_part(v, fact_hash("book"));
        CHECK(spells_compose(cat.spellbook, v, fact_hash("join"), fact_hash("book"), &fresh) >= 0 && fresh);
        CHECK_EQ(spells_params(f, v).major, 0);
        spells_record_upgrade(v, f.upgrades[0]);
        CHECK_EQ(spells_params(f, v).major, 1);
    }
    {
        // the margins: in the text after their paragraphs (the page turn is not one)
        char buf[512];
        const int bi = cat.find_item("book");
        text_with_notes(cat, bi, 0x1u, buf, sizeof(buf));
        CHECK_STR(buf, "One.\n\n> *In green ink:* a\n\nTwo.\n\n---\n\nThree.");      // note 2 follows paragraph 3
        text_with_notes(cat, bi, 0x2u, buf, sizeof(buf));
        CHECK(std::strstr(buf, "Three.\n\n> *In the margin:* b") != nullptr);
    }
    struct WheelFacts : FakeFacts {
        int found = 0; bool rooms = false; uint32_t end = 0;
        int musings_found() const override { return found; }
        int musings_total() const override { return 3; }
        bool all_rooms_restored() const override { return rooms; }
        uint32_t ending() const override { return end; }
    } wf;
    wf.names = &cat.names; wf.cat = &cat;
    const int ph = cat.find_puzzle_name(cat.names.find("hidden")), pa = cat.find_puzzle_name(cat.names.find("after")), ps = cat.find_puzzle_name(cat.names.find("some"));
    CHECK(!cond_eval(cat.conds, cat.puzzles[ph].when, wf));
    wf.found = 2;
    CHECK(cond_eval(cat.conds, cat.puzzles[ps].when, wf));
    wf.found = 3;
    CHECK(!cond_eval(cat.conds, cat.puzzles[ph].when, wf));           // every musing, but not every room
    wf.rooms = true;
    CHECK(cond_eval(cat.conds, cat.puzzles[ph].when, wf));
    CHECK(!cond_eval(cat.conds, cat.puzzles[pa].when, wf));
    wf.end = fact_hash("write-back");
    CHECK(cond_eval(cat.conds, cat.puzzles[pa].when, wf));
    static const char* BADEND = R"JSON({ "wheel": { "endings": [ { "id": "a" } ] },
        "puzzles": [ { "id": "x", "tier": "silent", "when": { "flag": "f" }, "effects": [ { "end_run": "b" } ] } ] })JSON";
    cat.clear();
    DataFile fe{ "badend", BADEND, int32_t(std::strlen(BADEND)) };
    CHECK(!catalog_load_all(cat, &fe, 1, err));                         // an ending the data does not name

    static const char* BADPHASE = R"JSON({ "puzzles": [ { "id": "x", "tier": "silent", "when": { "phase": "noon" } } ] })JSON";
    cat.clear();
    DataFile fbad{ "bad", BADPHASE, int32_t(std::strlen(BADPHASE)) };
    CHECK(!catalog_load_all(cat, &fbad, 1, err));
}

// THE SAVE'S VERSION (the lead, 2026-12-07): a save of an older version (none, or 1) is refused with the player's
// sentence, a newer one too; only this build's loads. (mm_slice writes a real quick save, reads its version file back,
// loads it, and is refused once the file says 1 or is gone)
static void test_save_version() {
    const auto ver = [](const char* s) { return save_version_of(reinterpret_cast<const unsigned char*>(s), int(std::strlen(s))); };
    CHECK_EQ(ver("2"), 2);
    CHECK_EQ(ver("1"), 1);
    CHECK_EQ(ver(""), 0);
    CHECK_EQ(ver("2x"), 0);
    CHECK_EQ(save_version_of(nullptr, 0), 0);
    CHECK(MM_SAVE_VERSION >= 3);
    CHECK(save_version_refusal(MM_SAVE_VERSION) == nullptr);
    // EVERY OLDER SAVE LOADS (design ruling, 2026-12-11: "Saves are not backwards compatible (this needs fixing moving forward)"):
    // none is refused for its age -- its migrations run after the load (mm_save_compat.cpp)
    for (int v : { 0, 1, 2, MM_SAVE_VERSION - 1 }) CHECK(save_version_refusal(v) == nullptr);
    CHECK(save_version_refusal(MM_SAVE_VERSION + 1) && std::strstr(save_version_refusal(MM_SAVE_VERSION + 1), "newer version"));
    // AN EXPORTED SAVE (game core, 2026-12-08): the header round-trips, the world's bytes follow it whole, and anything
    // else -- another file, a cut header -- is not a save
    {
        char h[256];
        const int hn = save_pack_header(h, int(sizeof(h)), MM_SAVE_VERSION, "slice", "12|Autumn");
        CHECK(hn > 0);
        std::vector<unsigned char> f(h, h + hn);
        const unsigned char world[] = { 0, '\n', 1, 2, 255, '\n', '\n', 7 };
        f.insert(f.end(), world, world + sizeof(world));
        int v = -1;
        char sc[96], nt[48];
        const int at = save_unpack(f.data(), int(f.size()), &v, sc, int(sizeof(sc)), nt, int(sizeof(nt)));
        CHECK_EQ(at, hn);
        CHECK_EQ(v, MM_SAVE_VERSION);
        CHECK_STR(sc, "slice");
        CHECK_STR(nt, "12|Autumn");
        CHECK(at > 0 && int(f.size()) - at == int(sizeof(world)) && !std::memcmp(f.data() + at, world, sizeof(world)));
        const int h1 = save_pack_header(h, int(sizeof(h)), 1, "slice", "");        // an older one reads, and is taken
        CHECK(save_unpack(reinterpret_cast<const unsigned char*>(h), h1, &v, sc, int(sizeof(sc)), nt, int(sizeof(nt))) == h1 && v == 1);
        CHECK(save_version_refusal(v) == nullptr);
        CHECK_EQ(save_unpack(f.data(), hn - 1, &v, nullptr, 0, nullptr, 0), -1);   // cut before the blank line
        const unsigned char other[] = "PK\x03\x04 not a save";
        CHECK_EQ(save_unpack(other, int(sizeof(other)), &v, nullptr, 0, nullptr, 0), -1);
        CHECK_EQ(save_pack_header(h, 8, 2, "slice", ""), 0);                       // too small: nothing
    }
}

// the title waits for the room behind it, and not for ever (2026-12-16)
static void test_title_hold() {
    TitleHold h;
    h.begin(1000.0);
    CHECK_EQ(h.percent(), -1);
    CHECK(!h.over(1016.0, false, 0, 0));                         // not counted yet
    CHECK_EQ(h.percent(), -1);
    CHECK(!h.over(1032.0, false, 30, 100));
    CHECK_EQ(h.percent(), 30);
    CHECK(!h.over(1048.0, false, 40, 400));                      // rooms wake, the total grows: the number does not go back
    CHECK_EQ(h.percent(), 30);
    CHECK(!h.over(1064.0, false, 400, 400));
    CHECK_EQ(h.percent(), 99);                                   // (the engine has not said yes yet)
    CHECK(h.over(1080.0, true, 400, 400));
    // nothing new: 8 s from the last thing that came, not from the start
    const auto run = [](double step, double every, double most) {   // one more thing in every `every` ms; when it goes
        TitleHold t; t.begin(0.0);
        for (double now = step; now <= most; now += step) if (t.over(now, false, every > 0.0 ? int(now / every) : 0, 1000)) return now;
        return -1.0;
    };
    const double stalled = run(16.0, 0.0, 60000.0);
    CHECK(stalled > 8000.0 && stalled < 8100.0);
    const double slow = run(16.0, 5000.0, 60000.0);                 // always something, slowly: 30 s in all
    CHECK(slow > 30000.0 && slow < 30100.0);
    // a hidden tab draws nothing for a minute: that is not waiting
    h.begin(0.0);
    CHECK(!h.over(500.0, false, 1, 10));
    CHECK(!h.over(60500.0, false, 1, 10));
    CHECK(!h.over(61000.0, false, 2, 10));
    CHECK(!h.over(61400.0, false, 2, 10));
    const double crawl = run(1500.0, 0.0, 60000.0);              // a frame every 1.5 s: it still goes
    CHECK(crawl > 8000.0 && crawl < 16000.0);
}

// through a door: black until the room is in, 4 s at the most, and hardly at all when it is in already (2026-12-17)
static void test_passage_fade() {
    PassageFade p;
    CHECK(!p.waiting && p.step(0.0, 16.f, false, 450.f) == 0.f);
    const auto black = [&](double step, double in_at) {           // ms of full black when the room is in from `in_at` on
        p.begin(0.0);
        double now = 0.0;
        while (now < 20000.0) { now += step; if (p.step(now, float(step), p.asks() && now >= in_at, 450.f) < 1.f) break; }
        return now;
    };
    CHECK(black(16.0, 0.0) <= 2 * 16.0);                           // in already: asked in the second frame, and gone
    CHECK(black(16.0, 1000.0) >= 1000.0 && black(16.0, 1000.0) < 1032.0);
    CHECK(black(16.0, 1e9) > 4000.0 && black(16.0, 1e9) < 4050.0);
    CHECK(black(500.0, 1e9) > 4000.0 && black(500.0, 1e9) <= 4500.0);          // two frames a second: 4 s all the same
    CHECK(black(1500.0, 1e9) <= 7500.0);                             // slower than one a second: still not for ever
    p.begin(0.0);
    CHECK(p.waiting && !p.asks());                                 // not asked in the first frame
    p.step(16.0, 16.f, true, 450.f);
    CHECK(p.waiting && p.asks());                                  // ...and an answer nobody asked for is not taken
    CHECK(p.step(60000.0, 16.f, false, 450.f) == 1.f);             // a minute in a hidden tab
    p.step(60016.0, 16.f, true, 450.f);
    CHECK(!p.waiting);
    int up = 0;
    for (; up < 100 && p.fade > 0.f; ++up) p.step(60032.0 + 16.0 * up, 16.f, false, 450.f);
    CHECK(up * 16 > 400 && up * 16 < 480);                         // then up from black as ever, not asked again
    p.begin(0.0); p.step(16.0, 16.f, false, 450.f);
    p.begin(32.0);                                                 // another door before it was done
    CHECK(p.waiting && !p.asks() && p.waited == 0.0);
}

// ONE KEY, ONE ACTION (project.json "actions"): the engine keeps one action a code and the later one takes it, so a key given to
// a second action is lost to the first, everywhere (a menu's own E took Grab's: nothing could be picked up with it). A pair may
// share a code only by standing here, with the reason it is safe. None does today
struct SharedKey { const char* code; const char* a; const char* b; const char* why; };
static const SharedKey SHARED_KEYS[] = { { nullptr, nullptr, nullptr, nullptr } };
static void test_one_key_one_action() {
    std::string text;
    if (FILE* f = std::fopen(MM_DATA_DIR "/../project.json", "rb")) {
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof(buf), f)) > 0;) text.append(buf, n);
        std::fclose(f);
    }
    int32_t nv = 0, nb = 0;
    json_measure(text.c_str(), int32_t(text.size()), &nv, &nb);
    std::vector<JVal> vals(size_t(nv) + 1);
    std::vector<char> strs(size_t(nb) + 1);
    JDoc d; d.vals = vals.data(); d.cap = nv + 1; d.strs = strs.data(); d.str_cap = nb + 1;
    CHECK(!text.empty() && json_parse(d, text.c_str(), int32_t(text.size())));
    const JVal* acts = d.get(d.at(d.root), "actions");
    CHECK(acts && acts->count > 40);
    std::vector<std::pair<std::string, std::string>> seen;      // code, its action
    int codes = 0;
    for (const JVal* a = d.first(acts); a; a = d.next(a))
        for (const JVal* k = d.first(d.get(a, "keys")); k; k = d.next(k)) {
            const std::string code = k->s ? k->s : "", name = d.str(a, "name");
            ++codes;
            for (const auto& s : seen) {
                if (s.first != code) continue;
                bool allowed = false;
                for (const SharedKey& x : SHARED_KEYS) allowed = allowed || (x.code && code == x.code && s.second == x.a && name == x.b);
                if (!allowed) std::printf("project.json: %s is both %s's and %s's; %s loses it\n", code.c_str(), s.second.c_str(), name.c_str(), s.second.c_str());
                CHECK(allowed);
            }
            seen.push_back({ code, name });
        }
    CHECK(codes > 60);
    std::printf("input: %d keys and buttons, each its own action's\n", codes);
    // THE GAMEPAD'S MENU BUTTON PAUSES (issue 156: Pause > Controls said "Menu  pause", and the press went nowhere): it is the
    // Pause action's, as Escape is, so it opens and closes the pause card and backs out of the title's cards as Esc does
    bool esc = false, menu = false;
    for (const auto& s : seen) if (s.second == "Pause") { esc = esc || s.first == "Escape"; menu = menu || s.first == "PadMenu"; }
    CHECK(esc && menu);
}

int main() {
#ifdef NDEBUG
    // ASSERTS ARE PART OF THE TEST (design ruling, 2026-12-10: the gate builds optimised, RelWithDebInfo with -DNDEBUG stripped in
    // CMakeLists): a build that compiled assert() away fails here, loudly
    std::printf("FAIL: built with NDEBUG -- assert() is off; configure RelWithDebInfo (CMakeLists strips it) or Debug\n");
    return 2;
#endif
    test_save_version();
    test_title_hold();
    test_passage_fade();
    test_gain_note();
    test_hold();
    test_next_rooms();
    test_keepers_book();
    test_spells_and_calendar();
    test_markup();
    test_ranges();
    test_knowledge();
    test_runs();
    test_facts_and_coverage();
    test_json();
    test_one_key_one_action();
    test_big_room_file();
    test_call_numbers();
    test_shelf_order();
    test_destination();
    test_catalog_and_puzzles();
    test_ledger();
    test_curses();
    test_rooms_forbidden();
    test_edge_hint();
    test_objectives();
    test_spine_turns();
    test_shipped_data();
    test_shipped_objectives();
    g_fail += test_narration(&g_checks, g_cat);  // tests/test_narration.cpp: the narration, over the shipped catalogue
    g_fail += test_note_lengths(&g_checks, g_cat);   // tests/test_notes.cpp: the notes, top right, are short
    g_fail += test_audio_rules(&g_checks);   // tests/test_audio.cpp: the sound player's rules
    std::printf("mm_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail;
}
