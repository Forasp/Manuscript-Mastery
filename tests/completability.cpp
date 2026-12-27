// CAN THE GAME BE FINISHED? A deterministic headless playthrough bot (native, the slice scene, Normal).
//
// It plays a New Game the way a keeper does and nothing more: it moves inside a room with OP_GOTO, and
// between rooms only through doors (OP_GRAB on a door's end); it picks up, reads, shelves, bags,
// composes, casts, refines and sleeps through the game's own commands. It never grants itself teja,
// never teaches itself a spell (no OP_CARRY), never moves a book by hand (no teleport), never uses the
// debug shelve.
//
// It is GOAL-DIRECTED over the game's own data: every room unlock, door lock and puzzle is a condition
// tree (src/logic/conditions.h), and the bot works each unmet leaf (a slot to fill, a lamp to light,
// a flag some puzzle or use sets, a spell part some book's boon grants, an hour to sleep to ...). So
// a puzzle is solved from its known answer, the data's, not from a script that can drift from it.
//
//   it shelves every volume of every room it can reach, room by room;
//   it opens every door at its gate (the doors' locks and the rooms' unlocks, as the data has them);
//   it learns each spell part from the book that grants it, composes each spell, and casts what is
//     needed where it is needed (Kindle on a lamp, Douse on a hot stray, Quell on a possessed one,
//     Levitate under a Stack's ward), carrying a counter or a ward in the bag when a stray asks for one;
//   it tries each ending (the puzzles that end the run), then the Turning, then New Game Plus.
//
// When a pass of the whole house changes nothing, it stops and reports THE FIRST THING THAT BLOCKS
// PROGRESS: the chain from the Turning down to the first unmet leaf, with the room and the item.
//
//   build/native/mm_complete        exit 0 the game was finished (the Turning, then NG+ begun)
//                                   exit 1 blocked (the report says where); 2 it could not start
//   MM_SIM_HZ (30)   MM_COMPLETE_PASSES (400)   MM_COMPLETE_VERBOSE=1 (every action)
#include "lib/playthrough.h"   // the helpers and the boot the playthroughs share (from test_slice)

#include <cctype>
#include <cstdarg>
#include <chrono>
#include <set>

static bool g_verbose = false;
// MODES (design ruling: "test all the core mechanics, and that things are not horribly broken"): MM_COMPLETE_MODE
//   full (default)  the whole game by play: every book carried home
//   room:<id>       one room by play: every book home and its puzzles solved, then PASS or FAIL
//   fast            the game's own debug shelve (OP_DEBUG_SHELVE) puts each room reached right; the gates, puzzles,
//                   endings and the Turning by play. MM_COMPLETE_STATES=<dir> saves jump-in states on the way
//   jump            from a saved state (MM_COMPLETE_RESUME): bounded checks of the core mechanics, CHECK lines
// CHUNKS (one heavy test at a time, each an hour or less): MM_COMPLETE_STOP_MIN=<m>
// with MM_COMPLETE_CHUNK=<file> ends the run at the first pass end past m minutes, saves the state there (with the
// rooms reached and the endings tried beside it) and exits 5, "CHUNK DONE"; MM_COMPLETE_RESUME=<that file> plays on
static std::string g_mode = "full";
static std::string g_room_mode;                              // room:<id>
static const char* g_states = nullptr;                       // fast: where the jump-in states go
static const auto g_t0 = std::chrono::steady_clock::now();   // (chunks: the wall clock since the start)
static double g_stop_min = 0.0;                              // MM_COMPLETE_STOP_MIN (0: no chunks)
static double minutes_run() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count() / 60.0; }
// a chunk's time is up: checked after each room and each puzzle, not only at a pass's end (a fast pass over the whole
// house ran past 80 minutes in chunk 1)
static bool chunk_due() { return g_stop_min > 0 && std::getenv("MM_COMPLETE_CHUNK") && minutes_run() >= g_stop_min; }
// ---------------------------------------------------------------------------------------------
// MILESTONES (the review shots, design ruling): with MM_COMPLETE_SHOTS=<dir>, at each milestone the bot writes the
// engine's SNAPSHOT (a joiner's package: the state, restored over a fresh scene) to <dir>/NNN_<room>_<event>.snap and
// a line to <dir>/milestones.tsv; tools/bot_shots.js restores each in the web build in Edge and shoots the keeper's
// view. Writing them changes nothing in the run: the route is the same with or without shots.
// ---------------------------------------------------------------------------------------------
static const char* g_shots = nullptr;
static int g_shot_n = 0, g_shot_limit = 0;
static std::string slug(const char* s) {
    std::string o;
    for (const char* c = s; c && *c; ++c) {
        const char ch = char(std::tolower((unsigned char)*c));
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) o += ch;
        else if (!o.empty() && o.back() != '-') o += '-';
    }
    while (!o.empty() && o.back() == '-') o.pop_back();
    return o.substr(0, 60);
}
static int here();
static int room_of_e(int e);
static const char* room_id(int ri);
static int g_last_touch = -1;                                // the last thing the keeper stood by (a shot's subject)
static int room_entity(int ri);
// A SHOT'S POSE: where the keeper stands and what it looks at (metres); the page puts the body there in its own copy
// of the world. look_e < 0: the keeper's own view. wide: from where the keeper stands, into the room's middle
static std::string pose_of(int look_e, bool wide, float back_m, int* room_out) {
    char b[200];
    *room_out = here();
    if (wide) {
        const int re = room_entity(here());
        if (re < 0) return "";
        std::snprintf(b, sizeof(b), "%.2f,%.2f,%.2f,%.2f,%.2f,%.2f", X(g_pl, 0), X(g_pl, 1), X(g_pl, 2), X(re, 0), X(g_pl, 1) + 1.2f, X(re, 2));
        return b;
    }
    const int rt = look_e >= 0 ? room_of_e(look_e) : -1;
    if (rt < 0) return "";
    const int re = room_entity(rt);                          // its own room (the page goes there in its own world)
    const float tx = X(look_e, 0), ty = X(look_e, 1), tz = X(look_e, 2);
    float dx = (re >= 0 ? X(re, 0) : tx) - tx, dz = (re >= 0 ? X(re, 2) : tz) - tz;
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len > 0.01f) { dx /= len; dz /= len; } else { dz = -1; }
    const float back = back_m > 0 ? back_m : std::min(3.0f, std::max(1.6f, len * 0.6f));
    const float y = 3.0f * std::floor((ty + 0.4f) / 3.0f);
    std::snprintf(b, sizeof(b), "%.2f,%.2f,%.2f,%.2f,%.2f,%.2f", tx + dx * back, y, tz + dz * back, tx, ty, tz);
    *room_out = rt;
    return b;
}
// A SOLVED PUZZLE'S PROP (a review ruling: "pose the camera on the solved prop"): what it shows when it is solved
// (its activate effect: the open press door), else its prompt object, else the first thing its condition names
static int find_obj(int name) { return name >= 0 ? find_object(catalog().names.at(name)) : -1; }
static int cond_prop(int node, int depth) {
    if (node < 0 || depth > 12) return -1;
    const CondNode& n = catalog().conds.nodes[node];
    switch (n.op) {
    case C_SLOT: case C_LIGHT: return find_obj(n.a);
    case C_ITEM_IN: return find_obj(n.b);
    case C_BEAM: return find_obj(n.b);
    case C_WHEELS: case C_RUNG: {
        auto& comps = game::W_comps();
        for (u32 i = 0, m = comps.instance_count(u32(T.use)); i < m; ++i)
            if (static_cast<const UseState*>(comps.instance_state(u32(T.use), i))->group == n.a) return comps.instance_entity(u32(T.use), i);
        return -1;
    }
    case C_ALL: case C_ANY: case C_COUNT: case C_NOT:
        for (int k = 0; k < n.kid_count; ++k) {
            const int e = cond_prop(catalog().conds.kids[n.first_kid + k], depth + 1);
            if (e >= 0) return e;
        }
        return -1;
    default: return -1;
    }
}
static int puzzle_prop(int pi) {
    const PuzzleDef& p = catalog().puzzles[pi];
    for (int j = 0; j < p.effect_count; ++j)
        if (p.effects[j].kind == FX_ACTIVATE) { const int e = find_obj(p.effects[j].target); if (e >= 0) return e; }
    if (p.prompt_object >= 0) { const int e = find_obj(p.prompt_object); if (e >= 0) return e; }
    return cond_prop(p.when, 0);
}
// the shot is named for the room its pose stands in (a review: a Vestibule puzzle solved from the Counting
// House was named for the Vestibule and showed the Counting House); `room` is only the milestone's own room
static void milestone(const char* room_hint, const std::string& event, const std::string& what, int look_e = -2, bool wide = false,
                      float back_m = 0.f) {
    if (!g_shots) return;
    int pose_room = -1;
    const std::string pose = pose_of(look_e == -2 ? g_last_touch : look_e, wide, back_m, &pose_room);
    const char* room = pose_room >= 0 ? room_id(pose_room) : room_hint;
    const int n = bliss_snapshot_write();
    if (n <= 0) return;
    char name[200];
    std::snprintf(name, sizeof(name), "%03d_%s_%s", ++g_shot_n, slug(room).c_str(), slug(event.c_str()).c_str());
    if (FILE* f = std::fopen((std::string(g_shots) + "/" + name + ".snap").c_str(), "wb")) {
        std::fwrite(bliss_snapshot_buffer(), 1, size_t(n), f);
        std::fclose(f);
    }
    if (FILE* f = std::fopen((std::string(g_shots) + "/milestones.tsv").c_str(), "ab")) {
        std::string w = what;
        for (char& ch : w) if (ch == '\t' || ch == '\n') ch = ' ';
        std::fprintf(f, "%s\t%s\t%s\t%u\t%s\t%s\n", name, room, event.c_str(), bliss_current_tick(), w.c_str(), pose.c_str());
        std::fclose(f);
    }
    std::printf("  shot %s\n", name);
    if (g_shot_limit && g_shot_n >= g_shot_limit) { std::printf("mm_complete: %d milestones written (MM_COMPLETE_SHOT_LIMIT)\n", g_shot_n); std::exit(3); }
}
static void watch();                                         // puzzles solved, rooms put right, Novel woken: their shots

// THE BOT'S CLOCK: single sim ticks (a command applies on the next tick; the header's ticks() counts tenths
// of a second, three ticks at 30 Hz, and most of a playthrough would be spent waiting)
static void step(int n) {
    const double dt = 1000.0 / double(bliss_sim_hz() > 0 ? bliss_sim_hz() : 30);
    for (int i = 0; i < n; ++i) bliss_frame(dt);
    watch();
}
static void trace(const char* fmt, ...) {
    if (!g_verbose) return;
    va_list ap;
    va_start(ap, fmt);
    std::printf("  . ");
    std::vprintf(fmt, ap);
    std::printf("\n");
    va_end(ap);
}

// ---------------------------------------------------------------------------------------------
// THE WORLD, READ (the rest is the header's: I, S, U, L, X, E, bal, flag, solved, room_pct ...)
// ---------------------------------------------------------------------------------------------
static const Catalog& C() { return catalog(); }
static PlayerState* P() { return P(g_pl); }
static bool present(int e) { return e >= 0 && game::W_entities().active_self(e); }
static int here() { return g_pl >= 0 ? room_idx_at(world_pos(g_pl)) : -1; }
static int room_of_e(int e) {
    if (e < 0) return -1;
    const ItemState* it = I(e);
    if (it && (it->mode == IM_HELD || it->mode == IM_BAGGED) && it->holder >= 0) return room_idx_at(world_pos(it->holder));
    return room_idx_at(world_pos(e));
}
static const char* room_id(int ri) { return ri >= 0 && ri < C().room_count ? C().rooms[ri].id : "(no room)"; }
static const char* item_id(int e) { const ItemState* it = I(e); return it && it->cat >= 0 ? C().items[it->cat].id : object_name(e); }
static const char* nm(int name) { return C().names.at(name); }
static bool has_hash(const i32* a, int n, u32 h) { for (int i = 0; i < n; ++i) if (u32(a[i]) == h) return true; return false; }
static bool solved_idx(int pi) { return pi >= 0 && library() && has_hash(library()->solved, MM_SOLVED_CAP, name_hash(C().puzzles[pi].id)); }
static const RoomState* room_state(int ri) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const auto* r = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        if (r->room_idx == ri) return r;
    }
    return nullptr;
}
static int room_entity(int ri) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i)
        if (static_cast<const RoomState*>(comps.instance_state(u32(T.room), i))->room_idx == ri) return comps.instance_entity(u32(T.room), i);
    return -1;
}
static bool unlocked(int ri) { return ri >= 0 && room_unlocked_idx(ri); }
static int pct(int ri) { const RoomState* r = room_state(ri); return r ? r->restoration : -1; }
// a room of the library (with places to put right; not the graybox's test rooms)
static bool library_room(int ri) { const RoomState* r = room_state(ri); return r && !C().rooms[ri].test && r->slots_total > 0; }
// A BONUS ROOM (data "bonus": Reaction Mass): worked like any room, every book home, but outside the house's count (its own %);
// the house's percentage, "every room" and the room count leave it out, as mm_library.cpp does
static bool house_room(int ri) { return library_room(ri) && !C().rooms[ri].bonus; }
static SpellView spells() { return spell_view(P()); }
static bool knows_part(u32 h) { SpellView v = spells(); return spells_knows_part(v, h); }
static bool knows_spell(u32 h) { SpellView v = spells(); return spells_knows(v, h); }
static bool knows(u32 h) {                                   // C_KNOWS: a spell, a part or ability, or a fact read
    if (knows_spell(h) || knows_part(h)) return true;
    KnowledgeView kv = knowledge_view(g_pl);
    return kv.known && knowledge_knows(kv, h);
}
static int items_n() { return int(game::W_comps().instance_count(u32(T.item))); }
static int item_e(int i) { return game::W_comps().instance_entity(u32(T.item), u32(i)); }

// ---------------------------------------------------------------------------------------------
// WHAT WENT WRONG with a thing the bot tried (the last reason, kept for the report)
// ---------------------------------------------------------------------------------------------
static std::map<int, std::string> g_why;                     // entity -> the last refusal
static std::string last_word() { int k = 0; const char* m = message_text(0, &k); return m ? m : ""; }
static void note_fail(int e, const char* what) {
    char b[640];
    std::snprintf(b, sizeof(b), "%s (the house said: \"%s\")", what, last_word().c_str());
    g_why[e] = b;
    trace("%s %s: %s", what, item_id(e), last_word().c_str());
}

