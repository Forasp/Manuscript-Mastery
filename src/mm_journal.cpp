// THE JOURNAL'S CONTENTS (mm_menu_data.h): each room's page, the keeper's own words, what is new, and the leads
#include "mm_menu_data.h"

#include <cstring>

#include "../bliss/game/world_api.h"
#include "logic/keepers_book.h"
#include "mm_view.h"

namespace mm {

static KeepersBook g_book;

static bool solved_puzzle(int pi) {
    const LibraryState* lib = library();
    return lib && (u32(lib->solved_bits[pi >> 5]) >> (pi & 31) & 1u);
}
static bool puzzle_of_room(const PuzzleDef& z, int room) {
    const Catalog& cat = catalog();
    return z.room >= 0 && room >= 0 && room < cat.room_count && !std::strcmp(cat.names.at(z.room), cat.rooms[room].id);
}

int journal_rooms(int* out, int cap) {
    const Catalog& cat = catalog();
    int n = 0;
    for (int r = 0; r < cat.room_count && n < cap; ++r) if (!cat.rooms[r].test && room_seen(r)) out[n++] = r;
    return n;
}

static JournalLine read_line(u32 fact) {
    const Catalog& cat = catalog();
    const int fi = cat.find_fact_hash(fact);
    JournalLine l;
    l.kind = JL_READ;
    if (fi < 0) return l;
    char key[72];
    std::snprintf(key, sizeof(key), "jy.r.%s", cat.facts[fi].id);
    const char* t = cat.message_text(key, nullptr);
    l.text = t ? t : cat.facts[fi].hint;
    l.source = fact_source(fact);
    return l;
}

int journal_page(int pe, int room, JournalLine* out, int cap) {
    const Catalog& cat = catalog();
    const bool hard = difficulty_now() == DIFF_HARD;
    int n = 0;
    if (room < 0 || room >= cat.room_count) return 0;
    const auto add = [&](const JournalLine& l) { if (l.text && l.text[0] && n < cap) out[n++] = l; };
    if (!hard && room_seen(room))
        for (int k = 0; k < 8; ++k) {
            char key[64];
            std::snprintf(key, sizeof(key), "jy.d.%s.%d", cat.rooms[room].id, k);
            JournalLine l;
            l.text = cat.message_text(key, nullptr);
            if (!l.text) break;
            add(l);
        }
    const KnowledgeView kv = knowledge_view(pe);
    for (int i = 0; kv.journal && i < kv.journal_cap; ++i) {
        if (!kv.journal[i]) continue;
        const int fi = cat.find_fact_hash(u32(kv.journal[i]));
        if (fi >= 0 && cat.facts[fi].needed_in == room) add(read_line(u32(kv.journal[i])));
    }
    for (int pi = 0; !hard && pi < cat.puzzle_count; ++pi) {
        const PuzzleDef& z = cat.puzzles[pi];
        if (!puzzle_of_room(z, room)) continue;
        const int upto = hints_bought(pi) < z.step_count ? hints_bought(pi) : z.step_count;
        const Catalog::Look* L = cat.look_of(0, pi);
        for (int k = 0; k < upto; ++k) {
            JournalLine l;
            l.kind = solved_puzzle(pi) || step_done(pi, k, pe) ? JL_STEP_DONE : JL_STEP;
            l.text = z.step_line[k] >= 0 ? cat.text.data() + z.step_line[k] : "";
            l.puzzle = L && L->name[0] ? L->name : z.prompt_object >= 0 ? cat.names.at(z.prompt_object) : "";
            add(l);
        }
    }
    return n;
}
int journal_lore(int pe, JournalLine* out, int cap) {
    const Catalog& cat = catalog();
    const KnowledgeView kv = knowledge_view(pe);
    int n = 0;
    for (int i = 0; kv.journal && i < kv.journal_cap && n < cap; ++i) {
        if (!kv.journal[i]) continue;
        const int fi = cat.find_fact_hash(u32(kv.journal[i]));
        if (fi < 0) continue;
        const int r = cat.facts[fi].needed_in;
        if (r >= 0 && !cat.rooms[r].test && room_seen(r)) continue;
        const JournalLine l = read_line(u32(kv.journal[i]));
        if (l.text && l.text[0]) out[n++] = l;
    }
    return n;
}

// ---- what is new ----
static u32 page_print(int pe, int room) {
    static JournalLine lines[256];
    u32 h = 2166136261u;
    const auto fold = [&](const char* s) { for (; *s; ++s) h = (h ^ u8(*s)) * 16777619u; h = (h ^ 10u) * 16777619u; };
    const int n = journal_page(pe, room, lines, 256);
    for (int i = 0; i < n; ++i) fold(lines[i].text);          // (a step that gets done is no news: its words are the same)
    return n ? (h ? h : 1u) : 0u;
}
bool journal_new(int pe, int room) {
    if (room < 0 || room >= catalog().room_count) return false;
    const u32 h = page_print(pe, room);
    if (!h) return false;
    const auto it = g_book.pages.find(catalog().rooms[room].id);
    return it == g_book.pages.end() || it->second.seen != h;
}
void journal_seen(int pe, int room) {
    if (room >= 0 && room < catalog().room_count) g_book.pages[catalog().rooms[room].id].seen = page_print(pe, room);
}

// ---- the keeper's own words ----
int journal_note_max() { return KeepersBook::NOTE_MAX; }
const char* journal_note(int room) {
    if (room < 0 || room >= catalog().room_count) return "";
    const auto it = g_book.pages.find(catalog().rooms[room].id);
    return it == g_book.pages.end() ? "" : it->second.note.c_str();
}
void journal_note_set(int room, const char* text) {
    if (room >= 0 && room < catalog().room_count) g_book.pages[catalog().rooms[room].id].note = KeepersBook::fit(text);
}

// ---- leads ----
bool journal_leads_shown() { return difficulty_now() != DIFF_HARD; }
void journal_met(int puzzle) {
    if (puzzle >= 0 && puzzle < catalog().puzzle_count) g_book.met.insert(catalog().puzzles[puzzle].id);
}
// a lead stands under the room its thing stands in: the wall of one room's puzzle can be in the room before it
static int lead_room(const PuzzleDef& z) {
    const Catalog& cat = catalog();
    const int e = z.prompt_object >= 0 ? find_object(cat.names.at(z.prompt_object)) : -1;
    const int at = e >= 0 ? room_idx_at(world_pos(e)) : -1;
    if (at >= 0) return at;
    for (int r = 0; r < cat.room_count; ++r) if (puzzle_of_room(z, r)) return r;
    return -1;
}
int journal_leads(int pe, JournalLead* out, int cap) {
    const Catalog& cat = catalog();
    int n = 0;
    if (!journal_leads_shown()) return 0;
    for (int r = 0; r < cat.room_count; ++r)
        for (int pi = 0; pi < cat.puzzle_count && n < cap; ++pi) {
            const PuzzleDef& z = cat.puzzles[pi];
            if (lead_room(z) != r || !room_seen(r) || solved_puzzle(pi) || !puzzle_found(pi, pe)) continue;       // (a secret one: once it is found)
            if (!g_book.met.count(z.id) && hints_bought(pi) <= 0) continue;
            char key[64];
            std::snprintf(key, sizeof(key), "lead.%s", z.id);
            const char* name = cat.message_text(key, nullptr);                  // a name writing has passed for this list; none, not listed
            if (!name || !name[0]) continue;
            out[n].room = r;
            out[n++].name = name;
        }
    return n;
}
// is this object what the puzzle's condition asks about: a place, a set of wheels, a peal
static bool asks_about(int root, int name, int group, int depth = 0) {
    const CondPool& c = catalog().conds;
    if (root < 0 || root >= c.node_count || depth > 16) return false;
    const CondNode& n = c.nodes[root];
    if (n.op == C_SLOT) return name >= 0 && n.a == name;
    if (n.op == C_ITEM_IN) return name >= 0 && n.b == name;
    if (n.op == C_WHEELS || n.op == C_RUNG) return group >= 0 && n.a == group;
    if (n.op != C_ALL && n.op != C_ANY && n.op != C_NOT && n.op != C_COUNT) return false;
    for (int k = 0; k < n.kid_count; ++k) if (asks_about(c.kids[n.first_kid + k], name, group, depth + 1)) return true;
    return false;
}
static void tried(int e) {
    const Catalog& cat = catalog();
    const int name = cat.names.find(object_name(e));
    const UseState* u = state_of<UseState>(T.use, e);
    const int group = u && (u->kind == UK_WHEEL || u->kind == UK_BELL) ? cat.names.find(game::W_table().get_str(u32(u->use))) : -1;
    for (int pi = 0; pi < cat.puzzle_count; ++pi)
        if ((name >= 0 && cat.puzzles[pi].prompt_object == name) || asks_about(cat.puzzles[pi].when, name, group)) journal_met(pi);
}
// COME ACROSS: its prompt under the eye for a second, or something tried on it: a thing put in its place, a wheel turned, a thing used
void journal_frame(int pe, float dt_ms) {
    static int at = -1, used = -1, gen = -1;
    static i32 was_face = 0, was_count = 0, was_place = -1;
    static float eye_ms = 0.f;
    const LibraryState* lib = library();
    if (!lib) return;
    static bool host = true;
    if (host && !net_is_host()) g_book.clear();               // (come into another's house: the book of one's own stays with its save)
    host = net_is_host();
    if (gen != g_hands_scene_gen) { gen = g_hands_scene_gen; at = used = -1; eye_ms = 0.f; was_place = lib->place_serial; }
    const FrameView& v = frame_view();
    const int pz = menu_holds_screen() || v.journal_open ? -1 : hud_prompt_puzzle();
    if (pz != at) { at = pz; eye_ms = 0.f; }
    else if (pz >= 0 && eye_ms < 1000.f && (eye_ms += dt_ms) >= 1000.f) journal_met(pz);
    const UseState* u = v.target >= 0 ? state_of<UseState>(T.use, v.target) : nullptr;
    if (u && v.target == used && (u->face != was_face || u->count != was_count)) tried(v.target);
    used = u ? v.target : -1;
    if (u) { was_face = u->face; was_count = u->count; }
    if (lib->place_serial != was_place) {
        was_place = lib->place_serial;
        if (lib->last_place_body == pe && lib->last_place_slot >= 0) tried(lib->last_place_slot);
    }
}

// ---- with the save ----
std::string journal_pack() { return g_book.pack(); }
void journal_unpack(const std::string& packed) { if (!g_book.unpack(packed)) g_book.clear(); }

}  // namespace mm
