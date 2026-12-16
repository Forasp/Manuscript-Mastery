// THE JOURNAL (J; docs/ui/menus.md): an open book. Its contents on the left, a page for each room entered and one each for the
// leads, the lore and the workings; on a room's page what is noted there, and facing it the next steps and the keeper's own
// notes. What it shows is mm_menu_data.h's; a hint is the game's own command (OP_HINT), asked in the room one stands in, as
// it was. The words are writing's (panel-texts journal and journal_menu).
#include "mm_menu_data.h"
#include "mm_menu_frame.h"
#include "mm_view.h"

#include "../bliss/engine/input/input.h"
#include "../bliss/engine/ui/ui.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/world_api.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace mm {
using namespace menu;

namespace {

constexpr Rgb INK_PAGE = hex(0x2B241B), INK_SOFT = hex(0x574A38), INK_HEAD = hex(0x7A4A1E), INK_FOOT = hex(0x5F523E), RULE = hex(0xA8946B),
              MARK = hex(0x8A5A28), OWN = hex(0x22303F), BOARD = hex(0x3A2A1B);
constexpr int HIT_HINT = HIT_FIRST, HIT_BACK = HIT_FIRST + 1, HIT_ON = HIT_FIRST + 2, HIT_ROW = HIT_FIRST + 16;
constexpr float LX = 544.f, RX = 1226.f, PW = 562.f, TOP = 192.f, FOOT = 944.f, LOW = 926.f, ROW = 58.f;
constexpr int ROOM_ROWS = 7;
enum Shelf { LEADS = 1000, LORE, WORKINGS };      // a page's id: a room's index, or one of these

struct Entry { int id; std::string name; int count; bool fresh; };
struct Step { std::string puzzle, text; bool done; };
struct Model {
    std::vector<Entry> rooms, shelves;
    std::string title, lead, head, foot;
    std::vector<std::string> items;
    std::vector<Step> steps;
    std::string hint_says, hint_button;           // what the next step waits on, and the button's words ("" no button)
    int hint_puzzle = -1, hint_form = 0, unseen = 0, at_no = 0;
    bool hint_can = false, hard = false, own_page = false;
} g_m;
int g_page_id = -1, g_turn = 0, g_top = 0, g_age = 0, g_turns = 1;      // the page, how far it is turned, the first room in the contents
bool g_was_up = false;
std::string g_note;                               // the field's words as last kept
int g_note_room = -1;

std::string word(const char* key, const char* fall, std::initializer_list<const char*> kv = {}) {
    char k[64], b[480];
    std::snprintf(k, sizeof(k), "journal_menu.%s", key);
    return text_of(b, sizeof(b), k, fall, kv);
}
int lines_in(const char* s, float size, float w) {
    int lines = 1;
    float at = 0.f;
    const float space = width_of(" ", size);
    char one[96];
    while (*s) {
        size_t k = 0;
        while (*s && *s != ' ' && k < sizeof(one) - 1) one[k++] = *s++;
        one[k] = 0;
        const float ww = width_of(one, size);
        if (at > 0.f && at + ww > w) { ++lines; at = 0.f; }
        at += ww;
        while (*s == ' ') { at += space; ++s; }
    }
    return lines;
}
float fitted(const std::string& s, float size, float w, Font f) { const float has = width_of(s.c_str(), size, f); return has > w ? size * w / has : size; }
std::string line_of(const JournalLine& l) { return l.source && l.source[0] ? std::string(l.text) + " (" + l.source + ")" : l.text; }

// ---- what the book holds now (looked up a few times a second, not every frame) ----
void read_hint(int pe, const PlayerState* p, int here) {
    // THE NEXT STEP, offered in the room one stands in (Easy free; Normal 5, 10, 20 teja, a book marked 3; Hard none)
    const Catalog& cat = catalog();
    const LibraryState* lib = library();
    const int hp = g_m.hard ? -1 : hint_puzzle_in(g_page_id, pe);
    if (hp < 0) return;
    if (g_page_id != here) { g_m.hint_says = word("hint_away", "Its next step can be asked for in the room itself."); return; }
    const bool easy = difficulty_now() == DIFF_EASY, ready = hint_step_ready(hp, pe);
    const int price = ready ? hint_price(steps_paid(hp)) : 3, has = ledger_balance(ledger_key(cat.ledger, "teja"));
    char num[16];
    std::snprintf(num, sizeof(num), "%d", price);
    g_m.hint_puzzle = hp;
    g_m.hint_form = ready ? 0 : 1;
    g_m.hint_can = easy || has >= price;
    if (!ready && p->hint_book >= 0 && lib && p->hint_until > lib->run_ticks) {
        const ItemState* it = state_of<ItemState>(T.item, p->hint_book);
        const int at = room_idx_at(world_pos(p->hint_book));
        g_m.hint_says = word("marked", "Marked for you: {book}, in {room}.",
                             { "{book}", it && it->cat >= 0 ? cat.items[it->cat].name : "", "{room}", at >= 0 ? cat.rooms[at].name : "" });
        return;
    }
    if (!ready) g_m.hint_says = word("read_first", "The next step rests on a book not yet read.");
    if (!g_m.hint_can) g_m.hint_button = word("hint_short", "{n} teja needed", { "{n}", num });
    else if (ready) g_m.hint_button = easy ? word("step", "Note the next step") : word("step_cost", "Note the next step, {n} teja", { "{n}", num });
    else g_m.hint_button = easy ? word("book", "Mark the book that knows") : word("book_cost", "Mark the book that knows, {n} teja", { "{n}", num });
}
void read_model(int pe, const PlayerState* p) {
    const Catalog& cat = catalog();
    static JournalLine ln[256];
    static JournalLead ld[128];
    g_m = Model{};
    g_m.hard = difficulty_now() == DIFF_HARD;
    int room[Catalog::ROOM_CAP];
    const int nr = journal_rooms(room, Catalog::ROOM_CAP);
    int all = 0;
    for (int r = 0; r < cat.room_count; ++r) all += !cat.rooms[r].test;
    g_m.unseen = std::max(0, all - nr);
    for (int k = 0; k < nr; ++k) {
        int c = 0;
        const int n = journal_page(pe, room[k], ln, 256);
        for (int i = 0; i < n; ++i) c += ln[i].kind == JL_DETAIL || ln[i].kind == JL_READ;
        g_m.rooms.push_back({ room[k], cat.rooms[room[k]].name, c, journal_new(pe, room[k]) });
    }
    const int leads = journal_leads_shown() ? journal_leads(pe, ld, 128) : 0;
    if (journal_leads_shown()) g_m.shelves.push_back({ LEADS, word("leads", "Leads"), leads, false });
    const int lore = journal_lore(pe, ln, 256);
    g_m.shelves.push_back({ LORE, word("lore", "Lore"), lore, false });
    const SpellBook& sb = cat.spellbook;
    const SpellView sv = spell_view(const_cast<PlayerState*>(p));
    std::string verbs, matters;
    std::vector<std::string> works;
    for (int k = 0; k < sb.part_count; ++k) {
        if (!spells_knows_part(sv, sb.parts[k].hash)) continue;
        std::string& to = sb.parts[k].kind == PART_VERB ? verbs : matters;
        to += (to.empty() ? "" : ", ") + std::string(sb.parts[k].name);
    }
    for (int k = 0; k < sb.spell_count; ++k) {
        const SpellDef& s = sb.spells[k];
        if (s.verb < 0 || s.object < 0 || !spells_knows(sv, s.hash)) continue;
        char key[64];
        std::snprintf(key, sizeof(key), "spells.%s.line", s.id);
        const char* l = cat.message_text(key, "");
        works.push_back(l[0] ? std::string(s.name) + ". " + l : std::string(s.name));
    }
    g_m.shelves.push_back({ WORKINGS, word("workings", "Workings"), int(works.size()), false });

    // the page itself
    const int here = room_idx_at(world_pos(pe));
    auto known = [&](int id) {
        for (const auto* v : { &g_m.rooms, &g_m.shelves }) for (const Entry& e : *v) if (e.id == id) return true;
        return false;
    };
    if (!known(g_page_id)) g_page_id = known(here) ? here : g_m.rooms.empty() ? int(LORE) : g_m.rooms[0].id;
    char num[16];
    if (g_page_id < LEADS) {
        g_m.own_page = true;
        g_m.title = cat.rooms[g_page_id].name;
        const int n = journal_page(pe, g_page_id, ln, 256);
        for (int i = 0; i < n; ++i) {
            if (ln[i].kind == JL_DETAIL && g_m.lead.empty()) g_m.lead = ln[i].text;
            else if (ln[i].kind == JL_DETAIL || ln[i].kind == JL_READ) g_m.items.push_back(line_of(ln[i]));
            else g_m.steps.push_back({ ln[i].puzzle, ln[i].text, ln[i].kind == JL_STEP_DONE });
        }
        g_m.head = g_m.hard ? word("pinned", "What you have pinned") : word("read", "What you have read");
        if (g_m.items.empty()) {
            char b[160];
            g_m.foot = text_of(b, sizeof(b), g_m.hard ? "journal.room_empty_hard" : "journal.room_empty",
                               g_m.hard ? "Nothing written or pinned here yet." : "Nothing noted here yet.");
        } else {
            std::snprintf(num, sizeof(num), "%d", int(g_m.items.size()));
            g_m.foot = g_m.items.size() == 1 ? word("notes_one", "1 note") : word("notes", "{n} notes", { "{n}", num });
        }
        for (size_t k = 0; k < g_m.rooms.size(); ++k) if (g_m.rooms[k].id == g_page_id) g_m.at_no = int(k) + 1;
        read_hint(pe, p, here);
        return;
    }
    g_m.head = word("noted", "Noted");
    if (g_page_id == LEADS) {
        g_m.title = word("leads", "Leads"); g_m.lead = word("leads_lead", "What you have come across and not yet solved.");
        for (int k = 0; k < leads; ++k)
            g_m.items.push_back(word("lead_line", "{name}, in {room}", { "{name}", ld[k].name, "{room}", ld[k].room >= 0 ? cat.rooms[ld[k].room].name : "" }));
        if (!leads) g_m.foot = word("leads_empty", "No leads yet. They come as you look at things and try them.");
    } else if (g_page_id == LORE) {
        g_m.title = word("lore", "Lore"); g_m.lead = word("lore_lead", "What the books say that belongs to no room you have seen.");
        for (int k = 0; k < lore; ++k) g_m.items.push_back(line_of(ln[k]));
        if (!lore) g_m.foot = word("lore_empty", "Nothing here yet. Read, and it fills.");
    } else {
        g_m.title = word("workings", "Workings"); g_m.lead = word("workings_lead", "The verbs and matters you know, and what you have made of them.");
        if (!verbs.empty()) g_m.items.push_back(word("verbs", "Verbs: {list}", { "{list}", verbs.c_str() }));
        if (!matters.empty()) g_m.items.push_back(word("matters", "Matters: {list}", { "{list}", matters.c_str() }));
        g_m.items.insert(g_m.items.end(), works.begin(), works.end());
        if (g_m.items.empty()) g_m.foot = word("workings_empty", "No parts yet. Books teach them.");
    }
    if (g_m.foot.empty()) {
        std::snprintf(num, sizeof(num), "%d", int(g_m.items.size()));
        g_m.foot = g_m.items.size() == 1 ? word("entries_one", "1 entry") : word("entries", "{n} entries", { "{n}", num });
    }
}

// ---- the contents ----
void row(const Entry& e, float y, int hit, const char* ic) {
    const bool on = e.id == g_page_id, over = hovered() == hit;
    Box b;
    b.bg = accent(); b.bg_a = on ? 1.f : 0.f; b.border = accent(); b.border_a = over && !on ? 0.6f : 0.f; b.border_w = 1.f; b.radius = 27.f; b.hit = hit;
    panel(75.f, y, 334.f, 54.f, b);
    const Rgb fg = on ? INK : TEXT_MID;
    float x = 92.f;
    if (ic) { icon(ic, x + 12.f, y + 27.f, 24.f, fg); x += 38.f; }
    char n[16];
    std::snprintf(n, sizeof(n), "%d", e.count);
    const float nw = width_of(n, 20.f), room = 392.f - x - nw - 12.f - (e.fresh ? 60.f : 0.f);
    label(x, y, room, 54.f, e.name.c_str(), fitted(e.name, 19.f, room, DISPLAY), fg, LEFT, DISPLAY, 1.f, 500, 0.03f);
    label(332.f, y, 60.f, 54.f, n, 20.f, fg, RIGHT);
    if (e.fresh) {
        const std::string s = word("new", "new");
        Box p;
        p.bg = on ? INK : accent(); p.bg_a = 1.f; p.radius = 11.f;
        const float nx = 392.f - nw - 12.f - 48.f;
        panel(nx, y + 16.f, 48.f, 23.f, p);
        label(nx, y + 15.f, 48.f, 23.f, s.c_str(), 17.f, on ? accent() : INK, CENTER, BODY, 1.f, 600);
    }
}
void draw_contents() {
    Box s;
    s.bg_a = 0.9f; s.border = accent(); s.border_a = 0.38f; s.border_w = 1.f; s.radius = 18.f;
    panel(56.f, 124.f, 372.f, 900.f, s);
    label(89.f, 150.f, 300.f, 28.f, word("rooms", "Rooms").c_str(), 20.f, accent());
    const int n = int(g_m.rooms.size()), shown = std::min(n, ROOM_ROWS);
    float y = 187.f;
    for (int k = 0; k < shown; ++k, y += ROW) row(g_m.rooms[size_t(g_top + k)], y, HIT_ROW + g_top + k, nullptr);
    char a[16], b[16], c[16];
    std::string say;
    if (n > ROOM_ROWS) {                                  // (the list is longer than its place: where it stands)
        std::snprintf(a, sizeof(a), "%d", g_top + 1); std::snprintf(b, sizeof(b), "%d", g_top + shown); std::snprintf(c, sizeof(c), "%d", n);
        say = word("shown", "{from} to {to} of {total}", { "{from}", a, "{to}", b, "{total}", c });
    } else if (g_m.unseen) {
        std::snprintf(a, sizeof(a), "%d", g_m.unseen);
        say = g_m.unseen == 1 ? word("unseen_one", "1 room not yet entered") : word("unseen", "{n} rooms not yet entered", { "{n}", a });
    }
    label(92.f, y, 300.f, 46.f, say.c_str(), 20.f, TEXT_DIM);
    y += 58.f;
    Box r;
    r.bg = accent(); r.bg_a = 0.38f;
    panel(89.f, y, 306.f, 1.f, r);
    label(89.f, y + 17.f, 300.f, 28.f, word("everywhere", "Everywhere").c_str(), 20.f, accent());
    y += 54.f;
    for (size_t k = 0; k < g_m.shelves.size(); ++k, y += ROW) {
        const int id = g_m.shelves[k].id;
        row(g_m.shelves[k], y, HIT_ROW + 200 + int(k), id == LEADS ? "journal.lead" : id == LORE ? "journal.lore" : "part.light");
    }
    const std::string keys = pad() ? word("keys_pad", "D-pad chooses a page, A takes the hint. B closes.")
                                   : word("keys", "Up and Down choose a page. Enter writes a note. J closes.");
    text(89.f, 954.f, 306.f, keys.c_str(), 18.f, TEXT_LOW, 1.35f);
}

// ---- the open book ----
void rule(float x, float y, float w, float a = 1.f) { Box b; b.bg = RULE; b.bg_a = a; panel(x, y, w, 1.f, b); }
float item_height(const std::string& s) { return float(lines_in(s.c_str(), 23.f, PW - 26.f)) * 23.f * 1.32f + 16.f; }
void draw_item(float x, float y, const std::string& s) {
    Box d;
    d.bg = MARK; d.bg_a = 1.f; d.turn = 45.f;
    panel(x, y + 12.f, 7.f, 7.f, d);
    text(x + 21.f, y, PW - 21.f, s.c_str(), 23.f, INK_PAGE, 1.32f);
}
void draw_left() {
    float y = TOP;
    y += text(LX, y, PW, g_m.title.c_str(), fitted(g_m.title, 36.f, PW, DISPLAY), INK_PAGE, 1.2f, LEFT, DISPLAY);
    if (!g_m.lead.empty()) y += 10.f + text(LX, y + 10.f, PW, g_m.lead.c_str(), 22.f, INK_SOFT, 1.35f, LEFT, ITALIC);
    y += 24.f; rule(LX, y, PW); y += 20.f;
    if (!g_m.items.empty()) { label(LX, y, PW, 30.f, g_m.head.c_str(), 22.f, INK_HEAD, LEFT, DISPLAY, 1.f, 500, 0.04f); y += 44.f; }
    // the entries, as many to a page as fit; a page that is no room's has both sides for them
    const int sides = g_m.own_page ? 1 : 2;
    std::vector<size_t> starts = { 0 };
    float left = LOW - y;
    for (size_t k = 0; k < g_m.items.size(); ++k) {
        const float h = item_height(g_m.items[k]);
        if (h > left && starts.back() != k) {
            left = sides == 2 && starts.size() % 2 == 1 ? LOW - TOP : LOW - y;      // (the side it goes on to)
            starts.push_back(k);
        }
        left -= h;
    }
    g_turns = (int(starts.size()) + sides - 1) / sides;
    g_turn = std::max(0, std::min(g_turn, g_turns - 1));
    for (int s = 0; s < sides; ++s) {
        const size_t c = size_t(g_turn * sides + s);
        if (c >= starts.size()) break;
        const size_t end = c + 1 < starts.size() ? starts[c + 1] : g_m.items.size();
        float iy = s ? TOP : y;
        for (size_t k = starts[c]; k < end; ++k) { draw_item(s ? RX : LX, iy, g_m.items[k]); iy += item_height(g_m.items[k]); }
    }
    label(LX, FOOT, 420.f, 28.f, g_m.foot.c_str(), fitted(g_m.foot, 20.f, g_turns > 1 ? 340.f : 560.f, BODY), INK_FOOT);
    if (g_turns < 2) return;
    char a[16], b[16];
    std::snprintf(a, sizeof(a), "%d", g_turn + 1); std::snprintf(b, sizeof(b), "%d", g_turns);
    label(LX + PW - 190.f, FOOT, 110.f, 28.f, word("turn", "{n} of {total}", { "{n}", a, "{total}", b }).c_str(), 20.f, INK_FOOT, RIGHT);
    for (int k = 0; k < 2; ++k) {
        const bool can = k ? g_turn + 1 < g_turns : g_turn > 0;
        const float cx = LX + PW - 52.f + 38.f * float(k), cy = FOOT + 14.f, d = k ? 4.f : -4.f;
        Box c;
        c.hit = can ? (k ? HIT_ON : HIT_BACK) : 0; c.radius = 16.f; c.border = INK_HEAD; c.border_w = 1.f; c.border_a = can ? 1.f : 0.3f;
        panel(cx - 16.f, cy - 16.f, 32.f, 32.f, c);
        line(cx - d, cy - 6.f, cx + d, cy, 2.f, can ? INK_HEAD : RULE); line(cx + d, cy, cx - d, cy + 6.f, 2.f, can ? INK_HEAD : RULE);
    }
}
// THE FACING PAGE of a room: the next steps, and the keeper's own words
float draw_steps(float y) {
    label(RX, y, PW, 30.f, word("steps", "Next steps").c_str(), 22.f, INK_HEAD, LEFT, DISPLAY, 1.f, 500, 0.04f);
    y += 40.f;
    std::string under;
    float space = 330.f;
    const std::string done = word("done", "Done.");
    for (int pass = 0; pass < 2; ++pass)                  // (those still to do first, then the ones done, while there is room)
        for (const Step& s : g_m.steps) {
            if (s.done != (pass == 1)) continue;
            const std::string t = s.done ? s.text + " " + done : s.text;
            const bool headed = s.puzzle == under;
            const float h = (headed ? 0.f : 34.f) + float(lines_in(t.c_str(), 22.f, PW)) * 22.f * 1.32f + 8.f;
            if (h > space) continue;
            if (!headed) { label(RX, y, PW, 30.f, s.puzzle.c_str(), fitted(s.puzzle, 23.f, PW, BODY), INK_PAGE, LEFT, BODY, 1.f, 600); y += 34.f; under = s.puzzle; }
            y += text(RX, y, PW, t.c_str(), 22.f, s.done ? INK_SOFT : INK_PAGE, 1.32f) + 8.f;
            space -= h;
        }
    if (g_m.steps.empty() && g_m.hint_says.empty() && g_m.hint_button.empty())
        y += text(RX, y, PW, word("steps_none", "None noted.").c_str(), 22.f, INK_SOFT, 1.32f) + 8.f;
    if (!g_m.hint_says.empty()) y += text(RX, y, PW, g_m.hint_says.c_str(), 22.f, INK_SOFT, 1.32f) + 8.f;
    if (!g_m.hint_button.empty()) {
        const float w = width_of(g_m.hint_button.c_str(), 21.f) * 1.06f + 48.f;
        Box b;
        b.radius = 24.f; b.border = INK_HEAD; b.border_w = hovered() == HIT_HINT && g_m.hint_can ? 2.f : 1.f; b.border_a = g_m.hint_can ? 1.f : 0.4f; b.hit = HIT_HINT;
        panel(RX, y + 6.f, w, 48.f, b);
        label(RX, y + 6.f, w, 48.f, g_m.hint_button.c_str(), 21.f, g_m.hint_can ? hex(0x5E3614) : INK_SOFT, CENTER, BODY, 1.f, 600);
        y += 62.f;
    }
    y += 18.f; rule(RX, y, PW);
    return y + 22.f;
}
void draw_own(float y) {
    label(RX, y, PW, 30.f, word("own", "Your notes").c_str(), 22.f, INK_HEAD, LEFT, DISPLAY, 1.f, 500, 0.04f);
    y += 38.f;
    constexpr float LINE = 42.f;
    const int rows = std::max(2, int((LOW - y) / LINE)), most = journal_note_max();
    const std::string say = pad() ? word("write_pad", "Writing needs a keyboard.") : word("write", "Write here.");
    const int id = field(RX + 4.f, y, PW - 8.f, float(rows) * LINE, g_note_room, g_note.c_str(), most, 25.f, LINE / 25.f, OWN, say.c_str());
    // the ruled lines lie under the words, and move with them
    const float off = id >= 0 ? game::world_ui_get(id, bliss::UIF_TA_SCROLL_Y) : 0.f, part = off - LINE * float(int(off / LINE));
    for (int k = 1; k <= rows; ++k) { const float ly = y + LINE * float(k) - 1.f - part; if (ly > y + 8.f) rule(RX, ly, PW, 0.55f); }
    label(RX, FOOT, 300.f, 28.f, word("only_you", "Only you write here.").c_str(), 20.f, INK_FOOT);
    const int used = int(std::count_if(g_note.begin(), g_note.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
    const bool near = used * 10 >= most * 8;              // (the room there is, once it begins to matter)
    char a[16], b[16];
    std::snprintf(a, sizeof(a), "%d", near ? used : g_m.at_no); std::snprintf(b, sizeof(b), "%d", near ? most : int(g_m.rooms.size()) + g_m.unseen);
    const std::string r = near ? word("used", "{n} of {max} letters", { "{n}", a, "{max}", b }) : word("room_no", "Room {n} of {total}", { "{n}", a, "{total}", b });
    label(RX + 300.f, FOOT, PW - 300.f, 28.f, r.c_str(), 20.f, INK_FOOT, RIGHT);
}
void draw_book() {
    Box board;
    board.bg = BOARD; board.bg_a = 1.f; board.radius = 10.f;
    panel(468.f, 124.f, 1396.f, 900.f, board);
    for (int k = 0; k < 2; ++k) {
        Box p;
        p.image = k ? "menu_page_right" : "menu_page_left"; p.tint = { 1.f, 1.f, 1.f };
        panel(484.f + 682.f * float(k), 138.f, 682.f, 872.f, p);
    }
    draw_left();
    if (g_m.own_page) draw_own(g_m.hard ? TOP : draw_steps(TOP));
}

uint32_t signature() {
    uint32_t h = 2166136261u;
    auto mix = [&](uint32_t x) { h = (h ^ x) * 16777619u; };
    auto fold = [&](const std::string& s) { for (char c : s) mix(uint32_t(static_cast<unsigned char>(c))); mix(10u); };
    mix(uint32_t(g_page_id)); mix(uint32_t(g_turn)); mix(uint32_t(g_top)); mix(uint32_t(g_m.unseen));
    for (const auto* v : { &g_m.rooms, &g_m.shelves }) for (const Entry& e : *v) { mix(uint32_t(e.id)); mix(uint32_t(e.count)); mix(e.fresh ? 1u : 0u); }
    for (const std::string& s : g_m.items) fold(s);
    for (const Step& s : g_m.steps) { fold(s.text); mix(s.done ? 1u : 0u); }
    fold(g_m.hint_says); fold(g_m.hint_button); mix(g_m.hint_can ? 1u : 0u);
    mix(g_note.size() * 10 >= size_t(journal_note_max()) * 7 ? uint32_t(g_note.size()) : 0u);
    if (const int f = field_node(); f >= 0) mix(uint32_t(int(game::world_ui_get(f, bliss::UIF_TA_SCROLL_Y))));
    const Rgb a = accent();
    mix(uint32_t(a.r * 255.f) << 16 | uint32_t(a.g * 255.f) << 8 | uint32_t(a.b * 255.f));
    return h;
}

// what is in the field is the keeper's at once; it reaches the disk when they save (mm_menu_data.h)
void keep_note() {
    const int f = field_node();
    if (f < 0 || g_note_room < 0 || field_key() != g_note_room) return;
    const char* t = game::world_ui_text(f);
    if (t && g_note != t) { g_note = t; journal_note_set(g_note_room, t); }
}
void looked_at(int pe) {
    if (g_note_room < 0) return;
    journal_seen(pe, g_note_room);
    for (Entry& e : g_m.rooms) if (e.id == g_note_room) e.fresh = false;
}
void show(int id, int pe, const PlayerState* p) {
    keep_note();
    if (game::world_ui_focus() >= 0) game::world_ui_set_focus(-1);
    g_page_id = id; g_turn = 0;
    read_model(pe, p);
    g_note_room = g_m.own_page ? g_page_id : -1;
    g_note = g_note_room >= 0 ? journal_note(g_note_room) : "";
    looked_at(pe);
    for (int k = 0; k < int(g_m.rooms.size()); ++k) {
        if (g_m.rooms[size_t(k)].id != g_page_id) continue;
        if (k < g_top) g_top = k;
        if (k >= g_top + ROOM_ROWS) g_top = k - ROOM_ROWS + 1;
    }
    g_top = std::max(0, std::min(g_top, int(g_m.rooms.size()) - ROOM_ROWS));
}

} // namespace

void menu_journal(const bliss::InputSystem& in, int body, PlayerState* p, bool up, bool* close) {
    if (!up || !p) {
        if (g_was_up) { keep_note(); g_was_up = false; }
        return;
    }
    if (!g_was_up) {                                      // it opens at the room one stands in
        g_was_up = true;
        const int here = room_idx_at(world_pos(body));
        g_top = 0; g_age = 0;
        show(here >= 0 && room_seen(here) ? here : g_page_id, body, p);
    }
    keep_note();
    if (++g_age % 15 == 0) { read_model(body, p); looked_at(body); }
    static unsigned short a_prev = 0xFFFF, a_next = 0xFFFF, a_hint = 0xFFFF;
    if (a_prev == 0xFFFF) { a_prev = game::game_action_id("PagePrev"); a_next = game::game_action_id("PageNext"); a_hint = game::game_action_id("Hint"); }
    const bool writing = game::world_ui_focus() >= 0;       // (the field has the keys)
    auto nav = [&](int verb) { return !writing && game::world_nav_active() && game::world_nav_pressed(verb); };
    auto key = [&](unsigned short a) {
        for (u32 i = 0; !writing && i < in.event_count(); ++i) if (a != 0xFFFF && in.events()[i].action == a && in.events()[i].type == bliss::EV_PRESSED) return true;
        return false;
    };
    const int step = nav(game::NAV_DOWN_V) ? 1 : nav(game::NAV_UP_V) ? -1 : 0;
    if (step) {
        std::vector<int> all;
        for (const auto* v : { &g_m.rooms, &g_m.shelves }) for (const Entry& e : *v) all.push_back(e.id);
        for (int k = 0; k < int(all.size()); ++k) {
            if (all[size_t(k)] != g_page_id) continue;
            const int to = k + step;
            if (to >= 0 && to < int(all.size())) { show(all[size_t(to)], body, p); sfx(SFX_PAGE); }
            break;
        }
    }
    if (key(a_prev) && g_turn > 0) { --g_turn; sfx(SFX_PAGE); }
    if (key(a_next) && g_turn + 1 < g_turns) { ++g_turn; sfx(SFX_PAGE); }
    bool hint = key(a_hint), write = false;
    if (nav(game::NAV_ACCEPT_V)) (pad() ? hint : write) = true;
    bool dirty = menu::frame(JOURNAL, signature());
    if (const int hit = clicked()) {
        dirty = true;
        if (hit == HIT_CLOSE) *close = true;
        else if (hit == HIT_HINT) hint = true;
        else if (hit == HIT_BACK && g_turn > 0) { --g_turn; sfx(SFX_PAGE); }
        else if (hit == HIT_ON && g_turn + 1 < g_turns) { ++g_turn; sfx(SFX_PAGE); }
        else if (hit >= HIT_ROW) {
            const int k = hit - HIT_ROW;
            const std::vector<Entry>& v = k >= 200 ? g_m.shelves : g_m.rooms;
            const size_t i = size_t(k >= 200 ? k - 200 : k);
            if (i < v.size() && v[i].id != g_page_id) { const int to = v[i].id; show(to, body, p); sfx(SFX_PAGE); }
        }
    }
    if (hint && g_m.hint_puzzle >= 0 && g_m.hint_can && !g_m.hint_button.empty())
        game::world_cmd_game(OP_HINT, body, g_m.hint_puzzle, g_m.hint_form, 0, 0);
    if (dirty && menu::open()) {
        menu::begin(word("title", "Journal").c_str(), word("close", "Close").c_str(), pad() ? "B" : "J");
        draw_contents();
        draw_book();
        menu::end();
    }
    if (write && g_note_room >= 0 && field_node() >= 0) game::world_ui_set_focus(field_node());
}

} // namespace mm
