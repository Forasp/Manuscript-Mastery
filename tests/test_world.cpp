// THE GAME IN THE ENGINE, HEADLESS: the authored graybox scene (project/scenes/graybox.bsb,
// made through the op protocol by tools/author_graybox.py) loaded into a native build of the
// engine with the game compiled in, then PLAYED through game commands — the same commands the
// frame hook sends — and checked system by system:
//
//   controller (walk, wall slide, crouch), hands (grab, carry, place, drop, rotate, read),
//   home slots (correct / wrong / misordered), the Keeper's Order runs, rooms (restoration,
//   milestones, unlock), puzzles of all three tiers, curses (flee, heavy, darken, repel) and
//   boons (light the room), Forbidden books (recursive, hot), simulacra (curses split and
//   merge), the ledger — and a SAVE ROUND-TRIP: serialize, rebuild the scene, deserialize,
//   and every saved fact is back; then the same save loaded twice replays to the same hash.
//
//   build/native/mm_world        exit code = number of failures
#include "no_dialogs.h"     // never a dialog: a failure prints and exits
#include "mm_world.h"
#include "mm_physics.h"
#include "mm_view.h"
#include "mm_teach.h"
#include "logic/markup.h"
#include "../bliss/game/game_registry.h"
#include "../bliss/game/world_api.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
unsigned char* bliss_bsb_buffer();
int bliss_bsb_load_as(int byte_len, const char* id);
int bliss_init();
void bliss_set_sim_hz(int hz);
int bliss_sim_hz();
void bliss_frame(double dt_ms);
int bliss_serialize();
const unsigned char* bliss_serialized();
int bliss_deserialize_now(const unsigned char* data, int len);
unsigned bliss_state_hash_lo();
unsigned bliss_state_hash_hi();
int bliss_frame_hook_violation();
void bliss_actions_begin(const char* project);
int bliss_actions_add(const char* name, const char* desc, const char* keys, const char* handler);
int bliss_actions_axis(const char* name, float per_count, float per_second);
void bliss_actions_commit();
void bliss_actions_reset();
void bliss_input_mouse_delta(float dx, float dy);
void bliss_pointer_lock_feed(int locked);
void bliss_input_button(int button, int down, float x, float y);
void bliss_input_move(float x, float y);
void bliss_set_viewport(float w, float h, float dpr);
float bliss_ui_get(int e, int f);
void bliss_page_event(int ev);
void bliss_page_save_asked();
int bliss_page_save_offered();
const char* bliss_page_save_why();
int bliss_ui_pointer_move(float x, float y);
int bliss_ui_pointer_button(int down, float x, float y);
}

