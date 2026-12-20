// THE SETTINGS MENU (M): the player's own mix (the director's ambience-bus ruling, 2026-11-26) and the settings
// that were bare keys before it: gentle possession (accessibility, per body; O still toggles it) and the
// difficulty (the host's; V still turns it), and the Text speed (NG+'s speed affordance, GDD §4.13: Auto is
// Quick in NG+ and Normal otherwise; Quick lets a message go sooner and the portal fade run short).
// Enter skips the message on screen at any speed (mm_hud.cpp).
//
// The engine owns the mixer and keeps the player's levels in the browser (world_audio_set_bus_volume,
// engine main b5141df: master, music, effects, voice, interface and AMBIENCE, the bus every room tone and
// bed is routed to); it leaves the screens to the game. This is that screen: M opens it, Up / Down pick a
// row, Left / Right turn it down / up or step a setting (the look keys, which the menu takes while it is
// open), and each row's - / + (or < / >) buttons do the same with the pointer free. The mix is
// PRESENTATION ONLY; a setting is sent as the game's own command (OP_SETTING 0, OP_DIFFICULTY), so every
// peer applies it on the same tick. A fair copy's menu is its own player's. While it is open the body is
// not on safe ground (mm_player.cpp sends OP_SETTING 1): no possession episode starts under it.
//
// The nodes are tools/hud_ops.py's: "Sound Panel", and per row "<Prefix>: <Row>" (its label), "<Prefix>:
// <Row> Value" and for a bus "Sound: <Row> Fill" (a bar anchored at the left, its right anchor the level),
// with the buttons whose events are "sound.<row index>.down" / ".up". The prefix is "Sound" for a bus,
// "Setting" for the others.
#include "mm_world.h"
#include "mm_view.h"
#include "mm_teach.h"
#include "logic/knowledge.h"

#include "../bliss/engine/input/input.h"
#include "../bliss/engine/ui/ui.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/world_api.h"

#include <cstdio>
#include <cstring>

