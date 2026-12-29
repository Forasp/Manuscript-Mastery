// CO-OP BY ROOM CODE (First Playable, fp-engine 2026-12-08): the title's JOIN CO-OP and the pause card's HOST.
// The engine's half is mm/coop-signal (bliss docs/signaling.md): world_net_request_host("") opens THIS running house
// to joiners and the shell makes a six-character ROOM CODE (world_net_room_code(), once NET_HOSTING); a joiner types
// it and world_net_request_join(code) replaces its world with the host's (NET_JOINING, then NET_PLAYING). Without a
// project.json export.signal_url the dev server's own mailbox carries it (co-op is LAN only: the director, open-questions).
//
//   * JOIN (Title > Join co-op): a small panel over the title -- the code field, a line saying where it stands, and
//     the shell's own words for a failure (world_net_error_text). Keyboard: type the code (case, spaces and dashes do
//     not matter); six code characters join at once, Enter joins what is there (after Esc gives the keys back), Esc
//     closes. A PAD has no keyboard: the D-pad dials the code -- Up / Down turn the letter under the cursor, Left /
//     Right move it, A joins, B closes. Admitted (NET_PLAYING), the title goes and the joiner is in the host's house.
//   * HOST (the pause card, alone in the house): M (pad: Y; I is game core's ImportSave) opens the house; the card then shows the code for the
//     others to type. Hosting changes nothing in the sim: the house runs on as it was.
// All of it is the NETWORK's state, not the simulation's: shown, never branched on in the sim (world_api.h).
// The nodes are made at run time (world_ui_add) under the authored Title and pause card, so no scene is re-authored.
#include "mm_world.h"
#include "mm_view.h"

#include "../bliss/engine/input/input.h"
#include "../bliss/engine/ui/ui.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/world_api.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace mm {