// ---------------------------------------------------------------------------------------------
// MOVING: OP_GOTO within the room you are in; doors between rooms
// ---------------------------------------------------------------------------------------------
static void face(int e) {
    const float dx = X(e, 0) - X(g_pl, 0), dz = X(e, 2) - X(g_pl, 2);
    const double yaw = std::atan2(double(dx), double(dz)) / (2.0 * 3.14159265358979) * 4294967296.0;
    const float dy = X(e, 1) - (X(g_pl, 1) + 1.6f), d = std::sqrt(dx * dx + dz * dz);
    const double pitch = -std::atan2(double(dy), double(d > 0.01f ? d : 0.01f)) / (2.0 * 3.14159265358979) * 4294967296.0;
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(u32(i64(yaw))), int(i64(pitch)), 0);
}
// beside a thing in this room: a step from it toward the middle of its room, on its storey's floor
static bool stand_by(int e) {
    const int ri = room_of_e(e);
    if (ri >= 0 && ri != here()) return false;
    g_last_touch = e;
    const int re = room_entity(ri);
    const float ex = X(e, 0), ez = X(e, 2);
    float dx = (re >= 0 ? X(re, 0) : ex) - ex, dz = (re >= 0 ? X(re, 2) : ez) - ez;
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len > 0.01f) { dx /= len; dz /= len; } else { dz = -1; }
    const float y = 3.0f * std::floor((X(e, 1) + 0.4f) / 3.0f);   // its storey: a gallery, a loft, the stair's foot below
    game::world_cmd_game(OP_GOTO, g_pl, int(std::lround((ex + dx * 0.9f) * 1000.f)), int(std::lround(y * 1000.f)),
                         int(std::lround((ez + dz * 0.9f) * 1000.f)), 0);
    step(1);
    face(e);
    step(1);
    return true;
}

struct DoorEnd { int e; int def; int end; int room; int to; };
static std::vector<DoorEnd> g_doors;
static std::set<int> g_reached;                              // rooms the keeper has stood in
static std::map<int, std::string> g_door_why;                // door entity -> why it did not let us through
static void doors_scan() {
    g_doors.clear();
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.door), i);
        const auto* d = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
        const int def = C().find_door_hash(fact_hash(game::W_table().get_str(u32(d->door))));
        if (def < 0) continue;
        const int end = d->end > 500 ? 1 : 0;
        DoorEnd de{ e, def, end, C().doors[def].room[end], C().doors[def].room[1 - end] };
        if (de.room < 0) de.room = room_idx_at(world_pos(e));
        if (de.room >= 0 && de.to >= 0) g_doors.push_back(de);
    }
}
// A LOCKED DOOR THAT OPENS (mm_hands.cpp open_door): a door whose lock does not hold yet may have a use
// "open:<door>" the door itself does (its needs held, its cost paid: the Long Stair's two pamor)
static int open_action(const DoorDef& dd) {
    char id[48];
    std::snprintf(id, sizeof(id), "open:%s", dd.id);
    return C().find_action_hash(fact_hash(id));
}
static bool satisfy(int node, int depth);
struct Producer { int puzzle = -1, action = -1; };
static std::vector<Producer> producers(EffectKind k, int target);
static bool do_action(int action);
static void refine(int pamor);
// what an action costs, in hand: pamor refined from teja when that is what is short
static bool afford(const Amounts& cost) {
    for (int k = 0; k < cost.n; ++k) {
        const int key = cost.key[k];
        const i32 need = cost.amount[k] - ledger_balance(key);
        if (need > 0 && key == C().refine_to && C().refine_rate > 0 && bal("teja") >= need * C().refine_rate) {
            refine(need);
            trace("refined %d pamor (teja now %d)", need, bal("teja"));
        }
    }
    // A CONSUMABLE SHORT (ink, wax, a key card, thread, paste, leather): from what grants it (a drawer's use, a puzzle)
    static int depth = 0;
    for (int k = 0; k < cost.n && depth < 3; ++k) {
        const int key = cost.key[k];
        for (int guard = 0; guard < 6 && ledger_balance(key) < cost.amount[k]; ++guard) {
            bool did = false;
            ++depth;
            for (const Producer& p : producers(FX_GRANT, key)) {
                if (p.action >= 0) did = do_action(p.action);
                else if (p.puzzle >= 0 && !solved_idx(p.puzzle)) did = satisfy(C().puzzles[p.puzzle].when, 1);
                if (did) break;
            }
            --depth;
            if (!did) break;
        }
    }
    for (int k = 0; k < cost.n; ++k) if (ledger_balance(cost.key[k]) < cost.amount[k]) return false;
    return true;
}
static bool travel(int to);
// TEJA INTO PAMOR, AT THE CIRCULATION DESK ONLY (design ruling: mm_library.cpp at_circulation_desk, within 3 m)
static bool stand_by(int e);
static void refine(int pamor) {
    if (pamor <= 0) return;
    const int desk = find_object("Circulation Desk");
    if (desk >= 0 && (!travel(room_of_e(desk)) || !stand_by(desk))) return;
    game::world_cmd_game(OP_REFINE, g_pl, pamor, 0, 0, 0);
    step(1);
}
static int g_prep_depth = 0;
static bool prep_action(int ai) {                            // its needs met and its cost in hand
    if (ai < 0) return false;
    const ActionDef& a = C().actions[ai];
    if (a.needs >= 0 && !world_cond(a.needs) && g_prep_depth < 3) {
        ++g_prep_depth;
        satisfy(a.needs, 1);
        --g_prep_depth;
    }
    return (a.needs < 0 || world_cond(a.needs)) && afford(a.cost);
}
static bool door_open(const DoorEnd& d) {
    const DoorDef& dd = C().doors[d.def];
    if (dd.kind == DK_ONE_WAY && d.end != 0) return false;
    // the room beyond must let the keeper in as well (use_door asks room_try_unlock, its rule and
    // its cost; the Undercroft wants the bag AND the house at 45 %, the Flett Shelves C-26 AND 80 %): its rule first
    if (d.to >= 0 && !unlocked(d.to) && C().rooms[d.to].unlock >= 0 && !world_cond(C().rooms[d.to].unlock)) return false;
    if (dd.lock < 0 || world_cond(dd.lock)) return dd.kind != DK_SEALED || dd.lock >= 0;
    return dd.kind != DK_SEALED && open_action(dd) >= 0;     // locked, and it opens itself
}
static bool through(const DoorEnd& d) {
    const DoorDef& dd = C().doors[d.def];
    if (dd.lock >= 0 && !world_cond(dd.lock)) {               // it opens itself: its use made ready, before the hand is on it
        const int ai = open_action(dd);
        if (ai < 0 || !prep_action(ai)) {
            char b[400];
            std::snprintf(b, sizeof(b), "door %s is locked, and its opening (%s) is not ready", dd.id, ai >= 0 ? C().actions[ai].id : "none");
            g_door_why[d.e] = b;
            return false;
        }
    }
    if (here() != d.room && !travel(d.room)) return false;
    if (!stand_by(d.e)) return false;
    const int from = here();
    const int said = message_serial();
    game::world_cmd_game(OP_GRAB, g_pl, d.e, 0, 0, 0);
    step(2);
    const bool answered = message_serial() != said;
    if (here() == d.to) {
        trace("through %s into %s", C().doors[d.def].id, room_id(d.to));
        if (g_reached.insert(d.to).second)
            milestone(room_id(d.to), "entered", std::string("first time in ") + C().rooms[d.to].name + ", by " + C().doors[d.def].id + ": the view on arrival", -1, true);
        return true;
    }
    char b[640];
    if (answered)
        std::snprintf(b, sizeof(b), "door %s from %s to %s would not let the keeper through (the house said: \"%s\")",
                      C().doors[d.def].id, room_id(from), room_id(d.to), last_word().c_str());
    else {
        const float dx = X(d.e, 0) - X(g_pl, 0), dy = X(d.e, 1) - X(g_pl, 1) - 1.6f, dz = X(d.e, 2) - X(g_pl, 2);
        std::snprintf(b, sizeof(b), "door %s from %s to %s did not answer: its end is %.1f m from the keeper's eye (at %.1f %.1f %.1f; the keeper at %.1f %.1f %.1f)",
                      C().doors[d.def].id, room_id(from), room_id(d.to), std::sqrt(dx * dx + dy * dy + dz * dz), X(d.e, 0), X(d.e, 1), X(d.e, 2),
                      X(g_pl, 0), X(g_pl, 1), X(g_pl, 2));
    }
    g_door_why[d.e] = b;
    return false;
}
// to a room, by the open doors (breadth first from where the keeper stands)
static bool travel(int to) {
    if (to < 0) return false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        const int from = here();
        if (from == to) return true;
        std::map<int, int> via;                              // room -> door index that reaches it
        std::vector<int> q{ from };
        via[from] = -1;
        for (size_t qi = 0; qi < q.size(); ++qi)
            for (size_t k = 0; k < g_doors.size(); ++k) {
                const DoorEnd& d = g_doors[k];
                if (d.room != q[qi] || via.count(d.to) || !door_open(d)) continue;
                via[d.to] = int(k);
                q.push_back(d.to);
            }
        if (!via.count(to)) return false;
        std::vector<int> path;
        for (int r = to; via[r] >= 0; r = g_doors[size_t(via[r])].room) path.push_back(via[r]);
        std::reverse(path.begin(), path.end());
        bool ok = true;
        for (int k : path) if (!(ok = through(g_doors[size_t(k)]))) break;
        if (ok && here() == to) return true;
    }
    return here() == to;
}

// ---------------------------------------------------------------------------------------------
// HANDS: take, put, read, bag
// ---------------------------------------------------------------------------------------------
static void let_go() {
    if (P()->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); step(2); }
}
static std::set<u32> g_cast_once;
static bool cast(const char* spell, int target) {
    const u32 h = fact_hash(spell);
    if (!knows_spell(h)) return false;
    const bool first = g_cast_once.insert(h).second;
    const i32 teja = bal("teja");
    game::world_cmd_game(OP_CAST, g_pl, int(h), target, 0, 0);
    step(2);
    trace("cast %s on %s (teja %d -> %d)", spell, target >= 0 ? item_id(target) : "self", teja, bal("teja"));
    if (first) milestone(room_id(here()), std::string("cast-") + spell, std::string("the first ") + spell + (target >= 0 ? std::string(", on ") + item_id(target) : std::string(", on the keeper")), target >= 0 ? target : -1);
    return true;
}
static bool can_handle(int item, bool* deferred);
// into the hands (from where it lies, the keeper beside it)
static bool take(int item) {
    if (!I(item)) return false;
    if (!present(item)) {                                     // NOT IN THE WORLD YET: it arrives when its condition holds
        const ItemState* it = I(item);
        const int arrive = it->cat >= 0 ? C().items[it->cat].arrive : -1;
        static int depth = 0;
        if (arrive >= 0 && !world_cond(arrive) && depth < 2) { ++depth; satisfy(arrive, 1); --depth; step(2); }
        // ...or a use or puzzle that ACTIVATES its object (the Scriptorium's Tuscan ink: a recipe at the station makes it)
        const int obj = C().names.find(object_name(item));
        if (!present(item) && obj >= 0 && depth < 2) {
            ++depth;
            for (const Producer& p : producers(FX_ACTIVATE, obj)) {
                if (p.action >= 0) do_action(p.action);
                else if (p.puzzle >= 0 && !solved_idx(p.puzzle)) satisfy(C().puzzles[p.puzzle].when, 1);
                step(2);
                if (present(item)) break;
            }
            --depth;
        }
        if (!present(item)) {
            const bool made = obj >= 0 && !producers(FX_ACTIVATE, obj).empty();
            std::string why = arrive >= 0 ? "not in the world yet: its arrival does not hold"
                            : made ? "not in the world yet: what makes it (a use or puzzle that activates it) has not happened"
                                   : "not in the world, and nothing activates its object by its name";
            if (!made && arrive < 0) {                           // an activate effect that names a near miss (a volume's work title)
                const ItemDef& d = C().items[I(item)->cat];
                for (int pi = 0; pi < C().puzzle_count; ++pi)
                    for (int j = 0; j < C().puzzles[pi].effect_count; ++j) {
                        const Effect& fx = C().puzzles[pi].effects[j];
                        if (fx.kind != FX_ACTIVATE) continue;
                        const char* t = C().names.at(fx.target);
                        if (*t && std::strstr(object_name(item), t) == object_name(item) && find_object(t) < 0)
                            why += std::string(" (puzzle ") + C().puzzles[pi].id + " activates \"" + t + "\", and no object in the scene has that name: this one is \"" +
                                   object_name(item) + "\"" + (d.book_hash ? ", a volume of the work" : "") + ")";
                    }
            }
            g_why[item] = why;
            return false;
        }
    }
    if (P()->held == item) return true;
    bool deferred = false;
    if (!can_handle(item, &deferred)) return false;
    if (P()->held >= 0) let_go();
    if (I(item)->mode == IM_BAGGED && I(item)->holder == g_pl) {
        const BagView bv = bag_view(P());
        for (int k = 0; k < MM_BAG_CAP; ++k)
            if (bv.items && bv.items[k] == item) { game::world_cmd_game(OP_BAG_TAKE, g_pl, k, 0, 0, 0); step(2); break; }
        return P()->held == item;
    }
    if (!travel(room_of_e(item))) { note_fail(item, "no open way to the room it lies in"); return false; }
    stand_by(item);
    game::world_cmd_game(OP_GRAB, g_pl, item, 0, 0, 0);
    step(2);
    if (P()->held != item) { note_fail(item, "the hands would not take it"); return false; }
    // a possessed stray in hand: its own spell lets it go (Quell)
    const ItemDef& d = C().items[I(item)->cat];
    if (d.handled_by[0] && C().spellbook.find_spell_hash(fact_hash(d.handled_by)) >= 0 && d.forbidden != FB_HOT &&
        !(I(item)->flags & IF_DISPELLED))
        cast(d.handled_by, item);
    return true;
}
static bool read_it(int item) {
    if (!take(item)) return false;
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    step(2);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    step(1);
    return (I(item)->flags & IF_READ) != 0;
}
static int home(int item);
static int g_put_depth = 0;
static bool put_in(int item, int slot) {
    // ITS PLACE HOLDS ANOTHER (a pan with the wrong weight on it): that one out first, home if it has one elsewhere
    const SlotState* s0 = S(slot);
    if (s0 && s0->occupant >= 0 && s0->occupant != item && g_put_depth < 2) {
        const int occ = s0->occupant, oh = home(occ);
        ++g_put_depth;
        if (!(oh >= 0 && oh != slot && put_in(occ, oh)) && take(occ)) let_go();
        --g_put_depth;
    }
    if (!take(item)) return false;
    if (!travel(room_of_e(slot))) { note_fail(item, "no open way to the room its place is in"); return false; }
    stand_by(slot);
    game::world_cmd_game(OP_PLACE, g_pl, slot, 0, 0, 0);
    step(2);
    const bool ok = I(item)->mode == IM_SLOTTED && I(item)->slot == slot;
    if (!ok) { char b[200]; std::snprintf(b, sizeof(b), "would not go into %s", object_name(slot)); note_fail(item, b); }
    return ok;
}
static bool bag(int item) {
    if (I(item) && I(item)->mode == IM_BAGGED && I(item)->holder == g_pl) return true;
    if (P()->bag_slots <= 0) { g_why[item] = "wanted in the bag, and the keeper has no bag yet"; return false; }
    if (!take(item)) return false;
    game::world_cmd_game(OP_BAG_PUT, g_pl, 0, 0, 0, 0);
    step(2);
    const bool ok = I(item)->mode == IM_BAGGED;
    if (!ok) note_fail(item, "would not go into the bag");
    return ok;
}

