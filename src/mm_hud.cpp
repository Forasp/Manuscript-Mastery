// THE HUD (presentation only, on_frame): what the hands are on, what they hold, the ledger,
// the room, the latest message, puzzle prompts, and the reading panel. It writes the RUNTIME
// half of UiText nodes the scene authored (world_ui_set_text); it never touches the sim.
//
// Plain text today: rich text (italics, drop caps, ruled pages) is an engine branch; the reader
// panel moves onto it when it lands (docs/game-core.md).
#include <algorithm>
#include "mm_world.h"
#include "mm_menu_frame.h"
#include "mm_play_text.h"
#include "mm_play_moments.h"
#include "mm_view.h"
#include "mm_teach.h"
#include "mm_look.h"
#include "logic/gain_note.h"
#include "logic/hold.h"
#include "mm_menu_frame.h"
#include "logic/keepers_order.h"
#include "logic/markup.h"

#include "../bliss/engine/ui/ui.h"

#include "../bliss/game/game_actions.h"
#include "../bliss/game/player.h"

#include "../bliss/engine/ui/ui.h"
#include "../bliss/game/world_api.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// the engine's frame counter (bliss shell/main.cpp, both builds): source_of's read table, once a frame
extern "C" unsigned bliss_frame_number();

namespace mm {
extern const char* const BUILD_VERSION;        // generated (tools/version.cmake): "v0.1.1", or "dev · <commit>"
const char* reading_layout_of(int e);          // mm_player.cpp: the held reading view's layout for a thing

bool sound_panel_open();   // mm_settings.cpp: Pause > Settings is up
int spell_pick_serial();   // mm_player.cpp: bumps each time N is pressed
int g_pause_rows = 4;      // the pause card's rows the scene has (4; 6 with Export and Import: hud_ops.py; 7 with I'm stuck, made here)
int pause_row_count() { return g_pause_rows; }
namespace {

void set_text(int e, const char* s) { if (e >= 0) game::world_ui_set_text(e, s); }

// A TURN BEGUN AT A TURNING (flag turned; writing's `turned` field): an item with a turned version is that, here
bool turned_version(const ItemDef& d) {
    const LibraryState* lib = library();
    return lib && lib->turned && d.turned_text >= 0;
}
const char* item_title(const ItemDef& d) {
    if (turned_version(d)) return d.turned_title;
    // writing's look name (look-texts.yaml) for a thing that is not a book
    if (!d.is_book) {
        const Catalog& cat = catalog();
        const int idx = int(&d - cat.items);
        if (idx >= 0 && idx < cat.item_count)
            if (const Catalog::Look* L = cat.look_of(1, idx); L && L->name[0]) return L->name;
    }
    return d.name;
}

// THE MENU PANELS' ICONS (art's 93, art/ui/icons.json; project/sprites/icon_<id>.png, the id's dots as underscores): a
// line that begins "\x01<icon id>\x02" shows that icon at its start, in the accent, its words moved over to make room.
// The icon is a node made under the line's own UiText the first time it is wanted (presentation band), and hidden on
// any line that has none.
float g_icon_tint[3] = { 0.831f, 0.698f, 0.416f };   // the accent (the library HUD's block keeps it current)
// THE MEDALLIONS (docs/ui/library-hud: Pause | Bag, Run Info, Journal, Upgrades, Crafting): their nodes, and the tooltip and
// badge each gets at run time (presentation band, on top of the HUD's canvas)
int g_med[6] = { -1, -1, -1, -1, -1, -1 };
int g_med_tip[6], g_med_tip_t[6], g_med_tip_d[6], g_med_badge[6], g_med_badge_t[6];
// THE MENUS' ROWS UNDER THE POINTER (design ruling, 2026-12-10: "When popups, menus, etc. are open, the mouse should be free to use and
// should control the UI"): the title's rows, the difficulty card's options, the pause card's buttons, made hit-testable at
// run time as the medallions are (the scene needs no re-author), and the two cards themselves (a click on a card between
// its rows is the card's, not a click back into the game). hud_menu_row_at names them for mm_player.cpp
int g_title_row_ids[7] = { -1, -1, -1, -1, -1, -1, -1 }, g_title_opt_ids[3] = { -1, -1, -1 }, g_pause_btn_ids[7] = { -1, -1, -1, -1, -1, -1, -1 };
int g_title_card_id = -1, g_pause_card_id = -1;
// the five counters, and what each has gained or lost just now (logic/gain_note.h)
const char* const RESOURCES[5] = { "teja", "pamor", "candle", "lamp_oil", "renown" };
GainNote g_gain[5];
static void make_hit(int e) { if (e >= 0) game::world_ui_set(e, bliss::UIF_INTERACTIVE, 1.f); }
// A LINE'S NODES BY SLOT (the run panel's design C, the lead 2026-12-11): slot 0 the icon at the line's left end, slot 1 a
// second icon just after it (a record's status ring, then its own icon), slot 2 a progress bar's track on a line of its
// own (its fill the track's one child). Made under the line's UiText the first time wanted, hidden when not
static const int LINE_SLOTS = 3;
int line_node(int line, bool want, int slot) {
    static int lines[LINE_SLOTS][192], nodes[LINE_SLOTS][192], n[LINE_SLOTS] = {}, stamp = -1;
    if (stamp != hud_stamp()) { stamp = hud_stamp(); for (int& c : n) c = 0; }   // (a load: another node may have one's number now)
    auto& ents = game::W_entities();
    int* L = lines[slot]; int* N = nodes[slot]; int& cnt = n[slot];
    for (int k = 0; k < cnt; ++k)
        if (L[k] == line) {
            if (ents.is_object(N[k]) && ents.parent(N[k]) == line) return N[k];
            L[k] = L[--cnt]; N[k] = N[cnt];                // (a scene reload took it: made again)
            break;
        }
    if (!want || cnt >= 192) return -1;
    const int e = game::world_ui_add(line, bliss::UI_PANEL);
    if (e < 0) return -1;
    // an icon: a square the line's height at its left end, or 22 px in (slot 1); a bar's track: 3 px tall across the
    // line's middle from the indent (the RectTransform measures offset_r / offset_b inward)
    const bool bar = slot == 2;
    const float x0 = bar ? 22.f : slot == 1 ? 22.f : 0.f;
    const float f[][2] = { { bliss::UIF_ANCHOR_MIN_X, 0 }, { bliss::UIF_ANCHOR_MIN_Y, bar ? 0.5f : 0.f }, { bliss::UIF_ANCHOR_MAX_X, 0 },
                           { bliss::UIF_ANCHOR_MAX_Y, bar ? 0.5f : 1.f }, { bliss::UIF_OFFSET_L, x0 }, { bliss::UIF_OFFSET_T, bar ? -1.5f : 1.f },
                           { bliss::UIF_OFFSET_R, -(x0 + (bar ? 220.f : 18.f)) }, { bliss::UIF_OFFSET_B, bar ? -1.5f : 1.f },
                           { bliss::UIF_BG_A, 0 }, { bliss::UIF_BORDER_A, 0 }, { bliss::UIF_BORDER_W, 0 }, { bliss::UIF_IMG_FIT, 1 },
                           { bliss::UIF_INTERACTIVE, 0 }, { bliss::UIF_RADIUS, bar ? 1.5f : 0.f } };
    for (const auto& kv : f) game::world_ui_set(e, int(kv[0]), kv[1]);
    if (bar) {                                          // the fill: the track's child, its width set by set_line_bar
        const int fill = game::world_ui_add(e, bliss::UI_PANEL);
        if (fill >= 0) {
            const float g[][2] = { { bliss::UIF_ANCHOR_MIN_X, 0 }, { bliss::UIF_ANCHOR_MIN_Y, 0 }, { bliss::UIF_ANCHOR_MAX_X, 0 },
                                   { bliss::UIF_ANCHOR_MAX_Y, 1 }, { bliss::UIF_OFFSET_L, 0 }, { bliss::UIF_OFFSET_T, 0 },
                                   { bliss::UIF_OFFSET_R, 0 }, { bliss::UIF_OFFSET_B, 0 }, { bliss::UIF_BORDER_A, 0 },
                                   { bliss::UIF_BORDER_W, 0 }, { bliss::UIF_INTERACTIVE, 0 }, { bliss::UIF_RADIUS, 1.5f } };
            for (const auto& kv : g) game::world_ui_set(fill, int(kv[0]), kv[1]);
        }
    }
    L[cnt] = line; N[cnt] = e; ++cnt;
    return e;
}
int line_icon(int line, bool want) { return line_node(line, want, 0); }
// an icon on a line's slot (0 or 1), tinted the accent at `alpha`; nullptr or "" hides it
void set_line_icon(int line, const char* id, int slot = 0, float alpha = 1.f) {
    const int e = line_node(line, id && *id, slot);
    if (e < 0) return;
    if (!id || !*id) { game::world_ui_set(e, bliss::UIF_VISIBLE, 0.f); return; }
    char nm[64] = "icon_";
    int k = 5;
    for (const char* c = id; *c && k < 63; ++c) nm[k++] = *c == '.' ? '_' : *c;
    nm[k] = 0;
    game::world_ui_set_image(e, nm);
    game::world_ui_set(e, bliss::UIF_IMG_R, g_icon_tint[0]);
    game::world_ui_set(e, bliss::UIF_IMG_G, g_icon_tint[1]);
    game::world_ui_set(e, bliss::UIF_IMG_B, g_icon_tint[2]);
    game::world_ui_set(e, bliss::UIF_IMG_A, alpha);
    game::world_ui_set(e, bliss::UIF_VISIBLE, 1.f);
}
// a progress bar on a line of its own: permille 0..1000 filled in the accent over a faint track; < 0 hides it
void set_line_bar(int line, int permille) {
    const int e = line_node(line, permille >= 0, 2);
    if (e < 0) return;
    if (permille < 0) { game::world_ui_set(e, bliss::UIF_VISIBLE, 0.f); return; }
    const int fill = game::W_entities().first_child(e);
    game::world_ui_set(e, bliss::UIF_BG_R, g_icon_tint[0] * 0.35f);
    game::world_ui_set(e, bliss::UIF_BG_G, g_icon_tint[1] * 0.35f);
    game::world_ui_set(e, bliss::UIF_BG_B, g_icon_tint[2] * 0.35f);
    game::world_ui_set(e, bliss::UIF_BG_A, 0.9f);
    if (fill >= 0) {
        const float w = 220.f * float(permille > 1000 ? 1000 : permille) / 1000.f;
        game::world_ui_set(fill, bliss::UIF_OFFSET_R, -(w < 2.f ? 2.f : w));
        game::world_ui_set(fill, bliss::UIF_BG_R, g_icon_tint[0]);
        game::world_ui_set(fill, bliss::UIF_BG_G, g_icon_tint[1]);
        game::world_ui_set(fill, bliss::UIF_BG_B, g_icon_tint[2]);
        game::world_ui_set(fill, bliss::UIF_BG_A, 1.f);
        game::world_ui_set(fill, bliss::UIF_VISIBLE, 1.f);
    }
    game::world_ui_set(e, bliss::UIF_VISIBLE, 1.f);
}

// The shells draw a UiText as ONE line (multi-line and rich text are an engine branch), so the
// reader word-wraps into the UiText children of its panel, in order. A newline starts a line.
// (An icon prefix, above, puts the icon at the line's start and indents it and its wrapped lines.)
void set_lines(int panel, const char* text, int width_chars) {
    if (panel < 0) return;
    int lines[32];
    int n = 0;
    auto& ents = game::W_entities();
    for (int c = ents.first_child(panel); c >= 0 && n < 32 && ents.is_object(c); c = ents.next_sibling(c)) lines[n++] = c;
    static const char INDENT[] = "            ";       // the icons' room: 6 spaces an icon (Cormorant's space ~ a quarter em)
    int li = 0;
    const char* p = text;
    char buf[256];
    char icon[48] = "", status[48] = "";
    int icons = 0, bar = -1;
    bool para = true;
    // A LINE'S PREFIXES (any order, each closed by \x02): \x01<id> its icon, \x05<id> a status icon before it (the run
    // panel's rings: the line's icon then stands in slot 1), \x06<permille> a progress bar (on a line with no text)
    auto prefix = [&](const char*& q, char* out, size_t cap) {
        size_t k = 0;
        ++q;
        while (*q && *q != '\x02' && *q != '\n' && k < cap - 1) out[k++] = *q++;
        out[k] = 0;
        if (*q == '\x02') ++q;
    };
    while (li < n) {
        if (!*p) { set_text(lines[li], ""); for (int sl = 0; sl < 2; ++sl) set_line_icon(lines[li], nullptr, sl); set_line_bar(lines[li], -1); ++li; continue; }
        if (para) {                                     // a new line of the text: its icons and bar, if it names them
            para = false;
            icon[0] = status[0] = 0;
            bar = -1;
            for (;;) {
                if (*p == '\x01') prefix(p, icon, sizeof(icon));
                else if (*p == '\x05') prefix(p, status, sizeof(status));
                else if (*p == '\x06') { char num[16]; prefix(p, num, sizeof(num)); bar = std::atoi(num); }
                else break;
            }
            icons = (icon[0] ? 1 : 0) + (status[0] ? 1 : 0);
        }
        int pre = 0;
        if (icons) { pre = 6 * icons; std::memcpy(buf, INDENT, size_t(pre)); }
        const int width = width_chars - 4 * icons;
        int take = 0, brk = -1;
        while (p[take] && p[take] != '\n' && take < width && take + pre < int(sizeof(buf)) - 1) {
            if (p[take] == ' ') brk = take;
            ++take;
        }
        if (p[take] && p[take] != '\n' && brk > 0) take = brk;
        std::memcpy(buf + pre, p, size_t(take));
        buf[pre + take] = 0;
        // ("\x05-\x02": the status column kept empty, so a line without a record lines up with the records' icons)
        if (status[0]) { set_line_icon(lines[li], std::strcmp(status, "-") ? status : nullptr, 0, std::strcmp(status, "run.done") ? 0.55f : 1.f); set_line_icon(lines[li], icon, 1); }
        else { set_line_icon(lines[li], icon, 0); set_line_icon(lines[li], nullptr, 1); }
        set_line_bar(lines[li], bar);
        icon[0] = status[0] = 0;                        // (its wrapped lines: indented, no icon, no bar)
        bar = -1;
        set_text(lines[li++], buf);
        p += take;
        while (*p == ' ') ++p;
        if (*p == '\n') { ++p; para = true; }
    }
}

// THE PROMPTS ON A PAD (First Playable, fp-engine 2026-12-08): the world's prompts and the status line name the keys
// ("[LMB] shelve it here", "[F] close the book"); with a pad in use (world_input_device) each bracketed key is said as
// the pad's button for the same action (project.json, the director's Librarian layout: the open design questions, E2). One
// pass over the text, so a button's name is never translated twice; a key with no entry is left as it is
// MARK SHELF, SAID WHERE IT WORKS (the playtest: no one could find how to mark a shelf): while Mark Shelf is the chosen spell
// and the hands are on a shelf -- a place on it, or a book shelved in it -- the hover line offers it, or its undoing on
// the shelf already marked. [RMB] casts (Q too; on a pad, on_pad says its button)
// WHAT F DOES WITH A THING, said only when it does something: a book or a sheet is read; anything else with words of its own is looked at
const char* f_offer(const ItemDef* d, const Catalog::Look* L, int item) {
    if (!d || d->is_book) return "   [F] read";
    if (L && L->examine[0]) return "   [F] examine";
    return d->text < 0 ? "" : hold_kind(item) == HOLD_FLAT ? "   [F] read" : "   [F] examine";
}
const char* mark_offer(const FrameView& v, const PlayerState* p, int slot) {
    const SpellBook& b = catalog().spellbook;
    if (!p || slot < 0 || v.spell < 0 || v.spell >= b.spell_count || b.spells[v.spell].hash != fact_hash("mark")) return "";
    const SlotState* s = state_of<SlotState>(T.slot, slot);
    const SlotRule* r = s ? slot_rule(s->rule_idx) : nullptr;
    if (!r || r->kind != RULE_SHELF) return "";
    switch (mark_next(p, slot)) {                              // (what the next cast here does)
    case MARK_CASE: return "   [RMB] mark its bookcase";
    case MARK_OFF: return p->mark_what == MARK_CASE ? "   [RMB] unmark it" : "   [RMB] unmark this shelf";
    default: return "   [RMB] mark this shelf";
    }
}
const char* on_pad(const char* s) {
    if (!s || game::world_input_device() != game::INPUT_PAD) return s;
    static const char* const MAP[][2] = {
        { "[X] / [Z]", "[RT] / [LT]" }, { "[LMB]", "[X]" }, { "[RMB]", "[D-pad Left]" }, { "[E]", "[X]" }, { "[F]", "[A]" }, { "[P]", "[Y]" },
        { "[X]", "[RT]" }, { "[Z]", "[LT]" }, { "[Enter]", "[View]" }, { "[H]", "[RB]" }, { "[G]", "[B]" },
        { "[R]", "[D-pad Up]" }, { "[T]", "[D-pad Down]" }, { "[Q]", "[D-pad Left]" }, { "[N]", "[LB]" },
        { "[B]", "[D-pad Right]" }, { "[J]", "[Y]" }, { "[Esc]", "[Menu]" }, { "[K]", "[A] in the run panel" },
        { "[U]", "[D-pad Right], then [LB] / [RB]" }, { "[Y]", "[D-pad Right], then [LB] / [RB]" },
        { "[L]", "[D-pad Right], then [LB] / [RB]" }, { "[C]", "[RS]" }, { "[Shift]", "[LS]" } };
    static char out[2048];
    size_t o = 0;
    while (*s && o + 40 < sizeof(out)) {
        bool hit = false;
        if (*s == '[')
            for (const auto& m : MAP) {
                const size_t n = std::strlen(m[0]);
                if (!std::strncmp(s, m[0], n)) {
                    const size_t r = std::strlen(m[1]);
                    if (o + r >= sizeof(out) - 1) break;
                    std::memcpy(out + o, m[1], r); o += r; s += n; hit = true;
                    break;
                }
            }
        if (!hit) out[o++] = *s++;
    }
    out[o] = 0;
    return out;
}

// THE STATUS LINE wraps into its box's three lines ("HUD Status"; one line ran a held book's lesson over the medallions
// and the almanac); a scene without the box gets the one line
void set_status(int first_line, const char* text) {
    text = on_pad(text);
    static int box = -2, stamp = -1;
    const int st = hud_stamp();
    if (box == -2 || st != stamp) { stamp = st; box = find_object("HUD Status"); }
    if (box >= 0) set_lines(box, text, 92);
    else set_text(first_line, text);
}

int call_text(const ItemDef& d, const ItemState& it, char* out, int cap) {
    if (!d.has_call) { out[0] = 0; return 0; }
    char full[48];
    call_format(d.call, full, sizeof(full));
    if (it.flags & IF_IDENTIFIED) return std::snprintf(out, size_t(cap), "%s", full);
    // unidentified: the stratum is the cataloguing puzzle (read it, or learn its tells)
    const char* rest = std::strstr(full, " \xC2\xB7 ");
    return std::snprintf(out, size_t(cap), "? %s", rest ? rest + 1 : full);
}

[[maybe_unused]] const char* status_word(int s) {   // (the hover no longer says it: name + action)
    switch (s) {
    case SLOT_EMPTY: return "empty";
    case SLOT_CORRECT: return "in its place";
    case SLOT_WRONG: return "the wrong book";
    case SLOT_MISORDERED: return "right shelf, out of order";
    }
    return "";
}

[[maybe_unused]] void describe_rule(const SlotState& s, char* out, int cap) {
    const SlotRule* r = slot_rule(s.rule_idx);
    if (!r) { std::snprintf(out, size_t(cap), "?"); return; }
    switch (r->kind) {
    case RULE_SHELF: {
        const char* room = (r->room >= 0 && r->room < catalog().room_count) ? catalog().rooms[r->room].name : "?";
        if (r->bay == BAY_OVERSIZE) std::snprintf(out, size_t(cap), "%s, oversize storage", room);
        else if (r->bay == BAY_FORBIDDEN) std::snprintf(out, size_t(cap), "%s, Severed", room);
        else if (r->bay >= 0) std::snprintf(out, size_t(cap), "%s, Stratum %s (%s)", room, stratum_roman(r->bay), stratum_name(r->bay));
        else std::snprintf(out, size_t(cap), "%s", room);
        break;
    }
    case RULE_ID: {
        const int i = catalog().find_item(r->text);
        std::snprintf(out, size_t(cap), "for %s", i >= 0 ? catalog().items[i].name : r->text);
        break;
    }
    case RULE_KIND: std::snprintf(out, size_t(cap), "for a %s", r->text); break;
    case RULE_CALL: std::snprintf(out, size_t(cap), "a particular shelf mark"); break;
    case RULE_BAD: std::snprintf(out, size_t(cap), "(a broken rule)"); break;
    default: std::snprintf(out, size_t(cap), "anything"); break;
    }
}

// THE READER. With the engine's rich text (MM_HAVE_RICH_TEXT) a book is one UiRichText node laid
// out across pages — styles, a drop cap, page turns — turned with PageNext / PagePrev; without
// it, the plain text word-wrapped into the panel's single-line nodes.
int g_reader_item = -1;
int g_reader_mask = 0;
char g_rich[48 * 1024];
char g_withnotes[40 * 1024];               // the text with the margin notes that show (logic/markup.h)
static uint32_t g_unwritten_seed = 0, g_unwritten_step = 0;   // the open unwritten volume's page (unwritten_page)
static int g_unwritten_head = 0, g_unwritten_split = -1;     // its heading's length in g_rich; where a <pagebreak> went in (-1 none)
static float g_unwritten_ms = 0.f;

// AN UNWRITTEN VOLUME (Reaction Mass, the author 2026-12-19: "empty besides ... some fluctuating symbols representing the text that
// will eventually fill the book"; the room's pedestal says the rest, so the pages carry no note of their own). Lines of
// symbol-words, the same shape for the same volume; `step` changes a few of them (the view re-sets its text as time passes).
// (every one in Space Grotesk's own cmap: game core's review read it; Greek capitals but Omega, and ʘ ○ ∴, are not)
static const char* const UNWRITTEN_GLYPHS[] = { "Ø", "Þ", "Ð", "Æ", "Œ", "§", "¶", "¤", "±", "×", "÷", "¦", "µ", "ß", "ŋ", "ħ",
                                                "Ω", "∆", "◊", "≠", "≈", "∞", "V", "X", "K", "R", "T", "H", "N", "M" };
static uint32_t unwritten_mix(uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
// A FIXED VOCABULARY (fp-engine, PR 244): the web shell caches each word's width, so the drifting words come from a few
// hundred made once, never new strings: after the first second every change is a cache hit. 5 lengths x 48 words.
static constexpr int UW_LENS = 5, UW_WORDS = 48;
static char g_uw_vocab[UW_LENS][UW_WORDS][32];
static void unwritten_vocab() {
    static bool made = false;
    if (made) return;
    made = true;
    const int NG = int(sizeof(UNWRITTEN_GLYPHS) / sizeof(UNWRITTEN_GLYPHS[0]));
    for (int L = 0; L < UW_LENS; ++L)
        for (int w = 0; w < UW_WORDS; ++w) {
            int n = 0;
            for (int k = 0; k < 2 + L; ++k)
                n += std::snprintf(g_uw_vocab[L][w] + n, size_t(32 - n), "%s",
                                   UNWRITTEN_GLYPHS[unwritten_mix(uint32_t(L * 7919 + w * 104729 + k * 31)) % uint32_t(NG)]);
        }
}
// the page: 4 paragraphs of symbol-words, the same shape for the same volume (seed); at each `step` one word in four turns
// into another of the SAME length, so the lines hardly move
static int unwritten_page(uint32_t seed, uint32_t step, char* out, int cap) {
    unwritten_vocab();
    int n = 0;
    for (int para = 0; para < 4 && n < cap - 64; ++para) {
        n += std::snprintf(out + n, size_t(cap - n), "<p=unwritten>");
        const int words = 9 + int(unwritten_mix(seed + 977u * uint32_t(para)) % 8u);
        for (int w = 0; w < words && n < cap - 48; ++w) {
            const uint32_t ws = unwritten_mix(seed ^ (uint32_t(para) * 131u + uint32_t(w) * 7919u));
            const int L = int(ws % uint32_t(UW_LENS));
            uint32_t pick = (ws >> 8) % uint32_t(UW_WORDS);
            if ((ws >> 20) % 4u == 0u) pick = (pick + step * 7u + uint32_t(w)) % uint32_t(UW_WORDS);   // a drifting word
            n += std::snprintf(out + n, size_t(cap - n), "%s%s", g_uw_vocab[L][pick], w + 1 < words ? " " : "");
        }
        n += std::snprintf(out + n, size_t(cap - n), "\n\n");
    }
    return n;
}
void define_book_styles() {
#if MM_HAVE_RICH_TEXT
    static bool done = false;
    if (done) return;
    done = true;
    // (drop=0: a title never takes a drop cap. The reading view gives one to a text's first paragraph when that paragraph
    //  says nothing of its own, and the first paragraph here is always the title)
    game::world_ui_text_style("title", "size=135% b align=center after=4 drop=0");
    game::world_ui_text_style("byline", "i align=center after=2");
    game::world_ui_text_style("call", "size=85% align=center color=#9a8a6a after=14");
    game::world_ui_text_style("heading", "size=120% b align=center before=8 after=6");
    game::world_ui_text_style("subheading", "b before=6 after=4");
    game::world_ui_text_style("quote", "i indent=24 after=6");
    game::world_ui_text_style("body", "align=justify indent=18 lh=1.35 after=4");
    game::world_ui_text_style("first", "align=justify lh=1.35 after=4 drop=3 dropcolor=#8a1c1c");
    game::world_ui_text_style("plain", "align=justify lh=1.35 after=4 drop=0");   // the first paragraph of a text with no drop cap
    // an UNWRITTEN volume's page (Reaction Mass): lines of symbols that will not settle into words (unwritten_page)
    game::world_ui_text_style("unwritten", "align=center lh=1.7 after=10 drop=0 color=#3d6f8e font=Space Grotesk");
    // each hand writes in its own face and ink (project/data/wheel.json "hands"). The Commonplace Book is NOT written
    // in the green hand: who writes green is inference only, never engineered (the lead, 2026-11-28)
    const Catalog& cat = catalog();
    for (int i = 0; i < cat.hand_count; ++i) {
        const Catalog::Hand& hd = cat.hands[i];
        char name[32], style[160];
        std::snprintf(name, sizeof(name), "hand_%s", hd.id);
        const char* col = hd.color[0] ? hd.color : (!std::strcmp(hd.id, "green") ? "#2f7a3a" : "#5a4e42");
        // UPRIGHT HANDS (art's project/assets/fonts.json "upright"; fp-art-ui 2026-12-13): a hand drawn upright is never
        // slanted by a synthetic italic (the Green Hand's open-top 4 against Flett's closed one is a clue, C-21); the rest
        // (the printed owners, the unknown) keep the italic of a note in the margin
        static const char* const UPRIGHT[] = { "green", "pencil", "flett", "tull", "quist", "mekhitar", "jaladri", "yusuf", "wen",
                                               "theodosia" };
        bool upright = false;
        for (const char* u : UPRIGHT) if (!std::strcmp(hd.id, u)) upright = true;
        std::snprintf(style, sizeof(style), "%sindent=24 lh=1.3 after=6 color=%s%s%s", upright ? "" : "i ", col,
                      hd.font[0] ? " font=" : "", hd.font);
        game::world_ui_text_style(name, style);
    }
    if (!cat.hand_of("green")) game::world_ui_text_style("hand_green", "indent=24 lh=1.3 after=6 color=#2f7a3a");   // (upright)
    // the Commonplace Book (J) is a HUD menu (the director's HUD): its title in the display face, its notes in the body face
    // (a family the engine does not have falls back to the UI font)
    game::world_ui_text_style("j_title", "size=135% align=center after=10 font=Cinzel color=#D4B26A");
    game::world_ui_text_style("j_note", "i align=center lh=1.3 font=Cormorant color=#D9D1BE");
#endif
}

// An unsolved explicit/hinted puzzle whose prompt object this is, or one of its parents (a kit
// piece's collision proxies are its children: looking at the proxy is looking at the piece).
const PuzzleDef* prompt_for(int e) {
    const LibraryState* lib = library();
    const Catalog& cat = catalog();
    for (int up = 0; up < 3 && e >= 0; ++up, e = game::W_entities().parent(e)) {
        const char* nm = object_name(e);
        for (int i = 0; i < cat.puzzle_count; ++i) {
            const PuzzleDef& p = cat.puzzles[i];
            if (p.tier == TIER_SILENT || p.prompt_object < 0 || !p.prompt[0]) continue;
            if (std::strcmp(cat.names.at(p.prompt_object), nm)) continue;
            if (lib && bit_get(reinterpret_cast<const uint32_t*>(lib->solved_bits), i)) continue;
            return &p;
        }
    }
    return nullptr;
}

// THE HINT QUERY (GDD §4.12): the first of `facts` this difficulty lets the player see — Easy any,
// Normal only what has been read, Hard none — as its Commonplace Book line, or "".
// THE GREEN HAND (GDD §4.12, ruled): a hint is a green-ink margin note, and it links to the
// glowing source passage in the Commonplace Book (J) — g_linked is that passage's fact.
int g_hud_body = -1;
uint32_t g_linked = 0;
bool g_linked_puzzle = false;          // the linked fact came from a puzzle being worked: its nudge, not its note
int g_prompt_puzzle = -1;              // the puzzle whose prompt object the crosshair is on
int g_worked_puzzle = -1;              // the puzzle looked at last (sticky): the one the hints are for, in its room
int g_journal_age = 0;                 // frames the journal has been open (its text is rebuilt every tenth)
// THE PUZZLE THE HINTS ARE FOR in a room (design ruling, 2026-11-28): the one worked last if it is here, else the first here, unsolved,
// that has a next step or a book still to read; -1 none
}  // namespace

// READING ALONG THE SHELF (the director, 2026-12-19): a page key with no page left that way opens the next book along the
// row of a book read where it stands (mm_hands.cpp shelf_row_step; OP_READ b = 1). The book in the hands never moves on.
// Going back, the book before opens at its last page: g_open_last is the item to open there
int g_open_last = -1;
bool read_along(const PlayerState* p, int pe, int dir) {
    if (!p || p->reading < 0 || p->reading == p->held) return false;
    const int to = shelf_row_step(p->reading, dir);
    if (to < 0) return false;                                // the row's end: it stays on its last (or first) page
    game::world_cmd_game(OP_READ, pe, to, 1, 0, 0);
    g_open_last = dir < 0 ? to : -1;
    return true;
}
int hint_puzzle_in(int room_idx, int body) {
    const Catalog& cat = catalog();
    if (room_idx < 0 || room_idx >= cat.room_count) return -1;
    const LibraryState* lib = library();
    auto ok = [&](int pi) {
        if (pi < 0 || pi >= cat.puzzle_count) return false;
        const PuzzleDef& pz = cat.puzzles[pi];
        if (pz.step_count <= 0 || pz.room < 0 || std::strcmp(cat.names.at(pz.room), cat.rooms[room_idx].id)) return false;
        if (lib && bit_get(reinterpret_cast<const uint32_t*>(lib->solved_bits), pi)) return false;
        return next_step(pi, body) >= 0;
    };
    if (ok(g_worked_puzzle)) return g_worked_puzzle;
    for (int pi = 0; pi < cat.puzzle_count; ++pi) if (ok(pi)) return pi;
    return -1;
}
namespace {
const char* hint_for(const uint32_t* facts, int n) {
    const KnowledgeView kv = knowledge_view(g_hud_body);     // THIS body's knowledge: nothing is shared
    if (!kv.known) return "";
    const int k = hint_pick(kv, facts, n, difficulty_now());
    if (k < 0) return "";
    const int fi = catalog().find_fact_hash(facts[k]);
    if (fi < 0) return "";
    g_linked = facts[k];
    return catalog().facts[fi].hint;
}
// the first book whose text teaches a fact (where the Commonplace Book says it was learned)
// INDEXED (2026-11-28, the 35k-volume house: the journal asks this per line every tenth frame, and
// each ask walked every item twice). Two tables answer exactly what the two walks did:
//   * the CATALOGUE's: fact -> the first item (catalogue order) whose text teaches it; built once
//     per catalogue load;
//   * the READ books': fact -> the first READ item (MMItem pool order) teaching it; one walk of the
//     pool per frame at most, however many lines ask.
const char* source_of(uint32_t fact) {
    const Catalog& cat = catalog();
    const int fi = cat.find_fact_hash(fact);
    if (fi < 0) return "";
    static std::vector<const char*> by_cat, by_read;   // per fact index: the book's name, or nullptr
    static const Catalog* cat_key = nullptr;
    static int cat_items = -1, cat_facts = -1;
    static uint64_t cat_print = 0;
    static unsigned read_frame = ~0u;
    static u32 read_n = ~0u;
    auto mark = [&](std::vector<const char*>& v, const ItemDef& d) {
        if (d.implicit_place >= 0 && d.implicit_place < int(v.size()) && !v[size_t(d.implicit_place)]) v[size_t(d.implicit_place)] = d.name;
        for (int t = 0; t < d.teach_count; ++t)
            if (d.teaches[t] >= 0 && d.teaches[t] < int(v.size()) && !v[size_t(d.teaches[t])]) v[size_t(d.teaches[t])] = d.name;
    };
    // which load: the counts, and the first and last item ids and fact hashes (a reload into the same
    // catalogue with the same counts is another load, cheaply told apart)
    uint64_t print = 1469598103934665603ULL;
    auto fold = [&](const char* str) { for (; str && *str; ++str) print = (print ^ uint8_t(*str)) * 1099511628211ULL; };
    if (cat.item_count > 0) { fold(cat.items[0].id); fold(cat.items[cat.item_count - 1].id); }
    if (cat.fact_count > 0) print = (print ^ cat.facts[0].hash ^ (uint64_t(cat.facts[cat.fact_count - 1].hash) << 32)) * 1099511628211ULL;
    if (cat_key != &cat || cat_items != cat.item_count || cat_facts != cat.fact_count || cat_print != print) {
        cat_key = &cat; cat_items = cat.item_count; cat_facts = cat.fact_count; cat_print = print;
        by_cat.assign(size_t(cat.fact_count), nullptr);
        for (int i = 0; i < cat.item_count; ++i) mark(by_cat, cat.items[i]);
        read_frame = ~0u;                                 // the read table indexes the same facts
    }
    {   // a book read that teaches it first (proofread #7: the primer's lesson was credited to the Catalogue)
        auto& comps = game::W_comps();
        const u32 n = comps.instance_count(u32(T.item));
        const unsigned frame = bliss_frame_number();
        if (frame != read_frame || n != read_n) {
            read_frame = frame; read_n = n;
            by_read.assign(size_t(cat.fact_count), nullptr);
            for (u32 i = 0; i < n; ++i) {
                const ItemState* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat < 0 || it->cat >= cat.item_count || !(it->flags & IF_READ)) continue;
                mark(by_read, cat.items[it->cat]);
            }
        }
        if (size_t(fi) < by_read.size() && by_read[size_t(fi)]) return by_read[size_t(fi)];
    }
    return size_t(fi) < by_cat.size() && by_cat[size_t(fi)] ? by_cat[size_t(fi)] : "";
}
int fact_hashes(const int32_t* idx, int n, uint32_t* out) {
    int m = 0;
    for (int i = 0; i < n; ++i) if (idx[i] >= 0 && idx[i] < catalog().fact_count) out[m++] = catalog().facts[idx[i]].hash;
    return m;
}

} // namespace

// THE HEADING ON ITS OWN PAGE (design ruling, 2026-12-07, via the lead): a two-page book whose text fits one page opens with its heading
// block on the left page (the title -- its volume numeral and subtitle in the name --, the byline, the call number, the text's
// own "# title", its "*as set down by...*" headnote, a "---" rule) and the text, with its drop cap, on the right. A text that
// runs past a page keeps the heading first and flows left to right, as before. "Fits" is the reading view's own pagination:
// the book opened with the break, and two pages is one spread. Scrolls and tablets (one page) keep theirs.
// g_reading_spread (e2e_hands): 2 heading left / text right, 1 flowed, 0 not a two-page book; g_reading_pages its pages
int g_reading_spread = 0;
int g_reading_pages = 0;
// where the text proper begins in rich markup: past `from`, the first paragraph that is not the heading block's (a "# "
// heading, the italic headnote before the first paragraph, a "---" break); -1 when there is none, or a break is there already
static int heading_break(const char* rich, int from) {
    const char* p = rich + from;
    bool brk = false;
    while (*p) {
        while (*p == '\n') ++p;
        if (!*p) return -1;
        const char* e = std::strstr(p, "\n\n");
        const char* end = e ? e : p + std::strlen(p);
        if (!std::strncmp(p, "<pagebreak>", 11)) {               // a rule: the heading's own break
            brk = true;
            p += 11;
            continue;
        }
        const bool head = !std::strncmp(p, "<p=heading>", 11);
        const bool headnote = !std::strncmp(p, "<p=body>", 8) && (!std::strncmp(p + 8, "<i>", 3) || !std::strncmp(p + 8, "<i ", 3));
        if (!head && !headnote) return brk ? -1 : int(p - rich);
        if (brk) return -1;                                        // (a heading after a rule: leave its own breaks be)
        p = end;
    }
    return -1;
}

// LOOK TEXTS (writing/look-texts.yaml): the look of a puzzle whose prompt object this is (or a parent of it, up to
// three), an unsolved one first; nullptr none
static const Catalog::Look* prop_look(int e);
static const Catalog::Look* look_for(int e) {
    const Catalog& cat = catalog();
    const LibraryState* lib = library();
    const Catalog::Look* solved = nullptr;
    const int e0 = e;
    if (e >= 0)                                          // a staged card (the endings' and the bridge's): its own words
        if (const Catalog::Look* L = cat.look_of(4, int32_t(fact_hash(object_name(e))))) return L;
    for (int up = 0; up < 3 && e >= 0; ++up, e = game::W_entities().parent(e)) {
        const char* nm = object_name(e);
        for (int i = 0; i < cat.puzzle_count; ++i) {
            const PuzzleDef& p = cat.puzzles[i];
            if (p.prompt_object < 0 || std::strcmp(cat.names.at(p.prompt_object), nm)) continue;
            const Catalog::Look* L = cat.look_of(0, i);
            if (!L) continue;
            if (!(lib && bit_get(reinterpret_cast<const uint32_t*>(lib->solved_bits), i))) return L;
            if (!solved || (!solved->done[0] && L->done[0])) solved = L;      // (two on one thing, both solved: the one that says so)
        }
        if (solved) return solved;
    }
    return e0 >= 0 && !state_of<ItemState>(T.item, e0) ? prop_look(e0) : nullptr;   // a puzzle's or an item's look wins
}
// A PROP'S LOOK (writing's look-texts props / props_by_room, 2026-11-28): the art piece the crosshair is on (its proxy's
// parent, up to three) by its mesh, the room's own look first; name alone when it has no examine
static const Catalog::Look* prop_look(int e) {
    if (T.mesh < 0) return nullptr;
    auto& comps = game::W_comps();
    static int f_mesh = -2;
    if (f_mesh == -2) {
        f_mesh = -1;
        const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
        for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "mesh")) f_mesh = int(i);
    }
    if (f_mesh < 0) return nullptr;
    for (int up = 0; up < 3 && e >= 0; ++up, e = game::W_entities().parent(e)) {
        if (!comps.has(u32(T.mesh), e)) continue;
        char mesh[64];
        std::snprintf(mesh, sizeof(mesh), "%s", game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, u32(f_mesh)))));
        if (char* dash = std::strrchr(mesh, '-')) if (dash[1] >= '0' && dash[1] <= '9') *dash = 0;   // a part: SM_X-1 is SM_X
        const int ri = room_idx_at(world_pos(e));
        if (const Catalog::Look* L = catalog().look_of_prop(ri >= 0 ? catalog().rooms[ri].id : "", mesh)) return L;
    }
    return nullptr;
}
// the hover NAME of a thing (design ruling 2026-11-27: name + action): writing's look name, else the object's own
const char* display_name(int e) {
    const Catalog::Look* L = look_for(e);
    if (L && L->name[0]) return L->name;
    // a collider's proxy (art's COL_* / UCX_* children: round 43's four-poster offered "COL_FourPoster_Post_1  [F] examine")
    // is named by the thing it belongs to
    for (int up = 0; up < 3 && e >= 0; ++up) {
        const char* nm = object_name(e);
        if (std::strncmp(nm, "COL_", 4) && std::strncmp(nm, "UCX_", 4)) return nm;
        const int pe = game::W_entities().parent(e);
        if (pe < 0) return nm;
        e = pe;
    }
    return object_name(e);
}
// a name that is an authoring id ("cellar-archive.chest-117 (note)"), not words for a player
bool is_authoring_id(const char* nm) {
    const char* dot = std::strchr(nm, '.');
    const char* space = std::strchr(nm, ' ');
    return dot && dot[1] && dot[1] != ' ' && (!space || dot < space);
}
// a place's name: its own, or (named by its authoring id) the place of the thing it takes, by that thing's own name
// (lighting's round 27 recheck)
const char* place_name(int slot, char* out, size_t cap) {
    const char* nm = display_name(slot);
    const SlotState* s = state_of<SlotState>(T.slot, slot);
    const SlotRule* r = s ? slot_rule(s->rule_idx) : nullptr;
    if (!r || r->kind != RULE_ID || !is_authoring_id(nm)) return nm;
    const int ci = catalog().find_item(r->text);
    std::snprintf(out, cap, "The place for %s", ci >= 0 ? catalog().items[ci].name : "it");
    return out;
}
// EXAMINE (F, design ruling 2026-11-27): what a thing's examine line says ("" for none): writing's look line, else (a
// prompt object) its puzzle's prompt words; a thing that is not a book: its look line
bool is_prompt_object(int e) { return prompt_for(e) != nullptr; }
const char* examine_text(int e) {
    if (state_of<DoorState>(T.door, e) && door_shut(e) == DOOR_LOCKED) {       // (a locked door: why)
        static char why[480];
        return door_reason(e, why, sizeof(why));
    }
    if (const Catalog::Look* L = look_for(e); L && L->examine[0]) {
        // (a puzzle's thing once it is solved: look_for gives a solved one only when none on it is open)
        const LibraryState* lib = library();
        return L->kind == 0 && L->done[0] && lib && bit_get(reinterpret_cast<const uint32_t*>(lib->solved_bits), L->index) ? L->done : L->examine;
    }
    if (const PuzzleDef* pz = prompt_for(e)) return pz->prompt;
    if (const ItemState* it = state_of<ItemState>(T.item, e); it && it->cat >= 0 && !catalog().items[it->cat].is_book)
        if (const Catalog::Look* L = catalog().look_of(1, it->cat); L && L->examine[0]) return L->examine;
    return "";
}