using namespace mm;

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { ++g_checks; long long _a = (long long)(a), _b = (long long)(b); if (_a != _b) { ++g_fail; \
    std::printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)

static std::vector<unsigned char> g_bsb;

static bool load_scene() {
    std::memcpy(bliss_bsb_buffer(), g_bsb.data(), g_bsb.size());
    return bliss_bsb_load_as(int(g_bsb.size()), "graybox") != 0;
}
static void ticks(int n) { for (int i = 0; i < n; ++i) bliss_frame(100.0); }   // 100 ms = one 10 Hz tick
static u64 hash() { return (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo(); }

static int E(const char* name) {
    const int e = find_object(name);
    if (e < 0) std::printf("  (no object \"%s\")\n", name);
    return e;
}
static PlayerState* P(int e) { return state_of<PlayerState>(T.player, e); }
static ItemState* I(int e) { return state_of<ItemState>(T.item, e); }
static SlotState* S(int e) { return state_of<SlotState>(T.slot, e); }
// The scene's numbers are the graybox's DECIMETRES (tools/author_graybox.py writes them so and
// scales by the world scale): the test reads and writes positions in those, at any scale.
static constexpr float DM_PER_UNIT = 10.0f / float(UNITS_PER_METRE);
static float X(int e, int axis) { return game::world_get_world_pos_milli(e, axis) / 1000.f * DM_PER_UNIT; }
static int dm(float decimetres) { return int(decimetres / DM_PER_UNIT * 1000.f + (decimetres >= 0 ? 0.5f : -0.5f)); }

static int g_pl = -1;
static void put_player(float x, float z, float yaw_deg = 0) {
    game::world_set_pos_milli(g_pl, dm(x), 0, dm(z));
    const u32 yaw = u32(double(yaw_deg) / 360.0 * 4294967296.0);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(yaw), 0, 0);
    ticks(1);
}
static void walk(int f, int s, float yaw_deg, int n, bool crouch = false) {
    const u32 yaw = u32(double(yaw_deg) / 360.0 * 4294967296.0);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(f, s, crouch), int(yaw), 0, 0);
    ticks(n);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(yaw), 0, 0);
    ticks(1);
}
// bring an item into the hands: put it beside the player, then grab it
static void fetch(int item) {
    ItemState* it = I(item);
    if (it->mode == IM_SLOTTED) { game::world_cmd_game(OP_GRAB, g_pl, item, 0, 0, 0); ticks(1); return; }
    const float px = X(g_pl, 0), pz = X(g_pl, 2);
    game::world_set_pos_milli(item, dm(px), dm(9), dm(pz + 3));
    it->mode = IM_FALLING;
    ticks(1);
    game::world_cmd_game(OP_GRAB, g_pl, item, 0, 0, 0);
    ticks(1);
}
static void place(int slot) { game::world_cmd_game(OP_PLACE, g_pl, slot, 0, 0, 0); ticks(1); }
static i32 bal(const char* key) { return ledger_balance(ledger_key(catalog().ledger, key)); }
static bool active(int e) { return game::W_entities().active_world(e); }

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);     // a crash must not swallow what was printed
    // ---- boot and load the authored scene ----
    {
        FILE* f = std::fopen(MM_PROJECT_DIR "/scenes/graybox.bsb", "rb");
        if (!f) { std::printf("no graybox.bsb: author it with tools/author_graybox.py\n"); return 1; }
        unsigned char buf[65536];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) g_bsb.insert(g_bsb.end(), buf, buf + n);
        std::fclose(f);
    }
    // THE SIM RATE: the project's (project.json "sim_hz"; 30 for this game), or MM_SIM_HZ. The
    // test speaks tenths of a second (ticks(n) = n frames of 100 ms), so it reads the same at any rate.
    {
        int hz = 0;
        if (const char* env = std::getenv("MM_SIM_HZ")) hz = std::atoi(env);
        if (hz <= 0) {
            if (FILE* pf = std::fopen(MM_PROJECT_DIR "/project.json", "rb")) {
                char pj[8192];
                const size_t n = std::fread(pj, 1, sizeof(pj) - 1, pf);
                pj[n] = 0;
                std::fclose(pf);
                if (const char* k = std::strstr(pj, "\"sim_hz\"")) { k = std::strchr(k, ':'); if (k) hz = std::atoi(k + 1); }
            }
        }
        bliss_set_sim_hz(hz > 0 ? hz : 10);
    }
    CHECK(bliss_init());
    std::printf("sim rate: %d Hz\n", bliss_sim_hz());
    CHECK(catalog_ok());
    std::printf("catalogue: %s\nworld scale: %d units per metre\n", catalog_error(), UNITS_PER_METRE);
    CHECK(load_scene());
    ticks(3);
    CHECK(library() != nullptr);
    CHECK(library() && library()->started);
    CHECK_EQ(bal("candle"), 1);
    CHECK_EQ(bal("lamp_oil"), 1);
    g_pl = E("Librarian");
    CHECK(g_pl >= 0);

    // ---- the authored mess: books authored on slots start in them ----
    const int calderan = E("On the Measure of Hours"), babbage = E("The Analytical Engine, Completed"),
              heph = E("The Daybook of the Lame Smith");
    CHECK_EQ(S(E("Slot 0.1"))->occupant, calderan);
    CHECK_EQ(S(E("Slot 0.1"))->status, SLOT_CORRECT);
    CHECK_EQ(S(E("Slot 0.2"))->occupant, babbage);
    CHECK_EQ(S(E("Slot 0.2"))->status, SLOT_WRONG);
    CHECK_EQ(S(E("Slot II.4"))->status, SLOT_WRONG);
    (void)heph;
    // loose books settled onto the floor (their half height above y = 0)
    const int hartwell = E("A Treatise on the Orrery");
    CHECK(I(hartwell)->mode == IM_LOOSE);
    CHECK(X(hartwell, 1) > 1.1f && X(hartwell, 1) < 1.2f);
    // ... and the ones on the desk onto the desk (top at 8)
    CHECK(X(E("The Grinding of Lenses"), 1) > 9.1f && X(E("The Grinding of Lenses"), 1) < 9.2f);
    const int hall = E("Room: Reading Room");
    const RoomState* hr = state_of<RoomState>(T.room, hall);
    CHECK(hr->unlocked);
    CHECK_EQ(hr->slots_total, 17);
    CHECK_EQ(hr->slots_correct, 1);
    CHECK_EQ(hr->restoration, 5);

    // ---- the controller ----
    put_player(0, -20, 0);
    walk(1, 0, 0, 10);                         // north, 1.4 units a tick, into the desk
    CHECK(X(g_pl, 2) > -12.f);
    CHECK(X(g_pl, 2) <= -6.5f && X(g_pl, 2) > -6.6f);   // flush against the desk (edge -3.5, body radius 3)
    put_player(45, -20, 0);
    walk(1, 0, 90, 20);                        // east into the wall
    CHECK(X(g_pl, 0) <= 47.0f && X(g_pl, 0) > 46.9f);    // flush against the wall (face 50, radius 3)
    const float z0 = X(g_pl, 2);
    walk(1, 0, 45, 10);                        // north-east: slides north along the wall
    CHECK(X(g_pl, 2) > z0 + 5.f);
    CHECK(X(g_pl, 0) <= 47.0f);
    {   // SPRINT (the playtest: Shift held): the intent's bit, 1.8 x the walk, the same on every peer
        put_player(0, -20, 0);
        walk(1, 0, 0, 2);
        const float w = X(g_pl, 2) + 20.f;
        put_player(0, -20, 0);
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, false, true), 0, 0, 0);
        ticks(2);
        CHECK_EQ(P(g_pl)->sprinting, 1);
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), 0, 0, 0);
        ticks(1);
        CHECK_EQ(P(g_pl)->sprinting, 0);
        const float r = (X(g_pl, 2) + 20.f) / (w > 0.01f ? w : 0.01f);
        CHECK(r > 1.7f && r < 1.9f);
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, true, true), 0, 0, 0);   // crouched, no sprint
        ticks(1);
        CHECK_EQ(P(g_pl)->sprinting, 0);
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), 0, 0, 0);
        ticks(1);
    }
    put_player(0, -20, 0);
    walk(1, 0, 0, 5, true);                    // crouching: half speed
    CHECK(X(g_pl, 2) > -17.f && X(g_pl, 2) < -15.f);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, true), 0, 0, 0);
    ticks(3);
    CHECK_EQ(P(g_pl)->crouched, 1);
    CHECK(P(g_pl)->eye_cur < UM(1200));        // ... and a lower eye
    walk(0, 0, 0, 6, false);
    CHECK_EQ(P(g_pl)->eye_cur, UM(1600));

    // ---- hands: take a book off a shelf, carry it, put it in its place ----
    put_player(-15, -31, 180);                 // facing the bookcases (south), both in reach
    fetch(babbage);
    CHECK_EQ(P(g_pl)->held, babbage);
    CHECK(I(babbage)->mode == IM_HELD);
    CHECK_EQ(S(E("Slot 0.2"))->occupant, -1);
    ticks(2);
    // it floats in front of the eye (hold distance 0.8 m), toward the bookcase
    CHECK(X(babbage, 2) < -30.f && X(babbage, 2) > -40.f);
    CHECK(X(babbage, 1) > 14.f && X(babbage, 1) < 18.f);
    game::world_cmd_game(OP_ROTATE, g_pl, 3, 0, 0, 0);    // 45 degrees
    ticks(1);
    CHECK_EQ(u32(P(g_pl)->hold_yaw), 3u * (0x100000000ull / 24));
    place(E("Slot II.2"));
    CHECK(I(babbage)->mode == IM_SLOTTED);
    CHECK_EQ(S(E("Slot II.2"))->status, SLOT_CORRECT);
    CHECK_EQ(bal("teja"), 3);                 // its shelve yield
    // a book from the floor
    fetch(hartwell);
    place(E("Slot 0.2"));
    CHECK_EQ(S(E("Slot 0.2"))->status, SLOT_CORRECT);
    CHECK_EQ(bal("teja"), 5);
    // a wrong guess is allowed and pays a quarter (of 2: nothing), then the right place pays the rest
    const int okonkwo = E("The Grinding of Lenses");
    fetch(okonkwo);
    place(E("Slot I.1"));
    CHECK_EQ(S(E("Slot I.1"))->status, SLOT_WRONG);
    CHECK_EQ(bal("teja"), 5);
    fetch(okonkwo);
    CHECK_EQ(S(E("Slot I.1"))->occupant, -1);
    place(E("Slot 0.3"));
    CHECK_EQ(S(E("Slot 0.3"))->status, SLOT_CORRECT);
    CHECK_EQ(bal("teja"), 6);                 // 3/4 of 2
    // a taken slot refuses
    fetch(E("Notes on the Engine's Dreaming"));
    place(E("Slot II.2"));
    CHECK(P(g_pl)->held >= 0);
    place(E("Slot II.3"));
    CHECK_EQ(S(E("Slot II.3"))->status, SLOT_CORRECT);

    // ---- the Keeper's Order: a correct book out of order is misordered ----
    fetch(E("The Daybook of the Lame Smith"));          // out of II.4 (wrong) ...
    place(E("Slot I.1"));                               // ... onto the Legendary shelf, slot 1
    fetch(E("The Star-Charts of Daedalus"));            // I 5.40 belongs BEFORE I 6.10
    place(E("Slot I.2"));
    CHECK_EQ(S(E("Slot I.1"))->status, SLOT_MISORDERED);
    CHECK_EQ(S(E("Slot I.2"))->status, SLOT_MISORDERED);
    // put them right: Hephaestus down for a moment, Daedalus first, then Hephaestus after him
    fetch(E("The Daybook of the Lame Smith"));
    place(-1);
    fetch(E("The Star-Charts of Daedalus"));
    place(E("Slot I.1"));
    fetch(E("The Daybook of the Lame Smith"));
    place(E("Slot I.2"));
    CHECK_EQ(S(E("Slot I.1"))->status, SLOT_CORRECT);
    CHECK_EQ(S(E("Slot I.2"))->status, SLOT_CORRECT);

    // ---- SILENT puzzle: the Divergent run complete AND the reading lamp lit ----
    fetch(E("The Recantation That Was Not"));
    place(E("Slot II.1"));
    fetch(E("On the Furnaces"));
    place(E("Slot II.4"));
    CHECK_EQ(S(E("Slot II.4"))->status, SLOT_CORRECT);
    const int niche = E("Hidden Niche");
    ticks(1);
    CHECK(!active(niche));                     // the lamp is dark: not yet
    const i32 before_lamp = bal("teja");
    put_player(2, -6, 0);
    game::world_cmd_game(OP_GRAB, g_pl, E("Reading Lamp"), 0, 0, 0);    // kindle: one candle
    const int serial_kindle = message_serial();
    ticks(1);
    CHECK_EQ(bal("candle"), 0);
    CHECK_EQ(state_of<LampState>(T.lamp, E("Reading Lamp"))->lit, 1);
    ticks(1);
    CHECK(active(niche));
    CHECK_EQ(bal("teja"), before_lamp + 5);
    CHECK_EQ(message_serial(), serial_kindle);       // silent means silent (and the lamp says nothing: it is seen to light)
    // THE FIRST LIGHTING COSTS (design ruling, 2026-11-27): snuffed and re-lit, free, with no candle left
    game::world_cmd_game(OP_GRAB, g_pl, E("Reading Lamp"), 0, 0, 0);
    ticks(1);
    CHECK_EQ(state_of<LampState>(T.lamp, E("Reading Lamp"))->lit, 0);
    game::world_cmd_game(OP_GRAB, g_pl, E("Reading Lamp"), 0, 0, 0);
    ticks(1);
    CHECK_EQ(state_of<LampState>(T.lamp, E("Reading Lamp"))->lit, 1);
    CHECK_EQ(bal("candle"), 0);

    // ---- EXPLICIT puzzle: the Key of Hours on its plinth opens the brass door ----
    const int door = E("Brass Door");
    const int annex = E("Room: Annex");
    CHECK(active(door));
    CHECK(!state_of<RoomState>(T.room, annex)->unlocked);
    put_player(-12, 29, 0);
    fetch(E("The Key of Hours"));
    place(E("Key Plinth"));
    ticks(2);
    CHECK(!active(door));
    CHECK(state_of<RoomState>(T.room, annex)->unlocked);
    put_player(0, 30, 0);
    walk(1, 0, 0, 15);                         // through the doorway
    CHECK(X(g_pl, 2) > 45.f);

    // ---- HINTED puzzle and the FLEE curse: CURSES ACT ONLY WHILE HELD (design ruling, 2026-11-27): on the floor Talos lies
    // still; in a hand it twists free after two seconds; caught and shelved quickly, it goes home ----
    const int talos = E("The Making of Talos");
    CHECK(I(talos)->curse_active);
    const float tx = X(talos, 0), tz = X(talos, 2);
    put_player(tx - 1.5f, tz + 1.5f, 0);
    ticks(6);
    const float fled = (X(talos, 0) - tx) * (X(talos, 0) - tx) + (X(talos, 2) - tz) * (X(talos, 2) - tz);
    CHECK(fled < 0.01f);                       // at rest it does nothing
    fetch(talos);
    CHECK_EQ(P(g_pl)->held, talos);
    ticks(25);                                 // past two seconds in the hand
    CHECK_EQ(P(g_pl)->held, -1);               // it twisted free
    const i32 talos_slots = P(g_pl)->bag_slots;
    {   // THE BAG COUNTS AS HELD (design ruling, 2026-11-27): a fleeing book never makes it into the bag while its curse is live
        if (talos_slots < 1) P(g_pl)->bag_slots = 4;
        fetch(talos);
        CHECK_EQ(P(g_pl)->held, talos);
        game::world_cmd_game(OP_BAG_PUT, g_pl, -1, 0, 0, 0);
        ticks(1);
        CHECK(I(talos)->mode != IM_BAGGED && P(g_pl)->held == talos);   // refused: still in the hand
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(2);
    }
    put_player(-30, -33, 180);
    const i32 candles = bal("candle");
    fetch(talos);
    CHECK_EQ(P(g_pl)->held, talos);
    place(E("Slot I.3"));
    CHECK(!I(talos)->curse_active);            // correct shelving breaks it
    ticks(1);
    CHECK(active(E("Candle Drawer")));
    CHECK_EQ(bal("candle"), candles + 2);
    {   // its curse broken, it bags like any book (and goes home again)
        fetch(talos);
        game::world_cmd_game(OP_BAG_PUT, g_pl, -1, 0, 0, 0);
        ticks(1);
        CHECK(I(talos)->mode == IM_BAGGED);
        game::world_cmd_game(OP_BAG_TAKE, g_pl, -1, 0, 0, 0);
        ticks(1);
        CHECK_EQ(P(g_pl)->held, talos);
        place(E("Slot I.3"));
        P(g_pl)->bag_slots = talos_slots;
    }

    // ---- SPELLS: discovered combinations, cast, and an upgrade tree (GDD §4.4) ----
    {
        PlayerState* ex = P(g_pl);
        SpellView sv = spell_view(ex);
        CHECK(spells_knows_part(sv, fact_hash("draw")) && spells_knows_part(sv, fact_hash("book")));   // the keeper's start
        CHECK(spells_knows_part(sv, fact_hash("lift")) && spells_knows_part(sv, fact_hash("name")));   // from the two puzzles
        CHECK(!spells_knows(sv, fact_hash("beckon")));
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("draw")), int(fact_hash("weight")), 0, 0);   // a pair that is nothing
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("draw")), int(fact_hash("book")), 0, 0);
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("lift")), int(fact_hash("weight")), 0, 0);
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("send")), int(fact_hash("name")), 0, 0);
        ticks(1);
        CHECK(spells_knows(sv, fact_hash("beckon")) && spells_knows(sv, fact_hash("levitate")) && spells_knows(sv, fact_hash("recall")));
        CHECK_EQ(knowledge_count(sv.spells, sv.spells_cap) - (spells_knows(sv, fact_hash("satchel")) ? 1 : 0), 3);   // (the satchel's tree: no working)
        // BECKON: a book 4 m away (out of reach, inside the spell's 6 m) comes to the hand
        const int kep = E("The Tablet of Nine Heavens");     // a tablet nobody else in this test needs
        put_player(X(kep, 0), X(kep, 2) - 40, 0);
        const i32 t0 = bal("teja");
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("beckon")), kep, 0, 0);
        ticks(1);
        CHECK_EQ(ex->held, kep);
        CHECK_EQ(bal("teja"), t0 - 1);
        // THE BAG: into it and out again
        CHECK_EQ(ex->bag_slots, 4);
        game::world_cmd_game(OP_BAG_PUT, g_pl, -1, 0, 0, 0);
        ticks(1);
        CHECK_EQ(ex->held, -1);
        CHECK(I(kep)->mode == IM_BAGGED);
        CHECK(!active(kep));
        CHECK_EQ(ex->bag_items[0], kep);
        game::world_cmd_game(OP_BAG_TAKE, g_pl, -1, 0, 0, 0);
        ticks(1);
        CHECK_EQ(ex->held, kep);
        CHECK(active(kep));
        game::world_cmd_game(OP_BAG_PUT, g_pl, -1, 0, 0, 0);            // and keep it there (the save carries it)
        ticks(1);
        // an UPGRADE: Beckon's reach, bought with teja; the far step needs pamor and the first step
        game::world_cmd_game(OP_UPGRADE, g_pl, int(fact_hash("beckon")), 2, 0, 0);   // needs beckon.reach first
        ticks(1);
        CHECK(!spells_can_upgrade(catalog().spellbook.spells[catalog().spellbook.find_spell("beckon")], sv, 0));   // UP_OK == 0: still buyable
        const i32 t1 = bal("teja");
        game::world_cmd_game(OP_UPGRADE, g_pl, int(fact_hash("beckon")), 0, 0, 0);
        ticks(1);
        CHECK_EQ(bal("teja"), t1 - 4);
        CHECK_EQ(spells_params(catalog().spellbook.spells[catalog().spellbook.find_spell("beckon")], sv).range, 9000);
        // REFINING: the ruled rate (README: 10 teja) folds into one pamor; enough teja first, read or not
        const int rate = int(catalog().refine_rate);
        CHECK_EQ(rate, 10);
        if (bal("teja") < rate)
            ledger_earn(*reinterpret_cast<Ledger*>(library()->ledger), ledger_key(catalog().ledger, "teja"), rate - bal("teja"));
        const i32 t2 = bal("teja"), p2 = bal("pamor");
        game::world_cmd_game(OP_REFINE, g_pl, 1, 0, 0, 0);
        ticks(1);
        CHECK_EQ(bal("teja"), t2 - rate);
        // NORMAL'S HINTS, BOUGHT (OP_HINT: 5, then 10 teja): a puzzle with hints, on Normal
        {
            const Catalog& cat = catalog();
            int pz = -1;
            for (int i = 0; i < cat.puzzle_count && pz < 0; ++i) if (cat.puzzles[i].hint_count >= 2 && cat.puzzles[i].tier != TIER_SILENT) pz = i;
            CHECK(pz >= 0);
            const i32 d0 = library()->difficulty;
            game::world_cmd_game(OP_DIFFICULTY, g_pl, DIFF_NORMAL, 0, 0, 0);
            ledger_earn(*reinterpret_cast<Ledger*>(library()->ledger), ledger_key(cat.ledger, "teja"), 20);
            const i32 h0 = bal("teja");
            // THE HINTS (design ruling, 2026-11-28, through the lead): the next step (form A) only once what it rests on is read;
            // before that, nothing given and nothing spent
            const bool read0 = hint_step_ready(pz, g_pl);
            if (!read0) {
                game::world_cmd_game(OP_HINT, g_pl, pz, 0, 0, 0);
                ticks(1);
                CHECK_EQ(hints_bought(pz), 0);
                CHECK_EQ(bal("teja"), h0);
                // the book (form B, H): the one that holds it, marked for this body, 3 teja
                game::world_cmd_game(OP_HINT, g_pl, pz, 1, 0, 0);
                ticks(1);
                const PlayerState* pp = state_of<PlayerState>(T.player, g_pl);
                if (pp->hint_book >= 0) {
                    CHECK_EQ(bal("teja"), h0 - 3);
                    CHECK(pp->hint_until > library()->run_ticks);
                } else CHECK_EQ(bal("teja"), h0);        // (no book in the house teaches it: nothing spent)
            }
            {   // read what both steps rest on
                KnowledgeView kv = knowledge_view(g_pl);
                uint32_t fh[4];
                int nf = 0;
                for (int k = 0; k < cat.puzzles[pz].hint_count && nf < 4; ++k)
                    if (cat.puzzles[pz].hints[k] >= 0) fh[nf++] = cat.facts[cat.puzzles[pz].hints[k]].hash;
                knowledge_read(kv, fh, nf, DIFF_NORMAL);
            }
            CHECK(hint_step_ready(pz, g_pl));
            const i32 h1 = bal("teja");
            game::world_cmd_game(OP_HINT, g_pl, pz, 0, 0, 0);
            ticks(1);
            CHECK_EQ(hints_bought(pz), 1);
            CHECK_EQ(bal("teja"), h1 - 5);
            game::world_cmd_game(OP_HINT, g_pl, pz, 0, 0, 0);
            ticks(1);
            CHECK_EQ(hints_bought(pz), 2);
            CHECK_EQ(bal("teja"), h1 - 15);
            // Hard: none
            game::world_cmd_game(OP_DIFFICULTY, g_pl, DIFF_HARD, 0, 0, 0);
            ticks(1);
            const i32 h2 = bal("teja");
            game::world_cmd_game(OP_HINT, g_pl, pz, 1, 0, 0);
            ticks(1);
            CHECK_EQ(bal("teja"), h2);
            game::world_cmd_game(OP_DIFFICULTY, g_pl, d0, 0, 0, 0);
            ticks(1);
        }
        // THE TEACHING'S SAVED COUNTS (OP_TAUGHT: two bits a prompt, at most 3; writing/teaching.yaml)
        {
            const PlayerState* pp = state_of<PlayerState>(T.player, g_pl);
            const int id = TEACH_right_row_wrong_slot;
            const int n0 = int((u32(pp->taught[id >> 4]) >> ((id & 15) * 2)) & 3u);
            for (int k = 0; k < 4; ++k) game::world_cmd_game(OP_TAUGHT, g_pl, id, 0, 0, 0);
            ticks(1);
            CHECK_EQ(int((u32(pp->taught[id >> 4]) >> ((id & 15) * 2)) & 3u), 3);
            CHECK(n0 <= 3);
            CHECK(catalog().message_text("teach.first_look_row", nullptr) != nullptr);   // writing's teaching imported
            CHECK(std::strstr(catalog().message_text("teach.first_look_row", ""), "[LMB]") != nullptr);   // {key:Grab} filled
            CHECK(catalog().message_text("endings.tried", nullptr) != nullptr);          // and its panel texts
        }
        // NO BOOK IN A HAND THAT IS GONE (late-join's soak: a session save loaded solo): held by a body that is no more,
        // it comes down at the librarian's feet within half a second
        {
            const int kep = E("The Tablet of Nine Heavens");
            ItemState* it = state_of<ItemState>(T.item, kep);
            CHECK(it != nullptr);
            if (it) {
                const ItemState keep = *it;
                it->mode = IM_HELD;
                it->holder = 65000;                          // no body
                ticks(6);
                CHECK(it->mode != IM_HELD && it->holder == -1);
                const Vec3fp d = world_pos(kep) - world_pos(g_pl);
                CHECK(std::fabs(fp_milli(d.x)) < 2000 && std::fabs(fp_milli(d.z)) < 2000);
                *it = keep;
                ticks(1);
            }
        }
        // THE SATCHEL'S TREE (writing d3525626: slots 9-12 from four upgrades in U): each step one more slot
        {
            PlayerState* pp = P(g_pl);
            SpellView sv = spell_view(pp);
            if (pp->bag_slots > 0 && spells_knows(sv, fact_hash("satchel"))) {
                ledger_earn(*reinterpret_cast<Ledger*>(library()->ledger), ledger_key(catalog().ledger, "teja"), 20);
                const i32 slots = pp->bag_slots;
                game::world_cmd_game(OP_UPGRADE, g_pl, int(fact_hash("satchel")), 0, 0, 0);
                ticks(1);
                CHECK_EQ(pp->bag_slots, slots + 1);
            } else std::printf("  (no satchel in this scene yet: its tree is the slice's)\n");
        }
        CHECK_EQ(bal("pamor"), p2 + 1);
    }

    // ---- HEAVY curse (carry), and the simulacra rules ----
    const int alx = E("The Automata of Alexandria, Unburned");
    put_player(30, 20, 0);
    fetch(alx);
    CurseView pv{ P(g_pl)->curse_def, P(g_pl)->curse_src, P(g_pl)->curse_ticks };
    CHECK_EQ(curse_count(pv), 1);
    ticks(1);
    CHECK_EQ(P(g_pl)->speed_milli, 450);
    // THE BAG COUNTS AS HELD (design ruling, 2026-11-27): into the bag, its carry curse goes on working on the one who carries it
    if (P(g_pl)->bag_slots < 1) P(g_pl)->bag_slots = 4;
    game::world_cmd_game(OP_BAG_PUT, g_pl, -1, 0, 0, 0);
    ticks(1);
    CHECK(I(alx)->mode == IM_BAGGED && P(g_pl)->held < 0);
    CHECK_EQ(curse_count(pv), 1);
    CHECK_EQ(P(g_pl)->speed_milli, 450);
    const float hz0 = X(g_pl, 2);
    walk(1, 0, 180, 10);
    CHECK(hz0 - X(g_pl, 2) > 9.8f && hz0 - X(g_pl, 2) < 12.5f);  // 25 * 0.45 per second (the walk is 2.5 m/s), bagged
    game::world_cmd_game(OP_BAG_TAKE, g_pl, -1, 0, 0, 0);       // taken out: in the hand, the same one curse
    ticks(1);
    CHECK_EQ(P(g_pl)->held, alx);
    CHECK_EQ(curse_count(pv), 1);
    // LEVITATE: what you carry weighs nothing while it lasts
    game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("levitate")), -1, 0, 0);
    ticks(2);
    CHECK(P(g_pl)->levitate > 0);
    CHECK_EQ(P(g_pl)->speed_milli, 1000);
    // a simulacrum joins: it carries none of the host's curses (a curse is its book's: the director, 2026-11-28)
    game::world_cmd_game(OP_SUMMON, g_pl, 0, 0, 0, 0);
    ticks(1);
    int sim = -1;
    for (u32 i = 0; i < game::W_comps().instance_count(u32(T.player)); ++i) {
        const int e = game::W_comps().instance_entity(u32(T.player), i);
        if (P(e)->is_host < 500 && active(e)) sim = e;
    }
    CHECK(sim >= 0);
    if (sim >= 0) {
        CurseView sv{ P(sim)->curse_def, P(sim)->curse_src, P(sim)->curse_ticks };
        CHECK_EQ(curse_count(sv), 0);
        CHECK_EQ(P(sim)->peer, 1);
        // it reads Zosimos: smoke darkens the room — a curse of its own
        const int zos = E("On the Furnaces");
        game::world_set_pos_milli(sim, dm(X(zos, 0)), 0, dm(X(zos, 2) + 3));
        ticks(1);
        CHECK(!knowledge_knows(knowledge_view(g_pl), fact_hash("place:gb.zosimos.furnaces")));
        const int zos_slot = I(zos)->mode == IM_SLOTTED ? I(zos)->slot : -1;
        game::world_cmd_game(OP_GRAB, sim, zos, 0, 0, 0);         // in its hand (curses act only while held)
        ticks(1);
        CHECK_EQ(P(sim)->held, zos);
        game::world_cmd_game(OP_READ, sim, -1, 0, 0, 0);
        ticks(1);
        CHECK_EQ(curse_count(sv), 1);                              // open in its hand: the smoke is its own
        CHECK(state_of<RoomState>(T.room, hall)->dark);
        CHECK_EQ(state_of<LampState>(T.lamp, E("Ceiling Lamp"))->effective, 0);
        CHECK_EQ(game::W_comps().get_field(u32(T.light), E("Ceiling Lamp"), 1), 200);
        game::world_cmd_game(OP_READ, sim, -1, 0, 0, 0);          // shut, and back where it was
        game::world_cmd_game(OP_PLACE, sim, zos_slot, 0, 0, 0);
        ticks(1);
        // nothing is shared: the copy knows it, the exemplar does not (yet)
        CHECK(knowledge_knows(knowledge_view(sim), fact_hash("place:gb.zosimos.furnaces")));
        CHECK(!knowledge_knows(knowledge_view(g_pl), fact_hash("place:gb.zosimos.furnaces")));
        CHECK_EQ(curse_count(sv), 0);                              // CURSES ACT ONLY WHILE HELD: let go, the smoke clears
        ticks(1);
        CHECK(!state_of<RoomState>(T.room, hall)->dark);
        // it leaves: its curses come home to the host
        game::world_cmd_game(OP_DISMISS, sim, 0, 0, 0, 0);
        ticks(1);
        CHECK(!game::W_entities().is_object(sim) || !active(sim));
        CHECK_EQ(curse_count(pv), 1);          // leaden (carry) only: the smoke ended when Zosimos was let go
        // what the fair copy read is now the exemplar's too (collation)
        CHECK(knowledge_knows(knowledge_view(g_pl), fact_hash("place:gb.zosimos.furnaces")));
    }
    // letting go of the heavy book ends the carry curse
    put_player(38, -3, 90);
    place(E("Slot Oversize.2"));
    CHECK_EQ(S(E("Slot Oversize.2"))->status, SLOT_CORRECT);
    CHECK_EQ(curse_count(pv), 0);
    ticks(1);
    CHECK_EQ(P(g_pl)->speed_milli, 1000);

    // ---- Forbidden: recursive and hot ----
    const int nul = E("The Unwritten Index"), ash = E("The Ashen Charter");
    put_player(-5, -6, 0);
    const float nx = X(nul, 0), ny = X(nul, 1), nz = X(nul, 2);
    game::world_cmd_game(OP_GRAB, g_pl, nul, 0, 0, 0);
    ticks(1);
    CHECK_EQ(P(g_pl)->held, nul);
    walk(-1, 0, 0, 8);
    place(-1);                                 // set it down far from home
    ticks(3);
    CHECK(X(nul, 0) > nx - 0.05f && X(nul, 0) < nx + 0.05f);
    CHECK(X(nul, 2) > nz - 0.05f && X(nul, 2) < nz + 0.05f);
    CHECK(X(nul, 1) > ny - 0.2f && X(nul, 1) < ny + 0.2f);
    put_player(40, 6, 0);
    fetch(ash);
    CHECK_EQ(P(g_pl)->held, ash);
    ticks(16);                                 // 1.5 s is all anyone can hold it
    CHECK_EQ(P(g_pl)->held, -1);
    CHECK(I(ash)->mode != IM_HELD);

    // ---- REPEL: the Sunward Almanac pushes loose books away, but only from a hand ----
    {
        const int sol = E("Sunward Almanac, Year 9"), kep = E("Notes Toward a Copper Familiar");
        game::world_set_pos_milli(kep, dm(X(sol, 0) + 0.8f), dm(3), dm(X(sol, 2)));
        I(kep)->mode = IM_FALLING;
        ticks(3);
        const float r0 = X(kep, 0) - X(sol, 0);
        ticks(5);
        CHECK(std::fabs((X(kep, 0) - X(sol, 0)) - r0) < 0.05f);      // at rest it pushes nothing
        const int sol_slot = I(sol)->mode == IM_SLOTTED ? I(sol)->slot : -1;
        fetch(sol);
        CHECK_EQ(P(g_pl)->held, sol);
        game::world_set_pos_milli(kep, dm(X(sol, 0) + 0.8f), dm(0.3f), dm(X(sol, 2)));
        I(kep)->mode = IM_FALLING;
        ticks(2);
        const float d0 = X(kep, 0) - X(sol, 0);
        // (up to 2 s: the held book still swings into the hand while it pushes, and a fixed 5 ticks read it short
        //  on some runs: audio's tree, 2026-11-28)
        for (int k = 0; k < 20 && !(X(kep, 0) - X(sol, 0) > d0 + 1.f); ++k) ticks(1);
        CHECK(X(kep, 0) - X(sol, 0) > d0 + 1.f);
        if (sol_slot >= 0) place(sol_slot);                         // home again, as it was
        else { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(1); }
    }

    // ---- READ: yields once, identifies ----
    {
        const int lumen = E("Lumen");
        put_player(X(lumen, 0), X(lumen, 2) - 3, 0);
        const i32 w0 = bal("teja");
        CHECK(!(I(lumen)->flags & IF_IDENTIFIED));
        // musings_total counts the whole game's data (graybox + writing/), not this scene:
        // the graybox's own two are in it, and writing adds the rest.
        CHECK(catalog().musings_total >= 2);
        CHECK_EQ(musings_found_count(), 0);
        game::world_cmd_game(OP_READ, g_pl, lumen, 0, 0, 0);    // INSTANT OPEN AND CLOSE (GDD §4.13): a tick each, no animation
        ticks(1);
        CHECK_EQ(P(g_pl)->reading, lumen);
        CHECK(I(lumen)->flags & IF_IDENTIFIED);
        // THE MARGINS (GDD §6.1): the green note and one pencil musing show; the other waits on the Annex
        CHECK_EQ(P(g_pl)->reading_notes, 3);
        CHECK_EQ(musings_found_count(), 1);
        {
            char buf[2048];
            text_with_notes(catalog(), I(lumen)->cat, u32(P(g_pl)->reading_notes), buf, sizeof(buf));
            CHECK(std::strstr(buf, "> *In green ink:* It finishes itself") != nullptr);
            CHECK(std::strstr(buf, "> *In pencil:* You always come back") != nullptr);
            CHECK(std::strstr(buf, "I knew you would.") == nullptr);
            text_with_notes(catalog(), I(lumen)->cat, u32(P(g_pl)->reading_notes), buf, sizeof(buf), true);
            CHECK(std::strstr(buf, "{hand:green}It finishes itself") != nullptr);       // the rich reader: in the hand's own style
        }
        CHECK_EQ(bal("teja"), w0 + 2);
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        ticks(1);
        CHECK_EQ(P(g_pl)->reading, -1);
        game::world_cmd_game(OP_READ, g_pl, lumen, 0, 0, 0);
        ticks(1);
        CHECK_EQ(bal("teja"), w0 + 2);        // once only
    }

    // ---- (the lights-room boon is cut: the director, 2026-11-27) Of Inks, shelved correctly, lights nothing ----
    {
        put_player(2, -6, 0);                  // snuff it first
        game::world_cmd_game(OP_GRAB, g_pl, E("Reading Lamp"), 0, 0, 0);
        ticks(1);
        CHECK_EQ(state_of<LampState>(T.lamp, E("Reading Lamp"))->lit, 0);
        put_player(-28, -33, 180);
        fetch(E("Of Inks and Their Keeping"));
        place(E("Slot 0.4"));
        ticks(1);
        CHECK_EQ(state_of<LampState>(T.lamp, E("Reading Lamp"))->lit, 0);
        put_player(2, -6, 0);                  // and lit again by hand
        game::world_cmd_game(OP_GRAB, g_pl, E("Reading Lamp"), 0, 0, 0);
        ticks(1);
        CHECK_EQ(state_of<LampState>(T.lamp, E("Reading Lamp"))->lit, 1);
    }

    // ---- DIFFICULTY AND THE COMMONPLACE BOOK (GDD §4.12) ----
    const uint32_t talos_fact = fact_hash("gb.hall:talos-last"), hours_fact = fact_hash("gb.hall:hours-key");
    {
        const KnowledgeView kv = knowledge_view(g_pl);          // the exemplar's own (co-op: nothing shared)
        CHECK_EQ(library()->difficulty, DIFF_NORMAL);
        CHECK(!knowledge_knows(kv, talos_fact));
        CHECK_EQ(hint_pick(kv, &talos_fact, 1, difficulty_now()), -1);      // Normal: not read, no hint
        CHECK_EQ(hint_pick(kv, &talos_fact, 1, DIFF_EASY), 0);              // Easy would show it
        put_player(0, -8, 0);
        game::world_cmd_game(OP_READ, g_pl, E("Keeper's Note"), 0, 0, 0);
        ticks(1);
        CHECK(knowledge_knows(kv, talos_fact));
        CHECK(knowledge_in_journal(kv, talos_fact));                        // Normal writes the journal itself
        CHECK_EQ(hint_pick(kv, &talos_fact, 1, difficulty_now()), 0);
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        // HARD: reading still counts as known, but the journal is the player's own
        game::world_cmd_game(OP_DIFFICULTY, g_pl, DIFF_HARD, 0, 0, 0);
        ticks(1);
        CHECK_EQ(library()->difficulty, DIFF_HARD);
        CHECK_EQ(library()->lowest_difficulty, DIFF_NORMAL);
        put_player(-15, -31, 180);
        game::world_cmd_game(OP_READ, g_pl, calderan, 0, 0, 0);
        ticks(1);
        CHECK_EQ(P(g_pl)->reading, calderan);
        CHECK(knowledge_knows(kv, hours_fact));
        CHECK(!knowledge_in_journal(kv, hours_fact));
        CHECK_EQ(hint_pick(kv, &hours_fact, 1, difficulty_now()), -1);     // Hard: no hints at all
        game::world_cmd_game(OP_PIN, g_pl, calderan, -1, 0, 0);            // its place first ...
        game::world_cmd_game(OP_PIN, g_pl, calderan, -1, 0, 0);            // ... then the key
        ticks(1);
        CHECK(knowledge_in_journal(kv, hours_fact));
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        // switching is free both ways; the save keeps the lowest ever used
        game::world_cmd_game(OP_DIFFICULTY, g_pl, DIFF_EASY, 0, 0, 0);
        game::world_cmd_game(OP_DIFFICULTY, g_pl, DIFF_NORMAL, 0, 0, 0);
        ticks(1);
        CHECK_EQ(library()->difficulty, DIFF_NORMAL);
        CHECK_EQ(library()->lowest_difficulty, DIFF_EASY);
        CHECK_EQ(hint_pick(kv, &hours_fact, 1, difficulty_now()), 0);      // read on Hard, hinted on Normal
    }
    // THE PAUSE CARD (the director's HUD): OP_PAUSE stands the clock and the run timer still, and resuming runs them on (the op
    // was once past OP_LAST, the range the engine hands the game, and never arrived)
    {
        LibraryState* lib = library();
        game::world_cmd_game(OP_PAUSE, g_pl, 1, 0, 0, 0);
        ticks(1);
        CHECK_EQ(lib->paused, 1);
        const i32 run0 = lib->run_ticks, clock0 = lib->clock_ticks;
        ticks(10);
        CHECK_EQ(lib->run_ticks, run0);
        CHECK_EQ(lib->clock_ticks, clock0);
        game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
        ticks(10);
        CHECK_EQ(lib->paused, 0);
        CHECK(lib->clock_ticks > clock0);
    }

    // ---- THE RUN TIMER counts sim ticks: a frame with no tick (a load) does not count ----
    {
        const i32 t0 = library()->run_ticks;
        CHECK(t0 > 100);
        bliss_frame(0.0);
        bliss_frame(0.0);
        CHECK_EQ(library()->run_ticks, t0);
        ticks(3);
        CHECK_EQ(library()->run_ticks, t0 + T10(3));
    }

    // ---- A SPLIT when a room is fully restored: the Annex's two books ----
    {
        const int annex_room = E("Room: Annex");
        put_player(0, 70, 0);
        fetch(E("Rosewater Sonnets"));
        place(E("Slot L.1"));
        CHECK_EQ(S(E("Slot L.1"))->status, SLOT_CORRECT);
        // RECALL: Lumen (read earlier, so identified) is sent home from across the room
        const ClockNow before = clock_now_world();
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("recall")), E("Lumen"), 0, 0);
        ticks(1);
        CHECK_EQ(S(E("Slot L.2"))->occupant, E("Lumen"));
        CHECK_EQ(S(E("Slot L.2"))->status, SLOT_CORRECT);
        ticks(1);
        // the clock runs with play (design ruling, 2b44e2d): a restored room no longer jumps it
        const ClockNow after = clock_now_world();
        CHECK(after.day > before.day || (after.day == before.day && after.time_milli >= before.time_milli));
        CHECK_EQ(state_of<RoomState>(T.room, annex_room)->restoration, 100);
        SplitView sv{ library()->split_room, library()->split_tick, MM_SPLIT_CAP };
        const i32 at = split_of(sv, name_hash("gb.annex"));
        CHECK(at > 0 && at <= library()->run_ticks);
        ticks(3);
        CHECK_EQ(split_of(sv, name_hash("gb.annex")), at);                  // once
    }

    // ---- rooms: restoration and its renown ----
    ticks(1);
    std::printf("Reading Room: %d%% (%d/%d), renown %d, teja %d\n", int(hr->restoration), int(hr->slots_correct),
                int(hr->slots_total), int(bal("renown")), int(bal("teja")));
    CHECK(hr->restoration >= 50);
    CHECK(hr->milestones & 3);
    CHECK(bal("renown") >= 2);

    // ---- SAVE ROUND-TRIP ----
    ticks(5);
    const int n = bliss_serialize();
    CHECK(n > 0);
    std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + n);
    // saved facts (what the save must restore by itself) and derived facts (recomputed by the
    // next tick from the saved ones: slot verdicts, restoration)
    auto snapshot = [&](bool derived) {
        std::vector<long long> v;
        for (int k = 0; k < MM_LEDGER_KEYS; ++k) v.push_back(library()->ledger[k]);
        for (u32 i = 0; i < game::W_comps().instance_count(u32(T.slot)); ++i) {
            const auto* s = static_cast<const SlotState*>(game::W_comps().instance_state(u32(T.slot), i));
            if (derived) v.push_back(s->status);
            else v.push_back(s->occupant >= 0 ? (long long)game::W_entities().uid(s->occupant) : -1);
        }
        for (u32 i = 0; i < game::W_comps().instance_count(u32(T.item)); ++i) {
            const int e = game::W_comps().instance_entity(u32(T.item), i);
            const auto* it = static_cast<const ItemState*>(game::W_comps().instance_state(u32(T.item), i));
            v.push_back(it->mode); v.push_back(it->flags); v.push_back(it->curse_active);
            for (int a = 0; a < 3; ++a) v.push_back(game::world_get_world_pos_milli(e, a));
        }
        for (u32 i = 0; i < game::W_comps().instance_count(u32(T.room)); ++i) {
            const auto* r = static_cast<const RoomState*>(game::W_comps().instance_state(u32(T.room), i));
            if (derived) v.push_back(r->restoration);
            else { v.push_back(r->unlocked); v.push_back(r->milestones); }
        }
        for (u32 i = 0; i < game::W_comps().instance_count(u32(T.lamp)); ++i)
            v.push_back(static_cast<const LampState*>(game::W_comps().instance_state(u32(T.lamp), i))->lit);
        for (int k = 0; k < MM_SOLVED_CAP; ++k) v.push_back(library()->solved[k]);
        v.push_back(library()->difficulty); v.push_back(library()->lowest_difficulty);
        const PlayerState* ex = P(E("Librarian"));
        for (int k = 0; k < MM_KNOWN_CAP; ++k) v.push_back(ex->known[k]);
        for (int k = 0; k < MM_JOURNAL_CAP; ++k) v.push_back(ex->journal[k]);
        for (int k = 0; k < MM_PART_CAP; ++k) v.push_back(ex->parts[k]);
        for (int k = 0; k < MM_SPELL_CAP; ++k) v.push_back(ex->spells[k]);
        for (int k = 0; k < MM_UPGRADE_CAP; ++k) v.push_back(ex->upgrades[k]);
        v.push_back(ex->bag_slots);
        for (int k = 0; k < MM_BAG_CAP; ++k) v.push_back(ex->bag_items[k] >= 0 ? (long long)game::W_entities().uid(ex->bag_items[k]) : -1);
        v.push_back(library()->clock_ticks);
        v.push_back(library()->run_ticks);
        for (int k = 0; k < MM_SPLIT_CAP; ++k) { v.push_back(library()->split_room[k]); v.push_back(library()->split_tick[k]); }
        v.push_back(active(E("Brass Door"))); v.push_back(active(E("Hidden Niche"))); v.push_back(active(E("Candle Drawer")));
        const PlayerState* p = P(E("Librarian"));
        v.push_back(p->yaw); v.push_back(p->held >= 0 ? (long long)game::W_entities().uid(p->held) : -1);
        for (int k = 0; k < MM_CURSE_SLOTS; ++k) { v.push_back(p->curse_def[k]); v.push_back(p->curse_ticks[k]); }
        for (int a = 0; a < 3; ++a) v.push_back(game::world_get_world_pos_milli(E("Librarian"), a));
        return v;
    };
    const std::vector<long long> before = snapshot(false), before_derived = snapshot(true);
    std::printf("  host held %d, item 11 is %s\n", P(E("Librarian"))->held, object_name(game::W_comps().instance_entity(u32(T.item), 11)));
    std::printf("save: %d bytes, %zu facts\n", n, before.size());

    // the world built again from the scene, the save laid over it
    CHECK(load_scene());
    const std::vector<long long> fresh = snapshot(false);
    CHECK(fresh != before);                    // the rebuilt world really is the authored mess
    CHECK_EQ(bliss_deserialize_now(save.data(), int(save.size())), 1);
    const std::vector<long long> after = snapshot(false);  // before any tick: what the save itself restored
    CHECK(after.size() == before.size());
    int diffs = 0;
    for (size_t i = 0; i < before.size() && i < after.size(); ++i)
        if (before[i] != after[i]) { if (diffs++ < 8) std::printf("  fact %zu: %lld before, %lld after\n", i, before[i], after[i]); }
    CHECK_EQ(diffs, 0);
    // a tick later the derived facts are what they were (slot verdicts, restoration ...);
    // items still moving (a book being repelled) move on, so only the derived prefix is compared
    ticks(1);
    const std::vector<long long> after_derived = snapshot(true);
    int ddiffs = 0;
    for (size_t i = 0; i < 17 + game::W_comps().instance_count(u32(T.slot)) && i < after_derived.size(); ++i)
        if (before_derived[i] != after_derived[i]) ++ddiffs;
    CHECK_EQ(ddiffs, 0);
    CHECK_EQ(state_of<RoomState>(T.room, E("Room: Reading Room"))->restoration, 76);

    // determinism: the same save, loaded twice and played the same way, hashes the same
    auto replay = [&]() {
        load_scene();
        bliss_deserialize_now(save.data(), int(save.size()));
        ticks(2);
        const int pl = E("Librarian");
        game::world_cmd_game(OP_INTENT, pl, pack_intent(1, 1, false), int(0x30000000u), 0, 0);
        ticks(20);
        return hash();
    };
    const u64 h1 = replay(), h2 = replay();
    std::printf("replay hash %016llx / %016llx\n", (unsigned long long)h1, (unsigned long long)h2);
    CHECK(h1 == h2);
    CHECK(!bliss_frame_hook_violation());

    // ---- REPLAY FILES (GDD §4.13): a run recorded from its scene load, written, played back and verified ----
    {
        replay_arm_record();                                    // what request_run does before its scene load
        load_scene();
        ticks(1);
        CHECK(replay_recording());
        g_pl = E("Librarian");
        game::world_cmd_game(OP_NEW_RUN, g_pl, 4242, 0, 0, 0);
        ticks(2);
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, false), int(0x20000000u), 0, 0);
        ticks(25);
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 1, false), int(0x70000000u), 0, 0);
        game::world_cmd_game(OP_DIFFICULTY, g_pl, DIFF_HARD, 0, 0, 0);
        ticks(25);
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(0x70000000u), 0, 0);
        ticks(70);                                              // past the 10 s checkpoint
        CHECK(replay_recorded() >= 5);
        CHECK(replay_checkpoints() >= 1);
        CHECK(replay_save("mm/test.mmr"));
        const float rx = X(g_pl, 0), rz = X(g_pl, 2);
        // play it back: the scene again, the commands put back on their ticks, the checkpoint compared
        CHECK(replay_play("mm/test.mmr", false));
        load_scene();
        CHECK(replay_playing());
        ticks(1);
        game::world_cmd_game(OP_INTENT, E("Librarian"), pack_intent(-1, 0, false), 0, 0, 0);   // a live command: dropped
        for (int i = 0; i < 200 && replay_playing(); ++i) ticks(1);
        CHECK(!replay_playing());
        int kind = 0;
        CHECK(std::strstr(message_text(0, &kind), "verified") != nullptr);
        CHECK_EQ(library()->run_seed, 4242);
        CHECK_EQ(library()->difficulty, int(DIFF_HARD));
        CHECK(std::fabs(X(E("Librarian"), 0) - rx) < 0.01f && std::fabs(X(E("Librarian"), 2) - rz) < 0.01f);
        // a replay that has been tampered with parts from its recording, and says so
        {
            const int n = game::world_file_size("mm/test.mmr");
            std::vector<unsigned char> f(size_t(n > 0 ? n : 0));
            game::world_file_read("mm/test.mmr", f.data(), n);
            const size_t first = 4 + 4 + 4 + 96 + 4 + 4;          // the header; entries of 7 x i32 follow
            for (size_t at = first; at + 28 <= f.size(); at += 28) {
                i32 op;
                std::memcpy(&op, f.data() + at + 4, 4);
                if (op == OP_INTENT) { i32 a = pack_intent(-1, 0, false); std::memcpy(f.data() + at + 12, &a, 4); break; }
            }
            game::world_file_write("mm/test2.mmr", f.data(), n);
            CHECK(replay_play("mm/test2.mmr", false));
            load_scene();
            for (int i = 0; i < 200 && replay_playing(); ++i) ticks(1);
            CHECK(std::strstr(message_text(0, &kind), "parted") != nullptr);
        }
        library()->difficulty = DIFF_NORMAL;
    }

    // ---- SEEDED RUNS (GDD §4.13): the mess is a pure function of the scene and the seed ----
    {
        auto loose = [&]() {
            std::vector<long long> v;
            for (u32 i = 0; i < game::W_comps().instance_count(u32(T.item)); ++i) {
                const int e = game::W_comps().instance_entity(u32(T.item), i);
                const auto* it = static_cast<const ItemState*>(game::W_comps().instance_state(u32(T.item), i));
                if (it->mode == IM_SLOTTED) continue;
                for (int a = 0; a < 3; ++a) v.push_back(game::world_get_world_pos_milli(e, a));
            }
            return v;
        };
        auto seeded = [&](int seed) {
            load_scene();
            ticks(2);
            game::world_cmd_game(OP_NEW_RUN, E("Librarian"), seed, 0, 0, 0);
            ticks(12);
            return loose();
        };
        load_scene();
        ticks(14);
        const std::vector<long long> authored = loose();
        const std::vector<long long> a = seeded(777), b = seeded(777), c = seeded(778);
        CHECK(a == b);                         // same seed, same library
        CHECK(a != c);                         // another seed, another mess
        CHECK(a != authored);
        CHECK_EQ(library()->run_seed, 778);
        CHECK_EQ(library()->run_ticks, T10(12));   // the timer restarts with the run
        // every scattered item is inside its room, and not inside a wall or a bookcase
        int outside = 0;
        for (u32 i = 0; i < game::W_comps().instance_count(u32(T.item)); ++i) {
            const int e = game::W_comps().instance_entity(u32(T.item), i);
            const auto* it = static_cast<const ItemState*>(game::W_comps().instance_state(u32(T.item), i));
            if (it->mode == IM_SLOTTED) continue;
            if (room_at(world_pos(e)) < 0) { ++outside; std::printf("  outside every room: %s\n", object_name(e)); }
        }
        CHECK_EQ(outside, 0);
    }

    // ---- NEW GAME PLUS: knowledge, abilities and the bag carry; currency and renown do not ----
    {
        load_scene();
        ticks(2);
        const int pl = E("Librarian");
        game::world_cmd_game(OP_NEW_RUN, pl, 99, 1, 0, 0);
        game::world_cmd_game(OP_CARRY, pl, 0, int(talos_fact), int(hours_fact), 0);
        game::world_cmd_game(OP_CARRY, pl, 1, int(hours_fact), 0, 0);
        game::world_cmd_game(OP_CARRY, pl, 6, 4, 0, 0);                 // the bag of holding, 4 slots
        game::world_cmd_game(OP_CARRY, pl, 3, int(fact_hash("beckon")), 0, 0);
        ticks(2);
        const KnowledgeView kv = knowledge_view(pl);
        CHECK_EQ(library()->ngplus, 1);
        CHECK(knowledge_knows(kv, talos_fact) && knowledge_knows(kv, hours_fact));
        CHECK(knowledge_in_journal(kv, hours_fact) && !knowledge_in_journal(kv, talos_fact));
        CHECK_EQ(P(pl)->bag_slots, 4);
        SpellView csv = spell_view(P(pl));
        CHECK(spells_knows(csv, fact_hash("beckon")));
        CHECK_EQ(bal("renown"), 0);
        CHECK_EQ(bal("teja"), 0);
        CHECK_EQ(bal("candle"), 1);            // the new-game ledger, granted again
        // a plain new run forgets
        game::world_cmd_game(OP_NEW_RUN, pl, 100, 0, 0, 0);
        ticks(1);
        CHECK(!knowledge_knows(kv, talos_fact));
        CHECK_EQ(P(pl)->bag_slots, 0);
    }
    // ---- A DUSK BEAM: the sim decides it from the clock and geometry ----
    {
        load_scene();
        ticks(2);
        g_pl = E("Librarian");
        const int lumen = E("Lumen");
        put_player(X(lumen, 0), X(lumen, 2) - 30, 0);          // facing +Z, Lumen 3 m ahead
        const int beam_flag = catalog().names.find("gb.beam");
        auto lit = [&] { const LibraryState* l = library(); for (int k = 0; k < MM_FLAG_CAP; ++k) if (u32(l->flags[k]) == name_hash("gb.beam")) return true; return false; };
        (void)beam_flag;
        ticks(2);
        CHECK(!lit());                                          // morning: no low sun
        const ClockRules cr = clock_rules();
        library()->clock_ticks = i32(clock_start(cr) + i64(cr.day_ticks) * (18 - 6) / 24);   // 18:00
        ticks(2);
        CHECK(clock_now_world().hour == 18);
        CHECK(lit());
    }

    // ---- POSSESSION (GDD §4.10, the fourth Closed Stack): a curse that drives the body ----
    {
        load_scene();
        ticks(2);
        g_pl = E("Librarian");
        const int book = E("Lumen");
        ItemDef& bd = const_cast<ItemDef&>(catalog().items[I(book)->cat]);
        const int was = bd.curse;
        bd.curse = catalog().find_curse("gb.possession");      // the test's curse, on a book for a while
        CHECK(bd.curse >= 0);
        put_player(X(book, 0), X(book, 2) - 3, 0);
        fetch(book);
        CHECK_EQ(P(g_pl)->held, book);
        CHECK(P(g_pl)->possess_t > 0 && !P(g_pl)->fit);
        ticks(30);                                              // the grace: 60 - 30 ticks
        CHECK_EQ(P(g_pl)->fit, 1);
        const float x0 = X(g_pl, 0), z0 = X(g_pl, 2);
        const i32 yaw0 = P(g_pl)->yaw;
        ticks(4);                                               // no intent: it walks and turns the body anyway
        CHECK(std::fabs(X(g_pl, 0) - x0) + std::fabs(X(g_pl, 2) - z0) > 0.5f);
        CHECK(P(g_pl)->yaw != yaw0 || P(g_pl)->drive_turn == 0);
        game::world_cmd_game(OP_GRAB, g_pl, E("Sunward Almanac, Year 9"), 0, 0, 0);    // the player's own hands wait
        ticks(1);
        CHECK_EQ(P(g_pl)->held, book);
        ticks(6);                                               // the act (every 10 ticks): it throws the book
        CHECK_EQ(P(g_pl)->held, -1);
        CHECK(I(book)->mode != IM_HELD);
        ticks(1);
        CHECK_EQ(P(g_pl)->fit, 0);                              // let go of it, and you are yourself again
        CHECK_EQ(P(g_pl)->possess_t, 0);
        CHECK(I(book)->glow > 0);                               // what it moved glows a while (easy to put back)
        // THE GUARANTEED OUT: mid-episode, a tap of Drop is refused; holding it a second always lets go
        fetch(book);
        ticks(32);
        CHECK_EQ(P(g_pl)->fit, 1);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(1);
        CHECK_EQ(P(g_pl)->held, book);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 1, 0, 0);    // the client sends this after a second's hold
        ticks(1);
        CHECK_EQ(P(g_pl)->held, -1);
        CHECK_EQ(P(g_pl)->fit, 0);
        // GENTLE POSSESSION: the episode comes, but never takes the walk or the hands
        game::world_cmd_game(OP_SETTING, g_pl, 0, 1, 0, 0);
        ticks(1);
        CHECK_EQ(P(g_pl)->gentle, 1);
        fetch(book);
        ticks(32);
        CHECK_EQ(P(g_pl)->fit, 1);
        {
            const float gx = X(g_pl, 0), gz = X(g_pl, 2);
            ticks(3);
            CHECK(std::fabs(X(g_pl, 0) - gx) + std::fabs(X(g_pl, 2) - gz) < 0.01f);
        }
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);    // a plain drop works
        ticks(1);
        CHECK_EQ(P(g_pl)->held, -1);
        game::world_cmd_game(OP_SETTING, g_pl, 0, 0, 0, 0);
        ticks(1);
        // writing's own pacing (no numbers in the data): a 10 s grace, a short episode, never with a page open
        CurseDef& pc = const_cast<CurseDef&>(catalog().curses[bd.curse]);
        const CurseDef keep = pc;
        pc.period = pc.fit = pc.grace = 0;
        pc.phased = true;
        pc.acts = POSSESS_WALK | POSSESS_GRAB | POSSESS_DROP | POSSESS_UNSHELVE | POSSESS_THROW;
        fetch(book);
        ticks(95);
        CHECK_EQ(P(g_pl)->fit, 0);                              // the grace
        ticks(10);
        CHECK_EQ(P(g_pl)->fit, 1);                              // a LEAN
        CHECK_EQ(P(g_pl)->drive_act, (int)POSSESS_WALK);
        ticks(45);
        CHECK_EQ(P(g_pl)->fit, 0);                              // 2-4 s, and over
        CHECK_EQ(P(g_pl)->held, book);                          // a lean only walks
        // the dead chain: its counter item in the bag stops every episode
        {
            std::snprintf(pc.counter, sizeof(pc.counter), "%s", "gb.candlestick");
            const int stick = E("Brass Candlestick");
            P(g_pl)->bag_slots = 4;
            game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
            ticks(1);
            fetch(stick);
            game::world_cmd_game(OP_BAG_PUT, g_pl, -1, 0, 0, 0);
            ticks(1);
            CHECK(body_carries(P(g_pl), "gb.candlestick"));
            fetch(book);
            ticks(450);                                         // 45 s held: no episode
            CHECK_EQ(P(g_pl)->fit, 0);
            CHECK_EQ(P(g_pl)->possess_t, 0);
        }
        pc = keep;
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(1);
        // ---- MOUSE LOOK (design ruling, round 27: the view turned the wrong way): the mouse moved LEFT turns the view LEFT ----
        // The camera's yaw grows to the left (bliss camera_basis: right = (-cos y, 0, sin y)), so a leftward move
        // RAISES the local yaw, locked or by right-drag (the look keys share the same sign).
        {
            bliss_actions_begin("ManuscriptMastery");            // the project's look actions (project.json)
            bliss_actions_add("LookX", "Look left / right", "MouseX", "");
            bliss_actions_axis("LookX", 0.12f, 180.f);
            bliss_actions_add("LookY", "Look up / down", "MouseY", "");
            bliss_actions_axis("LookY", 0.12f, 120.f);
            bliss_actions_add("LookDrag", "", "MouseRight", "");
            bliss_actions_commit();
            ticks(1);
            const auto turned = [](float dx, float dy) {
                const float y0 = look_yaw_now();
                bliss_input_mouse_delta(dx, dy);
                ticks(1);
                return look_yaw_now() - y0;
            };
            bliss_pointer_lock_feed(1);                          // pointer lock (the game shell's)
            ticks(1);
            const float left = turned(-40.f, 0.f);
            CHECK(left > 0.05f);                                 // 40 px left: about 4.8 degrees, to the left
            const float right = turned(40.f, 0.f);
            CHECK(right < -0.05f);
            {   // which way is left: the camera's forward at the new yaw leans away from its own right
                const float y0 = 0.f, y1 = left;
                const float fx = std::sin(y1), fz = std::cos(y1);
                const float rx = -std::cos(y0), rz = std::sin(y0);   // right at the old yaw
                CHECK(fx * rx + fz * rz < 0.f);
            }
            // the pointer free: right-drag. GIVEN BACK by the game first: the learned card opened and closed above, and a menu
            // that closes asks for the pointer -- one wanted and then lost is the player's Esc, which opens the pause card
            game::world_pointer_lock(false);
            bliss_pointer_lock_feed(0);
            {   // (a spell to cast, for the drag and the click below: this world's keeper starts with none)
                body_learn(P(g_pl), fact_hash("beckon"), "");
                CHECK(spells_knows(spell_view(P(g_pl)), fact_hash("beckon")));
            }
            ticks(1);
            bliss_input_button(2, 1, 500.f, 300.f);
            ticks(1);
            const float y0 = look_yaw_now();
            bliss_input_move(460.f, 300.f);                      // dragged 40 px left
            ticks(1);
            CHECK(look_yaw_now() - y0 > 0.05f);
            const float y1 = look_yaw_now();
            bliss_input_move(500.f, 300.f);                      // and back 40 px right: it turns right
            ticks(1);
            CHECK(look_yaw_now() - y1 < -0.05f);
            // A DRAG NEVER CASTS, A CLICK DOES (right click casts; with the pointer free a right drag is the look): the drag
            // above ends where it began, and is a drag all the same. A cast says something, done or refused
            {
                const int m0 = message_serial();
                bliss_input_button(2, 0, 500.f, 300.f);          // the drag let go, on the spot it was pressed
                ticks(2);
                CHECK_EQ(message_serial(), m0);
                bliss_input_button(2, 1, 500.f, 300.f);          // a press, a little under a hand's shake, a release: a click
                ticks(1);
                bliss_input_move(503.f, 301.f);
                ticks(1);
                CHECK_EQ(message_serial(), m0);                  // (nothing until it is let go: it may yet be a drag)
                bliss_input_button(2, 0, 503.f, 301.f);
                ticks(2);
                CHECK_EQ(message_serial(), m0 + 1);
                std::printf("a right click with the pointer free casts: \"%s\"\n", message_text(0, nullptr));
                const int m1 = message_serial();
                bliss_input_button(2, 1, 503.f, 301.f);          // 10 px, a short drag: the look, no cast
                ticks(1);
                bliss_input_move(513.f, 301.f);
                ticks(1);
                bliss_input_button(2, 0, 513.f, 301.f);
                ticks(2);
                CHECK_EQ(message_serial(), m1);
            }
            // THE GAME SAVES WHEN THE PLAYER ASKS, AND ONLY THEN (issue #97; design ruling, 2026-12-15): the page hidden and shown
            // writes nothing; its save button does, and what it wrote is this moment
            {
                game::world_file_delete("mm/quick.sav");
                bliss_page_event(1); ticks(1); bliss_page_event(2); ticks(1);
                CHECK_EQ(game::world_file_size("mm/quick.sav"), -1);
                CHECK_EQ(bliss_page_save_offered(), 1);
                bliss_page_save_asked();
                CHECK(game::world_file_size("mm/quick.sav") > 0);
                CHECK(!*bliss_page_save_why());
                const unsigned char* d = nullptr;
                const int n = quick_save_bytes(&d);
                CHECK(n > 0 && n == bliss_serialize());
                CHECK_EQ(quick_save_version_now(), MM_SAVE_VERSION);
            }
            // THE MENUS TAKE THE MOUSE AFTER A LOAD (this world is a scene loaded again): its HUD is the authored one, whose
            // nodes answer no pointer until the game says so -- once a HUD, and a reloaded one was taken for the last
            for (const char* n : { "HUD Pause Button 0", "HUD Pause Button 1", "HUD Pause Card", "HUD Medallion Bag" }) CHECK(bliss_ui_get(E(n), 1) > 0.5f);
            // A FAST TAP IS A CLICK (issue #46): the press and its release both between two frames. The pause card opened as a
            // player's Esc under the lock does, then Resume: by a press held over a frame, and by a tap. (A second click
            // within 150 ms of the last is the same press seen twice, and is spent: so a wait between them)
            {
                bliss_set_viewport(1280.f, 720.f, 1.f);
                const int resume = E("HUD Pause Button 0");
                for (int tap = 0; tap < 2; ++tap) {
                    game::world_pointer_lock(true);
                    bliss_pointer_lock_feed(1);
                    ticks(1);
                    bliss_pointer_lock_feed(0);
                    ticks(2);
                    CHECK(pause_card_open());
                    float b[4] = {};
                    CHECK(game::world_ui_rect(resume, b));
                    const float x = b[0] + b[2] / 2, y = b[1] + b[3] / 2;
                    const auto t0 = std::chrono::steady_clock::now();
                    while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(200)) {}
                    CHECK(bliss_ui_pointer_button(1, x, y) != 0);
                    if (!tap) bliss_frame(16.0);
                    bliss_ui_pointer_button(0, x, y);
                    bliss_frame(16.0);
                    CHECK(!pause_card_open());
                    bliss_ui_pointer_move(5.f, 5.f);
                    ticks(2);
                }
                game::world_pointer_lock(false);
            }
            bliss_actions_reset();
            ticks(1);
        }
        // SAFE GROUND: with a menu (or the journal) open the episode that is due waits, and comes when it shuts
        journal_set_open(true);                                 // the client tells the body (OP_SETTING 1)
        ticks(2);
        CHECK_EQ(P(g_pl)->menu, 1);
        fetch(book);
        ticks(40);
        CHECK_EQ(P(g_pl)->fit, 0);
        CHECK(P(g_pl)->possess_t > 0);
        journal_set_open(false);
        ticks(2);
        CHECK_EQ(P(g_pl)->menu, 0);
        CHECK_EQ(P(g_pl)->fit, 1);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 1, 0, 0);
        ticks(1);
        CHECK_EQ(P(g_pl)->held, -1);
        // CO-OP: another fair copy takes the book out of your hands mid-episode, and that ends it
        {
            game::world_cmd_game(OP_SUMMON, g_pl, 0, 0, 0, 0);
            ticks(1);
            int sim = -1;
            for (u32 i = 0; i < game::W_comps().instance_count(u32(T.player)); ++i) {
                const int e = game::W_comps().instance_entity(u32(T.player), i);
                if (P(e)->is_host < 500 && active(e)) sim = e;
            }
            CHECK(sim >= 0);
            if (sim >= 0) {
                fetch(book);
                game::world_cmd_game(OP_GRAB, sim, book, 0, 0, 0);    // not yet: no one takes it out of a hand at peace
                ticks(1);
                CHECK_EQ(P(g_pl)->held, book);
                CHECK_EQ(P(sim)->held, -1);
                game::world_set_pos_milli(sim, dm(X(g_pl, 0)), dm(X(g_pl, 1)), dm(X(g_pl, 2) + 1));
                ticks(30);
                CHECK_EQ(P(g_pl)->fit, 1);
                game::world_set_pos_milli(sim, dm(X(g_pl, 0)), dm(X(g_pl, 1)), dm(X(g_pl, 2) + 1));
                game::world_cmd_game(OP_GRAB, sim, book, 0, 0, 0);
                ticks(1);
                CHECK_EQ(P(sim)->held, book);
                CHECK_EQ(P(g_pl)->held, -1);
                CHECK_EQ(P(g_pl)->fit, 0);
                CHECK_EQ(I(book)->holder, sim);
                ticks(1);
                CHECK_EQ(P(g_pl)->possess_t, 0);                       // the host is free of it
                CHECK(P(sim)->possess_t > 0 && !P(sim)->fit);          // and the copy carries it from its grace
                game::world_cmd_game(OP_PLACE, sim, -1, 0, 0, 0);
                ticks(1);
                game::world_cmd_game(OP_DISMISS, sim, 0, 0, 0, 0);
                ticks(1);
            }
        }
        bd.curse = was;
    }

    // ---- SET DOWN WHERE IT WAS POINTED (a tap on the floor): the command's last two, a look of its own; without them, as ever ----
    {
        load_scene();
        ticks(2);
        g_pl = E("Librarian");
        const int book = E("Sunward Almanac, Year 9");
        const double to_bam = 4294967296.0 / 6.283185307179586;
        for (double off : { 1.0, -1.0 }) {
            fetch(book);
            ticks(10);
            CHECK_EQ(P(g_pl)->held, book);
            const double yaw = double(u32(P(g_pl)->yaw)) / to_bam + off;
            game::world_cmd_game(OP_PLACE, g_pl, -1, 0, int(u32(i64(std::llround(yaw * to_bam)))), int(std::llround(0.95 * to_bam)) | 1);
            ticks(1);
            CHECK_EQ(P(g_pl)->held, -1);
            const double dx = X(book, 0) - X(g_pl, 0), dz = X(book, 2) - X(g_pl, 2);
            double turned = std::atan2(dx, dz) - yaw;
            while (turned > 3.14159265) turned -= 6.283185307;
            while (turned < -3.14159265) turned += 6.283185307;
            std::printf("  set down by a tap: %.2f m off, %.2f rad from the way pointed\n", std::hypot(dx, dz) / 10.0, turned);
            CHECK(std::fabs(turned) < 0.2);
            CHECK(std::hypot(dx, dz) > 8.0 && std::hypot(dx, dz) < 13.0);       // (decimetres: an arm and a bit, where the way meets the floor)
            ticks(30);
        }
    }

    // ---- WORKINGS (writing/spells.md, ruled): the found ones, a dud, and a few of the fourteen ----
    {
        load_scene();
        ticks(2);
        g_pl = E("Librarian");
        PlayerState* ex = P(g_pl);
        for (const char* id : { "draw", "dust", "lift", "book", "guard", "thread", "join" }) body_learn(ex, fact_hash(id), "");
        Amounts a;
        a.add(ledger_key(catalog().ledger, "teja"), 100);
        a.add(ledger_key(catalog().ledger, "salt"), 5);
        a.add(ledger_key(catalog().ledger, "binding_thread"), 5);
        ledger_grant(a);
        const i32 t0 = bal("teja");
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("join")), int(fact_hash("book")), 0, 0);    // Fasten: found, not taught
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("draw")), int(fact_hash("dust")), 0, 0);    // Gather
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("lift")), int(fact_hash("book")), 0, 0);    // Hoist
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("guard")), int(fact_hash("thread")), 0, 0); // Ward
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("draw")), int(fact_hash("thread")), 0, 0);  // nothing
        ticks(1);
        SpellView sv = spell_view(ex);
        CHECK(spells_knows(sv, fact_hash("fasten")) && spells_knows(sv, fact_hash("gather")) && spells_knows(sv, fact_hash("hoist")) && spells_knows(sv, fact_hash("ward")));
        CHECK_EQ(bal("teja"), t0 + 3 + 1 + 1 + 1);              // a found working pays more
        CHECK(knowledge_knows(knowledge_view(g_pl), fact_hash("spell:fasten")));
        CHECK_EQ(catalog().spellbook.find_dud(fact_hash("draw"), fact_hash("name")), 0);
        // GATHER: loose things in reach come to a heap at the feet
        const int lumen = E("Lumen");
        put_player(X(lumen, 0) - 25, X(lumen, 2), 0);
        game::world_set_pos_milli(lumen, dm(X(g_pl, 0) + 30), dm(9), dm(X(g_pl, 2)));
        I(lumen)->mode = IM_FALLING;
        ticks(10);
        const float far0 = std::fabs(X(lumen, 0) - X(g_pl, 0));
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("gather")), -1, 0, 0);
        ticks(10);
        CHECK(std::fabs(X(lumen, 0) - X(g_pl, 0)) < far0 - 10);
        // FASTEN: pinned where it lies
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("fasten")), lumen, 0, 0);
        ticks(1);
        CHECK((I(lumen)->flags & IF_PINNED) && I(lumen)->still > 0);
        // WARD: a cursed book's curse sleeps
        const int talos = E("The Making of Talos");
        put_player(X(talos, 0), X(talos, 2) - 15, 0);
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("ward")), talos, 0, 0);
        ticks(1);
        CHECK(I(talos)->still > 0 && I(talos)->curse_active == 0);
        // HOIST: room for three more, floating, for a while; then they come down
        CHECK_EQ(ex->bag_slots, 0);
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("hoist")), -1, 0, 0);
        ticks(1);
        CHECK_EQ(ex->bag_slots, 3);
        ticks(1200);
        CHECK_EQ(ex->bag_slots, 0);
        CHECK_EQ(ex->hoist, 0);
    }

    // ---- THE RUN RECORD: what classifies a speedrun (GDD §4.13) ----
    {
        load_scene();
        ticks(2);
        game::world_cmd_game(OP_NEW_RUN, E("Librarian"), int(catalog().run_set_seed), 2, 0, 0);   // the set seed
        ticks(5);
        CHECK_EQ(library()->set_seed, 1);
        RunRecord rr = run_record();
        CHECK(!rr.finished);
        CHECK_EQ(rr.books_total, 19);
        CHECK_EQ(rr.rooms_total, 2);                       // the Reading Room and the Annex have slots
        CHECK_EQ(rr.musings_total, catalog().musings_total);   // game-wide, not per scene
        run_finish(fact_hash("hold-the-wheel"));
        rr = run_record();
        CHECK(rr.finished && rr.set_seed && rr.ending == fact_hash("hold-the-wheel"));
        CHECK(catalog().find_ending_hash(rr.ending) >= 0 && !catalog().endings[catalog().find_ending_hash(rr.ending)].hidden);
        CHECK_EQ(run_categories(rr), CAT_ANY | CAT_ENDING);
        // the calendar (writing/seasons.md, ruled): it opens on the 4th day of autumn, and only work moves it
        CHECK(clock_now_world().season == AUTUMN);
        CHECK_EQ(clock_now_world().day_of_season, 3);
        const ClockNow idle0 = clock_now_world();
        ticks(360);                                             // 36 s of standing still: a 36-minute day moves 1/60
        CHECK_EQ(clock_now_world().time_milli - idle0.time_milli, 16);  // idling moves it too (play time)
        // a night's sleep at the cot: the next dawn
        const ClockNow d0 = clock_now_world();
        game::world_cmd_game(OP_SLEEP, E("Librarian"), 0, 0, 0, 0);
        ticks(1);
        CHECK_EQ(clock_now_world().day, d0.day + 1);
        CHECK_EQ(clock_now_world().hour, 6);
    }

#if MM_HAVE_NET
    // ---- THE ENGINE'S PEER HOOK (drop-in sessions): a joiner splits the host, a leaver folds back ----
    {
        load_scene();
        ticks(2);
        PlayerState* host = P(body_for_slot(0));
        CurseView hv{ host->curse_def, host->curse_src, host->curse_ticks };
        curse_add(hv, catalog().find_curse("smoke"), -1, 50);
        game::game_peer_event(2, true, 0);                 // what the shim calls inside the tick a join executes
        const int sim = body_for_slot(2);
        CHECK(sim >= 0);
        if (sim >= 0) {
            CurseView sv{ P(sim)->curse_def, P(sim)->curse_src, P(sim)->curse_ticks };
            CHECK_EQ(curse_count(sv), 0);                  // none carried into the joiner (a curse is its book's)
        }
        game::game_peer_event(2, false, 0);
        CHECK_EQ(body_for_slot(2), -1);
        CHECK_EQ(curse_count(hv), 1);                      // and none brought home: the host's own as it was
        std::printf("peer hook: join/leave through the engine's session hook OK\n");
    }
#endif
    CHECK(!bliss_frame_hook_violation());

    std::printf("mm_world: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail;
}