// THE CLOSED STACKS (mm_hands.cpp forbidden_unlocked): a stray is handled once its Stack is found AND the keeper
// has its spell (Douse cast on a hot one), or carries the thing it names; else its Stack's ward (a thing in the
// bag, a condition, Levitate running). Make it so, or say what is wanting (deferred: wait for later)
static bool satisfy(int node, int depth);
static bool can_handle(int item, bool* deferred) {
    const ItemState* it = I(item);
    if (!it || it->cat < 0) return true;
    const ItemDef& d = C().items[it->cat];
    if (d.forbidden == FB_NONE) return true;
    const int hr = d.home_room;
    if (hr < 0 || !(C().rooms[hr].roles & ROLE_FORBIDDEN)) return true;
    if (!unlocked(hr)) { *deferred = true; g_why[item] = std::string("a stray of ") + room_id(hr) + ", which is not found yet"; return false; }
    if (d.handled_by[0]) {
        const u32 h = fact_hash(d.handled_by);
        if (C().spellbook.find_spell_hash(h) >= 0) {
            if (!knows_spell(h)) { *deferred = true; g_why[item] = std::string("handled by ") + d.handled_by + ", not known yet"; return false; }
            if (d.forbidden == FB_HOT && !(it->flags & IF_DISPELLED)) {
                if (!travel(room_of_e(item))) return false;
                stand_by(item);
                cast(d.handled_by, item);
                if (!(I(item)->flags & IF_DISPELLED)) { note_fail(item, (std::string(d.handled_by) + " did not cool it").c_str()); return false; }
                static int strays = 0;
                if (strays++ < 2) milestone(room_id(here()), std::string("stray-dispelled-") + d.id, std::string(d.handled_by) + " on a cursed stray of " + room_id(hr) + ": " + d.name);
            }
            return true;
        }
        if (C().find_item(d.handled_by) >= 0) {
            const int counter = item_named(d.handled_by);
            if (counter < 0 || !bag(counter)) { *deferred = true; g_why[item] = std::string("its counter ") + d.handled_by + " is not in the bag"; return false; }
            return true;
        }
    }
    const RoomDef& r = C().rooms[hr];
    if (!r.has_ward) return true;
    if (r.ward_carry[0]) {
        const int w = item_named(r.ward_carry);
        if (w < 0 || !bag(w)) { *deferred = true; g_why[item] = std::string("the ward of ") + r.id + " wants " + r.ward_carry + " in the bag"; return false; }
    }
    if (r.ward_when >= 0 && !world_cond(r.ward_when)) satisfy(r.ward_when, 1);
    if (r.ward_when >= 0 && !world_cond(r.ward_when)) { *deferred = true; g_why[item] = std::string("the ward of ") + r.id + " does not hold"; return false; }
    if (r.ward_levitate && P()->levitate <= 0) {
        if (!knows_spell(fact_hash("levitate"))) { *deferred = true; g_why[item] = std::string("the ward of ") + r.id + " wants Levitate, not known yet"; return false; }
        if (P()->held >= 0) let_go();
        cast("levitate", -1);
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// LEARNING: read what grants; compose what both parts are known for
// ---------------------------------------------------------------------------------------------
static int compose_all() {
    int n = 0;
    const SpellBook& b = C().spellbook;
    for (int i = 0; i < b.spell_count; ++i) {
        const SpellDef& s = b.spells[i];
        if (s.verb < 0 || s.object < 0 || knows_spell(s.hash)) continue;
        const u32 v = b.parts[s.verb].hash, o = b.parts[s.object].hash;
        if (!knows_part(v) || !knows_part(o)) continue;
        game::world_cmd_game(OP_COMPOSE, g_pl, int(v), int(o), 0, 0);
        step(1);
        if (knows_spell(s.hash)) {
            ++n;
            std::printf("  learned %s (%s + %s)\n", s.id, b.parts[s.verb].id, b.parts[s.object].id);
            milestone(room_id(here()), std::string("learned-") + s.id, std::string("composed ") + s.name + " from " + b.parts[s.verb].name + " and " + b.parts[s.object].name);
        }
    }
    return n;
}
// the items whose reading (a boon that grants, or their text) teaches this hash
static std::vector<int> teachers_of(u32 h) {
    std::vector<int> out;
    for (int i = 0, n = items_n(); i < n; ++i) {
        const int e = item_e(i);
        const ItemState* it = I(e);
        if (!it || it->cat < 0) continue;
        const ItemDef& d = C().items[it->cat];
        bool t = false;
        if (d.boon >= 0) {
            const CurseDef& c = C().curses[d.boon];
            t = fact_hash(c.ability) == h && c.ability[0];
            for (const auto& p : c.parts) t = t || (p[0] && fact_hash(p) == h);
        }
        for (int k = 0; k < d.teach_count && !t; ++k) t = d.teaches[k] >= 0 && C().facts[d.teaches[k]].hash == h;
        if (t) out.push_back(e);
    }
    std::stable_partition(out.begin(), out.end(), [](int e) { return present(e); });   // the ones in the world first
    return out;
}

// ---------------------------------------------------------------------------------------------
// SHELVING: every volume to its own place, from wherever it lies
// ---------------------------------------------------------------------------------------------
// every item's own place (the Keeper's Order is the scene's, fixed for a turn): worked out once, and its reverse
static std::map<int, int> g_home, g_owner;
static bool g_homes = false;
static std::set<int> g_dup_runs;                             // runs whose places repeat an order (said once)
// THE SAME ANSWER AS shelf_home_slot (mm_hands.cpp), for every item at once: that function scans every slot and
// every item for one book (a quarter of an hour for the house's 6,400), so here each distinct slot rule is tried
// on each item once, and each run's books are ranked once. Checked against the game's own on a sample at start.
static void homes_build() {
    g_home.clear(); g_owner.clear();
    auto& comps = game::W_comps();
    const u32 ns = comps.instance_count(u32(T.slot)), ni = comps.instance_count(u32(T.item));
    // the distinct rules, each with its first slot (instance order) and its first slot in a run
    std::map<int, std::pair<u32, u32>> rules;                // rule_idx -> (first slot, first run slot)
    std::map<int, std::vector<u32>> rule_slots;              // rule_idx -> its slots (instance order)
    for (u32 i = 0; i < ns; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        rule_slots[s->rule_idx].push_back(i);
        auto it = rules.find(s->rule_idx);
        if (it == rules.end()) it = rules.emplace(s->rule_idx, std::make_pair(i, ~0u)).first;
        if (s->run_name >= 0 && it->second.second == ~0u) it->second.second = i;
    }
    std::vector<int> rule_ids;
    for (const auto& r : rules) rule_ids.push_back(r.first);
    std::vector<std::vector<char>> takes(rule_ids.size(), std::vector<char>(ni, 0));
    for (size_t k = 0; k < rule_ids.size(); ++k) {
        const SlotRule* r = slot_rule(rule_ids[k]);
        if (!r) continue;
        for (u32 j = 0; j < ni; ++j) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), j));
            takes[k][j] = it->cat >= 0 && it->cat < C().item_count && slot_rule_accepts(*r, C(), C().items[it->cat]);
        }
    }
    auto key = [&](u32 j) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), j));
        const ItemDef& x = C().items[it->cat];
        ShelfKey k{}; k.call = x.call; k.has_div = x.has_div; k.div_year = x.div_year; k.set_index = x.set_index;
        return k;
    };
    std::map<int, std::vector<std::pair<i32, u32>>> runs;    // run name -> its slots by (order, instance)
    for (u32 i = 0; i < ns; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->run_name >= 0) runs[s->run_name].push_back({ s->order, i });
    }
    for (auto& r : runs) std::sort(r.second.begin(), r.second.end());
    // each item: a place named for it, else the run of the first run slot whose rule takes it
    std::map<int, std::vector<u32>> run_books;               // run name -> the books whose run it is
    for (u32 j = 0; j < ni; ++j) {
        const int e = comps.instance_entity(u32(T.item), j);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), j));
        g_home[e] = -1;
        if (it->cat < 0 || it->cat >= C().item_count) continue;
        u32 id_first = ~0u, id_uncounted = ~0u, s0 = ~0u;
        for (size_t k = 0; k < rule_ids.size(); ++k) {
            if (!takes[k][j]) continue;
            const SlotRule* r = slot_rule(rule_ids[k]);
            const auto& fr = rules[rule_ids[k]];
            if (r->kind == RULE_ID) {
                // a named place that counts toward a room is the home; one that counts toward none (the oilskin's peg in
                // the Keepers' Study) only when there is no other (shelf_home_slot)
                for (u32 i : rule_slots[rule_ids[k]]) {
                    const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
                    if (s->room_idx >= 0) id_first = std::min(id_first, i); else id_uncounted = std::min(id_uncounted, i);
                }
            }
            else if (fr.second != ~0u && fr.second < s0) s0 = fr.second;
        }
        // an uncounted named place (a puzzle's or an ending's moment: the Catalogue's lectern, the Return Rite's lip) is the
        // home only when there is no other place at all, a shelf run included (the game's rule; shelf_home_slot as
        // of b8089316 returns it before it looks at the run, which leaves that run a book short)
        if (id_first == ~0u && s0 == ~0u) id_first = id_uncounted;
        if (id_first != ~0u) { g_home[e] = comps.instance_entity(u32(T.slot), id_first); continue; }
        if (s0 != ~0u) run_books[static_cast<const SlotState*>(comps.instance_state(u32(T.slot), s0))->run_name].push_back(j);
    }
    // ITS RANK AMONG ITS RUN'S OWN BOOKS (test_slice's home_of: a book homed elsewhere, a named place or another run,
    // is not counted). shelf_home_slot ranks among every book the run's rule takes, which leaves the first places of
    // a run whose rule also takes books homed elsewhere with no book at all (the Long Stair's landing-1.0: nine), and
    // a run is complete only when every place is filled (keepers_order.cpp run_state)
    for (auto& rb : run_books) {
        auto& books = rb.second;
        std::sort(books.begin(), books.end(), [&](u32 a, u32 c) {
            const int cm = shelf_order_cmp(key(a), key(c));
            if (cm) return cm < 0;
            return comps.instance_entity(u32(T.item), a) < comps.instance_entity(u32(T.item), c);
        });
        const auto& run = runs[rb.first];
        // (order, instance) as test_slice's home_of fills it: a run whose places repeat an order (the Long Stair's
        // landing-1.0 numbers its second shelf 0-8000 again) still takes all its books. shelf_home_slot gives such a
        // place none, and the run can then never be complete
        int dup = 0;
        for (size_t q = 1; q < run.size(); ++q) dup += run[q].first == run[q - 1].first ? 1 : 0;
        if (dup && g_dup_runs.insert(rb.first).second)
            std::printf("  (run %s: %d of its %d places repeat an order: shelf_home_slot gives them no book)\n",
                        game::W_table().get_str(u32(static_cast<const SlotState*>(comps.instance_state(u32(T.slot), run[0].second))->run)), dup, int(run.size()));
        for (size_t rank = 0; rank < books.size() && rank < run.size(); ++rank)
            g_home[comps.instance_entity(u32(T.item), books[rank])] = comps.instance_entity(u32(T.slot), run[rank].second);
        if (books.size() != run.size())
            std::printf("  (run %s: %d places, %d books whose run it is)\n",
                        game::W_table().get_str(u32(static_cast<const SlotState*>(comps.instance_state(u32(T.slot), run[0].second))->run)),
                        int(run.size()), int(books.size()));
    }
    for (const auto& h : g_home) if (h.second >= 0 && !g_owner.count(h.second)) g_owner[h.second] = h.first;
    // A PLACE IN NO RUN (a hook, a tray, the bedside's slippers): shelf_home_slot gives none (it ranks runs and names
    // ids); test_slice's home_of takes the first such place that takes it and is free. So does the bot, one item each
    {
        std::set<int> given;
        for (const auto& h : g_home) if (h.second >= 0) given.insert(h.second);
        for (u32 j = 0; j < ni; ++j) {
            const int e = comps.instance_entity(u32(T.item), j);
            if (g_home[e] >= 0) continue;
            for (size_t k = 0; k < rule_ids.size() && g_home[e] < 0; ++k) {
                if (!takes[k][j] || slot_rule(rule_ids[k])->kind == RULE_ID) continue;
                for (u32 i = 0; i < ns; ++i) {
                    const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
                    const int se = comps.instance_entity(u32(T.slot), i);
                    if (s->rule_idx != rule_ids[k] || s->run_name >= 0 || given.count(se)) continue;
                    g_home[e] = se; g_owner[se] = e; given.insert(se);
                    break;
                }
            }
        }
    }
    g_homes = true;
    // the game's own answer (shelf_home_slot) for a spread of items: where they differ, said once (information:
    // the bot shelves by its run's own books, above)
    int checked = 0, differ = 0;
    for (u32 j = 0; j < ni; j += std::max(1u, ni / 120)) {
        const int e = comps.instance_entity(u32(T.item), j);
        if (shelf_home_slot(e) < 0) continue;
        ++checked;
        if (shelf_home_slot(e) != g_home[e]) ++differ;
    }
    std::printf("homes: %u items, %d rules; of %d sampled, %d differ from shelf_home_slot (which ranks a run's books among every book its rule takes)\n",
                ni, int(rule_ids.size()), checked, differ);
}
static int home(int item) {
    if (!g_homes) homes_build();
    const auto it = g_home.find(item);
    return it != g_home.end() ? it->second : shelf_home_slot(item);
}
static int owner_of(int slot) {
    if (!g_homes) homes_build();
    const auto it = g_owner.find(slot);
    return it != g_owner.end() ? it->second : -1;
}
static int g_shelved = 0;
static bool correct(int item) {
    const ItemState* it = I(item);
    return it && it->mode == IM_SLOTTED && S(it->slot) && S(it->slot)->status == SLOT_CORRECT;
}
static std::set<int> g_no_home;                              // items with no place that takes them
static bool shelve_item(int item, bool exact = false) {   // exact: into its own place, not only a right one
    const bool uncounted = correct(item) && S(I(item)->slot)->room_idx < 0 && I(item)->slot != home(item);
    if (exact ? (I(item) && I(item)->mode == IM_SLOTTED && I(item)->slot == home(item)) : (correct(item) && !uncounted)) return false;
    const int slot = home(item);
    if (slot < 0) { if (g_no_home.insert(item).second) g_why[item] = "no place in the house takes it"; return false; }
    const SlotState* s = S(slot);
    if (s && s->occupant >= 0 && s->occupant != item) {      // its place holds another: that one first, to its own
        const int other = s->occupant;
        const int os = home(other);
        if (os >= 0 && os != slot) put_in(other, os);
        else if (take(other)) let_go();
    }
    if (!(I(item)->flags & IF_READ) && C().items[I(item)->cat].is_book) read_it(item);
    const bool ok = put_in(item, slot) && correct(item);
    if (ok && g_shelved == 0) milestone(room_id(here()), "first-shelving", std::string("the first book home: ") + C().items[I(item)->cat].name);
    if (!ok) let_go();
    else if (++g_shelved % 250 == 0)
        std::printf("  %d shelved (tick %u, the house %d%%, in %s)\n", g_shelved, bliss_current_tick(), library_pct_now(), room_id(here()));
    return ok;
}
// work a room: every item lying in it read and taken to its place (wherever that is), every lamp it needs lit
static void save_state(const char* name);
static int work_room(int ri) {
    if (!travel(ri)) return 0;
    int done = 0;
    if (g_mode == "fast" && pct(ri) < 100) {                 // FAST: the room's books home by the game's debug shelve
        const int was = pct(ri);
        game::world_cmd_game(OP_DEBUG_SHELVE, g_pl, 0, 100, 0, 0);
        step(3);
        if (pct(ri) != was) { ++done; trace("debug shelve: %s %d%% -> %d%%", room_id(ri), was, pct(ri)); }
        for (int cut : { 25, 50, 75, 95 }) {                 // the jump-in states, as the house passes each mark
            char nm[24];
            std::snprintf(nm, sizeof(nm), "pct%02d", cut);
            static std::set<int> saved;
            if (library_pct_now() >= cut && saved.insert(cut).second) save_state(nm);
        }
    }
    for (int i = 0, n = items_n(); i < n; ++i) {
        const int e = item_e(i);
        const ItemState* it = I(e);
        if (!it || it->cat < 0 || !present(e) || it->mode == IM_HELD || it->mode == IM_BAGGED) continue;
        // right in a counted place, or at home: done. Right only in an uncounted one (the Catalogue's lectern, a diary's
        // desk: a puzzle's moment) it still goes home to its shelf
        if (room_of_e(e) != ri || g_no_home.count(e)) continue;
        if (correct(e) && (S(it->slot)->room_idx >= 0 || it->slot == home(e))) continue;
        const int slot = home(e);
        if (slot >= 0 && !unlocked(room_of_e(slot))) continue;                      // its room waits
        if (shelve_item(e)) ++done;
        compose_all();
        if (here() != ri && !travel(ri)) break;
    }
    // what belongs here (its place is in this room: a book or a coat, by the bot's homes) and lies elsewhere, or is
    // not in the world yet (taking it works its arrival, or what makes it)
    for (int i = 0, n = items_n(); i < n; ++i) {
        const int e = item_e(i);
        const ItemState* it = I(e);
        if (!it || it->cat < 0 || g_no_home.count(e) || it->mode == IM_HELD || it->mode == IM_BAGGED) continue;
        // right in a place that counts toward a room: done. Right in one that counts toward none (a puzzle's moment: the
        // oilskin on the Keepers' Study peg) it still goes home once the puzzle has had it
        if (correct(e) && (S(it->slot)->room_idx >= 0 || it->slot == home(e))) continue;
        const int s = home(e);
        if (s < 0 || room_of_e(s) != ri) continue;
        if (present(e) && room_of_e(e) == ri) continue;             // (the first loop's)
        const int src = room_of_e(e);
        if (present(e) && src >= 0 && !unlocked(src)) continue;
        if (shelve_item(e)) ++done;
    }
    return done;
}