bool g_toast_up = false;                         // a message is on the screen (the pad's View skips it before it stops the voice)
char g_objective_dbg[480] = "";                  // (tests: the HUD's objective line and note this frame, mm_debug_objective)
int resource_counter(int key) {
    for (int k = 0; k < 5; ++k) if (key >= 0 && key == ledger_key(catalog().ledger, RESOURCES[k])) return k;
    return -1;
}
void hud_gains_forget() { for (GainNote& g : g_gain) g.forget(); }
const char* hud_gain_text(int counter) {
    static char t[16];
    const i32 n = counter >= 0 && counter < 5 ? g_gain[counter].sum : 0;
    std::snprintf(t, sizeof(t), n ? "%+d" : "", int(n));
    return t;
}
// (round 2, art-ui's) HOW MUCH A HUD WORD OF `size` (the HUD canvas's units) GROWS ON THIS SCREEN: the engine draws every word at
// least at its floor (the game's, set on small screens by mm_play_moments.cpp, or the player's own minimum), so a box made for
// the authored size must grow by as much to hold it. 1 on a large screen. `any`: a node on the HUD's canvas
static float hud_text_grow(int any, float size) {
#if defined(MM_HAVE_TEXT_FLOOR)
    const float fl = std::fmax(game::world_ui_min_text_floor(), game::world_ui_min_text_px());
    float rr[4];
    const int cv = any >= 0 ? game::W_entities().parent(any) : -1;
    if (fl > 0.f && cv >= 0 && game::world_ui_rect(cv, rr) && rr[3] > 0.f) return std::fmax(1.f, fl / (size * rr[3] / 900.f));
#else
    (void)any; (void)size;
#endif
    return 1.f;
}