namespace {

const char ALPHABET[] = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";   // bliss_net.js / signal_server.py CODE_ALPHABET
constexpr int CODE_LEN = 6;
constexpr int NALPHA = int(sizeof(ALPHABET)) - 1;

bool g_open = false;
bool g_requested = false;                 // a join asked for and not yet failed or admitted
int g_parent = -1, g_panel = -1, g_head = -1, g_field = -1;
// the help and the status, each wrapped into up to NLINE single-line nodes (#158: one node ran the help past the panel's
// edge, and on a small screen the text floor drew it larger still); laid out by draw(), the panel as tall as they need
constexpr int NLINE = 4;
int g_help[NLINE] = { -1, -1, -1, -1 }, g_status[NLINE] = { -1, -1, -1, -1 };
constexpr float PANEL_W = 500.f, PAD = 20.f, TEXT_SZ = 14.f;
int g_host_parent = -1, g_host_line = -1;
char g_dial[CODE_LEN + 1] = "AAAAAA";      // the pad's code
int g_cursor = 0;
unsigned short A_HOST = 0xFFFF;

bool nav(int verb) { return game::world_nav_active() && game::world_nav_pressed(verb); }
bool pressed(const bliss::InputSystem& in, unsigned short a) {
    if (a == 0xFFFF) return false;
    for (u32 i = 0; i < in.event_count(); ++i)
        if (in.events()[i].action == a && in.events()[i].type == bliss::EV_PRESSED) return true;
    return false;
}

// a node at (l, t)-(r, b) px from its parent's top-left (the engine measures the right and bottom offsets inward: negated)
int node(int parent, int type, float l, float t, float r, float b) {
    const int e = game::world_ui_add(parent, type);
    if (e < 0) return -1;
    game::world_ui_set(e, bliss::UIF_ANCHOR_MIN_X, 0.f); game::world_ui_set(e, bliss::UIF_ANCHOR_MIN_Y, 0.f);
    game::world_ui_set(e, bliss::UIF_ANCHOR_MAX_X, 0.f); game::world_ui_set(e, bliss::UIF_ANCHOR_MAX_Y, 0.f);
    game::world_ui_set(e, bliss::UIF_OFFSET_L, l); game::world_ui_set(e, bliss::UIF_OFFSET_T, t);
    game::world_ui_set(e, bliss::UIF_OFFSET_R, -r); game::world_ui_set(e, bliss::UIF_OFFSET_B, -b);
    game::world_ui_set(e, bliss::UIF_VISIBLE, 1.f);
    return e;
}
void ink(int e, float r, float g, float b, float size, int align, const char* font = "Cormorant") {
    if (e < 0) return;
    game::world_ui_set(e, bliss::UIF_FG_R, r); game::world_ui_set(e, bliss::UIF_FG_G, g); game::world_ui_set(e, bliss::UIF_FG_B, b);
    game::world_ui_set(e, bliss::UIF_FG_A, 1.f); game::world_ui_set(e, bliss::UIF_TEXT_SIZE, size);
    game::world_ui_set(e, bliss::UIF_ALIGN, float(align));
    // THE HOUSE'S TYPE (a playtest screenshot, 2026-12-11: the host line drew in the UI's fallback sans -- these run-time nodes
    // never named a face): Cormorant for the body, Cinzel for the brass lines, as the HUD's own run-time nodes do
    game::world_ui_set_font(e, font);
}

// the join panel, under the Title (the settings panel's look: near-black, a brass border, brass heading)
void build_panel() {
    const int parent = find_object("Title");
    static int stamp = -1;
    if (parent < 0 || (parent == g_parent && stamp == hud_stamp())) return;
    g_parent = parent; stamp = hud_stamp();
    g_panel = game::world_ui_add(parent, bliss::UI_PANEL);
    if (g_panel < 0) return;
    game::world_ui_set(g_panel, bliss::UIF_ANCHOR_MIN_X, 0.5f); game::world_ui_set(g_panel, bliss::UIF_ANCHOR_MIN_Y, 0.5f);
    game::world_ui_set(g_panel, bliss::UIF_ANCHOR_MAX_X, 0.5f); game::world_ui_set(g_panel, bliss::UIF_ANCHOR_MAX_Y, 0.5f);
    game::world_ui_set(g_panel, bliss::UIF_OFFSET_L, -250.f); game::world_ui_set(g_panel, bliss::UIF_OFFSET_T, -120.f);
    game::world_ui_set(g_panel, bliss::UIF_OFFSET_R, -250.f); game::world_ui_set(g_panel, bliss::UIF_OFFSET_B, -120.f);
    game::world_ui_set(g_panel, bliss::UIF_BG_R, 0.047f); game::world_ui_set(g_panel, bliss::UIF_BG_G, 0.047f);
    game::world_ui_set(g_panel, bliss::UIF_BG_B, 0.063f); game::world_ui_set(g_panel, bliss::UIF_BG_A, 0.96f);
    game::world_ui_set(g_panel, bliss::UIF_BORDER_R, 0.831f); game::world_ui_set(g_panel, bliss::UIF_BORDER_G, 0.698f);
    game::world_ui_set(g_panel, bliss::UIF_BORDER_B, 0.416f); game::world_ui_set(g_panel, bliss::UIF_BORDER_A, 1.f);
    game::world_ui_set(g_panel, bliss::UIF_BORDER_W, 1.f); game::world_ui_set(g_panel, bliss::UIF_RADIUS, 8.f);
    game::world_ui_set(g_panel, bliss::UIF_VISIBLE, 0.f);
    char b[160];
    g_head = node(g_panel, bliss::UI_TEXT, 20.f, 16.f, 480.f, 42.f);
    ink(g_head, 0.831f, 0.698f, 0.416f, 18.f, bliss::UI_ALIGN_LEFT, "Cinzel");
    game::world_ui_set_text(g_head, text_of(b, sizeof(b), "coop.join.title", "JOIN CO-OP"));
    for (int k = 0; k < NLINE; ++k) {
        g_help[k] = node(g_panel, bliss::UI_TEXT, PAD, 52.f, PANEL_W - PAD, 72.f);
        ink(g_help[k], 0.9f, 0.88f, 0.8f, TEXT_SZ, bliss::UI_ALIGN_LEFT);
    }
    g_field = node(g_panel, bliss::UI_INPUT, 20.f, 108.f, 480.f, 148.f);
    ink(g_field, 0.937f, 0.910f, 0.839f, 24.f, bliss::UI_ALIGN_CENTER);
    if (g_field >= 0) {
        game::world_ui_set(g_field, bliss::UIF_BG_R, 0.1f); game::world_ui_set(g_field, bliss::UIF_BG_G, 0.09f);
        game::world_ui_set(g_field, bliss::UIF_BG_B, 0.08f); game::world_ui_set(g_field, bliss::UIF_BG_A, 1.f);
        game::world_ui_set(g_field, bliss::UIF_BORDER_R, 0.831f); game::world_ui_set(g_field, bliss::UIF_BORDER_G, 0.698f);
        game::world_ui_set(g_field, bliss::UIF_BORDER_B, 0.416f); game::world_ui_set(g_field, bliss::UIF_BORDER_A, 0.6f);
        game::world_ui_set(g_field, bliss::UIF_BORDER_W, 1.f); game::world_ui_set(g_field, bliss::UIF_RADIUS, 4.f);
    }
    for (int k = 0; k < NLINE; ++k) {
        g_status[k] = node(g_panel, bliss::UI_TEXT, PAD, 160.f, PANEL_W - PAD, 180.f);
        ink(g_status[k], 0.8f, 0.8f, 0.75f, TEXT_SZ, bliss::UI_ALIGN_LEFT);
    }
}

// the typed code, its code characters only, upper case (case, spaces and dashes do not matter)
int typed_code(char* out) {
    int n = 0;
    if (g_field >= 0) {
        char raw[64] = "";
        game::world_ui_text_copy(g_field, raw, int(sizeof(raw)));
        for (const char* c = raw; *c && n < CODE_LEN; ++c) {
            const char u = (*c >= 'a' && *c <= 'z') ? char(*c - 32) : *c;
            if (std::strchr(ALPHABET, u)) out[n++] = u;
        }
    }
    out[n] = 0;
    return n;
}

bool pad_now() { return game::world_input_device() == game::INPUT_PAD; }

void show_dial() {
    if (g_field < 0) return;
    char t[CODE_LEN * 3 + 4];
    int n = 0;
    for (int k = 0; k < CODE_LEN; ++k) n += std::snprintf(t + n, sizeof(t) - size_t(n), k == g_cursor ? "[%c]" : " %c ", g_dial[k]);
    game::world_ui_set_text(g_field, t);
}

void request(const char* code) {
    if (!code || std::strlen(code) != CODE_LEN || g_requested) return;
    g_requested = true;
    sfx_event("ui.click");
    game::world_net_request_join(code);
}

// HOW MUCH LARGER THAN AUTHORED THE PANEL'S WORDS DRAW: the engine draws no word under the small-screen floor or the player's
// minimum, in CSS px; the panel's own rect gives this screen's CSS px per panel unit. 1 on a large screen
float grow() {
#if defined(MM_HAVE_TEXT_FLOOR)
    float r[4];
    const float fl = std::fmax(game::world_ui_min_text_floor(), game::world_ui_min_text_px());
    if (fl > 0.f && g_panel >= 0 && game::world_ui_rect(g_panel, r) && r[2] > 0.f)
        return std::fmax(1.f, fl / (TEXT_SZ * r[2] / PANEL_W));
#endif
    return 1.f;
}

// `s` wrapped at spaces into `nodes` from y (panel units), lines lh apart; returns the y under the last line
float wrap(const int* nodes, const char* s, float y, float g) {
    const float avail = PANEL_W - 2.f * PAD, lh = 20.f * g;
    int k = 0;
    while (s && *s && k < NLINE) {
        while (*s == ' ') ++s;
        char seg[256];
        int take = int(std::strlen(s));
        if (take > int(sizeof(seg)) - 1) take = int(sizeof(seg)) - 1;
        for (;;) {
            std::memcpy(seg, s, size_t(take));
            seg[take] = 0;
            game::world_ui_set_text(nodes[k], seg);
            float w = game::world_ui_text_width(nodes[k]);
            if (w <= 0.f) w = 0.5f * TEXT_SZ * float(take);    // (not measured yet: about half an em a character)
            if (w * g <= avail || k == NLINE - 1) break;       // (the last line takes what is left)
            int sp = take - 1;
            while (sp > 0 && s[sp] != ' ') --sp;
            if (sp <= 0) break;
            take = sp;
        }
        game::world_ui_set(nodes[k], bliss::UIF_OFFSET_T, y);
        game::world_ui_set(nodes[k], bliss::UIF_OFFSET_B, -(y + lh));
        game::world_ui_set(nodes[k], bliss::UIF_VISIBLE, 1.f);
        y += lh;
        s += take;
        ++k;
    }
    for (; k < NLINE; ++k) { game::world_ui_set_text(nodes[k], ""); game::world_ui_set(nodes[k], bliss::UIF_VISIBLE, 0.f); }
    return y;
}

void draw() {
    if (g_panel < 0) return;
    game::world_ui_set(g_panel, bliss::UIF_VISIBLE, g_open ? 1.f : 0.f);
    if (!g_open) return;
    char b[200], h[200];
    if (pad_now()) text_of(b, sizeof(b), "coop.join.help_pad", "Dial the code your host sees. Up / Down turn a letter, Left / Right move, A joins, B goes back.");
    else text_of(b, sizeof(b), "coop.join.help", "Type the code your host sees on their pause card. Six letters and digits join at once. Esc goes back.");
    std::snprintf(h, sizeof(h), "%s", b);
    const int st = game::world_net_status();
    b[0] = 0;
    if (st == game::NET_JOINING) text_of(b, sizeof(b), "coop.join.joining", "Finding the house and walking in... (a big house takes a while to arrive)");
    else if (st == game::NET_FAILED) {
        const char* why = game::world_net_error_text();
        std::snprintf(b, sizeof(b), "%s", why && *why ? why : "That did not work. Check the code and try again.");
    } else if (g_requested) text_of(b, sizeof(b), "coop.join.asking", "Asking...");
    // laid out again only when the words or the screen's floor change (draw runs every frame the panel is open)
    static char said_h[200] = "", said_s[200] = "";
    static float said_g = -1.f;
    static int said_p = -1;                                      // (a title loaded again builds a new panel)
    const float g = grow();
    if (g == said_g && said_p == g_panel && !std::strcmp(h, said_h) && !std::strcmp(b, said_s)) return;
    said_g = g;
    said_p = g_panel;
    std::snprintf(said_h, sizeof(said_h), "%s", h);
    std::snprintf(said_s, sizeof(said_s), "%s", b);
    float y = wrap(g_help, h, 52.f, g) + 10.f;
    const float fh = 40.f;                                       // the code box: its 24-unit text
    game::world_ui_set(g_field, bliss::UIF_OFFSET_T, y);
    game::world_ui_set(g_field, bliss::UIF_OFFSET_B, -(y + fh));
    y = wrap(g_status, b, y + fh + 12.f, g);
    const float tall = std::fmax(240.f, y + 16.f);              // (the scene's 240, or taller: centred on the screen)
    game::world_ui_set(g_panel, bliss::UIF_OFFSET_T, -tall * 0.5f);
    game::world_ui_set(g_panel, bliss::UIF_OFFSET_B, -tall * 0.5f);
}

// the pause card's line: how to open the house, or its code
void host_line() {
    const int parent = find_object("HUD Pause Card");
    static int stamp = -1;
    if (parent >= 0 && (parent != g_host_parent || stamp != hud_stamp())) {
        g_host_parent = parent; stamp = hud_stamp();
        g_host_line = node(parent, bliss::UI_TEXT, 0.f, 0.f, 0.f, 0.f);
        if (g_host_line >= 0) {                        // along the card's bottom edge, inside it
            game::world_ui_set(g_host_line, bliss::UIF_ANCHOR_MIN_X, 0.f); game::world_ui_set(g_host_line, bliss::UIF_ANCHOR_MIN_Y, 1.f);
            game::world_ui_set(g_host_line, bliss::UIF_ANCHOR_MAX_X, 1.f); game::world_ui_set(g_host_line, bliss::UIF_ANCHOR_MAX_Y, 1.f);
            game::world_ui_set(g_host_line, bliss::UIF_OFFSET_L, 16.f); game::world_ui_set(g_host_line, bliss::UIF_OFFSET_T, -34.f);
            game::world_ui_set(g_host_line, bliss::UIF_OFFSET_R, 16.f); game::world_ui_set(g_host_line, bliss::UIF_OFFSET_B, 10.f);
            ink(g_host_line, 0.831f, 0.698f, 0.416f, 13.f, bliss::UI_ALIGN_CENTER, "Cinzel");
        }
    }
    if (g_host_line < 0) return;
    char b[160] = "";
    const int st = game::world_net_status();
    if (st == game::NET_HOSTING && *game::world_net_room_code())
        text_of(b, sizeof(b), "coop.host.code", "Co-op code: {code}   (others: Title > Join co-op)", { "{code}", game::world_net_room_code() });
    else if (st == game::NET_OPENING) text_of(b, sizeof(b), "coop.host.opening", "Opening the house...");
    else if (st == game::NET_FAILED && game::world_net_is_host())
        std::snprintf(b, sizeof(b), "%s", *game::world_net_error_text() ? game::world_net_error_text() : "The house could not be opened.");
    else if (st == game::NET_IDLE || st == game::NET_FAILED)
        text_of(b, sizeof(b), pad_now() ? "coop.host.offer_pad" : "coop.host.offer",
                pad_now() ? "Y: open this house to co-op" : "M: open this house to co-op");
    game::world_ui_set_text(g_host_line, b);
}

} // namespace