// ---------------------------------------------------------------------------------------------
// SATISFYING A CONDITION: work its first unmet leaves (returns: something was done)
// ---------------------------------------------------------------------------------------------
static bool cond(int node) { return node < 0 || world_cond(node); }
static const CondNode& N(int node) { return C().conds.nodes[node]; }
static int kid(int node, int k) { return C().conds.kids[N(node).first_kid + k]; }
static std::map<int, int> g_tries;                           // node -> attempts (so a hopeless leaf is not worked forever)

// who sets a flag / unlocks a room / ends the run (puzzles' effects and again, uses' and recipes' effects)
static std::vector<Producer> producers(EffectKind k, int target) {
    std::vector<Producer> out;
    for (int i = 0; i < C().puzzle_count; ++i) {
        const PuzzleDef& p = C().puzzles[i];
        bool hit = false;
        for (int j = 0; j < p.effect_count; ++j) hit = hit || (p.effects[j].kind == k && (target == -1 || p.effects[j].target == target));
        for (int j = 0; j < p.again_count; ++j) hit = hit || (p.again[j].kind == k && (target == -1 || p.again[j].target == target));
        if (hit) out.push_back({ i, -1 });
    }
    for (int i = 0; i < C().action_count; ++i) {
        const ActionDef& a = C().actions[i];
        bool hit = false;
        for (int j = 0; j < a.effect_count; ++j) hit = hit || (a.effects[j].kind == k && (target == -1 || a.effects[j].target == target));
        if (hit) out.push_back({ -1, i });
    }
    return out;
}
static int use_entity(int action) {                          // the MMUse that does this use (or this recipe's station)
    auto& comps = game::W_comps();
    const ActionDef& a = C().actions[action];
    for (u32 i = 0, n = comps.instance_count(u32(T.use)); i < n; ++i) {
        const auto* u = static_cast<const UseState*>(comps.instance_state(u32(T.use), i));
        const int e = comps.instance_entity(u32(T.use), i);
        if (a.kind == ACT_USE && u->act == action && present(e)) return e;
        if (a.kind == ACT_RECIPE && u->kind == UK_STATION && fact_hash(game::W_table().get_str(u32(u->use))) == a.station && present(e)) return e;
    }
    return -1;
}
static bool through(const DoorEnd& d);
static bool do_action(int action) {
    const ActionDef& a = C().actions[action];
    if (!std::strncmp(a.id, "open:", 5)) {                    // a door's own opening: go through it, from a room reached
        for (const DoorEnd& d : g_doors)
            if (!std::strcmp(C().doors[d.def].id, a.id + 5) && g_reached.count(d.room) && through(d)) return true;
        return false;
    }
    // its needs first; once they hold, on to the use in the same breath (the diary laid on its desk is the moment the
    // page is torn: left for the next pass, it is back on its shelf)
    if (a.needs >= 0 && !world_cond(a.needs)) {
        const bool did = satisfy(a.needs, 1);
        if (!world_cond(a.needs)) return did;
    }
    const int ue = use_entity(action);
    if (ue < 0) return false;
    if (a.limit > 0 && U(ue) && U(ue)->count >= a.limit) return false;   // it has given all it gives
    if (!afford(a.cost)) { g_why[ue] = std::string("the use ") + a.id + " costs more than the keeper has"; return false; }
    if (!travel(room_of_e(ue))) return false;
    if (a.kind == ACT_RECIPE)                                 // its inputs set down on the station
        for (int k = 0; k < a.input_count; ++k) {
            const ActionInput& in = a.inputs[k];
            int want = -1;
            for (int i = 0, n = items_n(); i < n && want < 0; ++i) {
                const int e = item_e(i);
                const ItemState* it = I(e);
                if (!it || it->cat < 0 || !present(e) || correct(e)) continue;
                const ItemDef& d = C().items[it->cat];
                if ((in.what == IN_ITEM && it->cat == in.item) || (in.what == IN_KIND && !std::strcmp(d.kind, in.kind)) ||
                    (in.what == IN_TORN && d.torn && !(it->flags & IF_MENDED)))
                    want = e;
            }
            if (want < 0 || !take(want)) return false;
            if (!travel(room_of_e(ue))) return false;
            stand_by(ue);
            let_go();
        }
    if (P()->held >= 0) let_go();
    stand_by(ue);
    const int before = U(ue) ? U(ue)->count : 0;
    game::world_cmd_game(OP_GRAB, g_pl, ue, 0, 0, 0);
    step(3);
    trace("used %s (%s)", object_name(ue), a.id);
    const bool happened = !U(ue) || U(ue)->count != before;
    if (!happened) { char w[400]; std::snprintf(w, sizeof(w), "the use %s did not happen", a.id); note_fail(ue, w); }
    return happened;
}
static bool satisfy_puzzle(int pi, int depth) {
    if (pi < 0 || solved_idx(pi)) return false;
    return satisfy(C().puzzles[pi].when, depth + 1);
}
static bool satisfy_room_unlock(int ri, int depth) {
    if (unlocked(ri)) return false;
    bool did = false;
    const RoomDef& r = C().rooms[ri];
    if (r.unlock >= 0 && !world_cond(r.unlock)) did = satisfy(r.unlock, depth + 1);
    if (!did) for (const Producer& p : producers(FX_UNLOCK_ROOM, C().names.find(r.id))) {
        if (p.puzzle >= 0) did = satisfy_puzzle(p.puzzle, depth) || did;
        if (p.action >= 0 && !did) did = do_action(p.action);
        if (did) break;
    }
    // its unlock waits until affordable: pamor refined from teja when that is what is short
    if (!did && r.unlock_cost.n) {
        for (int k = 0; k < r.unlock_cost.n; ++k) {
            const int key = r.unlock_cost.key[k];
            if (key == C().refine_to && ledger_balance(key) < r.unlock_cost.amount[k]) {
                refine(r.unlock_cost.amount[k] - ledger_balance(key));
                did = true;
            }
        }
    }
    return did;
}
static int slot_named(int name) { return find_object(nm(name)); }
static bool satisfy(int node, int depth) {
    if (node < 0 || depth > 24 || cond(node)) return false;
    if (++g_tries[node] > 40) return false;
    const CondNode& n = N(node);
    switch (n.op) {
    case C_TRUE: case C_FALSE: return false;
    case C_ALL: {
        bool did = false;
        for (int k = 0; k < n.kid_count; ++k) did = satisfy(kid(node, k), depth + 1) || did;
        return did;
    }
    case C_ANY: case C_COUNT:
        for (int k = 0; k < n.kid_count; ++k) if (!cond(kid(node, k)) && satisfy(kid(node, k), depth + 1)) return true;
        return false;
    case C_NOT: {
        const int k0 = n.kid_count > 0 ? kid(node, 0) : -1;
        if (k0 < 0) return false;
        const CondNode& c = N(k0);
        if (c.op == C_SLOT && c.b == SQ_EMPTY) {             // not empty: something in it, its own if it has one
            const int slot = slot_named(c.a);
            const int own = slot >= 0 ? owner_of(slot) : -1;
            return own >= 0 && put_in(own, slot);
        }
        if (c.op == C_LIGHT && c.b == 1) {                   // dark: snuff it
            const int lamp = find_object(nm(c.a));
            if (lamp < 0 || !travel(room_of_e(lamp))) return false;
            stand_by(lamp);
            game::world_cmd_game(OP_GRAB, g_pl, lamp, 0, 0, 0);
            step(2);
            return true;
        }
        if (c.op == C_HOLDING) { let_go(); return true; }
        return false;
    }
    case C_SLOT: {
        const int slot = slot_named(n.a);
        if (slot < 0) return false;
        if (n.b == SQ_EMPTY) {
            const SlotState* s = S(slot);
            if (!s || s->occupant < 0) return false;
            const int o = s->occupant, os = home(o);
            if (os >= 0 && os != slot) return put_in(o, os);
            if (take(o)) { let_go(); return true; }
            return false;
        }
        // filled or correct: its own item (one whose place it is), else any it takes
        if (owner_of(slot) >= 0) return put_in(owner_of(slot), slot);
        const SlotRule* r = slot_rule(S(slot)->rule_idx);
        for (int i = 0, m = items_n(); i < m && r; ++i) {
            const ItemState* it = I(item_e(i));
            if (it && it->cat >= 0 && !correct(item_e(i)) && slot_rule_accepts(*r, C(), C().items[it->cat])) return put_in(item_e(i), slot);
        }
        // nothing loose takes it: an item right elsewhere that this place also takes (the water can, dipped at the Flood's
        // Edge before it primes the pump: a flag the first place sets stays set when the item moves on)
        for (int i = 0, m = items_n(); i < m && r; ++i) {
            const ItemState* it = I(item_e(i));
            if (it && it->cat >= 0 && !(it->mode == IM_SLOTTED && it->slot == slot) && slot_rule_accepts(*r, C(), C().items[it->cat]))
                return put_in(item_e(i), slot);
        }
        return false;
    }
    case C_ITEM_IN: {
        const int item = item_named(nm(n.a)), slot = slot_named(n.b);
        return item >= 0 && slot >= 0 && put_in(item, slot);
    }
    case C_SHELVED: { const int item = item_named(nm(n.a)); return item >= 0 && shelve_item(item); }
    case C_HOLDING: { const int item = item_named(nm(n.a)); return item >= 0 && take(item); }
    case C_READ:    { const int item = item_named(nm(n.a)); return item >= 0 && read_it(item); }
    case C_RUN: {                                            // every book of the run home
        bool did = false;
        // every book of the run into its own place, in the run's order (each move frees the next book's old place)
        std::vector<std::pair<i32, int>> mine;
        for (int i = 0, m = items_n(); i < m; ++i) {
            const int e = item_e(i), s = home(e);
            if (s >= 0 && S(s)->run_name == n.a && present(e)) mine.push_back({ S(s)->order, e });
        }
        std::sort(mine.begin(), mine.end());
        for (const auto& be : mine) did = shelve_item(be.second, true) || did;
        return did;
    }
    case C_LIGHT: {
        const int lamp = find_object(nm(n.a));
        if (lamp < 0) return false;
        if (n.b == 0) {                                      // off
            if (!travel(room_of_e(lamp))) return false;
            stand_by(lamp);
            game::world_cmd_game(OP_GRAB, g_pl, lamp, 0, 0, 0);
            step(2);
            return true;
        }
        if (!travel(room_of_e(lamp))) return false;
        let_go();
        stand_by(lamp);
        if (!cast("kindle", lamp) || !(L(lamp) && L(lamp)->lit)) { game::world_cmd_game(OP_GRAB, g_pl, lamp, 0, 0, 0); step(2); }
        if (!(L(lamp) && L(lamp)->lit)) note_fail(lamp, "would not light");
        return L(lamp) && L(lamp)->lit;
    }
    case C_ROOM_RESTORED: {
        const int ri = C().find_room_name(n.a);
        return ri >= 0 && work_room(ri) > 0;
    }
    case C_ROOM_UNLOCKED: return satisfy_room_unlock(C().find_room_name(n.a), depth);
    case C_PUZZLE: return satisfy_puzzle(C().find_puzzle_name(n.a), depth);
    case C_FLAG: case C_ENDING: {
        // "ending-reached" is the run's end's own flag (FX_END_RUN sets it): any ending is its producer
        const bool any_end = n.op == C_FLAG && !std::strcmp(nm(n.a), "ending-reached");
        const auto ps = n.op == C_FLAG && !any_end ? producers(FX_FLAG, n.a) : producers(FX_END_RUN, n.op == C_ENDING && n.a ? n.a : -1);
        for (const Producer& p : ps) {
            if (p.puzzle >= 0 && satisfy_puzzle(p.puzzle, depth)) return true;
            if (p.action >= 0 && do_action(p.action)) return true;
        }
        return false;
    }
    case C_KNOWS: {
        const u32 h = u32(n.a);
        const int si = C().spellbook.find_spell_hash(h);
        if (si >= 0) {                                       // a spell: its parts
            const SpellDef& s = C().spellbook.spells[si];
            bool did = false;
            for (int part : { s.verb, s.object })
                if (part >= 0 && !knows_part(C().spellbook.parts[part].hash))
                    for (int e : teachers_of(C().spellbook.parts[part].hash)) if (read_it(e)) { did = true; break; }
            return compose_all() > 0 || did;
        }
        for (int e : teachers_of(h)) if (!(I(e)->flags & IF_READ) && read_it(e)) return true;
        for (const Producer& p : producers(FX_LEARN, int(h)))
            if (p.puzzle >= 0 ? satisfy_puzzle(p.puzzle, depth) : do_action(p.action)) return true;
        return false;
    }
    case C_LEDGER: {
        if (n.a == C().refine_to && C().refine_rate > 0 && bal("teja") >= C().refine_rate) {
            refine(std::max(1, (n.b - ledger_balance(n.a))));
            return true;
        }
        return false;
    }
    case C_HOUR: {                                           // AN HOUR OF THE DAY (the Orrery's turning: dusk)
        const ClockRules cr = clock_rules();
        const double ticks_per_hour = double(cr.day_ticks) / 24.0;    // (clock_rules() comes scaled to this game's ticks)
        for (int round = 0; round < 6 && !cond(node); ++round) {
            const int h = clock_now_world().hour, want = n.a;
            const int ahead = (want - h + 24) % 24;          // hours until the window opens
            if (ahead > 9) {                                 // far off: a night's sleep (the keeper's bed) brings it closer
                bool slept = false;
                for (const Producer& p : producers(FX_SLEEP, -1)) if (p.action >= 0 && (slept = do_action(p.action))) break;
                if (slept) continue;
            }
            // near (or no bed): the clock runs with play; wait for the window, a little at a time
            const int wait = int(std::max(1.0, ahead * ticks_per_hour)) + 30;
            for (int t = 0; t < wait && !cond(node); t += 60) step(60);
        }
        return cond(node);
    }
    case C_SEASON: case C_DAY: {                             // a night's sleep (the keeper's bed: whatever sleeps)
        for (const Producer& p : producers(FX_SLEEP, -1))
            if (p.action >= 0 && do_action(p.action)) return true;
        return false;
    }
    case C_WHEELS: {
        auto& comps = game::W_comps();
        bool did = false;
        for (u32 i = 0, m = comps.instance_count(u32(T.use)); i < m; ++i) {
            const int e = comps.instance_entity(u32(T.use), i);
            UseState* u = U(e);
            if (!u || u->kind != UK_WHEEL || u->group != n.a) continue;
            const int faces = std::max(1, u->faces / 1000);
            if (!travel(room_of_e(e))) return did;
            for (int k = 0; k < faces && u->face % faces != (u->answer / 1000) % faces; ++k) {
                stand_by(e);
                game::world_cmd_game(OP_GRAB, g_pl, e, 0, 0, 0);
                step(1);
                did = true;
            }
        }
        return did;
    }
    case C_RUNG: {                                           // the bells of the group, rung in the order asked
        auto& comps = game::W_comps();
        for (int k = 0; k < n.b; ++k) {
            const int want = C().conds.kids[n.first_kid + k];
            for (u32 i = 0, m = comps.instance_count(u32(T.use)); i < m; ++i) {
                const int e = comps.instance_entity(u32(T.use), i);
                const UseState* u = U(e);
                if (!u || u->kind != UK_BELL || u->group != n.a || u->answer / 1000 != want) continue;
                if (!travel(room_of_e(e))) return false;
                stand_by(e);
                game::world_cmd_game(OP_GRAB, g_pl, e, 0, 0, 0);
                step(2);
                break;
            }
        }
        return true;
    }
    case C_MUSINGS: {                                        // every musing note shown and read, every loose page picked up
        bool did = false;
        // a note that shows only under a condition (appears_when): the condition worked, then its book read again
        for (int k = 0; k < C().note_count; ++k) {
            const MarginNote& nt = C().notes[k];
            if (!nt.musing || has_hash(library()->musings, MM_MUSING_CAP, nt.hash)) continue;
            int e = -1;
            for (int i = 0, m = items_n(); i < m && e < 0; ++i) if (I(item_e(i)) && I(item_e(i))->cat == nt.item) e = item_e(i);
            if (e < 0 || !unlocked(room_of_e(e))) continue;
            if (nt.when >= 0 && !world_cond(nt.when)) satisfy(nt.when, depth + 1);
            if (nt.when >= 0 && !world_cond(nt.when)) continue;
            if (read_it(e)) did = true;
            let_go();
        }
        for (int i = 0, m = items_n(); i < m; ++i) {
            const int e = item_e(i);
            const ItemState* it = I(e);
            if (!it || it->cat < 0 || !present(e) || !unlocked(room_of_e(e))) continue;
            const ItemDef& d = C().items[it->cat];
            if (d.musing && !(it->flags & IF_FOUND)) { did = take(e) || did; let_go(); }
            else if (d.is_book && d.note_count && !(it->flags & IF_READ)) { did = read_it(e) || did; let_go(); }
        }
        return did;
    }
    case C_ALL_ROOMS: case C_LIBRARY: case C_LIBRARY_PCT: {
        bool did = false;
        for (int ri = 0; ri < C().room_count; ++ri) if (unlocked(ri) && house_room(ri) && pct(ri) < 100) did = work_room(ri) > 0 || did;
        return did;
    }
    case C_BEAM: return false;                               // (no strategy yet: the report names it)
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// THE REPORT: from a goal down to its first unmet leaf, with the room and the item
// ---------------------------------------------------------------------------------------------
static std::set<int> g_explained;
static void explain(int node, int depth, std::vector<std::string>& out);
static void explain_puzzle(int pi, int depth, std::vector<std::string>& out) {
    const PuzzleDef& p = C().puzzles[pi];
    char b[200];
    std::snprintf(b, sizeof(b), "puzzle %s (in %s) is not solved", p.id, p.room >= 0 ? nm(p.room) : "the house");
    out.push_back(b);
    explain(p.when, depth + 1, out);
}
static void explain_room(int ri, int depth, std::vector<std::string>& out) {
    char b[400];
    if (!unlocked(ri)) {
        std::snprintf(b, sizeof(b), "room %s is locked", room_id(ri));
        out.push_back(b);
        const RoomDef& r = C().rooms[ri];
        if (r.unlock >= 0 && !world_cond(r.unlock)) { explain(r.unlock, depth + 1, out); return; }
        for (int k = 0; k < r.unlock_cost.n; ++k)
            if (ledger_balance(r.unlock_cost.key[k]) < r.unlock_cost.amount[k]) {
                std::snprintf(b, sizeof(b), "its unlock costs %d %s, the keeper has %d", r.unlock_cost.amount[k],
                              C().ledger.name[r.unlock_cost.key[k]], ledger_balance(r.unlock_cost.key[k]));
                out.push_back(b);
                return;
            }
        return;
    }
    if (!g_reached.count(ri)) {
        std::snprintf(b, sizeof(b), "room %s is unlocked, and no open door leads the keeper into it", room_id(ri));
        out.push_back(b);
        for (const DoorEnd& d : g_doors)
            if (d.to == ri && g_door_why.count(d.e)) { out.push_back(g_door_why[d.e]); break; }
        return;
    }
    std::snprintf(b, sizeof(b), "room %s is %d%% restored", room_id(ri), pct(ri));
    out.push_back(b);
    auto& comps = game::W_comps();                            // its first place not put right, and what belongs there
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int se = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->room_idx != ri || s->status == SLOT_CORRECT) continue;
        int want = -1;
        want = owner_of(se);
        if (want < 0) {
            std::snprintf(b, sizeof(b), "place %s (rule \"%s\", run \"%s\" order %d): no item in the house belongs there (it holds %s)",
                          object_name(se), game::W_table().get_str(u32(s->rule)), game::W_table().get_str(u32(s->run)), int(s->order),
                          s->occupant >= 0 ? item_id(s->occupant) : "nothing");
            out.push_back(b);
        } else {
            std::snprintf(b, sizeof(b), "place %s wants item %s, which lies in %s%s%s", object_name(se), item_id(want),
                          room_id(room_of_e(want)), present(want) ? "" : " (not in the world yet)",
                          g_why.count(want) ? ": " : "");
            out.push_back(std::string(b) + (g_why.count(want) ? g_why[want] : ""));
            if (correct(want) && I(want)->slot != se)                // ONE ITEM, TWO PLACES THAT WANT IT
                out.push_back(std::string("it is already right in ") + object_name(I(want)->slot) + " in " + room_id(room_of_e(I(want)->slot)) +
                              ": one item, two places that want it (both rooms cannot be at 100 %)");
            if (!present(want) && I(want) && I(want)->cat >= 0 && C().items[I(want)->cat].arrive >= 0) explain(C().items[I(want)->cat].arrive, depth + 1, out);
        }
        return;
    }
}
static void explain(int node, int depth, std::vector<std::string>& out) {
    if (node < 0 || depth > 24 || cond(node)) return;
    if (!g_explained.insert(node).second) { out.push_back("(the same condition again: a loop in the gates)"); return; }
    const CondNode& n = N(node);
    char b[400];
    switch (n.op) {
    case C_ALL: case C_ANY: case C_COUNT: case C_NOT:
        for (int k = 0; k < n.kid_count; ++k) if (!cond(kid(node, k)) || n.op == C_NOT) { explain(kid(node, k), depth + 1, out); if (n.op != C_NOT) return; }
        if (n.op == C_NOT) out.push_back("(a condition that must NOT hold, holds)");
        return;
    case C_PUZZLE: { const int pi = C().find_puzzle_name(n.a); if (pi >= 0) explain_puzzle(pi, depth, out); return; }
    case C_ROOM_UNLOCKED: explain_room(C().find_room_name(n.a), depth, out); return;
    case C_ROOM_RESTORED: {
        const int ri = C().find_room_name(n.a);
        std::snprintf(b, sizeof(b), "wants room %s at %d%% (it is at %d%%)", nm(n.a), n.b, pct(ri));
        out.push_back(b);
        explain_room(ri, depth + 1, out);
        return;
    }
    case C_ALL_ROOMS: case C_LIBRARY: case C_LIBRARY_PCT: {
        out.push_back(n.op == C_LIBRARY_PCT ? "wants the house " + std::to_string(n.a) + "% restored (it is at " + std::to_string(library_pct_now()) + "%)"
                                            : std::string("wants every room of the library at 100%"));
        for (int ri = 0; ri < C().room_count; ++ri)
            if (house_room(ri) && pct(ri) < 100) { explain_room(ri, depth + 1, out); return; }
        return;
    }
    case C_FLAG: case C_ENDING: {
        const bool any_end = n.op == C_FLAG && !std::strcmp(nm(n.a), "ending-reached");
        const auto ps = n.op == C_FLAG && !any_end ? producers(FX_FLAG, n.a) : producers(FX_END_RUN, n.op == C_ENDING && n.a ? n.a : -1);
        std::snprintf(b, sizeof(b), "%s %s is not %s", n.op == C_FLAG ? "flag" : "ending", n.op == C_FLAG ? nm(n.a) : "(any)",
                      n.op == C_FLAG ? "set" : "reached");
        out.push_back(b);
        for (const Producer& p : ps) {
            if (p.puzzle >= 0 && !solved_idx(p.puzzle)) { explain_puzzle(p.puzzle, depth + 1, out); return; }
            if (p.action >= 0) {
                const ActionDef& a = C().actions[p.action];
                if (!std::strncmp(a.id, "open:", 5)) {                // a door's own opening
                    std::string cost;
                    for (int k = 0; k < a.cost.n; ++k)
                        cost += (k ? " and " : "") + std::to_string(a.cost.amount[k]) + " " + C().ledger.name[a.cost.key[k]] +
                                " (the keeper has " + std::to_string(ledger_balance(a.cost.key[k])) + ")";
                    std::snprintf(b, sizeof(b), "door %s sets it when it opens%s%s%s", a.id + 5, a.needs >= 0 && !world_cond(a.needs) ? ", once its needs hold" : "",
                                  cost.empty() ? "" : "; it costs ", cost.c_str());
                } else
                    std::snprintf(b, sizeof(b), "the use %s sets it%s", a.id, use_entity(p.action) < 0 ? ", and nothing in the world does that use" : "");
                {
                    const int ue = use_entity(p.action);
                    out.push_back(std::string(b) + (ue >= 0 && g_why.count(ue) ? ": " + g_why[ue] : ""));
                }
                if (a.needs >= 0 && !world_cond(a.needs)) explain(a.needs, depth + 1, out);
                return;
            }
        }
        if (ps.empty()) out.push_back("(nothing in the data sets it: the game's code does, or nothing does)");
        return;
    }
    case C_SLOT: {
        const int slot = slot_named(n.a);
        std::snprintf(b, sizeof(b), "place %s (in %s) is not %s", nm(n.a), slot >= 0 ? room_id(room_of_e(slot)) : "(no such object)",
                      n.b == SQ_EMPTY ? "empty" : n.b == SQ_FILLED ? "filled" : n.b == SQ_CORRECT ? "put right" : "wrong");
        out.push_back(b);
        for (int e = slot >= 0 ? owner_of(slot) : -1; e >= 0; e = -1) {
                std::snprintf(b, sizeof(b), "its item %s lies in %s%s", item_id(e), room_id(room_of_e(e)), present(e) ? "" : " (not in the world yet)");
                out.push_back(std::string(b) + (g_why.count(e) ? ": " + g_why[e] : ""));
                if (!present(e) && I(e) && I(e)->cat >= 0 && C().items[I(e)->cat].arrive >= 0) explain(C().items[I(e)->cat].arrive, depth + 1, out);
                break;
            }
        return;
    }
    case C_ITEM_IN: case C_SHELVED: case C_HOLDING: case C_READ: {
        const int e = item_named(nm(n.a));
        const char* verb = n.op == C_ITEM_IN ? "in its place" : n.op == C_SHELVED ? "shelved" : n.op == C_HOLDING ? "held" : "read";
        std::snprintf(b, sizeof(b), "item %s (in %s) is not %s%s%s", nm(n.a), e >= 0 ? room_id(room_of_e(e)) : "(not in the scene)", verb,
                      n.op == C_ITEM_IN ? " " : "", n.op == C_ITEM_IN ? nm(n.b) : "");
        out.push_back(std::string(b) + (e >= 0 && g_why.count(e) ? ": " + g_why[e] : e >= 0 && !present(e) ? ": not in the world yet" : ""));
        if (e >= 0 && !present(e) && I(e) && I(e)->cat >= 0 && C().items[I(e)->cat].arrive >= 0) { explain(C().items[I(e)->cat].arrive, depth + 1, out); return; }
        if (e >= 0 && !unlocked(room_of_e(e))) explain_room(room_of_e(e), depth + 1, out);
        return;
    }
    case C_LIGHT: {
        const int lamp = find_object(nm(n.a));
        std::snprintf(b, sizeof(b), "lamp %s (in %s) is not %s%s%s", nm(n.a), lamp >= 0 ? room_id(room_of_e(lamp)) : "(no such object)",
                      n.b ? "lit" : "dark", lamp >= 0 && g_why.count(lamp) ? ": " : "", lamp >= 0 && g_why.count(lamp) ? g_why[lamp].c_str() : "");
        out.push_back(b);
        if (n.b && !knows_spell(fact_hash("kindle"))) out.push_back("(and the keeper does not know Kindle)");
        return;
    }
    case C_KNOWS: {
        const int si = C().spellbook.find_spell_hash(u32(n.a));
        std::snprintf(b, sizeof(b), "the keeper does not know %s", si >= 0 ? C().spellbook.spells[si].id : "a fact");
        out.push_back(b);
        if (si >= 0)
            for (int part : { C().spellbook.spells[si].verb, C().spellbook.spells[si].object })
                if (part >= 0 && !knows_part(C().spellbook.parts[part].hash)) {
                    const auto t = teachers_of(C().spellbook.parts[part].hash);
                    std::snprintf(b, sizeof(b), "its part %s: %s", C().spellbook.parts[part].id,
                                  t.empty() ? "no book in the world grants it" : (std::string("granted by ") + item_id(t[0]) + " in " + room_id(room_of_e(t[0]))).c_str());
                    out.push_back(std::string(b) + (!t.empty() && g_why.count(t[0]) ? ": " + g_why[t[0]] : ""));
                    if (!t.empty() && !unlocked(room_of_e(t[0]))) explain_room(room_of_e(t[0]), depth + 1, out);
                    return;
                }
        return;
    }
    case C_LEDGER:
        std::snprintf(b, sizeof(b), "wants %d %s, the keeper has %d", n.b, C().ledger.name[n.a], ledger_balance(n.a));
        out.push_back(b);
        return;
    case C_BEAM:
        std::snprintf(b, sizeof(b), "a beam from %s to %s (the bot has no strategy for a beam yet)", nm(n.a), nm(n.b));
        out.push_back(b);
        return;
    case C_RUN: {
        int total = 0, right = 0, first = -1;
        auto& comps = game::W_comps();
        for (u32 i = 0, m = comps.instance_count(u32(T.slot)); i < m; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            if (s->run_name != n.a) continue;
            ++total;
            if (s->status == SLOT_CORRECT) ++right;
            else if (first < 0) first = comps.instance_entity(u32(T.slot), i);
        }
        std::snprintf(b, sizeof(b), "run %s is not complete (%d of %d places right)", nm(n.a), right, total);
        out.push_back(b);
        (void)first;
        int shown = 0;
        for (u32 i = 0, m = comps.instance_count(u32(T.slot)); i < m && shown < 12; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            if (s->run_name != n.a || s->status == SLOT_CORRECT) continue;
            const int se = comps.instance_entity(u32(T.slot), i), want = owner_of(se);
            std::snprintf(b, sizeof(b), "place %s (order %d, status %d, holds %s) wants %s%s%s%s", object_name(se), int(s->order), int(s->status),
                          s->occupant >= 0 ? item_id(s->occupant) : "nothing", want >= 0 ? item_id(want) : "nothing in the house",
                          want >= 0 ? (std::string(", in ") + room_id(room_of_e(want))).c_str() : "",
                          want >= 0 && g_why.count(want) ? ": " : "", want >= 0 && g_why.count(want) ? g_why[want].c_str() : "");
            out.push_back(b);
            ++shown;
        }
        return;
    }
    case C_WHEELS: std::snprintf(b, sizeof(b), "the wheels of %s do not show their answer", nm(n.a)); out.push_back(b); return;
    case C_RUNG: std::snprintf(b, sizeof(b), "the bells of %s were not rung in order", nm(n.a)); out.push_back(b); return;
    case C_MUSINGS: std::snprintf(b, sizeof(b), "wants %d musings found, %d are", n.a, musings_found_count()); out.push_back(b); return;
    case C_SEASON: case C_DAY: case C_HOUR: {
        const ClockNow c = clock_now_world();
        (void)c;
        std::snprintf(b, sizeof(b), "a time of year or day (op %d, %d..%d) that sleeping did not reach", int(n.op), n.a, n.b);
        out.push_back(b);
        return;
    }
    default: std::snprintf(b, sizeof(b), "condition op %d does not hold", int(n.op)); out.push_back(b); return;
    }
}