namespace mm {

namespace {

bool pressed(const bliss::InputSystem& in, unsigned short a) {
    if (a == 0xFFFF) return false;
    for (u32 i = 0; i < in.event_count(); ++i)
        if (in.events()[i].action == a && in.events()[i].type == bliss::EV_PRESSED) return true;
    return false;
}

enum RowKind { RK_BUS = 0, RK_GENTLE, RK_DIFFICULTY, RK_TEXT, RK_FOOTSTEPS, RK_CONTRAST, RK_RENDER_SCALE, RK_FRAME_CAP,
               RK_CAPTIONS, RK_PAD_SPEED, RK_PAD_INVERT, RK_NARRATION };
struct Row { const char* label; int kind; int bus; };
const Row ROWS[] = { { "Master", RK_BUS, game::BUS_MASTER }, { "Music", RK_BUS, game::BUS_MUSIC },
                     { "Effects", RK_BUS, game::BUS_SFX }, { "Ambience", RK_BUS, game::BUS_AMBIENCE },
                     // (DIFFICULTY IS FIXED AT NEW GAME, design ruling 2026-11-28 "No mid-game change": the title's card sets it, no row here)
                     { "Gentle possession", RK_GENTLE, 0 }, { "Text", RK_TEXT, 0 },
                     { "Footsteps", RK_FOOTSTEPS, 0 },              // their own level (the playtest: far too loud)
                     // HIGH CONTRAST (the lead, 2026-11-28, shell-gaps' colour check): the accent borders at 60 %, the Loop
                     // Stack's candle gold moved off brass; the director's palette stays the default. This player's own (kept in the browser)
                     { "High contrast", RK_CONTRAST, 0 },
                     // THE PLAYER'S GRAPHICS (design ruling, 2026-12-02): render scale and the frame cap only -- no lighting options (the
                     // engine picks lighting quality from the device); the engine's own graphics keys, kept per game by the shell
                     { "Render scale", RK_RENDER_SCALE, 0 }, { "Frame cap", RK_FRAME_CAP, 0 },
                     // FIRST PLAYABLE (fp-engine, 2026-12-08): captions (engine mm/accessibility: off / key sounds / every
                     // sound, the shell's and kept in the browser) and the pad's look (mm/input-gamepad: the right stick's own
                     // speed and invert). These rows are not in the authored panel (tools/hud_ops.py): add_runtime_rows makes
                     // them under it, so no scene is re-authored for them
                     // THE NARRATION (mm_voice.cpp): its own switch, and the voice bus's level (nothing else is on that bus)
                     { "Narration", RK_NARRATION, 0 }, { "Voice", RK_BUS, game::BUS_VOICE },
                     { "Captions", RK_CAPTIONS, 0 }, { "Pad look speed", RK_PAD_SPEED, 0 }, { "Pad invert look", RK_PAD_INVERT, 0 } };
const int FRAME_CAPS[] = { 0, 30, 60, 90, 120, 144 };   // 0: the display's own rate
constexpr int NCAPS = int(sizeof(FRAME_CAPS) / sizeof(FRAME_CAPS[0]));
constexpr int NROWS = int(sizeof(ROWS) / sizeof(ROWS[0]));
constexpr int AUTHORED_ROWS = 10;                    // rows 0..9 are hud_ops.py's; the rest are made at run time
constexpr float TOP = 1.5f, STEP = 0.1f;             // a bus is 0..2 (1 = as mixed); the menu offers 0..150 %

bool g_open = false;
int g_contrast = -1;                                 // -1 not read yet; 0 off, 1 on (world_persist "mm.contrast")
int g_text = 0;                                      // 0 Auto, 1 Normal, 2 Quick (presentation: this player's own)
const char* const TEXT_NAMES[] = { "Auto", "Normal", "Quick" };
int g_row = 0;
int g_panel = -2, g_label[NROWS], g_fill[NROWS], g_value[NROWS];
// THE MOUSE, EVERY ROW (the live title's Settings: nothing but the arrows reached it): a run-time row's < / > buttons,
// a bus's bar (its track: the fill's parent) to click or drag, and the panel's Back button; a press seen once
int g_less[NROWS], g_more[NROWS], g_bar[NROWS], g_back = -1, g_press_was = -1;
unsigned short A_SETTINGS = 0xFFFF, A_UP, A_DOWN, A_LEFT, A_RIGHT;
int g_stamp = -1;
int g_runtime_for = -1;                              // the panel the run-time rows were made under
const char* const CAPTION_NAMES[] = { "Off", "Key sounds", "Every sound" };

bool barred(int k) { return ROWS[k].kind == RK_BUS || ROWS[k].kind == RK_FOOTSTEPS; }

// the rows past the authored ones: a label and a value under the panel, in the authored rows' places and
// colours (hud_ops.py: 42 px apart from 52), the panel grown to hold them. Keys and pad only (no - / + buttons)
void add_runtime_rows() {
    if (g_panel < 0 || g_runtime_for == g_panel) return;
    g_runtime_for = g_panel;
    // THE KEY LINE ("Esc back   Up Down choose   Left Right change", hud_ops.py: 478 down, under the authored rows) must
    // not sit under a run-time row (game core, 2026-12-08: High contrast over the key line, the playtest's bug). Named
    // "Sound: Help" (hud_ops.py, from the next re-author), it moves to the grown panel's foot and the rows follow on
    // from the authored ones; in a scene authored before the name, the rows start below the line instead
    const int extra = NROWS - AUTHORED_ROWS;
    const int help = find_object("Sound: Help");
    const float first = help >= 0 ? 52.f + float(AUTHORED_ROWS) * 42.f : 512.f;     // the first run-time row's top
    constexpr float ROW = 42.f;                        // (the authored rows')
    const float foot = first + float(extra) * ROW + (help >= 0 ? 40.f : 4.f) + 44.f;   // the panel's height (+ Back)
    const float half = foot / 2.f > 256.f ? foot / 2.f : 256.f;
    game::world_ui_set(g_panel, bliss::UIF_OFFSET_T, -half);
    // (the right and bottom offsets are measured INWARD from their anchors, as everywhere in mm_hud.cpp: negated. They were
    //  not, here: the panel's bottom came out on its top and its card was a line, and the run-time rows' buttons and Back
    //  were inside out, so they drew no frames)
    game::world_ui_set(g_panel, bliss::UIF_OFFSET_B, -half);
    if (help >= 0) {
        game::world_ui_set(help, bliss::UIF_OFFSET_T, 2.f * half - 78.f);
        game::world_ui_set(help, bliss::UIF_OFFSET_B, -(2.f * half - 56.f));
    }
    auto button = [&](float l, float t, float r, float b, const char* label) {
        const int e = game::world_ui_add(g_panel, bliss::UI_BUTTON);
        if (e < 0) return -1;
        game::world_ui_set(e, bliss::UIF_ANCHOR_MIN_X, 0.f); game::world_ui_set(e, bliss::UIF_ANCHOR_MIN_Y, 0.f);
        game::world_ui_set(e, bliss::UIF_ANCHOR_MAX_X, 0.f); game::world_ui_set(e, bliss::UIF_ANCHOR_MAX_Y, 0.f);
        game::world_ui_set(e, bliss::UIF_OFFSET_L, l); game::world_ui_set(e, bliss::UIF_OFFSET_T, t);
        game::world_ui_set(e, bliss::UIF_OFFSET_R, -r); game::world_ui_set(e, bliss::UIF_OFFSET_B, -b);
        game::world_ui_set(e, bliss::UIF_BG_R, 0.25f); game::world_ui_set(e, bliss::UIF_BG_G, 0.2f); game::world_ui_set(e, bliss::UIF_BG_B, 0.15f);
        game::world_ui_set(e, bliss::UIF_BG_A, 1.f);
        game::world_ui_set(e, bliss::UIF_FG_R, 0.81f); game::world_ui_set(e, bliss::UIF_FG_G, 0.89f); game::world_ui_set(e, bliss::UIF_FG_B, 1.f);
        game::world_ui_set(e, bliss::UIF_FG_A, 1.f); game::world_ui_set(e, bliss::UIF_TEXT_SIZE, 16.f);
        game::world_ui_set(e, bliss::UIF_INTERACTIVE, 1.f); game::world_ui_set(e, bliss::UIF_VISIBLE, 1.f);
        game::world_ui_set_font(e, "Cormorant");             // (the authored rows' face: hud_ops.py's body)
        game::world_ui_set_text(e, label);
        return e;
    };
    g_back = button(168.f, 2.f * half - 44.f, 288.f, 2.f * half - 12.f, "Back");
    for (int k = AUTHORED_ROWS; k < NROWS; ++k) {
        const float y = first + float(k - AUTHORED_ROWS) * ROW;
        auto text = [&](float l, float r, float size, int align, float fr, float fg, float fb) {
            const int e = game::world_ui_add(g_panel, bliss::UI_TEXT);
            if (e < 0) return -1;
            game::world_ui_set(e, bliss::UIF_ANCHOR_MIN_X, 0.f); game::world_ui_set(e, bliss::UIF_ANCHOR_MIN_Y, 0.f);
            game::world_ui_set(e, bliss::UIF_ANCHOR_MAX_X, 0.f); game::world_ui_set(e, bliss::UIF_ANCHOR_MAX_Y, 0.f);
            game::world_ui_set(e, bliss::UIF_OFFSET_L, l); game::world_ui_set(e, bliss::UIF_OFFSET_T, y);
            game::world_ui_set(e, bliss::UIF_OFFSET_R, -r); game::world_ui_set(e, bliss::UIF_OFFSET_B, -(y + 24.f));
            game::world_ui_set(e, bliss::UIF_TEXT_SIZE, size); game::world_ui_set(e, bliss::UIF_ALIGN, float(align));
            game::world_ui_set(e, bliss::UIF_FG_R, fr); game::world_ui_set(e, bliss::UIF_FG_G, fg); game::world_ui_set(e, bliss::UIF_FG_B, fb);
            game::world_ui_set(e, bliss::UIF_FG_A, 1.f); game::world_ui_set(e, bliss::UIF_BG_A, 0.f);
            game::world_ui_set(e, bliss::UIF_VISIBLE, 1.f);
            game::world_ui_set_font(e, "Cormorant");
            return e;
        };
        g_label[k] = text(20.f, 250.f, 15.f, bliss::UI_ALIGN_LEFT, 0.9f, 0.88f, 0.8f);
        const bool bar = barred(k);                    // (a level: the authored sliders' places)
        g_value[k] = text(bar ? 384.f : 290.f, bar ? 450.f : 408.f, 14.f, bar ? bliss::UI_ALIGN_RIGHT : bliss::UI_ALIGN_CENTER, 0.8f, 0.8f, 0.75f);
        if (g_label[k] >= 0) game::world_ui_set_text(g_label[k], ROWS[k].label);
        for (int e : { g_label[k], g_value[k] }) if (e >= 0) game::world_ui_set(e, bliss::UIF_INTERACTIVE, 1.f);
        g_less[k] = bar ? button(124.f, y, 150.f, y + 26.f, "-") : button(260.f, y, 286.f, y + 26.f, "<");
        g_more[k] = bar ? button(355.f, y, 381.f, y + 26.f, "+") : button(412.f, y, 438.f, y + 26.f, ">");
        g_fill[k] = -1;
        g_bar[k] = -1;
        if (bar) {                                     // a level's bar, as the authored rows have: a track, and the fill in it
            auto panel = [&](int parent, float l, float t, float r, float b, float cr, float cg, float cb) {
                const int e = game::world_ui_add(parent, bliss::UI_PANEL);
                if (e < 0) return -1;
                game::world_ui_set(e, bliss::UIF_ANCHOR_MIN_X, 0.f); game::world_ui_set(e, bliss::UIF_ANCHOR_MIN_Y, 0.f);
                game::world_ui_set(e, bliss::UIF_ANCHOR_MAX_X, 0.f); game::world_ui_set(e, bliss::UIF_ANCHOR_MAX_Y, 0.f);
                game::world_ui_set(e, bliss::UIF_OFFSET_L, l); game::world_ui_set(e, bliss::UIF_OFFSET_T, t);
                game::world_ui_set(e, bliss::UIF_OFFSET_R, -r); game::world_ui_set(e, bliss::UIF_OFFSET_B, -b);
                game::world_ui_set(e, bliss::UIF_BG_R, cr); game::world_ui_set(e, bliss::UIF_BG_G, cg); game::world_ui_set(e, bliss::UIF_BG_B, cb);
                game::world_ui_set(e, bliss::UIF_BG_A, 1.f); game::world_ui_set(e, bliss::UIF_BORDER_W, 0.f); game::world_ui_set(e, bliss::UIF_VISIBLE, 1.f);
                return e;
            };
            g_bar[k] = panel(g_panel, 158.f, y + 9.f, 348.f, y + 17.f, 0.30f, 0.26f, 0.22f);
            if (g_bar[k] >= 0) {
                game::world_ui_set(g_bar[k], bliss::UIF_INTERACTIVE, 1.f);
                g_fill[k] = panel(g_bar[k], 0.f, 0.f, 0.f, 0.f, 0.831f, 0.698f, 0.416f);
                if (g_fill[k] >= 0) game::world_ui_set(g_fill[k], bliss::UIF_ANCHOR_MAX_Y, 1.f);   // (its right anchor is the level: draw)
            }
        }
    }
}

// the pad's right stick (the look): its own speed and invert, on top of the action's (world_api.h: pad tuning)
struct Stick { float dz, outer, curve, sens; bool ix, iy; };
Stick right_stick() { Stick s{}; game::world_input_stick_tuning(1, &s.dz, &s.outer, &s.curve, &s.sens, &s.ix, &s.iy); return s; }
void set_right_stick(const Stick& s) { game::world_input_set_stick_tuning(1, s.dz, s.outer, s.curve, s.sens, s.ix, s.iy); }

// the menus' keys OR the engine's navigation verbs (D-pad / left stick, A, B: mm_player.cpp turns the nav layer
// on while a menu holds the screen, and then those codes stop producing actions)
bool nav(int verb) { return game::world_nav_active() && game::world_nav_pressed(verb); }

const char* prefix(int k) { return barred(k) ? "Sound" : "Setting"; }

void look_up_nodes() {
    const int stamp = hud_stamp();
    if (g_panel != -2 && stamp == g_stamp) return;
    g_stamp = stamp;
    g_runtime_for = -1;                               // (the last scene's rows went with it, though this panel has its number)
    g_panel = find_object("Sound Panel");
    for (int k = 0; k < AUTHORED_ROWS; ++k) {
        char nm[64];
        std::snprintf(nm, sizeof(nm), "%s: %s", prefix(k), ROWS[k].label);
        g_label[k] = find_object(nm);
        std::snprintf(nm, sizeof(nm), "Sound: %s Fill", ROWS[k].label);
        g_fill[k] = barred(k) ? find_object(nm) : -1;
        std::snprintf(nm, sizeof(nm), "%s: %s Value", prefix(k), ROWS[k].label);
        g_value[k] = find_object(nm);
        g_less[k] = g_more[k] = -1;
        g_bar[k] = g_fill[k] >= 0 ? game::W_entities().parent(g_fill[k]) : -1;
        for (int e : { g_label[k], g_value[k], g_bar[k] })     // a row's label, value and bar answer the pointer
            if (e >= 0) game::world_ui_set(e, bliss::UIF_INTERACTIVE, 1.f);
    }
    if (g_runtime_for != g_panel)                     // (no stale nodes on the run-time rows before they are made)
        for (int k = AUTHORED_ROWS; k < NROWS; ++k) g_label[k] = g_value[k] = g_fill[k] = g_less[k] = g_more[k] = g_bar[k] = -1;
    add_runtime_rows();                               // once per panel (a new scene's panel gets its own)
    A_SETTINGS = game::game_action_id("Settings");
    A_UP = game::game_action_id("LookUp");
    A_DOWN = game::game_action_id("LookDown");
    A_LEFT = game::game_action_id("LookLeft");
    A_RIGHT = game::game_action_id("LookRight");
}

const PlayerState* local_body() { return state_of<PlayerState>(T.player, frame_view().player); }

void nudge(int row, int dir) {
    if (row < 0 || row >= NROWS) return;
    sfx_event("ui.click");                                // a control used (audio-coverage: Settings rows were silent)
    switch (ROWS[row].kind) {
    case RK_BUS: {
        float v = game::world_audio_bus_volume(ROWS[row].bus) + STEP * float(dir);
        v = v < 0.f ? 0.f : v > TOP ? TOP : v;
        v = float(int(v * 10.f + 0.5f)) / 10.f;      // whole tenths: the menu's steps
        game::world_audio_set_bus_volume(ROWS[row].bus, v, 150);
        break;
    }
    case RK_GENTLE:                                   // either way flips it: two values
        if (const PlayerState* p = local_body()) game::world_cmd_game(OP_SETTING, frame_view().player, 0, p->gentle ? 0 : 1, 0, 0);
        break;
    case RK_DIFFICULTY:
        if (const LibraryState* lib = library(); lib && frame_view().player >= 0)
            game::world_cmd_game(OP_DIFFICULTY, frame_view().player, (lib->difficulty + 3 + dir) % 3, 0, 0, 0);
        break;
    case RK_TEXT: g_text = (g_text + 3 + dir) % 3; break;
    case RK_FOOTSTEPS: footstep_set_level(float(int((footstep_level() + STEP * float(dir)) * 10.f + 0.5f)) / 10.f); break;
    case RK_CONTRAST:
        g_contrast = high_contrast() ? 0 : 1;
        game::world_persist_set("mm.contrast", g_contrast ? "1" : "0");
        break;
    case RK_NARRATION: voice_set_on(!voice_on()); break;
    case RK_CAPTIONS: game::world_captions_set_mode((game::world_captions_mode() + 3 + dir) % 3); break;
    case RK_PAD_SPEED: {                              // 25 % .. 300 % in quarters
        Stick s = right_stick();
        float v = float(int(s.sens * 4.f + 0.5f) + dir) / 4.f;
        s.sens = v < 0.25f ? 0.25f : v > 3.f ? 3.f : v;
        set_right_stick(s);
        break;
    }
    case RK_PAD_INVERT: { Stick s = right_stick(); s.iy = !s.iy; set_right_stick(s); break; }
    case RK_RENDER_SCALE: {                           // 50 % .. 200 % in eighths
        int v = game::world_graphics_get("render_scale");
        if (v < 0) v = 1000;
        v = (v + 62) / 125 * 125 + dir * 125;
        game::world_graphics_set("render_scale", v < 500 ? 500 : v > 2000 ? 2000 : v);
        break;
    }
    case RK_FRAME_CAP: {
        const int cur = game::world_graphics_get("frame_cap");
        int i = 0;
        for (int k = 0; k < NCAPS; ++k) if (FRAME_CAPS[k] == cur) i = k;
        game::world_graphics_set("frame_cap", FRAME_CAPS[(i + NCAPS + dir) % NCAPS]);
        break;
    }
    }
}

void draw() {
    if (g_panel < 0) return;
    game::world_ui_set(g_panel, bliss::UIF_VISIBLE, g_open ? 1.f : 0.f);
    if (!g_open) return;
    {   // THE CAPTIONS ROW SAYS WHAT EACH CHOICE SHOWS, on the key line while it is the picked one
        static int help = -1, for_panel = -1;
        static std::string keys;
        if (for_panel != g_panel) {
            for_panel = g_panel;
            help = find_object("Sound: Help");
            keys = help >= 0 && game::world_ui_text(help) ? game::world_ui_text(help) : "";
        }
        static const char* const SHOWS[3] = { "No captions", "Curses, locks, bells and other key sounds", "Every sound, down to steps and each book shelved" };
        const int m = game::world_captions_mode();
        const bool on = g_row >= 0 && g_row < NROWS && ROWS[g_row].kind == RK_CAPTIONS;
        if (help >= 0) game::world_ui_set_text(help, on ? SHOWS[m >= 0 && m < 3 ? m : 1] : keys.c_str());
    }
    for (int k = 0; k < NROWS; ++k) {
        char t[24] = "";
        if (barred(k)) {
            const float v = ROWS[k].kind == RK_FOOTSTEPS ? footstep_level() : game::world_audio_bus_volume(ROWS[k].bus);
            if (g_fill[k] >= 0) game::world_ui_set(g_fill[k], bliss::UIF_ANCHOR_MAX_X, v / TOP > 1.f ? 1.f : v / TOP);
            std::snprintf(t, sizeof(t), "%d %%", int(v * 100.f + 0.5f));
        } else if (ROWS[k].kind == RK_GENTLE) {
            const PlayerState* p = local_body();
            std::snprintf(t, sizeof(t), "%s", p && p->gentle ? "On" : "Off");
        } else if (ROWS[k].kind == RK_DIFFICULTY) {
            const LibraryState* lib = library();
            std::snprintf(t, sizeof(t), "%s", difficulty_name(lib ? lib->difficulty : DIFF_NORMAL));
        } else if (ROWS[k].kind == RK_CONTRAST) {
            std::snprintf(t, sizeof(t), "%s", high_contrast() ? "On" : "Off");
        } else if (ROWS[k].kind == RK_RENDER_SCALE) {
            const int v = game::world_graphics_get("render_scale");
            std::snprintf(t, sizeof(t), "%d %%", (v > 0 ? v : 1000) / 10);
        } else if (ROWS[k].kind == RK_FRAME_CAP) {
            const int v = game::world_graphics_get("frame_cap");
            if (v > 0) std::snprintf(t, sizeof(t), "%d fps", v);
            else std::snprintf(t, sizeof(t), "Display");
        } else if (ROWS[k].kind == RK_NARRATION) {
            std::snprintf(t, sizeof(t), "%s", voice_on() ? "On" : "Off");
        } else if (ROWS[k].kind == RK_CAPTIONS) {
            const int m = game::world_captions_mode();
            std::snprintf(t, sizeof(t), "%s", CAPTION_NAMES[m >= 0 && m < 3 ? m : 1]);
        } else if (ROWS[k].kind == RK_PAD_SPEED) {
            std::snprintf(t, sizeof(t), "%d %%", int(right_stick().sens * 100.f + 0.5f));
        } else if (ROWS[k].kind == RK_PAD_INVERT) {
            std::snprintf(t, sizeof(t), "%s", right_stick().iy ? "On" : "Off");
        } else std::snprintf(t, sizeof(t), "%s", g_text == 0 ? (text_quick() ? "Auto (quick)" : "Auto") : TEXT_NAMES[g_text]);
        if (g_value[k] >= 0) game::world_ui_set_text(g_value[k], t);
        if (g_label[k] >= 0) {                        // the picked row in brass (green is the green hand's alone)
            const bool on = k == g_row;
            game::world_ui_set(g_label[k], bliss::UIF_FG_R, on ? 0.831f : 0.9f);
            game::world_ui_set(g_label[k], bliss::UIF_FG_G, on ? 0.698f : 0.88f);
            game::world_ui_set(g_label[k], bliss::UIF_FG_B, on ? 0.416f : 0.8f);
        }
    }
}

} // namespace

bool sound_panel_open() { return g_open; }

// ---- THE LEARNED MOMENT (the director's request, 2026-12-14: Mark Shelf was learned without a word, and no one found how to
//      use it). Each ability below, the first time this keeper knows it, shows a card over the game -- its name, the
//      keeper's own line, and how to use it in the keys of the device in hand -- that holds the keys until dismissed
//      (Enter, Esc, any click, the pad's A or B). Once per keeper per save: dismissing it sends OP_TAUGHT
//      for its teaching bit (saved, each co-op keeper's own); a save from before it, whose keeper knows the ability
//      already, shows it once on its first frame. The words are writing's to replace ("learned.<id>.*"); a later ability
//      or upgrade adds a line here and a TeachId ----
namespace {
struct LearnedDef { const char* ability; TeachId seen; const char* key; const char* name; const char* text; const char* how_keys; const char* how_pad; };
const LearnedDef LEARNED[] = {
    { "mark", TEACH_learned_mark, "learned.mark", "Mark Shelf",
      "I recall now: a spell to find the books that belong on a shelf, simply by touching it.",
      "N to choose it, then right-click (or Q) while looking at a shelf to mark it. Right-click that shelf again to clear the mark.",
      "LB to choose it, then D-pad Left while looking at a shelf to mark it. D-pad Left on that shelf again clears the mark." } };
constexpr int NLEARNED = int(sizeof(LEARNED) / sizeof(LEARNED[0]));
int g_learned = -1, g_learned_for = -1;
bool g_learned_sent[NLEARNED] = {};
int g_lp_card = -1, g_lp_title = -1, g_lp_text = -1, g_lp_how = -1, g_lp_button = -1, g_lp_canvas = -2, g_lp_press_was = -1;
unsigned short A_SKIP = 0xFFFF, A_PAUSE = 0xFFFF, A_JUMP = 0xFFFF;

// a node spanning (l, t)-(r, b) px from the point at `anchor` of its parent (0 its top left, 0.5 its middle). The engine
// measures the right and bottom offsets INWARD, so they go in negated: given as they are, the node has no size at all (the
// first card: up, holding the keys, and not on the screen)
int lp_node(int parent, int type, float anchor, float l, float t, float r, float b) {
    const int e = game::world_ui_add(parent, type);
    if (e < 0) return -1;
    for (int f : { bliss::UIF_ANCHOR_MIN_X, bliss::UIF_ANCHOR_MIN_Y, bliss::UIF_ANCHOR_MAX_X, bliss::UIF_ANCHOR_MAX_Y }) game::world_ui_set(e, f, anchor);
    game::world_ui_set(e, bliss::UIF_OFFSET_L, l); game::world_ui_set(e, bliss::UIF_OFFSET_T, t);
    game::world_ui_set(e, bliss::UIF_OFFSET_R, -r); game::world_ui_set(e, bliss::UIF_OFFSET_B, -b);
    game::world_ui_set(e, bliss::UIF_VISIBLE, 1.f);
    return e;
}
void lp_rgba(int e, int f, float r, float g, float b, float a) {
    if (e < 0) return;
    game::world_ui_set(e, f, r); game::world_ui_set(e, f + 1, g); game::world_ui_set(e, f + 2, b); game::world_ui_set(e, f + 3, a);
}
bool lp_alive() {                                     // the card made before is still there (a load or a new run remakes the HUD)
    auto& ents = game::W_entities();
    return g_lp_card >= 0 && ents.is_object(g_lp_card) && ents.parent(g_lp_card) == g_lp_canvas &&
           g_lp_title >= 0 && ents.is_object(g_lp_title) && ents.parent(g_lp_title) == g_lp_card;
}
void lp_build() {                                     // a card in the pause card's style, over everything
    // on the CANVAS itself: the pause card's own parent, "HUD Pause", is hidden whenever the game is not paused, and all in
    // it with it (the second card: its size right, its flag up, inside something that was not)
    const int card = find_object("HUD Pause Card"), pause = card >= 0 ? game::W_entities().parent(card) : -1;
    const int canvas = pause >= 0 ? game::W_entities().parent(pause) : -1;
    if (canvas >= 0 && canvas == g_lp_canvas && lp_alive()) return;
    g_lp_canvas = canvas;
    g_lp_card = g_lp_title = g_lp_text = g_lp_how = g_lp_button = -1;
    if (g_lp_canvas < 0) return;
    // (its foot just below the screen's middle: the sound captions stand under that, and draw over the game's own UI)
    g_lp_card = lp_node(g_lp_canvas, bliss::UI_PANEL, 0.5f, -320.f, -250.f, 320.f, 10.f);
    if (g_lp_card < 0) return;
    lp_rgba(g_lp_card, bliss::UIF_BG_R, 0.082f, 0.075f, 0.059f, 0.97f);
    lp_rgba(g_lp_card, bliss::UIF_BORDER_R, 0.831f, 0.698f, 0.416f, 1.f);
    game::world_ui_set(g_lp_card, bliss::UIF_BORDER_W, 2.f); game::world_ui_set(g_lp_card, bliss::UIF_RADIUS, 8.f);
    game::world_ui_set(g_lp_card, bliss::UIF_INTERACTIVE, 1.f);       // (a click on the card is the card's, not the world's)
    g_lp_title = lp_node(g_lp_card, bliss::UI_TEXT, 0.f, 24.f, 18.f, 616.f, 48.f);
    if (g_lp_title >= 0) {
        game::world_ui_set(g_lp_title, bliss::UIF_TEXT_SIZE, 22.f); game::world_ui_set(g_lp_title, bliss::UIF_ALIGN, float(bliss::UI_ALIGN_CENTER));
        lp_rgba(g_lp_title, bliss::UIF_FG_R, 0.831f, 0.698f, 0.416f, 1.f);
        game::world_ui_set_font(g_lp_title, "Cinzel");
    }
    game::world_ui_text_style("learned_text", "align=center lh=1.3 drop=0 font=Cormorant");
    auto text = [&](float t, float b, float size, float r, float g, float bl) {      // (rich text: it wraps, a label does not)
        const int e = lp_node(g_lp_card, bliss::UI_RICH, 0.f, 32.f, t, 608.f, b);
        if (e < 0) return -1;
        game::world_ui_set(e, bliss::UIF_RICH_SIZE, size); game::world_ui_set(e, bliss::UIF_RICH_ALIGN, float(bliss::UI_ALIGN_CENTER));
        game::world_ui_set(e, bliss::UIF_RICH_DROP, 0.f); game::world_ui_set(e, bliss::UIF_RICH_INDENT, 0.f);
        lp_rgba(e, bliss::UIF_RICH_R, r, g, bl, 1.f);
        return e;
    };
    g_lp_text = text(60.f, 128.f, 21.f, 0.937f, 0.910f, 0.839f);
    g_lp_how = text(134.f, 200.f, 17.f, 0.80f, 0.80f, 0.75f);
    g_lp_button = lp_node(g_lp_card, bliss::UI_BUTTON, 0.f, 210.f, 208.f, 430.f, 242.f);
    if (g_lp_button >= 0) {
        lp_rgba(g_lp_button, bliss::UIF_BG_R, 0.831f, 0.698f, 0.416f, 1.f);
        lp_rgba(g_lp_button, bliss::UIF_FG_R, 0.082f, 0.075f, 0.059f, 1.f);
        game::world_ui_set_font(g_lp_button, "Cormorant");                  // (the house's face, not the UI's fallback sans)
        game::world_ui_set(g_lp_button, bliss::UIF_TEXT_SIZE, 18.f); game::world_ui_set(g_lp_button, bliss::UIF_INTERACTIVE, 1.f);
    }
    game::world_ui_set(g_lp_card, bliss::UIF_VISIBLE, 0.f);
}
bool lp_show(int k) {
    lp_build();
    if (g_lp_card < 0 || g_lp_title < 0 || g_lp_text < 0 || g_lp_how < 0) return false;
    const LearnedDef& d = LEARNED[k];
    const Catalog& cat = catalog();
    char key[64], title[96], rich[640];
    const bool pad = game::world_input_device() == game::INPUT_PAD;
    std::snprintf(key, sizeof(key), "%s.title", d.key);
    std::snprintf(title, sizeof(title), "You remember: %s", d.name);
    game::world_ui_set_text(g_lp_title, cat.message_text(key, title));
    std::snprintf(key, sizeof(key), "%s.text", d.key);
    std::snprintf(rich, sizeof(rich), "<p=learned_text>%s", cat.message_text(key, d.text));
    game::world_ui_set_text(g_lp_text, rich);
    std::snprintf(key, sizeof(key), "%s.how%s", d.key, pad ? ".pad" : "");
    std::snprintf(rich, sizeof(rich), "<p=learned_text>%s", cat.message_text(key, pad ? d.how_pad : d.how_keys));
    game::world_ui_set_text(g_lp_how, rich);
    game::world_ui_set_text(g_lp_button, pad ? "Continue (A)" : "Continue (click or Enter)");
    game::world_ui_set(g_lp_card, bliss::UIF_VISIBLE, 1.f);
    return true;
}
int g_lp_up = 0;                                      // frames the card has been up
int g_lp_unseen = 0;                                  // frames the card has been up with nothing of it on the screen
}  // namespace

bool learned_popup_open() { return g_learned >= 0; }
// each frame, after the menus: true while the card is up (it has the keys). `blocked`: a menu, the title or the reader is
// up -- the card waits for it to close
bool learned_popup_frame(const bliss::InputSystem& in, int body, bool blocked) {
    if (A_SKIP == 0xFFFF) { A_SKIP = game::game_action_id("SkipText"); A_PAUSE = game::game_action_id("Pause"); A_JUMP = game::game_action_id("Jump"); }
    static int stamp = -1;
    if (body != g_learned_for || stamp != hud_stamp()) {   // a new body, or a new world under its number (a load, a new run, a join): its own card state
        if (stamp != hud_stamp()) g_lp_card = -1;          // (the card went with the last scene)
        stamp = hud_stamp();
        g_learned_for = body;
        g_learned = -1;
        for (bool& s : g_learned_sent) s = false;
        if (lp_alive()) game::world_ui_set(g_lp_card, bliss::UIF_VISIBLE, 0.f);
    }
    const PlayerState* p = state_of<PlayerState>(T.player, body);
    if (!p) return false;
    if (g_learned < 0) {
        if (blocked) return false;
        for (int k = 0; k < NLEARNED; ++k) {
            if (g_learned_sent[k] || teach_count(LEARNED[k].seen) > 0) continue;
            if (!spells_knows(spell_view(const_cast<PlayerState*>(p)), fact_hash(LEARNED[k].ability))) continue;
            if (!lp_show(k)) { g_learned_sent[k] = true; continue; }   // (nowhere to draw it: play goes on; the next load tries again)
            g_learned = k;
            g_lp_unseen = g_lp_up = 0;
            sfx_event("ui.click");
            g_lp_press_was = game::world_ui_pressed();
            return g_learned >= 0;
        }
        return false;
    }
    // A CARD NO ONE CAN SEE NEVER HOLDS THE KEYS: gone with the HUD it was made in, inside something hidden, or with no size
    // on the screen, for half a second, it lets go (not marked seen: it is shown again after the next load)
    float rc[4] = {};
    g_lp_unseen = lp_alive() && game::world_ui_visible_rect(g_lp_card, rc) ? 0 : g_lp_unseen + 1;
    if (g_lp_unseen > 30) { g_learned_sent[g_learned] = true; g_learned = -1; return false; }
    const int live = game::world_ui_pressed(), pr = live >= 0 ? live : game::world_ui_pressed_since();
    // ANY CLICK dismisses it, not only one on Continue (in play the pointer is locked and cannot reach a button; and a card
    // that went wrong must still let go) -- but not in its first half second, when a click is still the shelving's
    ++g_lp_up;
    const bool clicked = g_lp_up > 30 && ((pr >= 0 && pr != g_lp_press_was) || in.pointer_pressed() || in.button_pressed(1) || in.button_pressed(2));
    g_lp_press_was = live;
    if (pressed(in, A_SKIP) || pressed(in, A_PAUSE) || pressed(in, A_JUMP) || clicked || nav(game::NAV_ACCEPT_V) || nav(game::NAV_BACK_V)) {
        game::world_cmd_game(OP_TAUGHT, body, int(LEARNED[g_learned].seen), 0, 0, 0);
        g_learned_sent[g_learned] = true;
        g_learned = -1;
        if (lp_alive()) game::world_ui_set(g_lp_card, bliss::UIF_VISIBLE, 0.f);
        sfx_event("ui.click");
        return true;                                  // (this frame's keys were the card's)
    }
    return true;
}
bool high_contrast() {
    if (g_contrast < 0) {
        char b[8] = "";
        g_contrast = game::world_persist_get("mm.contrast", b, int(sizeof(b))) > 0 && b[0] == '1' ? 1 : 0;
    }
    return g_contrast == 1;
}
void sound_panel_set_open(bool on) { look_up_nodes(); g_open = on; draw(); }   // Pause > Settings (the director's HUD: M is freed)

bool text_quick() {
    if (g_text) return g_text == 2;
    const LibraryState* lib = library();
    return lib && lib->ngplus > 0;
}

// Each frame, before the game reads its keys: true while the menu is open (it has the look keys).
bool sound_panel_frame(const bliss::InputSystem& in, float) {
    look_up_nodes();
    if (g_panel < 0) return false;                    // a scene without the menu (the graybox)
    if (pressed(in, A_SETTINGS)) { g_open = !g_open; draw(); }
    if (!g_open) return false;
    if (pressed(in, A_UP) || nav(game::NAV_UP_V)) g_row = (g_row + NROWS - 1) % NROWS;
    if (pressed(in, A_DOWN) || nav(game::NAV_DOWN_V)) g_row = (g_row + 1) % NROWS;
    if (pressed(in, A_LEFT) || nav(game::NAV_LEFT_V)) nudge(g_row, -1);
    if (pressed(in, A_RIGHT) || nav(game::NAV_RIGHT_V) || nav(game::NAV_ACCEPT_V)) nudge(g_row, 1);
    if (nav(game::NAV_BACK_V)) { g_open = false; draw(); return false; }   // the pad's B: back out (Esc's own path is mm_player's)
    // THE POINTER (from the title as from the pause card): hovering a row picks it; a press -- held, or a fast tap the
    // engine latched (world_ui_pressed_since) -- on a < / > steps it, on a row's label or value steps a setting, on a
    // bus's bar sets the level where it lands (and follows a drag), on Back closes; a click off the panel closes too
    {
        auto row_of = [&](int e) {
            if (e < 0) return -1;
            for (int k = 0; k < NROWS; ++k)
                if (e == g_label[k] || e == g_value[k] || e == g_less[k] || e == g_more[k] || e == g_bar[k] || e == g_fill[k]) return k;
            return -1;
        };
        auto level_at = [&](int k, float x) {
            float r[4];
            if (g_bar[k] < 0 || !game::world_ui_rect(g_bar[k], r) || r[2] <= 0.f) return;
            float t = (x - r[0]) / r[2];
            t = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
            const float v = float(int(t * TOP * 10.f + 0.5f)) / 10.f;
            if (ROWS[k].kind == RK_FOOTSTEPS) footstep_set_level(v);
            else game::world_audio_set_bus_volume(ROWS[k].bus, v, 60);
        };
        const int hov = row_of(game::world_ui_hover());
        if (hov >= 0) g_row = hov;
        const int live = game::world_ui_pressed(), p = live >= 0 ? live : game::world_ui_pressed_since();
        if (p >= 0 && p != g_press_was) {                     // a new press
            const int k = row_of(p);
            if (p == g_back) { g_open = false; g_press_was = live; draw(); return false; }
            if (k >= 0) {
                g_row = k;
                if (p == g_less[k]) nudge(k, -1);
                else if (p == g_more[k]) nudge(k, 1);
                else if (p == g_bar[k] || p == g_fill[k]) { level_at(k, in.cursor_x()); sfx_event("ui.click"); }
                else if (!barred(k)) nudge(k, 1);             // a setting's label or value: the next value
            }
        } else if (live >= 0) {                               // held: a drag along a bar
            const int k = row_of(live);
            if (k >= 0 && (live == g_bar[k] || live == g_fill[k])) level_at(k, in.cursor_x());
        }
        g_press_was = live;
        float pr[4];
        if (in.pointer_pressed() && g_panel >= 0 && game::world_ui_rect(g_panel, pr)) {   // (the game's press: off every node)
            const float x = in.cursor_x(), y = in.cursor_y();
            if (x < pr[0] || y < pr[1] || x > pr[0] + pr[2] || y > pr[1] + pr[3]) { g_open = false; draw(); return false; }
        }
    }
    // the buttons (the pointer free): "sound.<row>.down" / ".up". Only while open, so the shell's own
    // menu keeps every event it is owed the rest of the time (world_api.h: one consumer)
    char ev[48];
    while (game::world_ui_poll_event(ev, sizeof(ev)) > 0) {
        int row = -1;
        char dir[8] = {};
        if (std::sscanf(ev, "sound.%d.%7s", &row, dir) == 2) {
            g_row = row;
            nudge(row, std::strcmp(dir, "up") ? -1 : 1);
        } else if (!std::strcmp(ev, "sound.close")) g_open = false;
    }
    draw();
    return g_open;
}

} // namespace mm