bool coop_offered() {
#if defined(MM_PUBLIC_BUILD)
    return false;
#else
    return true;
#endif
}
bool coop_join_open() { return g_open; }

void coop_join_set_open(bool on) {
    build_panel();
    g_open = on && g_panel >= 0;
    // shown BEFORE the code box is given the keys (#155): the engine gives no focus to a field it cannot see, and the panel was
    // still hidden here, so opened with the mouse the box never had the keys (with Enter, Enter itself gave them a frame later)
    draw();
    if (g_open) {
        g_requested = false;
        g_cursor = 0;
        if (pad_now()) { game::world_ui_set_focus(-1); show_dial(); }
        else if (g_field >= 0) { game::world_ui_set_text(g_field, ""); game::world_ui_set_focus(g_field); }
    } else if (g_field >= 0 && game::world_ui_focus() == g_field) game::world_ui_set_focus(-1);
    draw();
}

// each frame while the title is up: true while the panel has the keys. Admitted to the host's house, it closes and
// tells the caller to put the title away (*admitted)
bool coop_join_frame(const bliss::InputSystem& in, bool back, bool* admitted) {
    *admitted = false;
    if (!g_open) return false;
    const int st = game::world_net_status();
    if (st == game::NET_PLAYING) { *admitted = true; coop_join_set_open(false); return false; }
    if (st == game::NET_FAILED || st == game::NET_IDLE) g_requested = false;
    const bool focused = g_field >= 0 && game::world_ui_focus() == g_field;
    if (pad_now() && !focused) {
        if (nav(game::NAV_UP_V) || nav(game::NAV_DOWN_V)) {
            const char* at = std::strchr(ALPHABET, g_dial[g_cursor]);
            int i = at ? int(at - ALPHABET) : 0;
            i = (i + (nav(game::NAV_UP_V) ? 1 : NALPHA - 1)) % NALPHA;
            g_dial[g_cursor] = ALPHABET[i];
        }
        if (nav(game::NAV_LEFT_V) && g_cursor > 0) --g_cursor;
        if (nav(game::NAV_RIGHT_V) && g_cursor < CODE_LEN - 1) ++g_cursor;
        show_dial();
        if (nav(game::NAV_ACCEPT_V)) request(g_dial);
        if (nav(game::NAV_BACK_V) || back) { coop_join_set_open(false); return true; }
    } else {
        char code[CODE_LEN + 1];
        const int n = typed_code(code);
        if (n == CODE_LEN && focused) request(code);
        if (!focused) {                                // Esc gave the keys back: Enter joins, Esc again closes
            static unsigned short a_ok = 0xFFFF;
            if (a_ok == 0xFFFF) a_ok = game::game_action_id("SkipText");
            if (pressed(in, a_ok) || nav(game::NAV_ACCEPT_V)) {
                if (n == CODE_LEN) request(code);
                else game::world_ui_set_focus(g_field);
            } else if (back || nav(game::NAV_BACK_V)) { coop_join_set_open(false); return true; }
        }
    }
    draw();
    return true;
}

// each frame while the pause card is open (and not in Settings or Controls): its host line, and M / Y opens the house
void coop_pause_frame(const bliss::InputSystem& in, bool card_open) {
    if (A_HOST == 0xFFFF) A_HOST = game::game_action_id("HostCoop");
    host_line();
    if (g_host_line >= 0) game::world_ui_set(g_host_line, bliss::UIF_VISIBLE, card_open && coop_offered() ? 1.f : 0.f);
    if (!card_open || !coop_offered() || !game::world_net_is_host()) return;
    const int st = game::world_net_status();
    if (st != game::NET_IDLE && st != game::NET_FAILED) return;   // already open (or opening)
    if (pressed(in, A_HOST) || nav(game::NAV_ALT2_V)) {
        sfx_event("ui.click");
        game::world_net_request_host("");
    }
}

} // namespace mm