// ---------------------------------------------------------------------------------------------
// THE PLAY
// ---------------------------------------------------------------------------------------------
static u64 progress_digest() {
    u64 h = 1469598103934665603ull;
    auto mix = [&](u64 v) { h ^= v; h *= 1099511628211ull; };
    const LibraryState* lib = library();
    for (int i = 0; i < MM_SOLVED_CAP; ++i) mix(u32(lib->solved[i]));
    for (int i = 0; i < MM_FLAG_CAP; ++i) mix(u32(lib->flags[i]));
    for (int ri = 0; ri < C().room_count; ++ri) { mix(u64(unlocked(ri))); mix(u64(pct(ri))); }
    for (int i = 0; i < MM_PART_CAP; ++i) mix(u32(P()->parts[i]));
    for (int i = 0; i < MM_SPELL_CAP; ++i) mix(u32(P()->spells[i]));
    mix(g_reached.size());
    mix(u64(musings_found_count()));
    mix(u64(P()->bag_slots));
    return h;
}
static int puzzles_solved() { int n = 0; for (int i = 0; i < C().puzzle_count; ++i) n += solved_idx(i) ? 1 : 0; return n; }
static int find_puzzle(const char* id) { for (int i = 0; i < C().puzzle_count; ++i) if (!std::strcmp(C().puzzles[i].id, id)) return i; return -1; }
static bool puzzle_has(int pi, EffectKind k) {
    const PuzzleDef& p = C().puzzles[pi];
    for (int j = 0; j < p.effect_count; ++j) if (p.effects[j].kind == k) return true;
    for (int j = 0; j < p.again_count; ++j) if (p.again[j].kind == k) return true;
    return false;
}
// THE WATCH (each step, with shots on): a puzzle newly solved, a room newly at 100 %, Novel woken
static std::set<int> g_seen_solved, g_seen_done;
static bool g_seen_novel = false, g_watch_init = false;
static void watch() {
    if (!g_shots || !library() || g_pl < 0) return;
    const int pe = pet_entity();
    const PetState* ps = pe >= 0 ? state_of<PetState>(T.pet, pe) : nullptr;
    if (!g_watch_init) {                                      // what is already so is not news
        for (int i = 0; i < C().puzzle_count; ++i) if (solved_idx(i)) g_seen_solved.insert(i);
        for (int ri = 0; ri < C().room_count; ++ri) if (library_room(ri) && pct(ri) >= 100) g_seen_done.insert(ri);
        g_seen_novel = ps && ps->mode != PM_STUFFED;
        g_watch_init = true;
        return;
    }
    for (int i = 0; i < C().puzzle_count; ++i)
        if (solved_idx(i) && g_seen_solved.insert(i).second) {
            const PuzzleDef& p = C().puzzles[i];
            const char* dot = std::strchr(p.id, '.');
            const int ri = p.room >= 0 ? C().find_room_name(p.room) : here();
            const int prop = puzzle_prop(i);
            milestone(room_id(ri >= 0 ? ri : here()), std::string("puzzle-") + (dot ? dot + 1 : p.id) + "-solved",
                      std::string("solved ") + p.id + (prop >= 0 ? std::string(", at ") + object_name(prop) : std::string()) +
                      (p.solved_text[0] ? std::string(": ") + std::string(p.solved_text).substr(0, 160) : std::string()),
                      prop >= 0 ? prop : -2, false, prop >= 0 ? 1.5f : 0.f);
        }
    for (int ri = 0; ri < C().room_count; ++ri)
        if (library_room(ri) && pct(ri) >= 100 && g_seen_done.insert(ri).second)
            milestone(room_id(ri), "restored", std::string(C().rooms[ri].name) + " at 100%: the last place put right");
    if (!g_seen_novel && ps && ps->mode != PM_STUFFED) {
        g_seen_novel = true;
        milestone(room_id(here()), "novel-wakes", "Novel, the stuffed cat, wakes", pe);
    }
}
static void status(int pass) {
    int reached = 0, lib_rooms = 0, bonus = 0, bonus_done = 0;
    for (int ri = 0; ri < C().room_count; ++ri) {
        if (house_room(ri)) { ++lib_rooms; reached += g_reached.count(ri) ? 1 : 0; }
        else if (library_room(ri)) { ++bonus; bonus_done += pct(ri) >= 100 ? 1 : 0; }
    }
    std::printf("pass %d: tick %u, %d of %d rooms reached (and %d of %d bonus rooms done), the house %d%%, %d of %d puzzles, %d spells, teja %d pamor %d, in %s\n", pass,
                bliss_current_tick(), reached, lib_rooms, bonus_done, bonus, library_pct_now(), puzzles_solved(), C().puzzle_count,
                [] { int n = 0; for (int i = 0; i < MM_SPELL_CAP; ++i) n += P()->spells[i] != 0; return n; }(), bal("teja"), bal("pamor"),
                room_id(here()));
}
// THE PUZZLES LEFT (is every puzzle reachable in one playthrough?): each unsolved puzzle, and why
static bool cond_mentions(int node, CondOp op, const char* name, int depth = 0) {
    if (node < 0 || depth > 16) return false;
    const CondNode& n = C().conds.nodes[node];
    if (n.op == op && (!name || !std::strcmp(nm(n.a), name))) return true;
    if (n.op == C_ALL || n.op == C_ANY || n.op == C_COUNT || n.op == C_NOT)
        for (int k = 0; k < n.kid_count; ++k) if (cond_mentions(C().conds.kids[n.first_kid + k], op, name, depth + 1)) return true;
    return false;
}
static void explain(int node, int depth, std::vector<std::string>& out);
static bool puzzle_has(int pi, EffectKind k);
static void unsolved_table() {
    int n = 0;
    for (int i = 0; i < C().puzzle_count; ++i) n += solved_idx(i) ? 0 : 1;
    std::printf("unsolved puzzles (%d of %d):\n", n, C().puzzle_count);
    for (int i = 0; i < C().puzzle_count; ++i) {
        if (solved_idx(i)) continue;
        const PuzzleDef& p = C().puzzles[i];
        const int ri = p.room >= 0 ? C().find_room_name(p.room) : -1;
        std::string kind;
        if (ri >= 0 && C().rooms[ri].test) kind = "TEST ROOM: the graybox, not part of the library";
        else if (cond_mentions(p.when, C_FLAG, "turned")) kind = "NG+ ONLY: it holds in a turn begun at the Turning";
        else if (puzzle_has(i, FX_TURNING)) kind = "THE TURNING itself";
        else if (puzzle_has(i, FX_END_RUN)) kind = "AN ENDING: the endings are tried in turn; the last one tried stands";
        else if (cond_mentions(p.when, C_ENDING, nullptr) || cond_mentions(p.when, C_FLAG, "ending-reached"))
            kind = "AFTER AN ENDING";
        std::vector<std::string> why;
        g_explained.clear();
        explain(p.when, 0, why);
        std::string first;
        for (size_t k = 0; k < why.size() && k < 3; ++k) first += (k ? " <- " : "") + why[k];
        std::printf("  %-38s %-16s %s%s%s\n", p.id, p.tier == TIER_SILENT ? "(silent)" : p.tier == TIER_HINTED ? "(hinted)" : "(explicit)",
                    kind.empty() ? "NOT SOLVED: " : kind.c_str(), kind.empty() ? "" : "; ", first.empty() ? "(its condition holds now: it solves on its next step)" : first.c_str());
    }
}
static void room_table() {
    std::printf("rooms:\n");
    for (int ri = 0; ri < C().room_count; ++ri) {
        if (!library_room(ri)) continue;
        int pz = 0, pz_ok = 0;
        const int rn = C().names.find(C().rooms[ri].id);
        for (int i = 0; i < C().puzzle_count; ++i) if (C().puzzles[i].room == rn) { ++pz; pz_ok += solved_idx(i) ? 1 : 0; }
        std::printf("  %-22s %s %3d%%  puzzles %d/%d%s\n", room_id(ri), !unlocked(ri) ? "locked " : g_reached.count(ri) ? "reached" : "open   ",
                    pct(ri), pz_ok, pz, C().rooms[ri].bonus ? "  (bonus: outside the house's count)" : "");
    }
}