void hud_frame(int, HudState* h, float dt_ms) {
    BootLap bl;                                           // (the first sim ticks' window only: hud_frame by section, in the boot-phases line)
    const FrameView& v = frame_view();
    const PlayerState* p = state_of<PlayerState>(T.player, v.player);
    char line[512];
    if (!catalog_ok()) {
        std::snprintf(line, sizeof(line), "DATA ERROR: %s", catalog_error());
        set_status(h->status, line);
        return;
    }
    if (!p) return;
    g_hud_body = v.player;
    if (h->fade >= 0) {                        // a portal journey: up from black (src/mm_player.cpp)
        static float shown = -1.f;
        // (the black stands over the pause card and Settings: with one of them up it goes, and their shade is the black, below)
        const float black = pause_card_open() || sound_panel_open() ? 0.f : v.fade;
        if (black != shown) { game::world_ui_set(h->fade, bliss::UIF_BG_A, black); shown = black; }
    }
    audio_frame(v.player, dt_ms);              // cues the sim named, the room's music and tone, footsteps
    pet_audio_frame();                         // Novel's paws
    voice_frame(dt_ms, g_toast_up);           // the narration (mm_voice.cpp)
    moments_frame(dt_ms);                      // the endings' grade and the Turning's lamps (mm_moments.cpp)
    g_linked = 0;
    g_linked_puzzle = false;
    g_prompt_puzzle = -1;

    bl.mark("hud.0_top");
    // ---- what the hands are on ----
    line[0] = 0;
    if (v.target >= 0 && v.what == Q_ITEMS) {
        const ItemState* it = state_of<ItemState>(T.item, v.target);
        const ItemDef* d = (it && it->cat >= 0) ? &catalog().items[it->cat] : nullptr;
        if (d) {
            // THE HOVER SHOWS THE TITLE (design ruling, playtest 2026-11-27d #2: "? · 0.09 · STR · f" read as broken text): the call
            // number is read in the book (the reader's call line), not shown at a glance
            char cn[64];
            cn[0] = 0;
            // NAME + ACTION only (the director's HUD; writing 2026-11-28): a flighty book's or a Severed one's state is read, not hovered
            const char* extra = "";
            const Catalog::Look* L = d->is_book ? nullptr : catalog().look_of(1, it->cat);
            if (p->held >= 0)                              // the stack of four: a loose book while one is held
                std::snprintf(line, sizeof(line), "%s      [LMB] stack it", item_title(*d));
            else
                std::snprintf(line, sizeof(line), "%s%s%s%s      [LMB] take%s%s", item_title(*d), cn[0] ? "   " : "", cn, extra,
                              f_offer(d, L, v.target), mark_offer(v, p, it->mode == IM_SLOTTED ? it->slot : -1));
        }
    } else if (v.target >= 0 && v.what == Q_LAMPS) {
        const LampState* l = state_of<LampState>(T.lamp, v.target);
        if (l) {
            const char* fuel = game::W_table().get_str(u32(l->fuel));
            (void)fuel;                                    // (the first lighting's cost is said when it is refused)
            std::snprintf(line, sizeof(line), "%s      [LMB] %s", display_name(v.target), l->lit ? "snuff" : "kindle");
        }
    } else if (v.target >= 0 && v.what == Q_SLOTS) {
        const SlotState* s = state_of<SlotState>(T.slot, v.target);
        if (s) {
            // NAME + ACTION: a shelf's place, or the place's own name (a hook, a socket); nothing on a taken one
            const SlotRule* r = slot_rule(s->rule_idx);
            char place[200];
            const char* nm = place_name(v.target, place, sizeof(place));
            if (s->occupant < 0)
                std::snprintf(line, sizeof(line), "%s      [LMB] %s%s", (r && r->kind == RULE_SHELF) ? "Shelf" : nm, hold_kind(p->held) ? "put it here" : "shelve it here",
                              mark_offer(v, p, v.target));
        }
    } else if (v.target >= 0 && v.what == Q_USE) {
        if (const PetState* s = state_of<PetState>(T.pet, v.target)) {       // Novel (GDD §4.15)
            if (s->mode == PM_STUFFED) std::snprintf(line, sizeof(line), "Stuffed Cat      [LMB] look");
            else std::snprintf(line, sizeof(line), "%s      [LMB] pet", object_name(v.target));
        } else if (const UseState* u = state_of<UseState>(T.use, v.target); u && u->kind == UK_CHOICE) {
            char opt[48];
            std::snprintf(line, sizeof(line), "%s: %s      [LMB] change it", display_name(v.target), choice_option(v.target, u, opt, sizeof(opt)));
        } else if (u) {
            // THINGS YOU USE SAY WHAT LMB DOES (writing's onboarding gap 11: the press read "[F] examine" only): a station
            // is worked, a wheel turned, a bell rung, a door, cupboard, case or drawer opened; anything else used
            const char* nm = display_name(v.target);
            const bool opens = std::strstr(nm, "Door") || std::strstr(nm, "Cupboard") || std::strstr(nm, "Case") ||
                               std::strstr(nm, "Drawer") || std::strstr(nm, "Chest") || std::strstr(nm, "Coffer") ||
                               std::strstr(nm, "Lid") || std::strstr(nm, "Hatch");
            static char desk_act[48];
            const char* act = u->kind == UK_STATION ? "work it" : u->kind == UK_WHEEL ? "turn it" : u->kind == UK_BELL ? "ring it"
                            : opens ? "open" : !std::strcmp(object_name(v.target), "Circulation Desk")
                            ? text_of(desk_act, sizeof(desk_act), "crafting_panel.desk_hover", "refine") : "use";
            const Catalog::Look* L = look_for(v.target);
            const bool ex = L && L->examine[0];
            if (use_spent(u)) std::snprintf(line, sizeof(line), "%s%s", nm, ex ? "      [F] examine" : "");   // (open, or empty: only looked at)
            else std::snprintf(line, sizeof(line), "%s      [LMB] %s%s", nm, act, ex ? "   [F] examine" : "");
        } else if (state_of<DoorState>(T.door, v.target)) {
            // (a locked one is not offered as a way through: it says so, and F or a press says why)
            const Amounts* price = nullptr;
            const DoorShut shut = door_shut(v.target, &price);
            if (shut == DOOR_LOCKED) std::snprintf(line, sizeof(line), "%s (locked)      [F] examine", display_name(v.target));
            else if (shut == DOOR_PRICED && price && price->n) {
                char cost[64] = "";
                for (int k = 0; k < price->n; ++k) {
                    const size_t len = std::strlen(cost);
                    std::snprintf(cost + len, sizeof(cost) - len, "%s%d %s", k ? " and " : "", int(price->amount[k]), catalog().ledger.name[price->key[k]]);
                }
                std::snprintf(line, sizeof(line), "%s (locked)      [LMB] open it for %s", display_name(v.target), cost);
            } else std::snprintf(line, sizeof(line), "%s      [LMB] go through", display_name(v.target));
        } else if (drop_lid_shut(v.target)) {
            char act[64];
            std::snprintf(line, sizeof(line), "%s      [LMB] %s   [F] examine", display_name(v.target), text_of(act, sizeof(act), "drop.open_lid", "open the lid"));
        }
    }
    // HOVER IS NAME + ACTION (design ruling, 2026-11-27: "Display case  [LMB] open"); a prompt's words are its EXAMINE line (F)
    if (!line[0]) {                                        // a thing with a look of its own (solved or not)
        const int at = v.target >= 0 ? v.target : v.looked_at;
        if (const Catalog::Look* L = look_for(at); L && (L->name[0] || L->examine[0]))
            std::snprintf(line, sizeof(line), "%s%s", display_name(at), L->examine[0] ? "      [F] examine" : "");
    }
    if (!line[0] && p->held >= 0 && v.target < 0)          // (a thing under the crosshair that full hands cannot take: why)
        if (const ItemState* it = state_of<ItemState>(T.item, v.looked_at); it && it->cat >= 0 && it->mode == IM_LOOSE) {
            char why[96];
            std::snprintf(line, sizeof(line), "%s: %s", item_title(catalog().items[it->cat]), text_of(why, sizeof(why), "thing_hands_full", "your hands are full"));
        }
    if (const PuzzleDef* pz = prompt_for(v.target >= 0 ? v.target : v.looked_at)) {
        size_t len = std::strlen(line);
        if (!len) std::snprintf(line, sizeof(line), "%s      [F] examine", display_name(v.target >= 0 ? v.target : v.looked_at));
        uint32_t hf[4];
        const int nh = fact_hashes(pz->hints, pz->hint_count, hf);
        g_prompt_puzzle = int(pz - catalog().puzzles);
        // THE PUZZLE WORKED (the hints, design ruling 2026-11-28): the one looked at last is the one the journal's next step and H's
        // marked book are for, in its room; finding the first on Easy or Normal says where the help is (teaching first_hint)
        (void)nh;
        if (pz->step_count > 0) {
            g_worked_puzzle = g_prompt_puzzle;
            // (writing fccbeffc: first_hint on Easy, first_hint_normal on Normal, at the first puzzle found)
            if (difficulty_now() == DIFF_EASY) teach(TEACH_first_hint);
            else if (difficulty_now() == DIFF_NORMAL) teach(TEACH_first_hint_normal);
        }
        (void)len;
    }
    if (v.target >= 0 && v.what == Q_ITEMS) {              // a cursed thing: how its curse ends
        const ItemState* it = state_of<ItemState>(T.item, v.target);
        const ItemDef* d = (it && it->cat >= 0) ? &catalog().items[it->cat] : nullptr;
        if (d && d->curse >= 0 && it->curse_active) {
            const CurseDef& c = catalog().curses[d->curse];
            uint32_t hf[4];
            hint_for(hf, fact_hashes(c.hints, c.hint_count, hf));
        }
    }
    // a menu up (the pause card, a menu panel) has the floor too: the world's prompt and the toasts wait behind it
    const bool menu_up = menu_holds_screen();
    // (the prompt stands over the crosshair on its plate, clear of the pale marker in the gap aimed at: mm_play_text.cpp)
    const bool has_floor = p->reading >= 0 || v.journal_open || menu_up;
    set_text(h->target, "");
    // (the view not yet captured, and nothing aimed at: the word to click)
    play::prompt(has_floor ? "" : line[0] ? on_pad(line) : !look_captured() ? "Click to look around." : "", p->held >= 0 ? v.mark_top : -1.f);

    bl.mark("hud.1_hands_hover");
    // ---- THE EDGE GLOW (design ruling, r41: "the edges of the screen don't glow in the direction of an off-screen shelf when holding
    //      a book (in easy) instead we see a tiny little arrow at the edge of the screen, this is bad"; was the edge hint's
    //      mark, playtest 2026-11-27b). While a book is held and its shelf is out of view, on Easy and Medium (never Hard:
    //      logic/knowledge.h edge_hint), the screen's side toward the shelf glows: a soft amber band along the whole side,
    //      strongest at the edge and fading inward (project/sprites/hud_edge_glow_{l,r,u}.png, art/tools/edge_glow_sprites.py),
    //      wider and brighter the further the shelf is out of view. Left or right, and above, each its own band: a shelf
    //      off to one side and above lights both, and they blend at the corner. Each fades in and out over 0.25 s. A shelf
    //      below the view (a low row at the keeper's feet) lights the bottom too, but faint and shallow: the held books stand
    //      there (the lead, 2026-12-10: it had no hint at all). The old marks (h->edge_*) stay hidden ----
    {
        float want[4] = { 0, 0, 0, 0 };                     // left, right, up, down: 0 none, else how far out (0..1]
        bool any = false;
        const ItemState* hit = state_of<ItemState>(T.item, p->held);
        const LibraryState* lib = library();
        if (hit && hit->cat >= 0 && catalog().items[hit->cat].is_book && lib && p->reading < 0 && !v.journal_open && !menu_up) {
            const int home = shelf_home_slot(p->held);
            if (home >= 0 && in_world(home) && same_room(home, v.player)) {   // (a home in this room; another room's is nowhere here)
                const float* me = game::world_render_pos(v.player);
                const float ex = me[0], ey = me[1] + p->eye_cur / 1000.f, ez = me[2];
                const float* hp = game::world_render_pos(home);
                const float dx = hp[0] - ex, dy = hp[1] - ey, dz = hp[2] - ez;
                // a rising yaw turns LEFT (forward is (sin y, cos y), right is (-cos y, sin y)): right = look - bearing
                const double look = double(u32(p->yaw)) * (360.0 / 4294967296.0);
                double right = look - std::atan2(dx, dz) * (180.0 / 3.14159265358979);
                while (right > 180.0) right -= 360.0;
                while (right < -180.0) right += 360.0;
                // a positive pitch looks DOWN (as the look sets it): the shelf's height in view is its elevation PLUS the
                // pitch (the lead's shot of the director's build, 2026-11-28)
                double pitch = double(p->pitch) * (360.0 / 4294967296.0);
                if (pitch > 180.0) pitch -= 360.0;
                const double up = std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * (180.0 / 3.14159265358979) + pitch;
                const EdgeHint e = edge_hint(float(right), float(up), lib->difficulty);
                if (e != EDGE_NONE) {                        // (out of view, not Hard: edge_hint's rules)
                    const float HX = 40.f, HY = 28.f;       // edge_hint's half fields of view
                    auto out = [](double past, double full) { const double t = past / full; return float(t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t); };
                    // a little glow just past the view's edge, all of it by 60 degrees beyond (behind: full)
                    if (right < -HX) want[0] = 0.15f + 0.85f * out(-right - HX, 60.0);
                    if (right > HX) want[1] = 0.15f + 0.85f * out(right - HX, 60.0);
                    if (up > HY) want[2] = 0.15f + 0.85f * out(up - HY, 45.0);
                    if (up < -HY) want[3] = 0.15f + 0.85f * out(-up - HY, 45.0);
                    any = want[0] + want[1] + want[2] + want[3] > 0.f;
                }
            }
        }
        const int marks[4] = { h->edge_l, h->edge_r, h->edge_u, h->edge_d };
        for (int k = 0; k < 4; ++k)
            if (marks[k] >= 0) game::world_ui_set(marks[k], bliss::UIF_VISIBLE, 0.f);
        // the bands: made the first time they are wanted, on the HUD's canvas (the marks' parent), never hit-tested
        static int band[4] = { -1, -1, -1, -1 };
        static float shown[4] = { 0, 0, 0, 0 }, reach[4] = { 0, 0, 0, 0 };
        const int canvas = marks[0] >= 0 ? game::W_entities().parent(marks[0]) : -1;
        auto& ents = game::W_entities();
        for (int k = 0; k < 4; ++k) {
            if (band[k] >= 0 && !(ents.is_object(band[k]) && ents.parent(band[k]) == canvas)) band[k] = -1;   // (a scene reload took it)
            if (band[k] < 0 && want[k] > 0.f && canvas >= 0) {
                const int e = game::world_ui_add(canvas, bliss::UI_PANEL);
                if (e >= 0) {
                    // left: anchored to the left side, full height; right: the right side; up: the top, full width; down:
                    // the bottom (the RectTransform measures offset_r / offset_b inward: negated). Its depth is set below
                    const float ax0 = k == 1 ? 1.f : 0.f, ax1 = k == 0 ? 0.f : 1.f, ay0 = k == 3 ? 1.f : 0.f, ay1 = k == 2 ? 0.f : 1.f;
                    const float f[][2] = { { bliss::UIF_ANCHOR_MIN_X, ax0 }, { bliss::UIF_ANCHOR_MAX_X, ax1 },
                                           { bliss::UIF_ANCHOR_MIN_Y, ay0 }, { bliss::UIF_ANCHOR_MAX_Y, ay1 },
                                           { bliss::UIF_OFFSET_L, 0 }, { bliss::UIF_OFFSET_T, 0 }, { bliss::UIF_OFFSET_R, 0 },
                                           { bliss::UIF_OFFSET_B, 0 }, { bliss::UIF_BG_A, 0 }, { bliss::UIF_BORDER_A, 0 },
                                           { bliss::UIF_BORDER_W, 0 }, { bliss::UIF_IMG_FIT, 0 }, { bliss::UIF_INTERACTIVE, 0 } };
                    for (const auto& kv : f) game::world_ui_set(e, int(kv[0]), kv[1]);
                    static const char* const SPRITE[4] = { "hud_edge_glow_l", "hud_edge_glow_r", "hud_edge_glow_u", "hud_edge_glow_d" };
                    game::world_ui_set_image(e, SPRITE[k]);
                    band[k] = e;
                }
            }
            // 0.25 s in and out; how far out eases toward the new reach so the band grows smoothly as the view turns
            const float step = dt_ms / 250.f;
            const float target = want[k] > 0.f ? 1.f : 0.f;
            shown[k] = shown[k] < target ? std::min(target, shown[k] + step) : std::max(target, shown[k] - step);
            if (want[k] > 0.f) reach[k] += (want[k] - reach[k]) * std::min(1.f, dt_ms / 120.f);
            if (band[k] < 0) continue;
            if (shown[k] <= 0.f) { game::world_ui_set(band[k], bliss::UIF_VISIBLE, 0.f); continue; }
            const float faint = k == 3 ? 0.7f : 1.f;           // (the bottom: fainter, under the held books; at half it barely showed)
            const float depth = (70.f + 110.f * reach[k]) * (k == 3 ? 0.85f : 1.f);   // canvas px (900 tall): 70 just out, 180 behind
            if (k == 0) game::world_ui_set(band[k], bliss::UIF_OFFSET_R, -depth);
            else if (k == 1) game::world_ui_set(band[k], bliss::UIF_OFFSET_L, -depth);
            else if (k == 2) game::world_ui_set(band[k], bliss::UIF_OFFSET_B, -depth);
            else game::world_ui_set(band[k], bliss::UIF_OFFSET_T, -depth);
            const float ease = shown[k] * shown[k] * (3.f - 2.f * shown[k]);
            game::world_ui_set(band[k], bliss::UIF_IMG_R, g_icon_tint[0] * 0.55f + 0.45f);   // the accent, warmed toward
            game::world_ui_set(band[k], bliss::UIF_IMG_G, g_icon_tint[1] * 0.55f + 0.30f);   // candle amber so it reads as
            game::world_ui_set(band[k], bliss::UIF_IMG_B, g_icon_tint[2] * 0.55f + 0.05f);   // light, not paint
            game::world_ui_set(band[k], bliss::UIF_IMG_A, faint * ease * (0.30f + 0.40f * reach[k]));
            game::world_ui_set(band[k], bliss::UIF_VISIBLE, 1.f);
        }
        if (any) teach(TEACH_first_edge_mark);
    }

    bl.mark("hud.2_edge_glow");
    // ---- what they hold ----
    if (const ItemState* it = state_of<ItemState>(T.item, p->held)) {
        const ItemDef* d = it->cat >= 0 ? &catalog().items[it->cat] : nullptr;
        // (the title and its keys on the pill at the top; what to do with it is the teaching's to say, and the prompt's)
        const Catalog::Look* L = d && !d->is_book ? catalog().look_of(1, it->cat) : nullptr;
        std::snprintf(line, sizeof(line), "%s      %s[G] drop%s", d ? item_title(*d) : object_name(p->held), d && !d->is_book ? "[LMB] set down   " : "", f_offer(d, L, p->held));
        play::held(on_pad(line));
        line[0] = 0;
        if (p->reading >= 0) std::snprintf(line, sizeof(line), "%s", difficulty_now() == DIFF_HARD ? "[F] close the book   [P] pin a passage in your journal" : "[F] close the book");
        uint32_t hf[1];
        const int nf = (d && d->place_fact >= 0) ? 1 : 0;      // where it shelves
        if (nf) hf[0] = catalog().facts[d->place_fact].hash;
        hint_for(hf, nf);
    } else {
        play::held("");
        // ([P] only on Hard: on Easy and Normal reading notes every fact, so P had nothing to do: writing's gap 12)
        std::snprintf(line, sizeof(line), "%s", p->reading < 0 ? "" : difficulty_now() == DIFF_HARD ?
                      "[F] close the book   [P] pin a passage in your journal" : "[F] close the book");
    }
    play::tip(on_pad(teach_line()));
    set_status(h->status, line);

    // ---- the ledger ----
    {
        const Catalog& cat = catalog();
        int len = 0;
        line[0] = 0;
        for (int k = 0; k < LEDGER_KEYS && len < int(sizeof(line)) - 48; ++k) {
            if (!cat.ledger.name[k][0]) continue;
            const i32 v2 = ledger_balance(k);
            if (k >= LK_CONSUMABLE0 && k < LK_RENOWN && v2 == 0) continue;     // only stocked consumables
            len += std::snprintf(line + len, sizeof(line) - size_t(len), "%s%s %d", len ? "   " : "", cat.ledger.name[k], int(v2));
        }
        set_text(h->ledger, line);
    }

    // ---- the room and the body ----
    {
        const int re = room_at(world_pos(v.player));
        const RoomState* r = state_of<RoomState>(T.room, re);
        int len = 0;
        line[0] = 0;
        if (r && r->room_idx >= 0) {
            const RoomDef& rd = catalog().rooms[r->room_idx];
            static const char* const ROLES[6] = { "storage", "catalogue", "study", "workshop", "story", "forbidden" };
            char roles[96] = {};
            int rl = 0;
            for (int b = 0; b < 6; ++b)
                if (rd.roles >> b & 1) rl += std::snprintf(roles + rl, sizeof(roles) - size_t(rl), "%s%s", rl ? ", " : "", ROLES[b]);
            len = std::snprintf(line, sizeof(line), "%s   %d%% restored (%d/%d)   %s%s", rd.name, int(r->restoration),
                                int(r->slots_correct), int(r->slots_total), roles, r->unlocked ? "" : "   [locked]");
        }
        // THE CURSE IS THE BOOK'S (design ruling, 2026-11-28: "you don't hold any curses"; writing 7cf9d16f): the line reads the
        // book in hand and the cursed books in the satchel (it counts as held), by writing's label for the kind
        {
            static const char* const KIND_KEY[CK_KIND_COUNT] = { "", "flees", "heavy", "darkens", "repels", "", "", "", "grants",
                                                                 "possesses", "scatters", "attracts", "whispers", "auto-sort", "", "" };
            auto curse_of = [&](int item) {
                const ItemState* it = state_of<ItemState>(T.item, item);
                if (!it || it->cat < 0 || catalog().items[it->cat].curse < 0) return;
                const CurseDef& c = catalog().curses[catalog().items[it->cat].curse];
                if (c.boon || len >= int(sizeof(line)) - 96) return;
                char key[64], lab[48], ln[120], st[48];
                std::snprintf(key, sizeof(key), "curses.%s.label", c.kind < CK_KIND_COUNT ? KIND_KEY[c.kind] : "");
                text_of(lab, sizeof(lab), key, "a curse");
                text_of(ln, sizeof(ln), "curse_line.curse", "Curse: {label}", { "{label}", lab });
                if (it->flags & IF_DISPELLED) text_of(st, sizeof(st), "curse_line.dispelled", "(quiet for good)");
                else if (it->still > 0) {
                    char sec[12];
                    std::snprintf(sec, sizeof(sec), "%d", int(it->still / (game::world_sim_hz() > 0 ? game::world_sim_hz() : 10)));
                    text_of(st, sizeof(st), "curse_line.quieted", "(quiet for {s} s)", { "{s}", sec });
                } else text_of(st, sizeof(st), "curse_line.while_held", "(while held)");
                len += std::snprintf(line + len, sizeof(line) - size_t(len), "   |   %s %s", ln, st);
            };
            curse_of(p->held);
            for (int k = 0; k < MM_BAG_CAP; ++k) if (p->bag_items[k] >= 0) curse_of(p->bag_items[k]);
        }
        if (view_debug()) {
            std::snprintf(line + len, sizeof(line) - size_t(len), "   |   [debug] look: %s   physics: %s   %s",
                          v.look_mode, physics().name(), catalog_error());
        }
        set_text(h->room, line);
    }

    // ---- NO HUD HINTS AT ALL (design ruling, 2026-11-28): the hints are the Commonplace Book's (the next step) and H's (the book that
    //      knows, lit); the HUD's hint line stays empty ----
    {
        set_text(h->hint, "");
        // READING, it stands below the reader's panel (design ruling, playtest 2026-11-27d: "the green line at the bottom of the
        // reading panel is nearly invisible", drawn over the panel's foot); else under the crosshair, as authored
        static int at_reader = -1, at_stamp = -1;
        if (at_stamp != hud_stamp()) { at_stamp = hud_stamp(); at_reader = -1; }
        const int want_reader = p->reading >= 0 ? 1 : 0;
        if (h->hint >= 0 && want_reader != at_reader) {
            at_reader = want_reader;
            game::world_ui_set(h->hint, bliss::UIF_OFFSET_T, want_reader ? 182.f : 116.f);
            game::world_ui_set(h->hint, bliss::UIF_OFFSET_B, want_reader ? -208.f : -142.f);   // (measured inward: negated)
        }
    }

    // ---- THE CONTROLS PAGE SAYS RIGHT CLICK CASTS (the director, 2026-12-14): a scene authored before tools/hud_ops.py's
    //      new line still reads "Q / N  cast, next spell"; that line is put right once a scene ----
    {
        static int fixed_for = -1;
        const int st = hud_stamp();
        if (st != fixed_for) {
            fixed_for = st;
            auto& ents = game::W_entities();
            auto fix = [&](auto&& self, int e, int depth) -> void {
                for (int c = e > 0 ? ents.first_child(e) : -1; c > 0; c = ents.next_sibling(c)) {
                    const char* t = game::world_ui_text(c);
                    if (t && !std::strncmp(t, "Q / N  cast", 11))
                        game::world_ui_set_text(c, "Right click / Q  cast      N  next spell      7 8 6  compose");
                    if (depth < 4) self(self, c, depth + 1);
                }
            };
            fix(fix, find_object("HUD Controls"), 0);
        }
    }

    // ---- THE SPELL LINE (the director, 2026-12-14: "N shows nothing", the spell chosen could not be told): while a spell is
    //      chosen, its name and its cost per cast stay on the line, quiet; when N is pressed (the same spell or another),
    //      or the verb and matter being composed change, the line is bright for three seconds. (Before, it showed only
    //      while switching: an always-on KEY line had been called bad design -- this is the spell, not its keys) ----
    {
        const SpellBook& b = catalog().spellbook;
        SpellView sv = spell_view(const_cast<PlayerState*>(p));
        static int was_spell = -2, was_verb = -2, was_object = -2, was_pick = -1;
        static float left_ms = 0.f;
        if (v.spell != was_spell || v.verb != was_verb || v.object != was_object || spell_pick_serial() != was_pick) {
            if (was_spell != -2) left_ms = 3000.f;           // (not at the start: nothing was switched)
            was_spell = v.spell; was_verb = v.verb; was_object = v.object; was_pick = spell_pick_serial();
        }
        left_ms = left_ms > dt_ms ? left_ms - dt_ms : 0.f;
        set_text(h->spell, "");
        char next[24] = "";                                  // (its key's cap, or the pad's button)
        {
            const char* k = on_pad("[N]");
            const size_t n = std::strlen(k);
            if (n > 2) std::snprintf(next, sizeof(next), "%.*s", int(n - 2), k + 1);
        }
        if (left_ms > 0.f && (v.verb >= 0 || v.object >= 0)) {
            char pv[64], pm[64], both[140];
            text_of(pv, sizeof(pv), "spell_line.pick_verb", "a verb");
            text_of(pm, sizeof(pm), "spell_line.pick_matter", "a matter");
            std::snprintf(both, sizeof(both), "%s + %s", v.verb >= 0 ? b.parts[v.verb].name : pv, v.object >= 0 ? b.parts[v.object].name : pm);
            play::spell("", "Compose", both, "");
        } else if (v.spell >= 0 && v.spell < b.spell_count) {
            const SpellDef& s = b.spells[v.spell];
            const SpellParams pr = spells_params(s, sv);
            char cost[64] = "free", ic[48];
            if (pr.cost.n) {
                int o = 0;
                for (int k = 0; k < pr.cost.n && o < int(sizeof(cost)) - 24; ++k)
                    o += std::snprintf(cost + o, sizeof(cost) - size_t(o), "%s%d %s", k ? ", " : "", int(pr.cost.amount[k]),
                                       catalog().ledger.name[pr.cost.key[k]]);
            }
            std::snprintf(ic, sizeof(ic), "spell.%s", s.id);
            play::spell(ic, s.name, cost, next);
        } else play::spell("", "", "", "");
    }

    // ---- THE OBJECTIVE (design ruling, 2026-12-13; project/data/objectives.json): the current one on its line under the room
    //      plaque, with its count ("3 / 10"); as one completes, its note for a few seconds ("Done: ..." or its done_text).
    //      Hidden while reading or with a menu up. A load or a new scene shows no note for what was done before it ----
    {
        const int line_e = find_object("HUD Objective"), note_e = find_object("HUD Objective Note");
        static int seen_serial = -1;
        static float note_ms = 0.f;                           // (the tests' g_objective_dbg: the note is up)
        static char note[200] = "";
        const int serial = objective_serial();
        if (seen_serial < 0 || serial < seen_serial) seen_serial = serial;     // (the first frame, or a world loaded)
        if (serial > seen_serial) {
            seen_serial = serial;
            const int li = objective_last();
            if (li >= 0) {
                const ObjectiveDef& o = catalog().objectives[li];
                std::snprintf(note, sizeof(note), "%s", o.done_text[0] ? o.done_text : o.text);
                play::note(MSG_GAIN, "hud.objective_done", on_pad(note), o.done_text[0] ? "" : "Done");
                note_ms = 4500.f;
                if (catalog().audio.event(fact_hash("objective.done"))) sfx_event("objective.done");   // (audio's, when it has one)
                else sfx(SFX_BOON);
            }
        }
        note_ms = note_ms > dt_ms ? note_ms - dt_ms : 0.f;
        const bool hide = p->reading >= 0 || menu_up || v.journal_open;
        char obj[200] = "", count[32] = "";
        const int ci = objective_current();
        if (!hide && ci >= 0) {
            const ObjectiveDef& o = catalog().objectives[ci];
            std::snprintf(obj, sizeof(obj), "%s", o.text);
            if (o.progress != OP_NONE) {
                const int have = objective_progress(ci);
                std::snprintf(count, sizeof(count), "%d / %d", have < o.goal ? have : o.goal, int(o.goal));
            }
        }
        play::objective(on_pad(obj), count);                 // (its keys said as the pad's buttons with a pad in use)
        {   // (the authored line and note, and their marks, stand empty: a chip and a card say them)
            static int stamp = -1;
            if (stamp != hud_stamp()) {
                stamp = hud_stamp();
                set_text(line_e, "");
                set_text(note_e, "");
                for (const char* m : { "HUD Objective Mark", "HUD Objective Note Mark" }) if (const int e = find_object(m); e >= 0) game::world_ui_set(e, bliss::UIF_VISIBLE, 0.f);
            }
        }
        if (count[0]) { const size_t n = std::strlen(obj); std::snprintf(obj + n, sizeof(obj) - n, "  %s", count); }
        std::snprintf(g_objective_dbg, sizeof(g_objective_dbg), "current %s | line %s | note %s", ci >= 0 ? catalog().objectives[ci].id : "-",
                      obj, note_ms > 0.f ? note : "");
    }

    // ---- the run: timer (sim ticks), difficulty, seed, the last split ----
    if (const LibraryState* lib = library()) {
        char t[32], last[96] = "";
        run_time_format(lib->run_end ? lib->run_end : lib->run_ticks, game::world_sim_hz(), t, sizeof(t));
        int ls = -1;
        for (int i = 0; i < MM_SPLIT_CAP; ++i) if (lib->split_room[i]) ls = i;
        if (ls >= 0) {
            char st[32];
            run_time_format(lib->split_tick[ls], game::world_sim_hz(), st, sizeof(st));
            const char* nm = "the ending";
            for (int r = 0; r < catalog().room_count; ++r)
                if (name_hash(catalog().rooms[r].id) == u32(lib->split_room[ls])) nm = catalog().rooms[r].name;
            std::snprintf(last, sizeof(last), "   split: %s %s", nm, st);
        }
        char diff[48];
        std::snprintf(diff, sizeof(diff), "%s", difficulty_name(lib->difficulty));   // (fixed at New Game: no "lowest")
        char seed[32] = "";
        if (lib->run_seed) std::snprintf(seed, sizeof(seed), "   seed %u", u32(lib->run_seed));
        const ClockNow cn = clock_now_world();
        std::snprintf(line, sizeof(line), "Day %d, %s, %02d:%02d      %s   %s%s%s%s", int(cn.day + 1), season_name(cn.season),
                      int(cn.hour), int(cn.minute), t, diff, seed, lib->ngplus ? "   NG+" : "", last);
        set_text(h->timer, line);
    }

    bl.mark("hud.3_hold_ledger_room_spell_run");
    // ---- THE LIBRARY HUD (the director's design, docs/ui/library-hud; tools/hud_ops.py authors it, found here by name) ----
    // The accent is the Lodestone brass in ordinary rooms; inside a Closed Stack the Stack's own (Ash ember, Lead pewter,
    // Loop candle gold, the Lodestone and a possession violet). Presentation only: nothing here reaches the sim
    {
        struct Node { const char* name; int id; };
        static Node nodes[] = {
            { "HUD Menu", -2 }, { "HUD Almanac", -2 }, { "HUD Dial", -2 }, { "HUD Dial Hand", -2 }, { "HUD Dial Marker", -2 },
            { "HUD Room Name", -2 }, { "HUD Room Bar Fill", -2 }, { "HUD Room Progress", -2 }, { "HUD Almanac Period", -2 },
            { "HUD Almanac Clock", -2 }, { "HUD Almanac Date", -2 }, { "HUD Run Line", -2 }, { "HUD Paused Chip", -2 },
            { "HUD Difficulty Chip", -2 }, { "HUD Difficulty Chip Text", -2 }, { "HUD Pause", -2 }, { "HUD Pause Card", -2 },
            { "HUD Pause Title", -2 }, { "HUD Controls", -2 }, { "HUD Menu Divider", -2 },
        };
        enum { N_MENU, N_ALM, N_DIAL, N_HAND, N_MARK, N_RNAME, N_RFILL, N_RPROG, N_PERIOD, N_CLOCK, N_DATE, N_RUN, N_PAUSED,
               N_DIFF, N_DIFF_T, N_PAUSE, N_PCARD, N_PTITLE, N_CONTROLS, N_DIV, N_COUNT };
        static int med[6], med_g[6], chip[4], chip_t[4], res[5], res_i[5], res_t[5], res_g[5], pbtn[7], pbtn_t[7];
        static int res_l[5], alm_edge = -1, med_ring[6];          // round 2 (art-ui's): the counters' words, the almanac's edge, the rings
        static int stamp = -1;
        const int st = hud_stamp();
        if (st != stamp) {
            stamp = st;
            for (Node& n : nodes) n.id = find_object(n.name);
            static const char* const MENUS[6] = { "Pause", "Bag", "Run Info", "Journal", "Upgrades", "Crafting" };
            char nm[64];
            for (int k = 0; k < 6; ++k) {
                std::snprintf(nm, sizeof(nm), "HUD Medallion %s", MENUS[k]); med[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "HUD Medallion %s Glyph", MENUS[k]); med_g[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "HUD Medallion %s Inner Ring", MENUS[k]); med_ring[k] = find_object(nm);   // (round 2)
                // (a medallion answers the pointer: hit-tested, so hover and press are read below and in mm_player.cpp)
                g_med[k] = med[k];
                if (med[k] >= 0) game::world_ui_set(med[k], bliss::UIF_INTERACTIVE, 1.f);
                g_med_tip[k] = g_med_tip_t[k] = g_med_tip_d[k] = g_med_badge[k] = g_med_badge_t[k] = -1;
            }
            for (int k = 0; k < 4; ++k) {
                std::snprintf(nm, sizeof(nm), "HUD Room Chip %d", k); chip[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "HUD Room Chip %d Text", k); chip_t[k] = find_object(nm);
            }
            for (int k = 0; k < 6; ++k) {                     // (4 and 5, Export and Import: once the scene has them)
                std::snprintf(nm, sizeof(nm), "HUD Pause Button %d", k); pbtn[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "HUD Pause Button %d Text", k); pbtn_t[k] = find_object(nm);
            }
            g_pause_rows = (pbtn[4] >= 0 && pbtn[5] >= 0) ? 6 : 4;
            g_pause_card_id = find_object("HUD Pause Card");
            // I'M STUCK: the card's last row (the v0.1.2 playtest's ruling), made here under the authored ones, in their style
            // and at their spacing, the card a row taller. Offsets from its right and bottom are measured inward
            pbtn[6] = pbtn_t[6] = -1;
            if (g_pause_rows == 6 && g_pause_card_id >= 0) {
                pbtn[6] = game::world_ui_add(g_pause_card_id, bliss::UI_PANEL);
                if (pbtn[6] >= 0) {
                    const float b[][2] = { { bliss::UIF_ANCHOR_MIN_X, 0.f }, { bliss::UIF_ANCHOR_MIN_Y, 0.f }, { bliss::UIF_ANCHOR_MAX_X, 0.f },
                                           { bliss::UIF_ANCHOR_MAX_Y, 0.f }, { bliss::UIF_OFFSET_L, 60.f }, { bliss::UIF_OFFSET_T, 393.1f },
                                           { bliss::UIF_OFFSET_R, -310.f }, { bliss::UIF_OFFSET_B, -433.1f }, { bliss::UIF_BG_A, 0.f },
                                           { bliss::UIF_BORDER_W, 1.f }, { bliss::UIF_RADIUS, 4.f }, { bliss::UIF_VISIBLE, 1.f } };
                    for (const auto& kv : b) game::world_ui_set(pbtn[6], int(kv[0]), kv[1]);
                    pbtn_t[6] = game::world_ui_add(pbtn[6], bliss::UI_TEXT);
                    if (pbtn_t[6] >= 0) {
                        const float t[][2] = { { bliss::UIF_ANCHOR_MIN_X, 0.f }, { bliss::UIF_ANCHOR_MIN_Y, 0.f }, { bliss::UIF_ANCHOR_MAX_X, 1.f },
                                               { bliss::UIF_ANCHOR_MAX_Y, 1.f }, { bliss::UIF_OFFSET_L, 0.f }, { bliss::UIF_OFFSET_T, 11.7f },
                                               { bliss::UIF_OFFSET_R, 0.f }, { bliss::UIF_OFFSET_B, 0.f }, { bliss::UIF_TEXT_SIZE, 14.3f },
                                               { bliss::UIF_ALIGN, 1.f }, { bliss::UIF_BG_A, 0.f }, { bliss::UIF_VISIBLE, 1.f } };
                        for (const auto& kv : t) game::world_ui_set(pbtn_t[6], int(kv[0]), kv[1]);
                        game::world_ui_set_font(pbtn_t[6], "Cinzel");
                        game::world_ui_set(pbtn_t[6], bliss::UIF_TEXT_WEIGHT, 400.f);
                        char ls[48];
                        set_text(pbtn_t[6], text_of(ls, sizeof(ls), "pause.stuck", "I'm stuck"));
                    }
                    game::world_ui_set(g_pause_card_id, bliss::UIF_OFFSET_T, -235.9f);
                    game::world_ui_set(g_pause_card_id, bliss::UIF_OFFSET_B, -235.9f);
                    g_pause_rows = 7;
                }
            }
            for (int k = 0; k < 7; ++k) { g_pause_btn_ids[k] = k < g_pause_rows ? pbtn[k] : -1; make_hit(g_pause_btn_ids[k]); }
            make_hit(g_pause_card_id);
            alm_edge = find_object("HUD Almanac Edge");          // (round 2, art-ui's; -1 in an older scene)
            for (int k = 0; k < 5; ++k) {
                std::snprintf(nm, sizeof(nm), "HUD Resource %d", k); res[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "HUD Resource %d Icon", k); res_i[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "HUD Resource %d Text", k); res_t[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "HUD Resource %d Label", k); res_l[k] = find_object(nm);     // (round 2; -1 in an older scene)
                // (its "+1", just under it: made here, so no scene is re-authored)
                g_gain[k].forget();
                res_g[k] = res[k] >= 0 ? game::world_ui_add(res[k], bliss::UI_TEXT) : -1;
                if (res_g[k] < 0) continue;
                const float g[][2] = { { bliss::UIF_ANCHOR_MIN_X, 0.f }, { bliss::UIF_ANCHOR_MIN_Y, 1.f }, { bliss::UIF_ANCHOR_MAX_X, 1.f },
                                       { bliss::UIF_ANCHOR_MAX_Y, 1.f }, { bliss::UIF_OFFSET_L, 24.f }, { bliss::UIF_OFFSET_R, 0.f },
                                       { bliss::UIF_TEXT_SIZE, 15.f }, { bliss::UIF_ALIGN, 0.f }, { bliss::UIF_BG_A, 0.f }, { bliss::UIF_VISIBLE, 0.f } };
                for (const auto& kv : g) game::world_ui_set(res_g[k], int(kv[0]), kv[1]);
                game::world_ui_set_font(res_g[k], "Cinzel");
                game::world_ui_set(res_g[k], bliss::UIF_TEXT_WEIGHT, 600.f);
            }
        }
        auto N = [&](int k) { return nodes[k].id; };
        if (N(N_MENU) >= 0) {
            auto ui = [](int id, int f, float v) { if (id >= 0) game::world_ui_set(id, f, v); };
            auto rgb = [&](int id, int f0, const float* c, float a) { ui(id, f0, c[0]); ui(id, f0 + 1, c[1]); ui(id, f0 + 2, c[2]); ui(id, f0 + 3, a); };
            // the accent: the room's Closed Stack, or a possession's violet
            const int re = room_at(world_pos(v.player));
            const RoomState* r = state_of<RoomState>(T.room, re);
            const char* rid = (r && r->room_idx >= 0) ? catalog().rooms[r->room_idx].id : "";
            float acc[3] = { 0.831f, 0.698f, 0.416f };                                   // Lodestone brass
            auto set_acc = [&](float a0, float a1, float a2) { acc[0] = a0; acc[1] = a1; acc[2] = a2; };
            if (!std::strcmp(rid, "ash-stack")) set_acc(0.933f, 0.541f, 0.306f);         // ember #EE8A4E
            else if (!std::strcmp(rid, "lead-stack")) set_acc(0.812f, 0.784f, 0.714f);   // pewter #CFC8B6
            else if (!std::strcmp(rid, "loop-stack")) {
                if (high_contrast()) set_acc(0.949f, 0.922f, 0.816f);                     // (High contrast: off brass, #F2EBD0)
                else set_acc(0.890f, 0.769f, 0.541f);                                     // candle gold #E3C48A
            }
            if (!std::strcmp(rid, "lodestone-stack") || (p->fit && !p->gentle)) set_acc(0.745f, 0.612f, 0.922f);   // violet #BE9CEB
            static float shown_acc[3] = { -1, -1, -1 };
            static int shown_hc = -1, shown_stamp = -1;          // (a load's HUD wears the authored colours: High contrast was lost)
            if (shown_stamp != stamp) { shown_stamp = stamp; shown_hc = -1; }
            const int hc = high_contrast() ? 1 : 0;
            const float ba = hc ? 0.6f : 0.38f;                // the accent borders (High contrast: 60 %, about 3:1 on the ink)
            std::memcpy(g_icon_tint, acc, sizeof(acc));          // (the menu panels' icons wear it too)
            const bool retint = acc[0] != shown_acc[0] || acc[1] != shown_acc[1] || acc[2] != shown_acc[2] || hc != shown_hc;
            if (retint) {
                std::memcpy(shown_acc, acc, sizeof(acc));
                shown_hc = hc;
                for (int id : { N(N_MENU), N(N_ALM), N(N_PCARD) }) rgb(id, bliss::UIF_BORDER_R, acc, ba);
                // (round 2, art-ui's: the almanac's plate is an image with a round end, its edge tinted; the medallions' inner rings)
                if (alm_edge >= 0) rgb(alm_edge, bliss::UIF_IMG_R, acc, ba);
                for (int k = 0; k < 6; ++k) if (med_ring[k] >= 0) rgb(med_ring[k], bliss::UIF_BORDER_R, acc, 0.22f);
                for (int k = 0; k < 4; ++k) { rgb(chip[k], bliss::UIF_BORDER_R, acc, ba); rgb(pbtn[k], bliss::UIF_BORDER_R, acc, ba); }
                for (int k = 0; k < 5; ++k) { rgb(res[k], bliss::UIF_BORDER_R, acc, ba); rgb(res_i[k], bliss::UIF_IMG_R, acc, 1.f); }
                rgb(N(N_DIAL), bliss::UIF_BORDER_R, acc, 1.f);
                rgb(N(N_HAND), bliss::UIF_BG_R, acc, 1.f);
                rgb(N(N_MARK), bliss::UIF_BORDER_R, acc, 1.f);
                rgb(N(N_RFILL), bliss::UIF_BG_R, acc, 1.f);
                rgb(N(N_DIV), bliss::UIF_BG_R, acc, ba);
                rgb(N(N_DIFF), bliss::UIF_BORDER_R, acc, ba);
                rgb(N(N_PAUSED), bliss::UIF_BG_R, acc, 1.f);
                rgb(N(N_PERIOD), bliss::UIF_FG_R, acc, 1.f);
                rgb(N(N_PTITLE), bliss::UIF_FG_R, acc, 1.f);
            }
            // the room plaque: its name, its restoration, its roles as chips
            if (r && r->room_idx >= 0) {
                const RoomDef& rd = catalog().rooms[r->room_idx];
                set_text(N(N_RNAME), rd.name);
                ui(N(N_RFILL), bliss::UIF_ANCHOR_MAX_X, float(r->restoration) / 100.f);
                char t[64];
                std::snprintf(t, sizeof(t), "%d%% restored \xC2\xB7 %d / %d", int(r->restoration), int(r->slots_correct), int(r->slots_total));
                set_text(N(N_RPROG), t);
                static const char* const ROLES[6] = { "STORAGE", "CATALOGUE", "STUDY", "WORKSHOP", "STORY", "FORBIDDEN" };
                const char* tags[4] = {};
                int nt = 0;
                if (p->fit && !p->gentle) tags[nt++] = "POSSESSED";   // (its own word, not only the violet: colour-blind safe)
                for (int b = 0; b < 6 && nt < 4; ++b) if (rd.roles >> b & 1) tags[nt++] = ROLES[b];
                if (!r->unlocked && nt < 4) tags[nt++] = "LOCKED";
                float x = 46.f * 900.f / 1080.f;
                const float gc = hud_text_grow(N(N_MENU), 10.f);         // (round 2, art-ui's: a small screen's floor grows the chips)
                for (int k = 0; k < 4; ++k) {
                    ui(chip[k], bliss::UIF_VISIBLE, k < nt ? 1.f : 0.f);
                    if (k >= nt) continue;
                    const float w = 16.f + 7.6f * gc * float(std::strlen(tags[k]));
                    ui(chip[k], bliss::UIF_OFFSET_L, x);
                    ui(chip[k], bliss::UIF_OFFSET_R, -(x + w));          // (the RectTransform measures the right edge inward)
                    ui(chip[k], bliss::UIF_OFFSET_B, -(game::world_ui_get(chip[k], bliss::UIF_OFFSET_T) + 18.f * gc));
                    set_text(chip_t[k], tags[k]);
                    x += w + 5.f;
                }
            }
            // the almanac: the period, the time, the day; the dial's hand (noon at the top), its marker filled by day
            {
                const ClockNow cn = clock_now_world();
                const int h = int(cn.hour), m = int(cn.minute);
                static const char* const PERIOD[24] = { "SMALL HOURS", "SMALL HOURS", "SMALL HOURS", "SMALL HOURS", "SMALL HOURS",
                    "DAWN BELL", "DAWN BELL", "DAWN BELL", "MORNING", "MORNING", "MORNING", "MORNING", "NOON BELL", "NOON BELL",
                    "AFTERNOON", "AFTERNOON", "AFTERNOON", "VESPERS", "VESPERS", "VESPERS", "LAMPLIGHTING", "LAMPLIGHTING",
                    "LAMPLIGHTING", "MIDNIGHT WATCH" };
                set_text(N(N_PERIOD), PERIOD[h < 0 || h > 23 ? 0 : h]);
                char t[48];
                std::snprintf(t, sizeof(t), "%02d:%02d", h, m);
                set_text(N(N_CLOCK), t);
                std::snprintf(t, sizeof(t), "Day %d \xC2\xB7 %s", int(cn.day + 1), season_name(cn.season));
                if (t[0]) { char* s = std::strstr(t, "\xC2\xB7 "); if (s && s[3] >= 'a' && s[3] <= 'z') s[3] = char(s[3] - 32); }
                set_text(N(N_DATE), t);
                ui(N(N_HAND), bliss::UIF_ROTATION, std::fmod(float(h * 60 + m) / 1440.f * 360.f + 180.f, 360.f));
                const bool day = h >= 6 && h < 18;
                ui(N(N_MARK), bliss::UIF_BG_A, day ? 1.f : 0.f);
                if (day) rgb(N(N_MARK), bliss::UIF_BG_R, acc, 1.f);
            }
            // the run line: PAUSED, the timer, the difficulty
            if (const LibraryState* lib = library()) {
                char t[32], line2[48];
                run_time_format(lib->run_end ? lib->run_end : lib->run_ticks, game::world_sim_hz(), t, sizeof(t));
                std::snprintf(line2, sizeof(line2), "RUN   %s", t);
                set_text(N(N_RUN), line2);
                ui(N(N_PAUSED), bliss::UIF_VISIBLE, lib->paused ? 1.f : 0.f);
                char d2[24];
                std::snprintf(d2, sizeof(d2), "%s", difficulty_name(lib->difficulty));
                for (char* c2 = d2; *c2; ++c2) if (*c2 >= 'a' && *c2 <= 'z') *c2 = char(*c2 - 32);
                set_text(N(N_DIFF_T), d2);
                {   // (round 2, art-ui's: on a small screen the run line's chips and words draw at the floor: their boxes grow to
                    //  hold them, from the right edge in -- the difficulty, the line, the paused chip -- as tools/hud_ops.py lays them)
                    const float gc = hud_text_grow(N(N_MENU), 10.f), gr = hud_text_grow(N(N_MENU), 19.f * 900.f / 1080.f);
                    const float edge = 40.f * 900.f / 1080.f, top = game::world_ui_get(N(N_DIFF), bliss::UIF_OFFSET_T);
                    const float dw = 72.f * gc, rw = 174.f * gr, pw = 68.f * gc;
                    ui(N(N_DIFF), bliss::UIF_OFFSET_L, -edge - dw); ui(N(N_DIFF), bliss::UIF_OFFSET_B, -(top + 18.f * gc));
                    ui(N(N_RUN), bliss::UIF_OFFSET_R, edge + dw + 6.f); ui(N(N_RUN), bliss::UIF_OFFSET_L, -edge - dw - 6.f - rw);
                    ui(N(N_PAUSED), bliss::UIF_OFFSET_R, edge + dw + 10.f + rw); ui(N(N_PAUSED), bliss::UIF_OFFSET_L, -edge - dw - 10.f - rw - pw);
                    ui(N(N_PAUSED), bliss::UIF_OFFSET_B, -(top + 18.f * gc));
                }
            }
            // the resources: teja, pamor, candle, lamp oil, renown
            {
                const Catalog& cat = catalog();
                const LibraryState* rlib = library();
                static int gain_gen = -1;                          // (a save loaded, a new run: its balances are no gain)
                if (gain_gen != g_hands_scene_gen) { gain_gen = g_hands_scene_gen; hud_gains_forget(); }
                const bool begun = rlib && rlib->tick_count > game::world_sim_hz() / 2;      // (a new game's first stores are no gain)
                for (int k = 0; k < 5; ++k) {
                    const int key = ledger_key(cat.ledger, RESOURCES[k]);
                    const i32 have = key >= 0 ? ledger_balance(key) : 0;
                    char t[48];
                    if (res_l[k] >= 0) {                               // (round 2, art-ui's: the count, then its word just after it)
                        std::snprintf(t, sizeof(t), "%d", int(have));
                        set_text(res_t[k], t);
                        set_text(res_l[k], k == 3 ? "lamp oil" : RESOURCES[k]);
                        game::world_ui_set(res_l[k], bliss::UIF_OFFSET_L, 24.f + menu::width_of(t, 900.f / 1080.f * 17.f, menu::DISPLAY) + 6.f);
                    } else {
                        std::snprintf(t, sizeof(t), "%d  %s", int(have), k == 3 ? "lamp oil" : RESOURCES[k]);
                        set_text(res_t[k], t);
                    }
                    // WHAT CAME OR WENT, JUST UNDER IT: "+1", adding up in place, drifting up a little as it fades (with reduced
                    // motion it only fades)
                    GainNote& g = g_gain[k];
                    if (!begun) g.forget();
                    g.step(have, dt_ms);
                    ui(res_g[k], bliss::UIF_VISIBLE, g.sum ? 1.f : 0.f);
                    if (!g.sum) continue;
                    std::snprintf(t, sizeof(t), "%s%d", g.sum > 0 ? "+" : "\xE2\x88\x92", g.sum > 0 ? int(g.sum) : -int(g.sum));
                    set_text(res_g[k], t);
                    const float y = game::world_reduced_motion() ? 4.f : 10.f - 8.f * g.drift();
                    ui(res_g[k], bliss::UIF_OFFSET_T, y);
                    ui(res_g[k], bliss::UIF_OFFSET_B, -(y + 20.f));            // (measured inward)
                    rgb(res_g[k], bliss::UIF_FG_R, acc, g.alpha());
                }
            }
            // the medallions: open (solid accent, ink glyph) while their menu is open
            {
                const bool open[6] = { pause_card_open(), bag_panel_open(), v.run_open, v.journal_open, upgrade_panel_open(),
                                       craft_panel_open() };
                static int shown[6] = { -1, -1, -1, -1, -1, -1 };
                for (int k = 0; k < 6; ++k) {
                    const int o = open[k] ? 1 : 0;
                    if (o == shown[k] && !retint) continue;
                    shown[k] = o;
                    static const float idle[3] = { 0.071f, 0.067f, 0.078f }, ink[3] = { 0.082f, 0.075f, 0.059f },
                                       txt[3] = { 0.937f, 0.910f, 0.839f };
                    rgb(med[k], bliss::UIF_BG_R, o ? acc : idle, o ? 1.f : 0.75f);
                    rgb(med[k], bliss::UIF_BORDER_R, acc, o ? 1.f : 0.38f);
                    rgb(med_g[k], bliss::UIF_IMG_R, o ? ink : txt, 1.f);   // its icon
                }
                // HOVER, TOOLTIP AND BADGE (docs/ui/library-hud's medallion states; the playtest checklist's "(not in this
                // build)"). Only with the pointer free (Esc, a menu's own pointer, ?nolock=1): a locked pointer's last place
                // means nothing. Hover: the accent at 22 % and a full border; the tooltip 92 px under the button, hidden while
                // that menu is open. A click on one is its key (mm_player.cpp, hud_medallion_at)
                const int hov = game::world_pointer_locked() ? -1 : hud_medallion_at(game::world_ui_hover());
                static int hov_shown = -1;
                const float D = 900.f / 1080.f, MED = 56.f * D;
                auto med_left = [&](int k) { return 40.f * D + 14.f * D + float(k) * MED + (k >= 1 ? 29.f * D + float(k - 1) * 14.f * D : 0.f); };
                const int canvas = game::W_entities().parent(N(N_MENU));
                auto add = [&](int parent, int type, float l, float t, float r, float b, float ax, float ay) {
                    const int e = game::world_ui_add(parent, type);
                    if (e < 0) return e;
                    ui(e, bliss::UIF_ANCHOR_MIN_X, ax); ui(e, bliss::UIF_ANCHOR_MAX_X, ax);
                    ui(e, bliss::UIF_ANCHOR_MIN_Y, ay); ui(e, bliss::UIF_ANCHOR_MAX_Y, ay);
                    ui(e, bliss::UIF_OFFSET_L, l); ui(e, bliss::UIF_OFFSET_T, t); ui(e, bliss::UIF_OFFSET_R, -r); ui(e, bliss::UIF_OFFSET_B, -b);
                    ui(e, bliss::UIF_INTERACTIVE, 0.f);
                    return e;
                };
                static const char* const TIP[6][2] = {
                    { "Pause", "Settings, save and quit" }, { "Bag of Holding", "Everything you are carrying" },
                    { "Run Info", "This run's progress and records" }, { "Journal", "Notes, lore and open leads" },
                    { "Upgrades", "Improve your tools and the library" }, { "Crafting", "Refine and compose materials" } };
                static const float tip_bg[3] = { 0.039f, 0.039f, 0.055f }, hi[3] = { 0.953f, 0.925f, 0.855f };
                for (int k = 0; k < 6 && canvas >= 0; ++k) {
                    if (med[k] < 0) continue;
                    const bool want_tip = hov == k && !open[k];
                    if (want_tip && g_med_tip[k] < 0) {            // made the first time it is wanted, on top of the canvas
                        const float W = 236.f, H = 52.f, cx = med_left(k) + MED / 2.f, top = 32.f * D + 12.f * D + 92.f * D;
                        const float l = cx - W / 2.f < 8.f ? 8.f : cx - W / 2.f;
                        const int e = add(canvas, bliss::UI_PANEL, l, top, l + W, top + H, 0.f, 0.f);
                        g_med_tip[k] = e;
                        if (e >= 0) {
                            rgb(e, bliss::UIF_BG_R, tip_bg, 0.92f);
                            rgb(e, bliss::UIF_BORDER_R, acc, 0.38f);
                            ui(e, bliss::UIF_BORDER_W, 1.f); ui(e, bliss::UIF_RADIUS, 6.f);
                            g_med_tip_t[k] = add(e, bliss::UI_TEXT, 12.f, 6.f, W - 12.f, 24.f, 0.f, 0.f);
                            g_med_tip_d[k] = add(e, bliss::UI_TEXT, 12.f, 26.f, W - 12.f, 46.f, 0.f, 0.f);
                            if (g_med_tip_t[k] >= 0) {
                                game::world_ui_set_font(g_med_tip_t[k], "Cinzel");
                                ui(g_med_tip_t[k], bliss::UIF_TEXT_SIZE, 14.f); ui(g_med_tip_t[k], bliss::UIF_ALIGN, 0.f);
                                rgb(g_med_tip_t[k], bliss::UIF_FG_R, acc, 1.f);
                                set_text(g_med_tip_t[k], TIP[k][0]);
                            }
                            if (g_med_tip_d[k] >= 0) {
                                game::world_ui_set_font(g_med_tip_d[k], "Cormorant");
                                ui(g_med_tip_d[k], bliss::UIF_TEXT_SIZE, 15.f); ui(g_med_tip_d[k], bliss::UIF_ALIGN, 0.f);
                                ui(g_med_tip_d[k], bliss::UIF_TEXT_WEIGHT, 500.f);
                                rgb(g_med_tip_d[k], bliss::UIF_FG_R, hi, 1.f);
                                set_text(g_med_tip_d[k], TIP[k][1]);
                            }
                        }
                    }
                    if (g_med_tip[k] >= 0) {
                        ui(g_med_tip[k], bliss::UIF_VISIBLE, want_tip ? 1.f : 0.f);
                        if (want_tip && retint) { rgb(g_med_tip[k], bliss::UIF_BORDER_R, acc, 0.38f); rgb(g_med_tip_t[k], bliss::UIF_FG_R, acc, 1.f); }
                    }
                }
                if (hov != hov_shown || retint || hov >= 0) {    // the hover look (an open one stays solid)
                    for (int k = 0; k < 6; ++k) {
                        if (med[k] < 0 || open[k]) continue;
                        static const float idle[3] = { 0.071f, 0.067f, 0.078f };
                        if (k == hov) { rgb(med[k], bliss::UIF_BG_R, acc, 0.22f); rgb(med[k], bliss::UIF_BORDER_R, acc, 1.f); }
                        else if (k == hov_shown || retint) { rgb(med[k], bliss::UIF_BG_R, idle, 0.75f); rgb(med[k], bliss::UIF_BORDER_R, acc, 0.38f); }
                    }
                    hov_shown = hov;
                }
                // THE BADGES: the journal's entries written since it was last open; the upgrades ready and affordable now
                int count[6] = {};
                {
                    static int journal_seen = -1;
                    const KnowledgeView kv = knowledge_view(v.player);
                    const int jn = kv.journal ? knowledge_count(kv.journal, kv.journal_cap) : 0;
                    if (journal_seen < 0 || open[3] || jn < journal_seen) journal_seen = jn;
                    count[3] = jn - journal_seen;
                    const SpellBook& sb = catalog().spellbook;
                    const LibraryState* lib = library();
                    if (lib) {
                        SpellView sv = spell_view(const_cast<PlayerState*>(p));
                        const Ledger& lg = *reinterpret_cast<const Ledger*>(lib->ledger);
                        for (int i = 0; i < sb.spell_count; ++i) {
                            if (!spells_knows(sv, sb.spells[i].hash)) continue;
                            for (int u = 0; u < sb.spells[i].upgrade_count; ++u)
                                if (spells_can_upgrade(sb.spells[i], sv, u) == UP_OK && ledger_can_afford(lg, sb.spells[i].upgrades[u].cost)) ++count[4];
                        }
                    }
                }
                static int badge_shown[6] = { -1, -1, -1, -1, -1, -1 };
                static const float ink2[3] = { 0.082f, 0.075f, 0.059f };
                for (int k = 0; k < 6; ++k) {
                    if (med[k] < 0) continue;
                    const int c = open[k] ? 0 : (count[k] > 99 ? 99 : count[k]);
                    if (c > 0 && g_med_badge[k] < 0) {
                        const int e = add(med[k], bliss::UI_PANEL, -13.f, -4.f, 5.f, 14.f, 1.f, 0.f);
                        g_med_badge[k] = e;
                        if (e >= 0) {
                            rgb(e, bliss::UIF_BG_R, acc, 1.f); rgb(e, bliss::UIF_BORDER_R, ink2, 1.f);
                            ui(e, bliss::UIF_BORDER_W, 1.f); ui(e, bliss::UIF_RADIUS, 9.f);
                            g_med_badge_t[k] = add(e, bliss::UI_TEXT, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f);
                            if (g_med_badge_t[k] >= 0) {
                                ui(g_med_badge_t[k], bliss::UIF_ANCHOR_MAX_X, 1.f); ui(g_med_badge_t[k], bliss::UIF_ANCHOR_MAX_Y, 1.f);
                                game::world_ui_set_font(g_med_badge_t[k], "Cinzel");
                                ui(g_med_badge_t[k], bliss::UIF_TEXT_SIZE, 11.f); ui(g_med_badge_t[k], bliss::UIF_ALIGN, 1.f);
                                ui(g_med_badge_t[k], bliss::UIF_TEXT_WEIGHT, 600.f);
                                rgb(g_med_badge_t[k], bliss::UIF_FG_R, ink2, 1.f);
                            }
                        }
                        badge_shown[k] = -1;
                    }
                    if (g_med_badge[k] < 0) continue;
                    if (c != badge_shown[k] || retint) {
                        badge_shown[k] = c;
                        ui(g_med_badge[k], bliss::UIF_VISIBLE, c > 0 ? 1.f : 0.f);
                        rgb(g_med_badge[k], bliss::UIF_BG_R, acc, 1.f);
                        char t[8];
                        std::snprintf(t, sizeof(t), "%d", c);
                        set_text(g_med_badge_t[k], t);
                    }
                }
            }
            // the pause card and Pause > Controls
            // (under Pause > Settings or Controls the card stands aside: its words showed through the settings panel)
            // SETTINGS HAS THE PAUSE'S DIM BEHIND IT, from the title as from the pause card: the pause's full-screen shade
            // stays up over the HUD and the world, and only its card stands aside
            const bool settings = sound_panel_open();
            // (and behind Controls while a door's black waits for its room: that card has no shade of its own)
            const bool under_controls = controls_open() && v.fade > 0.f;
            ui(N(N_PAUSE), bliss::UIF_VISIBLE, settings || (pause_card_open() && (!controls_open() || under_controls)) ? 1.f : 0.f);
            ui(g_pause_card_id, bliss::UIF_VISIBLE, settings || under_controls ? 0.f : 1.f);
            ui(N(N_PAUSE), bliss::UIF_BG_A, v.fade > 0.62f ? v.fade : 0.62f);      // (0.62: as tools/hud_ops.py has it)
            {   // ...AND FROM THE TITLE, THE TITLE'S PICTURE: the title screen stands aside for Settings, and it is what covers
                // the house while that still loads (a bare wall, an unfinished room, the HUD of a game not begun). Its picture
                // stands here instead, darkened, over the shade and the HUD and under the Settings card
                static int art = -1, art_for = -1, art_stamp = -1;
                const int dim = N(N_PAUSE);
                if (dim >= 0 && (dim != art_for || hud_stamp() != art_stamp)) {
                    art_for = dim; art_stamp = hud_stamp();
                    art = game::world_ui_add(dim, bliss::UI_PANEL);
                    const float g[][2] = { { bliss::UIF_ANCHOR_MIN_X, 0.f }, { bliss::UIF_ANCHOR_MIN_Y, 0.f }, { bliss::UIF_ANCHOR_MAX_X, 1.f },
                                           { bliss::UIF_ANCHOR_MAX_Y, 1.f }, { bliss::UIF_OFFSET_L, 0.f }, { bliss::UIF_OFFSET_T, 0.f },
                                           { bliss::UIF_OFFSET_R, 0.f }, { bliss::UIF_OFFSET_B, 0.f }, { bliss::UIF_INTERACTIVE, 0.f },
                                           { bliss::UIF_BG_R, 0.024f }, { bliss::UIF_BG_G, 0.024f }, { bliss::UIF_BG_B, 0.035f }, { bliss::UIF_BG_A, 1.f },
                                           { bliss::UIF_BORDER_W, 0.f }, { bliss::UIF_BORDER_A, 0.f }, { bliss::UIF_RADIUS, 0.f },
                                           { bliss::UIF_IMG_FIT, 2.f }, { bliss::UIF_IMG_R, 0.4f }, { bliss::UIF_IMG_G, 0.4f },
                                           { bliss::UIF_IMG_B, 0.4f }, { bliss::UIF_IMG_A, 1.f } };
                    if (art >= 0) {
                        for (const auto& kv : g) game::world_ui_set(art, int(kv[0]), kv[1]);
                        game::world_ui_set_image(art, "title_keyart");
                    }
                }
                if (art >= 0) ui(art, bliss::UIF_VISIBLE, settings && title_open() ? 1.f : 0.f);
            }
            ui(N(N_CONTROLS), bliss::UIF_VISIBLE, controls_open() ? 1.f : 0.f);
            {   // PAUSE > CONTROLS ON A PAD (fp-engine, 2026-12-08): the card's lines are the keys (tools/hud_ops.py); with a
                // pad in use a sheet of the pad's buttons covers them (made at run time under the card, the card's colours)
                static int sheet = -1, sheet_for = -1, sheet_stamp = -1;
                const int card = N(N_CONTROLS);
                if (card >= 0 && (card != sheet_for || hud_stamp() != sheet_stamp)) {
                    sheet_for = card; sheet_stamp = hud_stamp();
                    sheet = game::world_ui_add(card, bliss::UI_PANEL);
                    if (sheet >= 0) {
                        const float f[][2] = { { bliss::UIF_ANCHOR_MIN_X, 0.f }, { bliss::UIF_ANCHOR_MIN_Y, 0.f }, { bliss::UIF_ANCHOR_MAX_X, 1.f },
                                               { bliss::UIF_ANCHOR_MAX_Y, 1.f }, { bliss::UIF_OFFSET_L, 1.f }, { bliss::UIF_OFFSET_T, 1.f },
                                               { bliss::UIF_OFFSET_R, -1.f }, { bliss::UIF_OFFSET_B, -1.f }, { bliss::UIF_BG_R, 0.047f },
                                               { bliss::UIF_BG_G, 0.047f }, { bliss::UIF_BG_B, 0.063f }, { bliss::UIF_BG_A, 1.f },
                                               { bliss::UIF_BORDER_A, 0.f }, { bliss::UIF_RADIUS, 9.f } };
                        for (const auto& kv : f) game::world_ui_set(sheet, int(kv[0]), kv[1]);
                        static const char* const LINES[] = {
                            "CONTROLS", "",
                            "Left stick  walk      LS  sprint      RS  crouch      Right stick  look",
                            "X  take, place, kindle      B  set down      A  read / close",
                            "D-pad Up / Down  turn the held book      LT / RT  turn the page",
                            "D-pad Left  cast      LB  next spell      RB  a nudge (hint)",
                            "D-pad Right  bag; then LB / RB: crafting, upgrades, the run",
                            "Y  the journal (reading, on Hard: pin a passage)",
                            "View  skip the message, or the voice      Menu  pause",
                            "In menus: D-pad choose, A take, B back", "", "B  back" };
                        for (int k = 0; k < int(sizeof(LINES) / sizeof(LINES[0])); ++k) {
                            const int t = game::world_ui_add(sheet, bliss::UI_TEXT);
                            if (t < 0) continue;
                            const float g[][2] = { { bliss::UIF_ANCHOR_MIN_X, 0.f }, { bliss::UIF_ANCHOR_MIN_Y, 0.f }, { bliss::UIF_ANCHOR_MAX_X, 1.f },
                                                   { bliss::UIF_ANCHOR_MAX_Y, 0.f }, { bliss::UIF_OFFSET_L, 23.f }, { bliss::UIF_OFFSET_T, 19.f + 28.f * float(k) },
                                                   { bliss::UIF_OFFSET_R, 23.f }, { bliss::UIF_OFFSET_B, -(43.f + 28.f * float(k)) },   // (measured inward)
                                                   { bliss::UIF_TEXT_SIZE, k == 0 ? 18.f : 14.f }, { bliss::UIF_ALIGN, k == 0 ? 1.f : 0.f },
                                                   { bliss::UIF_FG_R, k == 0 ? 0.831f : 0.937f }, { bliss::UIF_FG_G, k == 0 ? 0.698f : 0.910f },
                                                   { bliss::UIF_FG_B, k == 0 ? 0.416f : 0.839f }, { bliss::UIF_FG_A, 1.f }, { bliss::UIF_BG_A, 0.f },
                                                   { bliss::UIF_VISIBLE, 1.f } };
                            for (const auto& kv : g) game::world_ui_set(t, int(kv[0]), kv[1]);
                            game::world_ui_set_text(t, LINES[k]);
                        }
                    }
                }
                if (sheet >= 0) ui(sheet, bliss::UIF_VISIBLE, controls_open() && game::world_input_device() == game::INPUT_PAD ? 1.f : 0.f);
            }
            if (pause_card_open()) {
                // (in a session the card pauses no one: the director, 2026-11-28; late-join's spec 2: it says so)
                static int shown_coop = -1, coop_stamp = -1;
                if (coop_stamp != stamp) { coop_stamp = stamp; shown_coop = -1; }
                const int coop = net_present_count() > 1 ? 1 : 0;
                if (coop != shown_coop) {
                    shown_coop = coop;
                    char pt[96];
                    if (coop) text_of(pt, sizeof(pt), "pause.co_op_title", "THE HOUSE RUNS ON");
                    else text_of(pt, sizeof(pt), "pause.title", "Paused");
                    for (char* c = pt; *c; ++c) if (*c >= 'a' && *c <= 'z') *c = char(*c - 32);
                    set_text(N(N_PTITLE), pt);
                }
                static const float ink[3] = { 0.082f, 0.075f, 0.059f }, txt[3] = { 0.937f, 0.910f, 0.839f };
                for (int k = 0; k < g_pause_rows; ++k) {
                    const bool on = k == pause_card_sel();
                    rgb(pbtn[k], bliss::UIF_BG_R, acc, on ? 1.f : 0.f);
                    rgb(pbtn[k], bliss::UIF_BORDER_R, acc, on ? 1.f : 0.38f);
                    rgb(pbtn_t[k], bliss::UIF_FG_R, on ? ink : txt, 1.f);
                }
            }
        }
    }

    bl.mark("hud.4_library_hud");
    // ---- THE TITLE AND MAIN MENU (src/mm_player.cpp drives it; art's docs/ui/title-and-menus.md 1; the words are writing's
    //      panel-texts title_menu): rows idle, chosen (accent fill, full border) or locked (43 % text, its note) ----
    {
        static int root = -2, stamp = -1;
        static int rows[7], row_t[7], row_n[7], card = -1, opt[3], opt_n[3], opt_l[3], cred = -1, cred_body = -1, card_note = -1, card_warn[2] = { -1, -1 };
        static bool shown = false, texts = false;
        const int st = hud_stamp();
        if (root == -2 || st != stamp) {
            stamp = st; root = find_object("Title"); shown = false; texts = false;
            char nm[48];
            for (int k = 0; k < 7; ++k) {
                std::snprintf(nm, sizeof(nm), "Title Row %d", k); rows[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "Title Row %d Text", k); row_t[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "Title Row %d Note", k); row_n[k] = find_object(nm);
            }
            card = find_object("Title Card");
            for (int k = 0; k < 3; ++k) {
                std::snprintf(nm, sizeof(nm), "Title Card Option %d", k); opt[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "Title Card Option %d Name", k); opt_n[k] = find_object(nm);
                std::snprintf(nm, sizeof(nm), "Title Card Option %d Line", k); opt_l[k] = find_object(nm);
                card_note = find_object("Title Card Note");
            }
            cred = find_object("Title Credits");
            cred_body = find_object("Title Credits Lines");
            for (int k = 0; k < 7; ++k) make_hit(g_title_row_ids[k] = rows[k]);
            for (int k = 0; k < 3; ++k) make_hit(g_title_opt_ids[k] = opt[k]);
            make_hit(g_title_card_id = card);
            // THE CARD, WIDER than the scene has it (Easy's and Normal's lines ran past its edge), and under its note two lines of
            // room for the warning that a save will be replaced. Canvas units; right and bottom are measured inward, so negated
            card_warn[0] = card_warn[1] = -1;
            if (card >= 0) {
                constexpr float W = 700.f / 1.2f;              // (the scene's: 560)
                auto right = [](int e, float x) { if (e >= 0) game::world_ui_set(e, bliss::UIF_OFFSET_R, -x); };
                right(card, 720.f / 1.2f + W);
                for (int k = 0; k < 3; ++k) { right(opt[k], W - 16.f / 1.2f); right(opt_n[k], W - 48.f / 1.2f); right(opt_l[k], W - 48.f / 1.2f); }
                right(card_note, W - 32.f / 1.2f);
                for (int k = 0; k < 2; ++k) {
                    const int e = card_warn[k] = game::world_ui_add(card, bliss::UI_TEXT);
                    if (e < 0) break;
                    const float top = (360.f + 26.f * float(k)) / 1.2f;
                    const float f[][2] = { { bliss::UIF_ANCHOR_MIN_X, 0.f }, { bliss::UIF_ANCHOR_MAX_X, 0.f }, { bliss::UIF_ANCHOR_MIN_Y, 0.f }, { bliss::UIF_ANCHOR_MAX_Y, 0.f },
                                           { bliss::UIF_OFFSET_L, 32.f / 1.2f }, { bliss::UIF_OFFSET_R, -(W - 32.f / 1.2f) }, { bliss::UIF_OFFSET_T, top },
                                           { bliss::UIF_OFFSET_B, -(top + 26.f / 1.2f) }, { bliss::UIF_TEXT_SIZE, 18.f / 1.2f }, { bliss::UIF_TEXT_WEIGHT, 600.f },
                                           { bliss::UIF_INTERACTIVE, 0.f }, { bliss::UIF_FG_R, 0.941f }, { bliss::UIF_FG_G, 0.639f }, { bliss::UIF_FG_B, 0.478f },
                                           { bliss::UIF_FG_A, 1.f } };
                    for (const auto& kv : f) game::world_ui_set(e, int(kv[0]), kv[1]);
                    game::world_ui_set_font(e, "Cormorant");
                }
            }
        }
        // (Settings opened from the title draws in the title's place: the title screen stood over it, so the panel that
        //  had the keys could not be seen -- the live build's "frozen" title)
        const bool want = title_open() && !sound_panel_open() && root >= 0;
        if (root >= 0 && want != shown) { game::world_ui_set(root, bliss::UIF_VISIBLE, want ? 1.f : 0.f); shown = want; }
        if (want) {
            static const float acc[3] = { 0.831f, 0.698f, 0.416f }, ink[3] = { 0.082f, 0.075f, 0.059f }, txt[3] = { 0.937f, 0.910f, 0.839f };
            auto rgb = [](int e, int f, const float* c, float a) {
                if (e < 0) return;
                game::world_ui_set(e, f, c[0]); game::world_ui_set(e, f + 1, c[1]); game::world_ui_set(e, f + 2, c[2]); game::world_ui_set(e, f + 3, a);
            };
            static int said_loading = 0, said_row = 0;     // the note of the row pressed is "Loading" while its save, or its room, is on its way
            static char continue_note[160] = "";
            if (!texts) {                                  // the words, once
                texts = true;
                said_loading = 0;
                continue_note[0] = 0;
                if (const int stamp_e = find_object("Title Stamp"); stamp_e >= 0) {
                    // (the menus' Cormorant writes its figures at the small letters' height: its 0 reads as an o, "vo.1.1")
                    game::world_ui_set_font(stamp_e, "EB Garamond");
                    set_text(stamp_e, BUILD_VERSION);
                }
                static const char* const KEYS[7] = { "title_menu.rows.continue", "title_menu.rows.new_game", "title_menu.rows.new_game_plus",
                                                     "title_menu.rows.join", "title_menu.rows.settings", "title_menu.rows.credits",
                                                     "title_menu.rows.quit" };
                static const char* const FALL[7] = { "Continue", "New Game", "New Game Plus", "Join co-op", "Settings", "Credits", "Quit" };
                char b[160];
                for (int k = 0; k < 7; ++k) {
                    text_of(b, sizeof(b), KEYS[k], FALL[k]);
                    for (char* c = b; *c; ++c) if (*c >= 'a' && *c <= 'z') *c = char(*c - 32);   // the rows in capitals (Cinzel)
                    set_text(row_t[k], b);
                }
                char save[48] = "";
                if (game::world_persist_get("mm.save_note", save, int(sizeof(save))) > 0) {
                    char* bar = std::strchr(save, '|');
                    if (bar) { *bar = 0; text_of(b, sizeof(b), "title_menu.rows.continue_note", "Day {day} \xC2\xB7 {season}", { "{day}", save, "{season}", bar + 1 });
                               if (char* s = std::strstr(b, "\xC2\xB7 "); s && s[3] >= 'a' && s[3] <= 'z') s[3] = char(s[3] - 32);
                               std::snprintf(continue_note, sizeof(continue_note), "%s", b);
                               set_text(row_n[0], b); }
                }
                // (a save from a NEWER build says so: this one refuses it. An older one loads and is migrated: mm_save_compat.cpp)
                if (title_row_enabled(0) && quick_save_version_now() > MM_SAVE_VERSION)
                {
                    std::snprintf(continue_note, sizeof(continue_note), "%s", text_of(b, sizeof(b), "title_menu.rows.continue_newer", "from a newer version"));
                    set_text(row_n[0], continue_note);
                }
                else if (!title_row_enabled(0) && continue_note[0]) {      // (there was a save, and its file is empty)
                    std::snprintf(continue_note, sizeof(continue_note), "couldn't be read");
                    set_text(row_n[0], continue_note);
                }
                set_text(row_n[2], title_row_enabled(2) ? "" : text_of(b, sizeof(b), "title_menu.rows.new_game_plus_after_ending", "after an ending"));
                set_text(row_n[3], "");                           // (its code panel: mm_coop.cpp)
                // NO CO-OP OFFERED (the public site, coop_offered): Join's row hidden, Settings and Credits close the gap,
                // each into the row above's place (slice.bscene's Title Rows 3 and 4: top 533.3 / 591.7, bottom -580 / -638.3)
                if (!coop_offered()) {
                    static const float TOP[2] = { 533.3f, 591.7f }, BOT[2] = { -580.f, -638.3f };
                    for (int k = 4; k <= 5; ++k) if (rows[k] >= 0) {
                        game::world_ui_set(rows[k], bliss::UIF_OFFSET_T, TOP[k - 4]);
                        game::world_ui_set(rows[k], bliss::UIF_OFFSET_B, BOT[k - 4]);
                    }
                }
                static const char* const DK[3] = { "easy", "normal", "hard" };
                static const char* const DN[3] = { "Easy", "Normal", "Hard" };
                static const char* const DL[3] = { "Your journal notes each room for you. Hints are free.",
                                                   "Your journal notes each room for you. Hints cost teja.",
                                                   "No hints. Your journal notes only what you pin." };
                if (card_note >= 0)
                    set_text(card_note, text_of(b, sizeof(b), "title_menu.difficulty.note", "Chosen once, for this house. It can't be changed later."));
                {   // the warning, in two lines: broken after a sentence, or else at a space
                    text_of(b, sizeof(b), "title_menu.difficulty.replaces", "Your saved game stays until you save in the new one. That first save replaces it.");
                    char* cut = nullptr;
                    if (std::strlen(b) > 76) for (char* c = b; *c && c - b <= 76; ++c) if (*c == ' ') { if (c > b && c[-1] == '.') { cut = c; break; } cut = c; }
                    if (cut) *cut = 0;
                    set_text(card_warn[0], b);
                    set_text(card_warn[1], cut ? cut + 1 : "");
                }
                for (int k = 0; k < 3; ++k) {
                    char key[64];
                    std::snprintf(key, sizeof(key), "title_menu.difficulty.%s.name", DK[k]);
                    set_text(opt_n[k], text_of(b, sizeof(b), key, DN[k]));
                    std::snprintf(key, sizeof(key), "title_menu.difficulty.%s.line", DK[k]);
                    set_text(opt_l[k], text_of(b, sizeof(b), key, DL[k]));
                }
                // the credits: writing's roles, a line each ({name}: the director's to fill)
                if (cred_body >= 0) {
                    static char cr[2048];
                    int n = 0;
                    const Catalog& cat = catalog();
                    for (int i = 0; i < cat.message_count && n < int(sizeof(cr)) - 200; ++i)
                        if (!std::strncmp(cat.messages[i].key, "credits.", 8))
                            n += std::snprintf(cr + n, sizeof(cr) - size_t(n), "%s\n", cat.messages[i].text);
                    if (!n) std::snprintf(cr, sizeof(cr), "Manuscript Mastery\n");
                    set_lines(cred_body, cr, 70);
                }
            }
            const bool loading = title_loading();
            const char* failed = loading || quick_save_version_now() > MM_SAVE_VERSION ? nullptr : title_load_failed();
            const int lrow = loading ? title_loading_row() : 0, pct = loading ? title_loading_percent() : -1;
            const int says = loading ? -2 - pct : failed ? 2 + failed[0] + int(std::strlen(failed)) : 0;
            if (says != said_loading || lrow != said_row) {
                char b[160];
                if (said_loading < 0 && said_row > 0 && lrow != said_row) set_text(row_n[said_row], "");
                if (loading) {
                    char p[40] = "";
                    const char* word = text_of(b, sizeof(b), "title_menu.rows.continue_loading", "Loading\xE2\x80\xA6");
                    if (pct >= 0) std::snprintf(p, sizeof(p), " %d%%", pct);
                    char line[208];
                    std::snprintf(line, sizeof(line), "%s%s", word, p);
                    set_text(row_n[lrow], line);
                }
                else set_text(row_n[0], failed ? failed : continue_note);   // (the message says it in full, for a few seconds; the row keeps it)
                said_loading = says;
                said_row = lrow;
            }
            const int sel = title_sel(), cs = title_card();
            for (int k = 0; k < 7; ++k) {
                const bool en = title_row_enabled(k) && (!loading || k == lrow);
                // (Quit: desktop builds; Join co-op: where co-op is offered, coop_offered)
                if (rows[k] >= 0) game::world_ui_set(rows[k], bliss::UIF_VISIBLE, k == 6 || (k == 3 && !coop_offered()) ? 0.f : 1.f);
                const bool on = en && k == sel && cs < 0 && !title_credits();
                const bool opened = en && k == sel && (cs >= 0 || title_credits());
                rgb(rows[k], bliss::UIF_BG_R, acc, opened ? 1.f : on ? 0.22f : 0.f);
                rgb(rows[k], bliss::UIF_BORDER_R, acc, on || opened ? 1.f : 0.f);
                rgb(row_t[k], bliss::UIF_FG_R, opened ? ink : txt, en ? 1.f : 0.43f);
            }
            if (card >= 0) game::world_ui_set(card, bliss::UIF_VISIBLE, cs >= 0 ? 1.f : 0.f);
            if (card >= 0 && cs >= 0) {
                // (one save is kept, and only the player's own press writes it: a new game's first save takes the old one's place)
                const bool kept = game::world_file_size("mm/quick.sav") > 0;
                game::world_ui_set(card, bliss::UIF_OFFSET_B, -(490.f + (kept ? 432.f : 372.f)) / 1.2f);
                for (const int e : card_warn) if (e >= 0) game::world_ui_set(e, bliss::UIF_VISIBLE, kept ? 1.f : 0.f);
            }
            for (int k = 0; k < 3; ++k) {
                rgb(opt[k], bliss::UIF_BG_R, acc, k == cs ? 0.22f : 0.f);
                rgb(opt[k], bliss::UIF_BORDER_R, acc, k == cs ? 1.f : 0.f);
            }
            if (cred >= 0) game::world_ui_set(cred, bliss::UIF_VISIBLE, title_credits() ? 1.f : 0.f);
        }
    }

    bl.mark("hud.5_title");
    // ---- messages: THE RECENT ONES TOGETHER (writing's onboarding gap 2: lines landing together hid all but the newest).
    //      Each shows the moment it lands and stays its few seconds (Quick text: sooner); several at once share the
    //      toast's three lines, the newest first; Enter clears them. HudState.last_msg_serial: the serial last seen ----
    {
        // A LINE THAT ANSWERS A MENU SHOWS OVER IT (the short set's e2e_save_transfer, 2026-12-10): one that landed while a menu was up is
        // shown at once, over it; the world's lines wait behind it, and do not grow old there
        const int serial = message_serial();
        if (h->last_msg_serial > serial) h->last_msg_serial = 0;                  // a new scene's messages
        for (int back = std::min(serial - h->last_msg_serial, 8) - 1; back >= 0; --back) {
            int kind = 0;
            const char* m = message_text(back, &kind);
            if ((kind & MSG_IN_MENU) && menu::open()) continue;
            kind &= ~MSG_IN_MENU;
            play::message(kind, on_pad(m), menu_holds_screen() && !menu::open());      // (a full-screen menu answers for itself: the card waits)
        }
        h->last_msg_serial = serial;
        static unsigned short a_skip = 0xFFFF;
        if (a_skip == 0xFFFF) a_skip = game::game_action_id("SkipText");
        if (const bliss::InputSystem* in = game::player_input(); in && a_skip != 0xFFFF)
            for (u32 k = 0; k < in->event_count(); ++k)
                if (in->events()[k].action == a_skip && in->events()[k].type == bliss::EV_PRESSED) play::skip();
        h->msg_ms = 0.f;
        static int emptied = -1;                              // (the authored band stands empty)
        if (emptied != hud_stamp()) {
            emptied = hud_stamp();
            if (h->message >= 0 && game::W_entities().first_child(h->message) > 0) set_lines(h->message, "", 72); else set_text(h->message, "");
        }
        play::frame(dt_ms, has_floor, menu_holds_screen());
        moments::frame(dt_ms, v.player, has_floor || menu_holds_screen() || voice_speaking() || hud_prompt_puzzle() >= 0);   // a room's name (art-ui's)
        g_toast_up = play::messages_up();
    }

    bl.mark("hud.6_messages");
    // ---- THE RUN PANEL (L; GDD §4.13's categories and splits overlay): what this run is playing for, how far
    // it has got toward each category, and every split so far. Found by name ("Run Panel", tools/hud_ops.py),
    // its lines word-wrapped into the panel's text children like the plain reader
    {
        static int panel = -2, stamp = -1;
        static bool shown = false;
        const int st = hud_stamp();
        if (panel == -2 || st != stamp) { stamp = st; panel = find_object("Run Panel"); shown = false; }
        const LibraryState* lib = library();
        // the bag (B) and crafting (Y) panels share the run panel's node (one is open at a time)
        const char* other = bag_panel_open() ? bag_panel_text() : craft_panel_open() ? craft_panel_text() : nullptr;
        const bool up = other && panel >= 0;
        const bool want = (v.run_open && lib && panel >= 0) || up;
        if (panel >= 0 && want != shown) { game::world_ui_set(panel, bliss::UIF_VISIBLE, want ? 1.f : 0.f); shown = want; }
        if (up) set_lines(panel, other, 60);
        else if (want) {
            static char txt[4096];
            const RunRecord rr = run_record();
            const int hz = game::world_sim_hz();
            char t[32], lab[128];
            int n = 0;
            run_time_format(rr.ticks, hz, t, sizeof(t));
            // (writing's panel-texts run_info: its words, the HUD's numbers)
            char sd[64], num[16], ln[160], fin[32];
            std::snprintf(num, sizeof(num), "%u", rr.seed);
            if (!rr.seed) text_of(sd, sizeof(sd), "run_info.seed_none", "No seed: the house as built");
            else if (rr.set_seed) text_of(sd, sizeof(sd), "run_info.seed_set", "Set seed {seed}", { "{seed}", num });
            else text_of(sd, sizeof(sd), "run_info.seed_random", "Random seed {seed}", { "{seed}", num });
            text_of(fin, sizeof(fin), rr.finished ? "run_info.finished" : nullptr, rr.finished ? "   (finished)" : "");
            if (game::world_input_device() == game::INPUT_PAD)   // (the pad's way round: the panels' ring, and K's replay)
                n += std::snprintf(txt + n, sizeof(txt) - size_t(n), "%s\n",
                                   lib && lib->run_end ? "[A] watch the last run   [B] close   [LB] [RB] bag, crafting, upgrades"
                                                       : "[B] close   [LB] [RB] bag, crafting, upgrades");
            // THE RUN PANEL'S ICONS (the lead, 2026-12-11, Run Info design B/C: art/tools/run_icons.py, project/sprites/
            // icon_run_*.png): the run's line the hourglass, each record its own (Any% the hourglass, All Books the stack,
            // All Rooms the door, an ending the closed book), the pencil notes the pencil, each split a flag
            n += std::snprintf(txt + n, sizeof(txt) - size_t(n), "\x01run.hourglass\x02%s\n",
                               text_of(ln, sizeof(ln), "run_info.line", "The Run   {time}   {seed}{finished}",
                                       { "{time}", t, "{seed}", sd, "{finished}", fin }));
            const int ei = rr.ending ? catalog().find_ending_hash(rr.ending) : -1;
            const char* ending_name = ei >= 0 ? catalog().endings[ei].name : "";
            const uint32_t cats = rr.finished ? run_categories(rr) : 0;
            const uint32_t order[4] = { CAT_ANY, CAT_ALL_BOOKS, CAT_ALL_ROOMS, CAT_ENDING };
            for (uint32_t c : order) {
                run_category_label(rr, c, ending_name, lab, sizeof(lab));
                char prog[64] = "";
                if (c == CAT_ALL_BOOKS) std::snprintf(prog, sizeof(prog), "   %d / %d books", int(rr.books_catalogued), int(rr.books_total));
                else if (c == CAT_ALL_ROOMS) std::snprintf(prog, sizeof(prog), "   %d / %d rooms", int(rr.rooms_restored), int(rr.rooms_total));
                else if (c == CAT_ENDING && !rr.ending) text_of(lab, sizeof(lab), "run_info.categories.ending_none", "An ending: none tried yet");
                const char* ic = c == CAT_ALL_BOOKS ? "run.books" : c == CAT_ALL_ROOMS ? "run.door" : c == CAT_ENDING ? "run.ending" : "run.hourglass";
                // (design C: each record's ring before its icon, a gold disc with the tick knocked out once a finished run
                // achieved it, else a faint ring, in place of the '+ / -' marks; All Books and All Rooms a progress bar
                // on the line below)
                const char* ring = rr.finished && (cats & c) ? "run.done" : "run.open";
                n += std::snprintf(txt + n, sizeof(txt) - size_t(n), "\x05%s\x02\x01%s\x02%s%s\n", ring, ic, lab, prog);
                const int of = c == CAT_ALL_BOOKS ? int(rr.books_total) : c == CAT_ALL_ROOMS ? int(rr.rooms_total) : 0;
                const int got = c == CAT_ALL_BOOKS ? int(rr.books_catalogued) : c == CAT_ALL_ROOMS ? int(rr.rooms_restored) : 0;
                if (of > 0) n += std::snprintf(txt + n, sizeof(txt) - size_t(n), "\x06%d\x02\n", int(int64_t(got) * 1000 / of));
            }
            {   // (G21: "beloved" is ruled to the Keepers' Study; the pencil notes are what the panel counts)
                char a1[12], a2[12], sl[32];
                std::snprintf(a1, sizeof(a1), "%d", int(rr.musings_found));
                std::snprintf(a2, sizeof(a2), "%d", int(rr.musings_total));
                n += std::snprintf(txt + n, sizeof(txt) - size_t(n), "\x05-\x02\x01run.pencil\x02%s\n\n%s\n",
                                   text_of(ln, sizeof(ln), "run_info.musings", "Pencil notes found: {n} / {total}",
                                           { "{n}", a1, "{total}", a2 }),
                                   text_of(sl, sizeof(sl), "run_info.splits", "Splits"));
            }
            int shown_splits = 0;
            for (int i = 0; i < MM_SPLIT_CAP && n < int(sizeof(txt)) - 96; ++i) {
                if (!lib->split_room[i]) continue;
                char sp[32];
                run_time_format(lib->split_tick[i], hz, sp, sizeof(sp));
                const char* nm = "The ending";
                for (int r = 0; r < catalog().room_count; ++r)
                    if (name_hash(catalog().rooms[r].id) == u32(lib->split_room[i])) nm = catalog().rooms[r].name;
                n += std::snprintf(txt + n, sizeof(txt) - size_t(n), "\x01run.flag\x02%s   %s\n", nm, sp);
                ++shown_splits;
            }
            if (!shown_splits) n += std::snprintf(txt + n, sizeof(txt) - size_t(n), "  %s\n",
                                                  text_of(ln, sizeof(ln), "run_info.splits_none", "None yet. Each room restored is a split."));
            set_lines(panel, txt, 60);
        }
    }

    bl.mark("hud.7_run_panel");
    // ---- THE HANDS' STACK (design ruling, playtest 2026-11-27d #6): the books carried, the held one first, at the lower right ----
    {
        static int panel = -2, stamp = -1, hands = -1;
        static bool shown = false;
        const int st = hud_stamp();
        if (panel == -2 || st != stamp) { stamp = st; panel = find_object("Hand Stack"); hands = find_object("Keeper Hands"); shown = false; }
        int n = 0;
        for (i32 s : p->stack_items) n += s >= 0 ? 1 : 0;
        // (design ruling: "shown at the lower right until there are hand models": with the keeper's hands in the scene, they show it)
        const bool want = panel >= 0 && hands < 0 && p->held >= 0 && n > 0;
        if (panel >= 0 && want != shown) { game::world_ui_set(panel, bliss::UIF_VISIBLE, want ? 1.f : 0.f); shown = want; }
        if (want) {
            static char txt[1024];
            int len = 0;
            auto title = [&](int e) {
                const ItemState* it = state_of<ItemState>(T.item, e);
                return (it && it->cat >= 0) ? item_title(catalog().items[it->cat]) : "a book";
            };
            len += std::snprintf(txt + len, sizeof(txt) - size_t(len), "In your hands (%d of %d)\n%s\n", n + 1, int(catalog().hand_stack), title(p->held));
            for (int k = MM_STACK_CAP - 1; k >= 0 && len < int(sizeof(txt)) - 100; --k)
                if (p->stack_items[k] >= 0) len += std::snprintf(txt + len, sizeof(txt) - size_t(len), "%s\n", title(p->stack_items[k]));
            set_lines(panel, txt, 44);
        }
    }

    bl.mark("hud.8_hands_stack");
    // ---- THE COMMONPLACE BOOK (J): this body's journal; the passage the Green Hand points at glows ----
    if (v.journal_open && p->reading < 0) {
        const KnowledgeView kv = knowledge_view(v.player);
        static char book[24 * 1024];
        int n = 0;
#if MM_HAVE_RICH_TEXT
        const bool rich = h->reader_rich >= 0;
#else
        const bool rich = false;
#endif
        char jt[96], jl[200];
        const bool rebuild = (g_journal_age++ % 10) == 0;   // (rebuilt every tenth frame: its lines are looked up by key)
        if (!rebuild) goto journal_shown;
        text_of(jt, sizeof(jt), "journal.title", "Journal");
        n += std::snprintf(book + n, sizeof(book) - size_t(n), rich ? "<p=j_title>%s\n\n" : "%s\n\n", jt);
        // THE JOURNAL BY ROOM (design ruling, 2026-11-28: "No hints on hard. No automatic journal entries on hard. Automatic journal
        // entries are automatic on easy and normal"; writing/journal.yaml, c0ef92e4): a section for the room you are in,
        // then each room entered, in the house's order. Each holds your notes (kept in the browser, mm.notes.<room>; the
        // typing field comes with the engine's text area), then on Easy and Normal what is noted for you: the room's
        // details, the knowledge read that the room needs (with its book), and the next steps asked for (form A). On Hard,
        // the notes and the passages pinned. The section you stand in offers the hint ([H]): the next step when what it
        // rests on is read or sorted away, else the book that holds it, marked. Rebuilt every tenth frame (the lines are
        // looked up by key)
        {
            const Catalog& cat = catalog();
            const int diff = difficulty_now();
            const int here = room_idx_at(world_pos(v.player));
            int order[Catalog::ROOM_CAP], no = 0;
            if (here >= 0) order[no++] = here;
            for (int r = 0; r < cat.room_count && no < Catalog::ROOM_CAP; ++r)
                if (r != here && !cat.rooms[r].test && room_seen(r)) order[no++] = r;
            const LibraryState* lib = library();
            // THE JOURNAL'S ICONS (art's journal.note / .lore / .lead, project/sprites/icon_journal_*.png; engine round 19's
            // inline <icon=NAME>): a line starts with its kind's icon, in the line's own colour (the gold of a step to take)
            enum { J_NONE, J_NOTE, J_LORE, J_LEAD };
            auto note = [&](char* body, int& bl, size_t cap, const char* t, bool gold, int kind = J_NONE) {
                if (bl >= int(cap) - 8) return;
                char ic[48] = "";
#if MM_HAVE_RICH_ICON
                static const char* const ICON[4] = { "", "icon_journal_note", "icon_journal_lore", "icon_journal_lead" };
                if (rich && kind > J_NONE) std::snprintf(ic, sizeof(ic), "<icon=%s> ", ICON[kind]);
#else
                (void)kind;
#endif
                bl += std::snprintf(body + bl, cap - size_t(bl),
                                    rich ? (gold ? "<p=j_note><color=#D4B26A>%s%s</color>\n\n" : "<p=j_note>%s%s\n\n") : "%s%s\n", ic, t);
                if (bl > int(cap) - 1) bl = int(cap) - 1;
            };
            for (int oi = 0; oi < no && n < int(sizeof(book)) - 600; ++oi) {
                const int ri = order[oi];
                const RoomDef& rd = cat.rooms[ri];
                char body[5120];
                int bl = 0;
                body[0] = 0;
                {   // the notes
                    char key[96], notes[1200] = "";
                    std::snprintf(key, sizeof(key), "mm.notes.%s", rd.id);
                    if (game::world_persist_get(key, notes, int(sizeof(notes))) > 0 && notes[0]) note(body, bl, sizeof(body), notes, false, J_NOTE);
                }
                bool any_auto = false;
                if (diff != DIFF_HARD) {
                    if (room_seen(ri) || ri == here)            // the room's details, once entered
                        for (int k = 0; k < 8; ++k) {
                            char key[64];
                            std::snprintf(key, sizeof(key), "jy.d.%s.%d", rd.id, k);
                            const char* t = cat.message_text(key, nullptr);
                            if (!t) break;
                            note(body, bl, sizeof(body), t, false, J_NOTE);
                            any_auto = true;
                        }
                }
                // the knowledge read that the room needs (Hard: the passages pinned)
                for (int i = 0; kv.journal && i < kv.journal_cap && bl < int(sizeof(body)) - 600; ++i) {
                    if (!kv.journal[i]) continue;
                    const int fi = cat.find_fact_hash(u32(kv.journal[i]));
                    if (fi < 0 || cat.facts[fi].needed_in != ri) continue;
                    char key[72], ln[640];
                    std::snprintf(key, sizeof(key), "jy.r.%s", cat.facts[fi].id);
                    const char* t = cat.message_text(key, nullptr);
                    const char* src = source_of(u32(kv.journal[i]));
                    std::snprintf(ln, sizeof(ln), *src ? "%s (%s)" : "%s", t ? t : cat.facts[fi].hint, src);
                    note(body, bl, sizeof(body), ln, false, J_LORE);
                    any_auto = true;
                }
                // THE NEXT STEPS GIVEN (form A; writing's facts.yaml `puzzles:`), under each puzzle's name; a step done says so
                if (diff != DIFF_HARD) {
                    bool headed = false;
                    for (int pi = 0; pi < cat.puzzle_count && bl < int(sizeof(body)) - 600; ++pi) {
                        const PuzzleDef& pz = cat.puzzles[pi];
                        if (!pz.step_count || pz.room < 0 || std::strcmp(cat.names.at(pz.room), rd.id)) continue;
                        const int upto = hints_bought(pi) < pz.step_count ? hints_bought(pi) : pz.step_count;
                        if (!upto) continue;
                        if (!headed) {
                            text_of(jl, sizeof(jl), "journal.steps_heading", "Next steps");
                            note(body, bl, sizeof(body), jl, false);
                            headed = true;
                        }
                        const bool solved_now = lib && bit_get(reinterpret_cast<const uint32_t*>(lib->solved_bits), pi);
                        const Catalog::Look* pl = cat.look_of(0, pi);
                        const char* pname = pl && pl->name[0] ? pl->name : pz.prompt_object >= 0 ? cat.names.at(pz.prompt_object) : pz.id;
                        note(body, bl, sizeof(body), pname, false);
                        char dn[48];
                        text_of(dn, sizeof(dn), "journal.step_done", "Done.");
                        for (int k = 0; k < upto; ++k) {
                            char ln[520];
                            const bool dk = solved_now || step_done(pi, k, v.player);
                            std::snprintf(ln, sizeof(ln), dk ? "%s   %s" : "%s", pz.step_line[k] >= 0 ? cat.text.data() + pz.step_line[k] : "", dn);
                            note(body, bl, sizeof(body), ln, !dk, J_LEAD);
                        }
                        any_auto = true;
                    }
                }
                if (!bl) {
                    text_of(jl, sizeof(jl), diff == DIFF_HARD ? "journal.room_empty_hard" : "journal.room_empty",
                            diff == DIFF_HARD ? "Nothing pinned here yet." : "Nothing noted here yet.");
                    note(body, bl, sizeof(body), jl, false);
                }
                (void)any_auto;
                // THE NEXT STEP ON OFFER, in the section you stand in ([Enter]; Easy free, Normal 5/10/20 teja; Hard none): when
                // what it needs is not yet read, it waits, and H lights the book that knows
                if (ri == here && diff != DIFF_HARD) {
                    const int hp = hint_puzzle_in(here, v.player);
                    if (hp >= 0) {
                        char price[12], ask[120], ln[200];
                        std::snprintf(price, sizeof(price), "%d", hint_price(steps_paid(hp)));
                        if (hint_step_ready(hp, v.player)) {
                            if (diff == DIFF_EASY) text_of(ask, sizeof(ask), "journal.hint.offer_step", "[Enter] note the next step");
                            else text_of(ask, sizeof(ask), "journal.hint.offer_step_cost", "[Enter] note the next step ({n} teja)", { "{n}", price });
                        } else text_of(ask, sizeof(ask), "journal.hint.read_first", "The next step rests on a book not yet read. [H] marks it.");
                        std::snprintf(ln, sizeof(ln), "%s", ask);
                        note(body, bl, sizeof(body), ln, true, J_LEAD);
                    }
                }
                char head[96];
                text_of(head, sizeof(head), "journal.room_heading", "{room}", { "{room}", rd.name });
                n += std::snprintf(book + n, sizeof(book) - size_t(n), rich ? "<p=subheading>%s\n\n%s" : "%s\n%s", head, body);
                if (n > int(sizeof(book)) - 1) n = int(sizeof(book)) - 1;
            }
            // what was read that no room needs (Lore), or that a room not yet entered does
            {
                char body[4096];
                int bl = 0;
                body[0] = 0;
                for (int i = 0; kv.journal && i < kv.journal_cap && bl < int(sizeof(body)) - 600; ++i) {
                    if (!kv.journal[i]) continue;
                    const int fi = cat.find_fact_hash(u32(kv.journal[i]));
                    if (fi < 0) continue;
                    const int nr = cat.facts[fi].needed_in;
                    bool listed = false;
                    for (int k = 0; k < no && !listed; ++k) listed = order[k] == nr;
                    if (listed) continue;
                    char key[72], ln[640];
                    std::snprintf(key, sizeof(key), "jy.r.%s", cat.facts[fi].id);
                    const char* t = cat.message_text(key, nullptr);
                    const char* src = source_of(u32(kv.journal[i]));
                    std::snprintf(ln, sizeof(ln), *src ? "%s (%s)" : "%s", t ? t : cat.facts[fi].hint, src);
                    note(body, bl, sizeof(body), ln, false, J_LORE);
                }
                if (bl) {
                    text_of(jl, sizeof(jl), "journal.lore", "Lore");
                    n += std::snprintf(book + n, sizeof(book) - size_t(n), rich ? "<p=subheading>%s\n\n%s" : "%s\n%s", jl, body);
                    if (n > int(sizeof(book)) - 1) n = int(sizeof(book)) - 1;
                }
            }
            if (!no) n += std::snprintf(book + n, sizeof(book) - size_t(n), "%s%s\n\n", rich ? "<p=j_note>" : "",
                                        diff == DIFF_HARD
                                            ? text_of(jl, sizeof(jl), "journal.empty_hard", "Blank pages. Pin passages here while you read ([P]).")
                                            : text_of(jl, sizeof(jl), "journal.empty", "Nothing yet. Read, and it fills."));
        }
        // THE WORKINGS PAGE (spells.md 1; writing's onboarding gap 17): the verbs and matters known, the workings found
        {
            const SpellBook& sb = catalog().spellbook;
            text_of(jt, sizeof(jt), "journal.workings", "Workings");
            n += std::snprintf(book + n, sizeof(book) - size_t(n), rich ? "<p=j_title>%s\n\n" : "%s\n\n", jt);
            char verbs[400] = "", matters[400] = "", works[600] = "";
            size_t lv = 0, lm = 0, lw = 0;
            for (i32 x : p->parts) {
                if (!x) continue;
                const int pi = sb.find_part_hash(u32(x));
                if (pi < 0) continue;
                char* dst = sb.parts[pi].kind == PART_VERB ? verbs : matters;
                size_t& l = sb.parts[pi].kind == PART_VERB ? lv : lm;
                l += size_t(std::snprintf(dst + l, 400 - l, "%s%s", l ? ", " : "", sb.parts[pi].name));
                if (l >= 400) l = 399;
            }
            for (i32 x : p->spells) {
                if (!x || x == i32(fact_hash("satchel"))) continue;   // (the satchel is no working)
                for (int si = 0; si < sb.spell_count; ++si)
                    if (sb.spells[si].hash == u32(x)) {
                        lw += size_t(std::snprintf(works + lw, sizeof(works) - lw, "%s%s", lw ? ", " : "", sb.spells[si].name));
                        if (lw >= sizeof(works)) lw = sizeof(works) - 1;
                        break;
                    }
            }
            if (!lv && !lm && !lw)
                n += std::snprintf(book + n, sizeof(book) - size_t(n), "%s%s\n", rich ? "<p=j_note>" : "",
                                   text_of(jl, sizeof(jl), "journal.workings_empty", "No parts yet. Books teach them."));
            else
                n += std::snprintf(book + n, sizeof(book) - size_t(n), rich ? "<p=j_note>Verbs: %s\n<p=j_note>Matters: %s\n<p=j_note>Workings: %s\n"
                                                                            : "Verbs: %s\nMatters: %s\nWorkings: %s\n",
                                   lv ? verbs : "none yet", lm ? matters : "none yet", lw ? works : "none yet");
        }
    journal_shown:
        if (h->reader >= 0) {                                  // the HUD's panel: ink, translucent, a brass edge
            game::world_ui_set(h->reader, bliss::UIF_BG_R, 0.039f);
            game::world_ui_set(h->reader, bliss::UIF_BG_G, 0.039f);
            game::world_ui_set(h->reader, bliss::UIF_BG_B, 0.055f);
            game::world_ui_set(h->reader, bliss::UIF_BG_A, 0.86f);
            game::world_ui_set(h->reader, bliss::UIF_BORDER_R, 0.831f);
            game::world_ui_set(h->reader, bliss::UIF_BORDER_G, 0.698f);
            game::world_ui_set(h->reader, bliss::UIF_BORDER_B, 0.416f);
            game::world_ui_set(h->reader, bliss::UIF_BORDER_A, 0.38f);
        }
#if MM_HAVE_RICH_TEXT
        if (rich) {
            define_book_styles(); set_text(h->reader_rich, book); g_reader_item = -2;
            // THE BOOK'S PAGES (fp-engine, 2026-12-08): the page keys turn the Commonplace Book as they turn a book read
            // (X / Z; a pad's RT / LT), so a long book is all reachable; the page is kept across its rebuilds
            static int jpage = 0;
            static unsigned short a_next = 0xFFFF, a_prev = 0xFFFF;
            if (a_next == 0xFFFF) { a_next = game::game_action_id("PageNext"); a_prev = game::game_action_id("PagePrev"); }
            const int pages = game::world_ui_rich_page_count(h->reader_rich);
            if (const bliss::InputSystem* in = game::player_input())
                for (u32 k = 0; k < in->event_count(); ++k) {
                    if (in->events()[k].type != bliss::EV_PRESSED) continue;
                    if (in->events()[k].action == a_next && jpage + 1 < pages) { ++jpage; sfx(SFX_PAGE); }
                    if (in->events()[k].action == a_prev && jpage > 0) { --jpage; sfx(SFX_PAGE); }
                }
            if (jpage >= pages) jpage = pages > 0 ? pages - 1 : 0;
            game::world_ui_rich_set_page(h->reader_rich, jpage);
            return;
        }
#endif
        set_lines(h->reader, book, 64);
        return;
    }
    g_journal_age = 0;                                         // (closed: rebuilt at once when it opens)
#if MM_HAVE_RICH_TEXT
    if (g_reader_item == -2 && h->reader_rich >= 0) { set_text(h->reader_rich, ""); g_reader_item = -1; }
#endif

    bl.mark("hud.9_commonplace");
    // ---- reading ----
    {
        const ItemState* it = state_of<ItemState>(T.item, p->reading);
        const ItemDef* d = (it && it->cat >= 0) ? &catalog().items[it->cat] : nullptr;
        // the panel stays laid out and fades its plate in and out (a node made visible at run
        // time is not re-laid out by the solve until something authored changes)
        if (h->reader >= 0) {                                  // the reader's own plate (the journal borrows it in the HUD's colours)
            game::world_ui_set(h->reader, bliss::UIF_BG_R, 0.16f);
            game::world_ui_set(h->reader, bliss::UIF_BG_G, 0.13f);
            game::world_ui_set(h->reader, bliss::UIF_BG_B, 0.10f);
            game::world_ui_set(h->reader, bliss::UIF_BG_A, d ? 0.94f : 0.f);
            game::world_ui_set(h->reader, bliss::UIF_BORDER_R, 0.23f);
            game::world_ui_set(h->reader, bliss::UIF_BORDER_G, 0.36f);
            game::world_ui_set(h->reader, bliss::UIF_BORDER_B, 0.58f);
            game::world_ui_set(h->reader, bliss::UIF_BORDER_A, d ? 1.f : 0.f);
        }
        if (!d) set_lines(h->reader, "", 64);
#if MM_HAVE_RICH_TEXT
        // THE HELD BOOK (design ruling, 2026-11-30: not a full-screen page; the book held before the camera, the world behind; art's
        // cut-out for its form, engine mm/reading-view): the page below is built as before and opened there. Where no held
        // layout is defined (the native shell, a form art has none for), the panel as before
        static int held_item = -1, held_mask = -1;
        static bool held_open = false;
        // A LOOSE SHEET HAS A BACK: its even pages (0, 2, ..) are on the front and its odd ones on the back. The two layouts
        // differ only in the paper, so the text falls on the same pages and a turn opens it again on the other side
        static bool sheet = false;
        static std::string sheet_text;                         // (g_rich is the journal's and others' too)
        const auto sheet_side = [](int page) { return (page & 1) ? "reading_sheet_back" : "reading_sheet"; };
        if (held_open && (!d || held_item != p->reading)) {
            game::world_docview_close();
            held_open = false;
            held_item = -1;
        }
        if (h->reader_rich >= 0) {
            if (!d) {
                if (g_reader_item != -1) { set_text(h->reader_rich, ""); g_reader_item = -1; }
            } else {
                define_book_styles();
                if (g_reader_item != p->reading || g_reader_mask != p->reading_notes || (held_open && held_mask != p->reading_notes)) {
                    char cn[64];
                    call_text(*d, *it, cn, sizeof(cn));
                    const bool tv = turned_version(*d);
                    int n = tv ? std::snprintf(g_rich, sizeof(g_rich), "<p=title>%s\n\n", d->turned_title)   // the house's own card
                        : d->is_book
                        ? std::snprintf(g_rich, sizeof(g_rich), "<p=title>%s\n\n<p=byline>%s%s%s\n\n<p=call>%s\n\n",
                                        d->name, d->author, d->era[0] ? ", " : "", d->era, cn)
                        : std::snprintf(g_rich, sizeof(g_rich), "<p=title>%s\n\n", d->name);   // a note: no byline, no shelf mark
                    if (n < 0) n = 0;
                    // ITS STATE, IN THE BOOK (not on the hover: name + action): a flighty book, a Severed one (writing's
                    // look-texts messages state_flees / state_severed)
                    if (!tv && n < int(sizeof(g_rich)) - 400) {
                        const char* st = nullptr;
                        if (d->forbidden != FB_NONE) st = catalog().message_text("state_severed", "Severed. It is not of this house, and it resists the shelf.");
                        else if (it->curse_active && d->curse >= 0 && catalog().curses[d->curse].kind == CK_FLEE)
                            st = catalog().message_text("state_flees", "It edges away from your hand, as if it would rather be somewhere else.");
                        if (st) n += std::snprintf(g_rich + n, sizeof(g_rich) - size_t(n), "<p=byline>%s\n\n", st);
                    }
                    if (d->unwritten && !tv) {                    // not yet written: symbols, no words (unwritten_page)
                        g_unwritten_seed = 0x5eedu ^ uint32_t(it->cat) * 2246822519u;
                        g_unwritten_step = 0;
                        g_unwritten_head = n;
                        g_unwritten_ms = 0.f;
                        unwritten_page(g_unwritten_seed, g_unwritten_step, g_rich + n, int(sizeof(g_rich)) - n);
                    } else {
                        if (tv) std::snprintf(g_withnotes, sizeof(g_withnotes), "%s", catalog().text.data() + d->turned_text);
                        else text_with_notes(catalog(), it->cat, u32(p->reading_notes), g_withnotes, int(sizeof(g_withnotes)), true);
                        markup_to_rich(g_withnotes, g_rich + n, int(sizeof(g_rich)) - n);
                    }
                    if (d->no_drop_cap)                              // (the tags are the same length: changed in place)
                        if (char* f = std::strstr(g_rich + n, "<p=first>")) std::memcpy(f, "<p=plain>", 9);
                    const int keep = held_open ? game::world_docview_page() : 0;     // a margin note shown: the same page
                    const char* layout = reading_layout_of(p->reading);
                    sheet = !std::strcmp(layout, "reading_sheet");
                    if (sheet) layout = sheet_side(keep);
                    g_reading_spread = 0;
                    g_reading_pages = 0;
                    bool opened = false;
                    g_unwritten_split = -1;
                    // a book's heading on the left page, its text on the right, when the text fits one page (above)
                    if (*layout && d->is_book && !tv) {
                        const int at = heading_break(g_rich, n);
                        static char split[sizeof(g_rich) + 16];
                        const int len = int(std::strlen(g_rich));
                        if (at > 0 && len + 12 < int(sizeof(split))) {
                            std::memcpy(split, g_rich, size_t(at));
                            std::memcpy(split + at, "<pagebreak>", 11);
                            std::memcpy(split + at + 11, g_rich + at, size_t(len - at) + 1);
                            if (game::world_docview_open(layout, split, 0)) {
                                g_reading_pages = game::world_docview_page_count();
                                game::world_docview_goto(1);               // a spread's right page shows on its left's: page 0
                                const bool spread = g_reading_pages >= 2 && game::world_docview_page() == 0;   // (a scroll: 1)
                                if (spread && g_reading_pages == 2) {
                                    game::world_docview_goto(keep);
                                    opened = true;
                                    g_unwritten_split = at;
                                    g_reading_spread = 2;
                                } else {
                                    game::world_docview_close();
                                    g_reading_spread = spread ? 1 : 0;
                                }
                            }
                        }
                    }
                    if (opened || (*layout && game::world_docview_open(layout, g_rich, keep))) {
                        if (!opened) {
                            g_reading_pages = game::world_docview_page_count();
                            if (g_reading_spread == 0) {                   // (no break tried: is it a spread?)
                                const int pg = game::world_docview_page();
                                game::world_docview_goto(1);
                                if (game::world_docview_page() == 0 && g_reading_pages >= 2) g_reading_spread = 1;
                                game::world_docview_goto(pg);
                            }
                        }
                        held_open = true;
                        held_item = p->reading;
                        held_mask = p->reading_notes;
                        if (g_open_last == p->reading) {     // read along the shelf backwards: the book before, from its end
                            if (const int last = game::world_docview_page_count() - 1; last > 0) game::world_docview_goto(last);
                            g_open_last = -1;
                        }
                        if (sheet) sheet_text = g_rich;
                        set_text(h->reader_rich, "");
                    } else {
                        held_open = false;
                        set_text(h->reader_rich, g_rich);
                        if (g_reader_item != p->reading) {
                            const int last = g_open_last == p->reading ? game::world_ui_rich_page_count(h->reader_rich) - 1 : 0;
                            game::world_ui_rich_set_page(h->reader_rich, last > 0 ? last : 0);
                            g_open_last = -1;
                        }
                    }
                    g_reader_item = p->reading;
                    g_reader_mask = p->reading_notes;
                }
                // AN UNWRITTEN VOLUME'S SYMBOLS DRIFT while it is open (held still for reduced motion): its page re-set in
                // place every ~0.22 s (world_docview_set_text keeps the page, the place on screen and the sway)
                if (d->unwritten && held_open && held_item == p->reading && !game::world_reduced_motion()) {
                    g_unwritten_ms += dt_ms;
                    if (g_unwritten_ms >= 220.f) {
                        g_unwritten_ms = 0.f;
                        ++g_unwritten_step;
                        unwritten_page(g_unwritten_seed, g_unwritten_step, g_rich + g_unwritten_head, int(sizeof(g_rich)) - g_unwritten_head);
                        if (g_unwritten_split > 0) {
                            static char usplit[sizeof(g_rich) + 16];
                            const int len = int(std::strlen(g_rich));
                            if (len + 12 < int(sizeof(usplit))) {
                                std::memcpy(usplit, g_rich, size_t(g_unwritten_split));
                                std::memcpy(usplit + g_unwritten_split, "<pagebreak>", 11);
                                std::memcpy(usplit + g_unwritten_split + 11, g_rich + g_unwritten_split, size_t(len - g_unwritten_split) + 1);
                                game::world_docview_set_text(usplit);
                            }
                        } else {
                            game::world_docview_set_text(g_rich);
                        }
                    }
                }
                static unsigned short a_next = 0xFFFF, a_prev = 0xFFFF;
                if (a_next == 0xFFFF) { a_next = game::game_action_id("PageNext"); a_prev = game::game_action_id("PagePrev"); }
                const bliss::InputSystem* in = menu::open() ? nullptr : game::player_input();      // (a full-screen menu over the book has the page keys)
                if (held_open) {                           // THE PAGES LAID OUT AGAIN (the director's FP playtest, FP-3): a web font that
                    // arrives after the book opened re-measures its text and the engine lays the pages out again; the count
                    // and the spread kept from the open were the fallback font's. Read again whenever the count moves
                    if (const int now_pages = game::world_docview_page_count(); now_pages != g_reading_pages) {
                        if (g_reading_spread == 2) {
                            // heading left / text right was chosen for two pages: no longer two, build the book again
                            // (next frame, by the same choice as an open, now with the font in)
                            g_reader_item = -1;
                        } else {
                            g_reading_pages = now_pages;
                            const int pg = game::world_docview_page();
                            game::world_docview_goto(1);           // (a goto shows the pages again: each side's page and
                            g_reading_spread = (game::world_docview_page() == 0 && now_pages >= 2) ? 1 : 0;   // whether the
                            game::world_docview_goto(pg);          // right one shows, by the count as it is now)
                        }
                    }
                }
                if (held_open) {                           // the held book turns on the game's own page keys (the keeper walks
                    // with it up: world_docview_drive would turn on the left stick too); the HUD is hidden while it is open
                    const char hf = (it && it->cat >= 0 && catalog().items[it->cat].has_call) ? catalog().items[it->cat].call.form : 0;
                    for (u32 k = 0; in && k < in->event_count(); ++k) {
                        if (in->events()[k].type != bliss::EV_PRESSED) continue;
                        const int dir = in->events()[k].action == a_next ? 1 : in->events()[k].action == a_prev ? -1 : 0;
                        if (!dir) continue;
                        const int before = game::world_docview_page();
                        game::world_docview_turn(dir);
                        if (const int now = game::world_docview_page(); now != before) {
                            if (sheet && ((now ^ before) & 1)) game::world_docview_open(sheet_side(now), sheet_text.c_str(), now);
                            g_hands_turn = true;              // the hands turn it too (read_turn, the book's width)
                            if (hf == FORM_SCROLL) sfx_event("read.scroll.creak");
                            else if (hf == FORM_FOLIO) sfx_event("book.page_turn_folio");
                            else sfx(SFX_PAGE);
                            teach(TEACH_first_pages);
                        } else read_along(p, v.player, dir);   // no page left that way: the next book along the shelf
                    }
                    return;
                }
                const int page = game::world_ui_rich_page(h->reader_rich), pages = game::world_ui_rich_page_count(h->reader_rich);
                // a turn's sound by the form (audio 47d1f9a3): a scroll creaks as it rolls, a folio's leaf is heavy
                const char form = (it && it->cat >= 0 && catalog().items[it->cat].has_call) ? catalog().items[it->cat].call.form : 0;
                const auto turned = [form] {
                    g_hands_turn = true;
                    if (form == FORM_SCROLL) sfx_event("read.scroll.creak");      // (its own 450 ms cooldown)
                    else if (form == FORM_FOLIO) sfx_event("book.page_turn_folio");
                    else sfx(SFX_PAGE);
                };
                for (u32 k = 0; in && k < in->event_count(); ++k) {
                    if (in->events()[k].type != bliss::EV_PRESSED) continue;
                    if (in->events()[k].action == a_next) {
                        if (page + 1 < pages) { game::world_ui_rich_set_page(h->reader_rich, page + 1); turned(); }
                        else read_along(p, v.player, 1);
                    }
                    if (in->events()[k].action == a_prev) {
                        if (page > 0) { game::world_ui_rich_set_page(h->reader_rich, page - 1); turned(); }
                        else read_along(p, v.player, -1);
                    }
                }
                {   // (the keys it has: [P] on Hard, the page keys while there are pages: writing's gaps 12 and 13)
                    int ln = std::snprintf(line, sizeof(line), "[F] close%s", difficulty_now() == DIFF_HARD ? "   [P] pin a passage" : "");
                    if (pages > 1) {
                        ln += std::snprintf(line + ln, sizeof(line) - size_t(ln), "   [X] / [Z] turn the page   page %d of %d",
                                            game::world_ui_rich_page(h->reader_rich) + 1, pages);
                        teach(TEACH_first_pages);
                    }
                    if (const char* t = on_pad(teach_line()); *t) std::snprintf(line + ln, sizeof(line) - size_t(ln), "\n%s", t);
                }
                set_status(h->status, line);
                return;                                    // the rich page is the reader; the line nodes stay empty
            }
        }
#endif
        if (d) {
            char cn[64];
            call_text(*d, *it, cn, sizeof(cn));
            char plain[1400], body[1600];
            const bool tv = turned_version(*d);
            if (tv) std::snprintf(g_withnotes, sizeof(g_withnotes), "%s", catalog().text.data() + d->turned_text);
            else text_with_notes(catalog(), it->cat, u32(p->reading_notes), g_withnotes, int(sizeof(g_withnotes)));
            markup_to_plain(g_withnotes, plain, sizeof(plain));
            if (tv)
                std::snprintf(body, sizeof(body), "%s\n\n%s", d->turned_title, plain);
            else if (d->is_book)
                std::snprintf(body, sizeof(body), "%s\n%s%s%s\n%s\n\n%s", d->name, d->author, d->era[0] ? ", " : "", d->era, cn, plain);
            else
                std::snprintf(body, sizeof(body), "%s\n\n%s", d->name, plain);
            set_lines(h->reader, body, 64);
        }
    }
    bl.mark("hud.10_reading");
}