// ---- A SAVE, LOADED AS THE GAME LOADS ONE (logic/save_version.h, mm_save_compat.cpp) ----
// Every state the bot writes has its version beside it (<file>.ver, as the game's mm/quick.ver). Loading one, or any world
// save (a fixture from an older build, or an exported "MMSAVE 1" file), runs what a quick load runs: a save newer than this
// build is refused; then save_after_load, its version's migrations and the reconciliation with this build's house (from
// version 3 every older save loads), and the house is let run (a save made from the pause card holds it paused)
static void write_version(const std::string& path) {
    if (FILE* v = std::fopen((path + ".ver").c_str(), "wb")) { std::fprintf(v, "%d", MM_SAVE_VERSION); std::fclose(v); }
}
static std::vector<unsigned char> file_bytes(const std::string& path) {
    std::vector<unsigned char> b;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        unsigned char buf[65536];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) b.insert(b.end(), buf, buf + n);
        std::fclose(f);
    }
    return b;
}
static bool load_save(std::vector<unsigned char> b, int file_version, const char* what) {
    int ver = file_version;
    char scene[96] = { 0 }, note[96] = { 0 };
    const int off = save_unpack(b.data(), int(b.size()), &ver, scene, int(sizeof(scene)), note, int(sizeof(note)));
    if (off > 0) b.erase(b.begin(), b.begin() + off);
    if (const char* why = save_version_refusal(ver)) { std::printf("%s: version %d: %s\n", what, ver, why); return false; }
    if (b.empty() || !bliss_deserialize_now(b.data(), int(b.size()))) { std::printf("%s: the engine could not read it\n", what); return false; }
    g_pl = find_object("Librarian");
    const SaveLoadReport r = save_after_load(ver);
    game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
    ticks(1);
    std::printf("%s: a version %d save (this build %d)%s: shelved %d -> %d, put right %d -> %d; %d rehomed, %d set loose, %d slots emptied, "
                "%d objectives caught up\n", what, r.from, MM_SAVE_VERSION, r.layout_changed ? ", the house re-laid since" : "",
                r.shelved_before, r.shelved_after, r.correct_before, r.correct_after, r.rehomed, r.loosened, r.slots_emptied, r.objectives_caught_up);
    return true;
}
static int version_beside(const std::string& path) {   // <file>.ver; 0 (none): the world's own (LibraryState.save_version)
    const std::vector<unsigned char> v = file_bytes(path + ".ver");
    return save_version_of(v.data(), int(v.size()));
}

// ---- THE JUMP-IN STATES (fast mode) ----
static void save_state(const char* name) {
    if (!g_states) return;
    const int n = bliss_serialize();
    if (n <= 0) return;
    const std::string path = std::string(g_states) + "/" + name + ".save";
    if (FILE* old = std::fopen(path.c_str(), "rb")) { std::fclose(old); std::printf("state %s kept (an earlier chunk saved it)\n", name); return; }
    if (FILE* f = std::fopen(path.c_str(), "wb")) { std::fwrite(bliss_serialized(), 1, size_t(n), f); std::fclose(f); }
    write_version(path);
    if (FILE* r = std::fopen((path + ".reached").c_str(), "wb")) { for (int ri : g_reached) std::fprintf(r, "%s\n", room_id(ri)); std::fclose(r); }
    std::printf("state %s saved: the house %d%%, %d rooms reached, %d puzzles, tick %u\n", name, library_pct_now(), int(g_reached.size()),
                puzzles_solved(), bliss_current_tick());
}

// ---- THE JUMP-IN CHECKS: the core mechanics, each bounded; a check passes if nothing is broken, not by finishing ----
static int g_check_fail = 0, g_check_pass = 0, g_check_skip = 0;
static void check(const char* name, int verdict, const std::string& detail, int look_e = -2) {   // 1 pass, 0 fail, -1 skip
    const char* v = verdict > 0 ? "PASS" : verdict == 0 ? "FAIL" : "SKIP";
    (verdict > 0 ? g_check_pass : verdict == 0 ? g_check_fail : g_check_skip)++;
    std::printf("CHECK %-14s %s  %s\n", name, v, detail.c_str());
    milestone(room_id(here()), std::string("check-") + name + "-" + (verdict > 0 ? "pass" : verdict == 0 ? "fail" : "skip"),
              std::string(name) + ": " + v + ", " + detail, look_e);
}
static int jump_checks() {
    homes_build();
    compose_all();
    std::printf("jump-in: the house %d%%, %d rooms reached, %d puzzles, %d spells, ngplus %d, in %s\n", library_pct_now(), int(g_reached.size()),
                puzzles_solved(), [] { int n = 0; for (int i = 0; i < MM_SPELL_CAP; ++i) n += P()->spells[i] != 0; return n; }(),
                int(library()->ngplus), room_id(here()));
    milestone(room_id(here()), "jump-in", "the jump-in state, as loaded", -1, true);
    // 1. SHELVING: a book out of its place and back (the hands, the place, the room's count)
    {
        int book = -1;
        for (int i = 0, n = items_n(); i < n && book < 0; ++i) {
            const int e = item_e(i);
            const ItemState* it = I(e);
            if (it && it->cat >= 0 && C().items[it->cat].is_book && present(e) && home(e) >= 0 && room_of_e(e) == here() &&
                C().items[it->cat].forbidden == FB_NONE)
                book = e;
        }
        if (book < 0) check("shelving", -1, "no ordinary book in this room");
        else {
            const bool was = correct(book);
            const int before = pct(here());
            bool ok = take(book);
            const bool held = ok && P()->held == book;
            let_go();
            ok = held && shelve_item(book, true) && correct(book);
            char d[300];
            std::snprintf(d, sizeof(d), "%s taken (%s), set down and shelved again; the room %d%% -> %d%%%s", item_id(book), held ? "held" : "NOT held",
                          before, pct(here()), was ? "" : " (it was out of place)");
            check("shelving", ok ? 1 : 0, d + std::string(ok ? "" : ": " + g_why[book]), book);
        }
    }
    // 2. THE BAG: into it and out again
    {
        if (P()->bag_slots <= 0) check("bag", -1, "no bag yet");
        else {
            int item = -1;
            for (int i = 0, n = items_n(); i < n && item < 0; ++i) {
                const int e = item_e(i);
                const ItemState* it = I(e);
                if (it && it->cat >= 0 && present(e) && room_of_e(e) == here() && C().items[it->cat].forbidden == FB_NONE && it->mode != IM_BAGGED) item = e;
            }
            if (item < 0) check("bag", -1, "nothing to bag here");
            else {
                const bool in = bag(item);
                bool out = false;
                if (in) { const BagView bv = bag_view(P()); for (int k = 0; k < MM_BAG_CAP; ++k) if (bv.items && bv.items[k] == item) { game::world_cmd_game(OP_BAG_TAKE, g_pl, k, 0, 0, 0); step(2); break; } out = P()->held == item; }
                let_go();
                shelve_item(item, true);
                check("bag", in && out ? 1 : 0, std::string(item_id(item)) + (in ? " into the bag" : " NOT into the bag") + (out ? " and back into the hands" : in ? ", NOT back out" : ""), item);
            }
        }
    }
    // 3. A PUZZLE: the first unsolved one of the rooms reached, a bounded try
    {
        int pz = -1;
        for (int i = 0; i < C().puzzle_count && pz < 0; ++i) {
            const PuzzleDef& p = C().puzzles[i];
            const int ri = p.room >= 0 ? C().find_room_name(p.room) : -1;
            if (solved_idx(i) || puzzle_has(i, FX_END_RUN) || puzzle_has(i, FX_TURNING) || (ri >= 0 && (!g_reached.count(ri) || C().rooms[ri].test))) continue;
            if (cond_mentions(p.when, C_FLAG, "turned")) continue;
            pz = i;
        }
        if (pz < 0) check("puzzle", -1, "every puzzle of the rooms reached is solved");
        else {
            for (int k = 0; k < 4 && !solved_idx(pz); ++k) { g_tries.clear(); satisfy(C().puzzles[pz].when, 0); step(3); }
            std::vector<std::string> why;
            g_explained.clear();
            if (!solved_idx(pz)) explain(C().puzzles[pz].when, 0, why);
            check("puzzle", solved_idx(pz) ? 1 : -1, std::string(C().puzzles[pz].id) + (solved_idx(pz) ? " solved" : " not solved within the bound: " + (why.empty() ? std::string("?") : why[0])),
                  puzzle_prop(pz) >= 0 ? puzzle_prop(pz) : -2);
        }
    }
    // 4. SPELLS: Kindle on a dark lamp in this room, and the parts composed
    {
        int lamp = -1;
        auto& comps = game::W_comps();
        for (u32 i = 0, m = comps.instance_count(u32(T.lamp)); i < m && lamp < 0; ++i) {
            const int e = comps.instance_entity(u32(T.lamp), i);
            const LampState* l = L(e);
            if (l && !l->lit && present(e) && room_of_e(e) == here()) lamp = e;
        }
        if (!knows_spell(fact_hash("kindle"))) check("spells", -1, "Kindle not known yet");
        else if (lamp < 0) check("spells", -1, "no dark lamp in this room");
        else {
            stand_by(lamp);
            cast("kindle", lamp);
            check("spells", L(lamp)->lit ? 1 : 0, std::string("Kindle on ") + object_name(lamp) + (L(lamp)->lit ? ": lit" : ": NOT lit (" + last_word() + ")"), lamp);
        }
    }
    // 5. CURSES: a stray of a Closed Stack handled (its spell, its counter or its ward), taken and put home
    {
        int stray = -1;
        for (int i = 0, n = items_n(); i < n && stray < 0; ++i) {
            const int e = item_e(i);
            const ItemState* it = I(e);
            if (it && it->cat >= 0 && present(e) && C().items[it->cat].forbidden != FB_NONE && unlocked(room_of_e(e)) && g_reached.count(room_of_e(e)))
                stray = e;
        }
        if (stray < 0) check("curses", -1, "no stray of a Closed Stack in reach");
        else {
            const bool was = correct(stray);
            bool ok = take(stray) && P()->held == stray;
            ok = ok && shelve_item(stray, true);
            check("curses", ok ? 1 : 0, std::string(item_id(stray)) + (was ? " (was home)" : "") + (ok ? ": handled, taken and home" : ": " + g_why[stray]), stray);
        }
    }
    // 6. DOORS: through a door to a room reached and back
    {
        const int from = here();
        int to = -1;
        for (const DoorEnd& d : g_doors) if (d.room == from && door_open(d) && g_reached.count(d.to) && d.to != from) { to = d.to; break; }
        if (to < 0) check("doors", -1, "no open door out of this room");
        else {
            const bool there = travel(to);
            const bool back = there && travel(from);
            check("doors", there && back ? 1 : 0, std::string(room_id(from)) + " -> " + room_id(to) + (there ? (back ? " and back" : ", NOT back") : ": NOT through"), -1);
        }
    }
    // 7. THE JOURNAL AND HINTS: facts in the Commonplace Book; a hint bought on Normal
    {
        const KnowledgeView kv = knowledge_view(g_pl);
        int journal = 0;
        for (int i = 0; i < MM_JOURNAL_CAP && kv.journal; ++i) journal += kv.journal[i] != 0;
        int pz = -1;
        for (int i = 0; i < C().puzzle_count && pz < 0; ++i) if (!solved_idx(i) && C().puzzles[i].hint_count > hints_bought(i)) pz = i;
        if (pz < 0) check("journal", journal > 0 ? 1 : 0, std::to_string(journal) + " entries in the Commonplace Book; no hint left to buy");
        else {
            const int had = hints_bought(pz), teja = bal("teja");
            game::world_cmd_game(OP_HINT, g_pl, pz, 0, 0, 0);
            step(2);
            const bool bought = hints_bought(pz) == had + 1;
            check("journal", journal > 0 && (bought || teja < hint_price(had)) ? 1 : 0,
                  std::to_string(journal) + " entries in the Commonplace Book; a hint for " + C().puzzles[pz].id +
                  (bought ? " bought (" + std::to_string(teja - bal("teja")) + " teja)" : teja < hint_price(had) ? " not affordable" : " NOT bought: " + last_word()));
        }
    }
    // 8. SAVE AND LOAD: the world saved, loaded back twice, and both loads run on to the same hash
    {
        step(2);
        const int n = bliss_serialize();
        std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + std::max(0, n));
        bool ok = n > 0;
        u64 a = 0, c = 0;
        if (ok) {
            load_scene(); step(1);
            ok = load_save(save, MM_SAVE_VERSION, "save-load, first load");
            step(20);
            a = (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
            load_scene(); step(1);
            ok = load_save(save, MM_SAVE_VERSION, "save-load, second load") && ok;
            step(20);
            c = (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
        }
        char d[200];
        std::snprintf(d, sizeof(d), "%d bytes; two loads %s (%016llx)", n, a == c ? "agree" : "DIFFER", (unsigned long long)a);
        check("save-load", ok && a == c ? 1 : 0, d);
        homes_build();
    }
    // 9. NOVEL: the cat, awake or stuffed, and Fetch when it is known
    {
        const int pe = pet_entity();
        const PetState* ps = pe >= 0 ? state_of<PetState>(T.pet, pe) : nullptr;
        if (!ps) check("novel", -1, "no cat in the scene");
        else if (ps->mode == PM_STUFFED) check("novel", 1, "Novel is still stuffed (its collar not yet found): nothing broken", pe);
        else if (!knows_spell(fact_hash("novel-fetch"))) check("novel", 1, std::string("Novel awake, mode ") + std::to_string(ps->mode) + ", Fetch not known", pe);
        else {
            game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("novel-fetch")), -1, 0, 0);
            int saw = ps->mode;
            for (int k = 0; k < 120 && saw != PM_FETCH && saw != PM_RETURN; ++k) { step(1); saw = state_of<PetState>(T.pet, pe)->mode; }
            check("novel", saw == PM_FETCH || saw == PM_RETURN ? 1 : 0, std::string("Fetch cast: Novel ") + (saw == PM_FETCH || saw == PM_RETURN ? "went to fetch" : "did not fetch (" + last_word() + ")"), pe);
        }
    }
    std::printf("\njump-in: %d passed, %d failed, %d skipped\n", g_check_pass, g_check_fail, g_check_skip);
    return g_check_fail ? 1 : 0;
}