void hud_accent(float out[3]) { std::memcpy(out, g_icon_tint, sizeof(g_icon_tint)); }     // (the full-screen menus wear it: mm_menu_frame.cpp)
int hud_prompt_puzzle() { return g_prompt_puzzle; }

// WHICH MEDALLION a UI node is (0 Pause .. 5 Crafting), -1 for none: mm_player.cpp takes a press on one as its key
int hud_medallion_at(int node) {
    if (node < 0) return -1;
    for (int k = 0; k < 6; ++k)
        if (g_med[k] >= 0 && (node == g_med[k] || game::W_entities().parent(node) == g_med[k])) return k;
    return -1;
}

// WHICH MENU ROW a UI node is (the pointer's; the row itself or a child of it): MROW_TITLE .. MROW_PAUSE with *row its index,
// MROW_CARD for a card's own panel between its rows, MROW_NONE (0) else
int hud_menu_row_at(int node, int* row) {
    *row = -1;
    if (node < 0) return MROW_NONE;
    const int up = game::W_entities().parent(node);
    auto is = [&](int id) { return id >= 0 && (node == id || up == id); };
    for (int k = 0; k < 7; ++k) if (is(g_title_row_ids[k])) { *row = k; return MROW_TITLE; }
    for (int k = 0; k < 3; ++k) if (is(g_title_opt_ids[k])) { *row = k; return MROW_TITLE_OPTION; }
    for (int k = 0; k < 7; ++k) if (is(g_pause_btn_ids[k])) { *row = k; return MROW_PAUSE; }
    if (is(g_title_card_id) || is(g_pause_card_id)) return MROW_CARD;
    return MROW_NONE;
}

// (e2e_hands: PageNext in the held reading view, as the reader's key turns it: 1 when a page turned, and the hands turn it)
int debug_page_next() {
    const int before = game::world_docview_page();
    game::world_docview_turn(1);
    if (game::world_docview_page() == before) return 0;
    g_hands_turn = true;
    return 1;
}

} // namespace mm