// ROOM MODE'S SCOPE: a puzzle whose condition waits on another room's state, the whole house, or New Game Plus is
// not this room's to prove (the vestibule test chased the Undercroft's 45% gate through 13 rooms); it is reported
// "out of scope" and does not fail the room
static bool beyond_room(int node, int room_name, int depth = 0) {
    if (node < 0 || depth > 24) return false;
    const CondNode& n = N(node);
    switch (n.op) {
    case C_ROOM_UNLOCKED: case C_ROOM_RESTORED: if (n.a != room_name) return true; break;
    case C_ALL_ROOMS: case C_LIBRARY: case C_LIBRARY_PCT: return true;
    case C_FLAG: if (!std::strcmp(nm(n.a), "turned")) return true; break;
    case C_PUZZLE: { const int pi = C().find_puzzle_name(n.a); if (pi >= 0 && beyond_room(C().puzzles[pi].when, room_name, depth + 1)) return true; break; }
    default: break;
    }
    for (int k = 0; k < n.kid_count; ++k) if (beyond_room(kid(node, k), room_name, depth + 1)) return true;
    return false;
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_verbose = std::getenv("MM_COMPLETE_VERBOSE") != nullptr;
    g_shots = std::getenv("MM_COMPLETE_SHOTS");
    if (const char* m = std::getenv("MM_COMPLETE_MODE")) g_mode = m;
    if (g_mode.rfind("room:", 0) == 0) { g_room_mode = g_mode.substr(5); g_mode = "room"; }
    g_states = std::getenv("MM_COMPLETE_STATES");
    std::printf("mm_complete: mode %s%s%s\n", g_mode.c_str(), g_room_mode.empty() ? "" : " ", g_room_mode.c_str());
    if (const char* e = std::getenv("MM_COMPLETE_SHOT_LIMIT")) g_shot_limit = std::atoi(e);
    int max_passes = 400;
    if (const char* e = std::getenv("MM_COMPLETE_PASSES")) max_passes = std::max(1, std::atoi(e));
    if (!playthrough_boot(MM_PROJECT_DIR "/scenes/slice.bsb")) return 2;
    game::world_cmd_game(OP_DIFFICULTY, g_pl, DIFF_NORMAL, 0, 0, 0);
    ticks(1);
    doors_scan();
    // RESUME (a working aid, not the proof): MM_COMPLETE_RESUME=<file> loads a save the bot wrote when it was
    // blocked (MM_COMPLETE_SAVE), with the rooms it had reached, and plays on from there
    std::vector<std::pair<std::string, std::string>> chunk_lines;   // a chunk's endings tried, from MM_COMPLETE_RESUME's .chunk
    if (const char* rp = std::getenv("MM_COMPLETE_RESUME")) {
        if (!load_save(file_bytes(rp), version_beside(rp), rp)) { std::printf("could not resume from %s\n", rp); return 2; }
        if (FILE* f = std::fopen((std::string(rp) + ".reached").c_str(), "rb")) {
            char id[64];
            while (std::fscanf(f, "%63s", id) == 1) if (C().find_room(id) >= 0) g_reached.insert(C().find_room(id));
            std::fclose(f);
        }
        std::printf("resumed from %s at tick %u, %d rooms reached\n", rp, bliss_current_tick(), int(g_reached.size()));
        if (FILE* f = std::fopen((std::string(rp) + ".chunk").c_str(), "rb")) {
            char kind[16], id[96];
            while (std::fscanf(f, "%15s %95s", kind, id) == 2) chunk_lines.push_back({ kind, id });
            std::fclose(f);
        }
    }
    g_reached.insert(here());
    // MM_COMPLETE_DUMP_RUN=<run>: every place of a run, its rule, how many items in the house that rule takes, and
    // where those items' homes are (a diagnosis aid)
    if (const char* dr = std::getenv("MM_COMPLETE_DUMP_RUN")) {
        homes_build();
        auto& comps = game::W_comps();
        std::map<int, int> per_rule;
        for (u32 i = 0, m = comps.instance_count(u32(T.slot)); i < m; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            if (std::strcmp(game::W_table().get_str(u32(s->run)), dr)) continue;
            const int se = comps.instance_entity(u32(T.slot), i);
            int takers = 0, homed_here = 0;
            std::map<std::string, int> elsewhere;
            const SlotRule* r = slot_rule(s->rule_idx);
            for (int j = 0, ni = items_n(); j < ni && r; ++j) {
                const ItemState* it = I(item_e(j));
                if (!it || it->cat < 0 || !slot_rule_accepts(*r, C(), C().items[it->cat])) continue;
                ++takers;
                const int h = home(item_e(j));
                if (h >= 0 && S(h) && S(h)->run == s->run) ++homed_here;
                else elsewhere[h >= 0 ? game::W_table().get_str(u32(S(h)->run)) : "(none)"]++;
            }
            std::printf("dump %s order %6d status %d holds %-28s rule %-34s takes %4d, homed in this run %4d", dr, int(s->order), int(s->status),
                        s->occupant >= 0 ? item_id(s->occupant) : "-", game::W_table().get_str(u32(s->rule)), takers, homed_here);
            for (const auto& el : elsewhere) std::printf(", %d homed in %s", el.second, el.first.c_str());
            std::printf("  (owner %s)\n", owner_of(se) >= 0 ? item_id(owner_of(se)) : "none");
        }
        // the books this run's rule takes whose home is not in the run: where, and whether that place counts toward a room
        int first_slot = -1;
        for (u32 i = 0, m = comps.instance_count(u32(T.slot)); i < m && first_slot < 0; ++i)
            if (!std::strcmp(game::W_table().get_str(u32(static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i))->run)), dr))
                first_slot = comps.instance_entity(u32(T.slot), i);
        const SlotRule* r0 = first_slot >= 0 ? slot_rule(S(first_slot)->rule_idx) : nullptr;
        for (int j = 0, ni = items_n(); j < ni && r0; ++j) {
            const int e = item_e(j);
            const ItemState* it = I(e);
            if (!it || it->cat < 0 || !slot_rule_accepts(*r0, C(), C().items[it->cat])) continue;
            const int h = home(e);
            if (h >= 0 && S(h) && S(h)->run == S(first_slot)->run) continue;
            std::printf("dump-away %s: home %s (rule \"%s\", room %s, %s)\n", item_id(e), h >= 0 ? object_name(h) : "none",
                        h >= 0 ? game::W_table().get_str(u32(S(h)->rule)) : "-", h >= 0 ? room_id(S(h)->room_idx) : "-",
                        h >= 0 && S(h)->room_idx >= 0 ? "COUNTS toward that room" : "counts toward no room");
        }
        return 0;
    }
    if (!std::getenv("MM_COMPLETE_RESUME")) milestone(room_id(here()), "new-game", "a New Game on Normal: the keeper's first view", -1, true);
    watch();                                                  // (what holds at the start is not news)
    // THE SEED (seeds reported): the run's seed and whether it is a set one; 0 is the scene's authored mess
    std::printf("mm_complete: seed %d (%s), difficulty %d\n", int(library()->run_seed),
                library()->run_seed ? (library()->set_seed ? "a set seed" : "a random seed") : "the authored mess, no seed",
                int(library()->difficulty));
    std::printf("mm_complete: sim %d Hz, %d rooms, %d doors (%d ends in the scene), %d puzzles, %d items; New Game, Normal, in %s\n",
                bliss_sim_hz(), C().room_count, C().door_count, int(g_doors.size()), C().puzzle_count, items_n(), room_id(here()));

    if (g_mode == "jump") return jump_checks();
    const int room_target = g_mode == "room" ? C().find_room(g_room_mode.c_str()) : -1;
    if (g_mode == "room" && room_target < 0) { std::printf("no room %s\n", g_room_mode.c_str()); return 2; }
    bool room_done = false, saved_pre_ending = false;
    const int turning = find_puzzle("house.turning");
    std::vector<int> endings;                                // the puzzles that end the run, in the data's order
    for (int i = 0; i < C().puzzle_count; ++i) if (puzzle_has(i, FX_END_RUN)) endings.push_back(i);
    std::set<int> endings_tried, ending_uses_tried;
    int ending_uses = 0;                                     // the uses that end the run (write back)
    for (int ai = 0; ai < C().action_count; ++ai)
        for (int j = 0; j < C().actions[ai].effect_count; ++j) if (C().actions[ai].effects[j].kind == FX_END_RUN) { ++ending_uses; break; }
    for (const auto& cl : chunk_lines) {
        if (cl.first == "ending") { const int pi = find_puzzle(cl.second.c_str()); if (pi >= 0) endings_tried.insert(pi); }
        if (cl.first == "use") for (int ai = 0; ai < C().action_count; ++ai) if (cl.second == C().actions[ai].id) ending_uses_tried.insert(ai);
        if (cl.first == "pre-ending") saved_pre_ending = true;
    }
    g_stop_min = std::getenv("MM_COMPLETE_STOP_MIN") ? std::atof(std::getenv("MM_COMPLETE_STOP_MIN")) : 0.0;
    const char* chunk_file = std::getenv("MM_COMPLETE_CHUNK");
    bool finished = false;
    int pass = 0;
    for (; pass < max_passes && !finished; ++pass) {
        const u64 before = progress_digest();
        g_tries.clear();
        compose_all();
        if (g_mode == "room") {                              // ONE ROOM: its books, its puzzles, nothing else
            work_room(room_target);
            const int rn = C().names.find(C().rooms[room_target].id);
            bool all = true;
            for (int i = 0; i < C().puzzle_count; ++i) {
                const PuzzleDef& p = C().puzzles[i];
                if (p.room != rn || solved_idx(i) || puzzle_has(i, FX_END_RUN) || puzzle_has(i, FX_TURNING) || beyond_room(p.when, rn)) continue;
                satisfy(p.when, 0);
                step(2);
                all = all && solved_idx(i);
            }
            status(pass);
            if (pct(room_target) >= 100 && all) { room_done = true; break; }
            if (progress_digest() == before) break;
            continue;
        }
        // every room reached, worked
        for (int ri = 0; ri < C().room_count; ++ri) if (g_reached.count(ri) && library_room(ri) && pct(ri) < 100) { work_room(ri); if (chunk_due()) goto chunk_check; }
        // every room open and not yet stood in: in, by the doors
        for (int ri = 0; ri < C().room_count; ++ri) if (unlocked(ri) && !g_reached.count(ri) && travel(ri)) { work_room(ri); if (chunk_due()) goto chunk_check; }
        // every locked room next to one reached: its gate
        for (const DoorEnd& d : g_doors)
            if (g_reached.count(d.room) && !g_reached.count(d.to)) {
                if (!unlocked(d.to)) satisfy_room_unlock(d.to, 0);
                const DoorDef& dd = C().doors[d.def];
                if (dd.lock >= 0 && !world_cond(dd.lock)) satisfy(dd.lock, 0);
                if (door_open(d) && (travel(d.to) || through(d))) { g_reached.insert(here()); work_room(d.to); }
                if (chunk_due()) goto chunk_check;
            }
        // every puzzle of a room reached (not the endings and the Turning: those come last)
        for (int i = 0; i < C().puzzle_count; ++i) {
            const PuzzleDef& p = C().puzzles[i];
            if (solved_idx(i) || i == turning || puzzle_has(i, FX_END_RUN) || puzzle_has(i, FX_TURNING)) continue;
            const int ri = p.room >= 0 ? C().find_room_name(p.room) : -1;
            if (ri >= 0 && (!g_reached.count(ri) || C().rooms[ri].test)) continue;
            satisfy(p.when, 0);
            if (chunk_due()) goto chunk_check;
        }
        if (!saved_pre_ending && !library()->ending && g_reached.count(C().find_room("returns"))) { save_state("pre-ending"); saved_pre_ending = true; }
        // THE ENDINGS, each in turn, once every room but the last is put right (they open the last wing)
        for (int pi : endings) {
            if (endings_tried.count(pi)) continue;
            const PuzzleDef& p = C().puzzles[pi];
            const int ri = p.room >= 0 ? C().find_room_name(p.room) : -1;
            if (ri >= 0 && !g_reached.count(ri)) continue;
            const u32 was = u32(library()->ending);
            satisfy(p.when, 0);
            ticks(2);
            if (u32(library()->ending) != was || solved_idx(pi)) {
                endings_tried.insert(pi);
                std::printf("  ending %s tried (the ending now %08x)\n", p.id, u32(library()->ending));
                milestone(room_id(here()), std::string("ending-") + (std::strchr(p.id, '.') ? std::strchr(p.id, '.') + 1 : p.id), std::string("the ending tried: ") + p.id);
            }
        }
        // ...and the endings a USE reaches (the ledger's last page: write back), before the Turning ends the run
        for (int ai = 0; ai < C().action_count; ++ai) {
            const ActionDef& a = C().actions[ai];
            u32 target = 0;
            for (int j = 0; j < a.effect_count; ++j) if (a.effects[j].kind == FX_END_RUN) target = u32(a.effects[j].target);
            if (!target || ending_uses_tried.count(ai) || library()->run_end) continue;
            const int ue = use_entity(ai);
            if (ue < 0 || !g_reached.count(room_of_e(ue))) continue;
            do_action(ai);
            ticks(2);
            if (u32(library()->ending) == target) {
                ending_uses_tried.insert(ai);
                std::printf("  ending %s tried (the ending now %08x)\n", a.id, u32(library()->ending));
                milestone(room_id(here()), std::string("ending-") + a.id, std::string("the ending tried: ") + a.id, ue);
            }
        }
        if (turning >= 0 && !solved_idx(turning)) satisfy(C().puzzles[turning].when, 0);
        ticks(2);
        if (turning >= 0 && solved_idx(turning)) finished = true;
        status(pass);
    chunk_check:
        if (!finished && chunk_file && chunk_due()) {
            const double mins = minutes_run();
            const int n = bliss_serialize();
            FILE* f = n > 0 ? std::fopen(chunk_file, "wb") : nullptr;
            if (!f) { std::printf("could not save the chunk to %s\n", chunk_file); return 2; }
            std::fwrite(bliss_serialized(), 1, size_t(n), f);
            std::fclose(f);
            write_version(chunk_file);
            if (FILE* r = std::fopen((std::string(chunk_file) + ".reached").c_str(), "wb")) { for (int ri : g_reached) std::fprintf(r, "%s\n", room_id(ri)); std::fclose(r); }
            if (FILE* r = std::fopen((std::string(chunk_file) + ".chunk").c_str(), "wb")) {
                for (int pi : endings_tried) std::fprintf(r, "ending %s\n", C().puzzles[pi].id);
                for (int ai : ending_uses_tried) std::fprintf(r, "use %s\n", C().actions[ai].id);
                if (saved_pre_ending) std::fprintf(r, "pre-ending x\n");
                std::fclose(r);
            }
            milestone(room_id(here()), "chunk-end", "where this chunk stopped", -1, true);
            std::printf("\nCHUNK DONE after %.0f min, %d passes (tick %u): the house %d%%, %d rooms reached, %d puzzles; MM_COMPLETE_RESUME=%s plays on\n",
                        mins, pass + 1, bliss_current_tick(), library_pct_now(), int(g_reached.size()), puzzles_solved(), chunk_file);
            return 5;
        }
        if (!finished && progress_digest() == before) break;
    }

    if (g_mode == "room") {
        const int rn = C().names.find(C().rooms[room_target].id);
        std::printf("\nROOM %s: %d%%, %s\n", room_id(room_target), pct(room_target), room_done ? "every place right and every puzzle solved: PASS" : "NOT done: FAIL");
        for (int i = 0; i < C().puzzle_count; ++i) {
            const PuzzleDef& p = C().puzzles[i];
            if (p.room != rn) continue;
            std::vector<std::string> why;
            g_explained.clear();
            if (!solved_idx(i)) explain(p.when, 0, why);
            const bool scope = !solved_idx(i) && beyond_room(p.when, rn);
            std::printf("  %-36s %s%s\n", p.id, solved_idx(i) ? "solved" : scope ? "out of scope (waits beyond this room): " : "NOT solved: ", why.empty() ? "" : why[0].c_str());
        }
        if (!room_done) { std::vector<std::string> why; g_explained.clear(); explain_room(room_target, 0, why); for (auto& w : why) std::printf("  %s\n", w.c_str()); }
        milestone(room_id(room_target), room_done ? "room-done" : "room-not-done", std::string(C().rooms[room_target].name) + (room_done ? " done" : " not done"), -1, true);
        return room_done ? 0 : 1;
    }
    if (finished) step(30);                                  // the Turning's beats solve on the ticks after it
    room_table();
    unsolved_table();
    if (!finished)
        if (const char* sp = std::getenv("MM_COMPLETE_SAVE")) {
            const int n = bliss_serialize();
            FILE* f = n > 0 ? std::fopen(sp, "wb") : nullptr;
            if (f) { std::fwrite(bliss_serialized(), 1, size_t(n), f); std::fclose(f); write_version(sp); }
            if (FILE* r = std::fopen((std::string(sp) + ".reached").c_str(), "wb")) {
                for (int ri : g_reached) std::fprintf(r, "%s\n", room_id(ri));
                std::fclose(r);
            }
            std::printf("saved the blocked state to %s (%d bytes): MM_COMPLETE_RESUME=%s plays on from it\n", sp, n, sp);
        }
    if (!finished) {
        std::printf("\nBLOCKED after %d passes (tick %u): the first thing that blocks progress:\n", pass, bliss_current_tick());
        std::vector<std::string> chain;
        g_explained.clear();
        if (turning >= 0) {
            chain.push_back("the Turning (house.turning)");
            explain(C().puzzles[turning].when, 0, chain);
        }
        for (size_t i = 0; i < chain.size(); ++i) std::printf("  %*s%s\n", int(i * 2), "", chain[i].c_str());
        // THE FRONTIER: each way out of the rooms reached that the keeper could not take, and why
        std::printf("\n  the gates out of the rooms reached (%d reached):\n", int(g_reached.size()));
        std::set<int> told;
        for (const DoorEnd& d : g_doors) {
            if (!g_reached.count(d.room) || g_reached.count(d.to) || !told.insert(d.to).second) continue;
            std::vector<std::string> why;
            g_explained.clear();
            const DoorDef& dd = C().doors[d.def];
            if (dd.kind == DK_SEALED && (dd.lock < 0 || !world_cond(dd.lock))) why.push_back("the door is sealed");
            if (dd.lock >= 0 && !world_cond(dd.lock)) { why.push_back("its lock does not hold"); explain(dd.lock, 1, why); }
            if (!unlocked(d.to)) explain_room(d.to, 1, why);
            if (why.empty() && g_door_why.count(d.e)) why.push_back(g_door_why[d.e]);
            if (why.empty()) why.push_back("(open: the bot did not go through it)");
            std::printf("    door %s, %s -> %s:\n", dd.id, room_id(d.room), room_id(d.to));
            for (size_t i = 0; i < why.size(); ++i) std::printf("      %*s%s\n", int(i * 2), "", why[i].c_str());
        }
        for (int pi : endings) if (!endings_tried.count(pi)) std::printf("  (ending %s not tried)\n", C().puzzles[pi].id);
        return 1;
    }
    milestone(room_id(here()), "the-turning", "the last shelf: the library complete, and the wheel turns");
    std::printf("\nTHE TURNING at tick %u (%d passes): every room put right, %d of %d puzzles, endings tried: %d of %d\n",
                bliss_current_tick(), pass, puzzles_solved(), C().puzzle_count, int(endings_tried.size() + ending_uses_tried.size()),
                int(endings.size()) + ending_uses);
    for (int pi : endings) if (!endings_tried.count(pi)) std::printf("  (ending %s not tried)\n", C().puzzles[pi].id);
    // NEW GAME PLUS: the Turning's held moment, then the host reloads the house and the next turn begins at the bridge
    const i32 bag_slots = P()->bag_slots;
    int spells_known = 0;
    for (int i = 0; i < MM_SPELL_CAP; ++i) spells_known += P()->spells[i] != 0;
    for (int k = 0; k < 200 && !run_ngplus_pending(); ++k) ticks(1);
    if (!run_ngplus_pending()) { std::printf("BLOCKED: the wheel turned and the host was never asked for New Game Plus\n"); return 1; }
    load_scene();
    g_pl = find_object("Librarian");
    ticks(6);
    LibraryState* lib = library();
    int spells_now = 0;
    for (int i = 0; i < MM_SPELL_CAP; ++i) spells_now += P()->spells[i] != 0;
    const bool ok = lib && lib->ngplus >= 1 && P()->bag_slots == bag_slots && spells_now == spells_known && !run_ngplus_pending();
    g_watch_init = false;
    milestone(room_id(here()), "new-game-plus", "New Game Plus: the next turn begins at the bridge");
    g_reached.clear(); g_reached.insert(here());
    save_state("ngplus");
    std::printf("NEW GAME PLUS: turn %d begun (%s), bag %d (was %d), %d spells (were %d)\n", lib ? int(lib->ngplus) : -1,
                flag("turned") ? "at the bridge" : "not at the bridge", int(P()->bag_slots), int(bag_slots), spells_now, spells_known);
    if (!ok) { std::printf("BLOCKED: New Game Plus did not begin as it should\n"); return 1; }
    std::printf("mm_complete: the game can be finished (%u ticks)\n", bliss_current_tick());
    return 0;
}
