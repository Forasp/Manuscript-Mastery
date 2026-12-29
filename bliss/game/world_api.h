// Game layer ← world access surface (implemented by the shim, shell/main.cpp).
//
// Game code sees the scene through the engine's own primitives — the entity
// pool, the component system, the data table — plus the command pipeline
// and a handful of sim services. The shim owns the instances; game code
// borrows references. Nothing here knows what the game IS: game meaning
// enters scenes only as components attached to objects.
#pragma once

#include "../engine/scene/entity.h"
#include "../engine/scene/components.h"
#include "../engine/scene/region.h"          // RegionEvent, CH_REGION, REGION_AUTO/_AWAKE/_DORMANT
#include "../engine/core/datatable.h"
#include "../engine/events/event_bus.h"
#include "../engine/fpmath/quat.h"

namespace game {

// ---- the world's building blocks -------------------------------------------
bliss::EntityPool&      W_entities();
bliss::ComponentSystem& W_comps();
bliss::DataTable&       W_table();

// ---- commands (the lockstep wire: applied at tick boundaries) ---------------
// Game command channel (engine cmd type 4): op + 4 args, opaque to the
// engine, dispatched to game_cmd at the tick boundary.
void world_cmd_game(int op, int entity, int a, int b, int c, int d);
// The one channel the game speaks on. Carries op + a full pose so every
// game verb fits, leaving the engine with no verbs of its own.
void game_cmd(int op, int entity, int a, int b, int c, int d,
              int e = 0, int f = 0, int g = 1000);   // game-implemented

// Non-zero while an editor has the scene open for authoring. Game code that
// would CHANGE the world from a user gesture must check this: in the editor a
// viewport click means "select/move this object", never a gameplay order.
int  world_authoring();

// ---- audio ------------------------------------------------------------------
// Ask the engine to play the AudioSource on this object. WHEN a sound plays is
// game logic; how it reaches the speakers is not. Presentation only — a play
// request never touches the sim or the lockstep wire.
void world_audio_play(int entity);
void world_audio_stop(int entity);
// The same with a RAMP, for music that crossfades: play starts silent and rises
// to the source's volume over fade_ms; stop falls to silence over fade_ms and
// then ends the voice. The source counts as stopped at once (playing it again
// during the tail starts a fresh voice). fade_ms 0 is plain play/stop.
void world_audio_play_fade(int entity, int fade_ms);
void world_audio_stop_fade(int entity, int fade_ms);
// Does the engine believe this source has a live voice (play asked, no stop)?
bool world_audio_playing(int entity);

// LIVE VOLUME on a playing voice, ramped over ramp_ms (0 = at once): a bed that follows a
// restoration %, a layer trimmed in and out. Remembered as the source's volume from then on
// (a later play starts at it); the authored `volume` field is not changed.
void world_audio_set_volume(int entity, int vol_milli, int ramp_ms);

// DORMANT: a source the game will not play for a while (a room tone of another season). Its clip
// is left out of what the drawn rooms want, so the web shell neither fetches, decodes nor keeps
// it (memory). Playing it still works (decoded on demand, a moment late); a playing source is
// wanted whatever this says. Presentation only, this peer's, not saved; a scene load clears it.
void world_audio_set_dormant(int entity, bool on);
bool world_audio_dormant(int entity);

// FIRE-AND-FORGET ONE-SHOTS: a named clip at a point, with NO object behind it. Allocates
// nothing in the simulation — no entity, no component, no string-table entry — so it is safe
// from a tick, a frame hook, or an effect only one peer sees. Positions are milli world units;
// bus is the AudioSource numbering (0 sfx, 1 music, 2 ui, 3 voice, 4 ambience). Positioned
// against the AudioListener's position and facing, with inverse distance falloff: full volume
// inside ref_m, quieter with distance at `rolloff` (milli, 1000 = natural), capped at max_m.
// A variant pick (footstep_03 of _01.._08) is the caller's, from a PRESENTATION random
// source, never the sim's.
void world_audio_play_clip(const char* clip, int bus, int xm, int ym, int zm,
                           int vol_milli = 1000, int pitch_milli = 1000,
                           int ref_m = 1000, int max_m = 50000, int rolloff_milli = 1000);
// The same, heard everywhere at once (no position): a UI blip, a stinger.
void world_audio_play_clip_2d(const char* clip, int bus, int vol_milli = 1000, int pitch_milli = 1000);

// LOOPING CLIPS WITH A HANDLE: a named clip that loops until it is stopped, with no object
// behind it — a hum that follows a carried thing, a room loop the game owns. Arguments as the
// one-shots above, plus fade_ms (rises from silence). Returns a handle > 0, or 0 when refused
// (no name, a name of 64 bytes or more, or 64 loops already sounding). Allocates nothing in the
// simulation, like the one-shots: the handle is a presentation counter, safe from a tick or a
// peer-local effect. Unlike a one-shot a loop is STATE: it is kept while a peer catches up, it
// is asked for again when the browser's autoplay gate opens, and one in a dormant room waits
// behind the room gate. Handles die when the world is rebuilt (the game hears it as
// game_on_scene_new); stopping a dead handle does nothing.
int  world_audio_loop_clip(const char* clip, int bus, int xm, int ym, int zm,
                           int vol_milli = 1000, int pitch_milli = 1000,
                           int ref_m = 1000, int max_m = 50000, int rolloff_milli = 1000, int fade_ms = 0);
int  world_audio_loop_clip_2d(const char* clip, int bus, int vol_milli = 1000, int pitch_milli = 1000,
                              int fade_ms = 0);
// Stop it, falling to silence over fade_ms. It counts as stopped at once.
void world_audio_stop_clip(int handle, int fade_ms = 0);
// Carry a positioned loop (milli world units): the voice follows, and so does the room it is
// heard in. Unchanged positions cost nothing; a 2d loop ignores it.
void world_audio_move_clip(int handle, int xm, int ym, int zm);
// Its live volume, ramped over ramp_ms (a replay starts at it).
void world_audio_set_clip_volume(int handle, int vol_milli, int ramp_ms = 0);
// Is this handle a loop the engine believes is sounding (asked, not stopped, world not rebuilt)?
bool world_audio_clip_playing(int handle);

// ONE LONG SOUND, HELD BY ITS HANDLE: a named clip played once, unpositioned -- a narration, a recording, a song a
// radio plays -- that the game can pause, take up again from any point, stop, and ask where it is (to time captions
// or a scene by it). Unlike a one-shot it WAITS for its clip (fetched when asked for, never prewarmed) and for the
// browser's autoplay gate, and its decoded sound is dropped as it ends rather than kept in the clip cache. On the voice
// bus it does not join the queue: the game has the handle and orders its own. Returns a handle > 0, or 0 when refused
// (no name, a name of 64 bytes or more, 8 already held, or a peer replaying the past). Presentation: nothing in the
// sim, safe from a tick. A handle dies as its sound ends, fails, is stopped, or the world is rebuilt.
enum : int { SHOT_DEAD = 0 /* ended, stopped, or never was */, SHOT_WAITING = 1 /* for its clip, or the autoplay gate */,
             SHOT_SOUNDING = 2, SHOT_PAUSED = 3, SHOT_FAILED = 4 /* no clip, or no audio here: said until it is stopped */ };
int  world_audio_shot_2d(const char* clip, int bus, int vol_milli = 1000, int fade_ms = 0);
// on: silence over fade_ms, holding the place it was at. Off: on again, from `from_ms` (-1: where it was held).
void world_audio_shot_pause(int handle, bool on, int fade_ms = 0, int from_ms = -1);
void world_audio_shot_stop(int handle, int fade_ms = 0);
int  world_audio_shot_state(int handle);          // SHOT_*
int  world_audio_shot_ms(int handle);             // how far into the clip it is, 0 before it sounds

// A START GROUP: play every source at ONE instant, once all their clips are decoded — stems
// of one piece that must stay in time. Returns how many it started. fade_ms ramps each in.
int  world_audio_play_group(const int* entities, int n, int fade_ms = 0);

// The one shared mute, which every game has and no game should implement twice.
// The engine holds the flag; the shell applies it to the master gain and
// remembers it across sessions. Game code reads it to label a mute button and
// writes it when that button is pressed.
//
// Presentation, like everything else in this block: not hashed, never on the
// wire, and two peers are free to disagree about it forever.
bool world_audio_muted();
void world_audio_set_muted(bool on);

// ---- interface events -------------------------------------------------------
// Pop the next UiButton click event, or 0 when the queue is empty. The engine
// owns buttons, hit-testing and the FIFO; it has no idea what "menu.start"
// means, and that is the whole point — WHAT a button does is game logic, so
// game code reads the name and decides.
//
// ONE CONSUMER. The queue is a FIFO and popping is destructive, so whichever
// side drains it owns the events: game code polling here, or a shell polling
// bliss_ui_poll_event (shell/game.html does, for its menu). A scene must not
// expect both.
int  world_ui_poll_event(char* out, int cap);   // 0 = none, else length
// LINKS in rich text (2026-12-23; rich_text.h: <a href=https://example.org>the words</a>, styled by a named style "link"
// where the game defines one, world_ui_text_style): a click on one pushes the event "link:<node>" (world_ui_poll_event),
// and world_ui_link_last gives the clicked link's value (copied into out; its length, 0 for none) and its node. A web shell
// opens an http(s) value in a new browser tab itself, in the click's own handler (popup blockers allow nothing later);
// any other value only reaches the game, so a link can name a game action too. A native build opens nothing: it logs.
// world_ui_link_hovered: the rich node whose link is under the pointer, or -1 (the web shell shows a pointer cursor).
int  world_ui_link_last(char* out, int cap, int* node);
int  world_ui_link_hovered();
// MAKE A UI NODE from game code (a scene authors most; a screen built at run time needs this): a
// UiType preset (engine/ui/ui.h: UI_CANVAS with parent -1, UI_PANEL, UI_TEXT, UI_BUTTON, UI_INPUT,
// UI_SCROLL, UI_RICH, UI_TEXTAREA) under `parent`. Returns the node (an object in the presentation
// band, never sim state), -1 when it could not. world_ui_remove destroys a node and its subtree.
int  world_ui_add(int parent, int type);
void world_ui_remove(int entity);

// Write a UiText node's LIVE label. The RUNTIME half of text, exactly as
// world_sprite_shown is the runtime half of visibility: `UiText.text` is
// AUTHORED level data — what the scene says when it opens, saved in the
// .bscene, editable and translatable by a designer — and this is what is drawn
// right now. A HUD that has to say a number (a score, a level's size, why a
// level will not validate) cannot be four authored strings, so this is the call
// that makes one possible. The engine already had it (UiSystem::set_text); it
// simply was not reachable from game code.
//
// Capped at UiTextState.text's size and truncated, never overrun.
void world_ui_set_text(int entity, const char* s);
// A UiText node's font FAMILY ("" = the UI font): one a project lists in project.json "fonts"
// (docs/project-json.md ▸ Fonts), or any the browser has. Its weight is the node's text_weight.
void world_ui_set_font(int entity, const char* family);
const char* world_ui_font(int entity);
// HOW WIDE A LABEL'S TEXT IS, in its canvas's reference px (the unit of its offsets): for a plate
// that fits its words. A UiText or a button; its font, weight, size and letter spacing as drawn, the
// player's minimum text size included. 0 for anything else. It is the text alone: a left- or
// right-aligned label is drawn 8 CSS px in from its box's edge, so leave room for that. A font that
// is still loading is measured as its fallback: ask again while the label shows (the answer is cached).
float world_ui_text_width(int entity);

// Swap a UiImage node's TEXTURE, by the same name a SpriteRenderer would use.
// Unlike a label this has no runtime buffer of its own: the name is interned
// into the scene's data table, which deduplicates, so a script cycling through
// a fixed set of names ("locked", "unlocked", "gold") costs one entry each and
// never grows. Pass "" or nullptr to show no texture at all.
void world_ui_set_image(int entity, const char* name);

// Write ANY UiField of a node at runtime (UiField index from engine/ui/ui.h:
// UIF_VISIBLE, UIF_OFFSET_R, UIF_BG_R ...), in the field's natural units (a
// milli field takes 0..1, an offset takes pixels). This is what a bar that
// fills, a panel that hides, or a colour that answers a number needs; the
// authored value is untouched exactly as with set_text.
void world_ui_set(int entity, int field, float v);
// ...and read one, in the same units: where a list or a text area is scrolled to (UIF_SCROLL_Y,
// UIF_TA_SCROLL_Y), so what is drawn behind it can move with it. 0 when the node has no such field.
float world_ui_get(int entity, int field);
// THE STRINGS OF A FIELD OR A BUTTON MADE WITH world_ui_add. The hint a text field shows while it is empty (63 bytes;
// it may change at any time: "Write here", or why one cannot). And the event it pushes through world_ui_poll_event
// (23 bytes): a button's click; a one-line field's Enter; of a text area, `which` 0 its commit (it lost the focus), 1 its
// change, 2 its submit (Ctrl+Enter).
void world_ui_set_placeholder(int entity, const char* hint);
void world_ui_set_event(int entity, const char* name, int which = 0);

// READ a UiText node's live label. The other half of world_ui_set_text, and the
// reason it now exists: a UiInput's VALUE is its UiText live buffer, so this is
// how game code finds out what the player typed. Without it a text field would
// be write-only from the game's side, which is no use at all to the level
// editor that needed one.
const char* world_ui_text(int entity);
// ...COPIED into the caller's buffer (a text area's value runs to 16384 characters): writes at
// most cap - 1 bytes, never half a code point, NUL-terminated; returns the value's whole length in
// bytes (so out is complete when the answer < cap). The pointer world_ui_text returns is the
// engine's and lasts until the value next changes.
int  world_ui_text_copy(int entity, char* out, int cap);

// RICH, PAGINATED TEXT (UiRichText; engine/ui/rich_text.h: markup, paragraph styles, drop caps).
// world_ui_set_text / world_ui_text carry a rich node's text too, UNBOUNDED there (a letter or a
// chapter, not a label's 255 bytes). The node shows one page; the game turns them:
int  world_ui_rich_page_count(int entity);       // lays out first if anything changed
int  world_ui_rich_page(int entity);
void world_ui_rich_set_page(int entity, int page);   // clamped to 0..count-1
// Bookmarks that survive a re-layout (another font size, another box): keep the BYTE a page
// starts at, and find its page again after.
int  world_ui_rich_page_start(int entity, int page);  // -1 out of range
int  world_ui_rich_page_of_byte(int entity, int byte);
// A NAMED STYLE for <p=name> / <s=name>: an attribute string ("align=justify indent=18 lh=1.4
// size=15 font='Serif Face'"); "" removes it. Wins over a scene's UiTextStyle of the same name.
void world_ui_text_style(const char* name, const char* attrs);

// A MULTI-LINE TEXT FIELD (UiTextArea, UiType 7: world_ui_add(parent, 7); engine/ui/ui.h): a
// journal's notes, a letter. Word-wrapped, scrolling, with a caret, a selection, copy/cut/paste
// and IME in the browser. Its style is its UiText's (size, colour, weight, font); its fields are
// set with world_ui_set: UIF_MAX_LEN (characters, default 4000, at most 16384), UIF_READONLY,
// UIF_TA_WRAP, UIF_TA_LINE_HEIGHT (x the size), UIF_TA_SCROLL_Y — all of them at run time too (a
// journal locks its field with UIF_READONLY); its placeholder and its three event names
// (`change`, `submit`, `commit`: string fields 1, 2 and 8) are authored string fields, or set at
// run time with world_ui_set_placeholder and world_ui_set_event. UIF_SEL_R, _G, _B: its selection's colour.
//   * THE VALUE is world_ui_set_text / world_ui_text, UNBOUNDED here (up to max_len); a new line is
//     a '\n' byte. A game's set_text sends no event and puts the caret at the end, the view at the top.
//   * A PLAYER's edit (typing, a paste, a cut, a deletion, an IME commit) pushes its `change`
//     event through world_ui_poll_event, AT MOST ONCE A FRAME per field. Ctrl+Enter pushes
//     `submit`; Enter is a new line. When the field LOSES FOCUS (Esc, a click elsewhere, the
//     pad's Back, set_focus) it pushes `commit`, after its last `change`: the moment to save.
//   * FOCUS (world_ui_focus / world_ui_set_focus, a click, Accept in world_ui_nav_drive): while a
//     field holds it, no key reaches a game binding, and the keys held when it took focus let go.
//     Esc gives it up. With a pad, the D-pad moves the caret, and Back gives the field up and is
//     used up for that frame (world_nav_pressed(NAV_BACK_V) is false), so it does not also close
//     the screen.
//   * PRESENTATION: never hashed, never sent. A game that keeps what was typed saves it itself.

// THE DOCUMENT VIEW (2026-11-30; docs/docview.md): a document shown as one, not a HUD panel. A background with
// the text laid out into its text rects, in ink that multiplies the paper: HELD in front of the camera over the
// running world, or full screen (contain / cover). While it is open no other UI canvas is drawn (the HUD comes back
// as it was). LAYOUTS are data: a project's assets/docview/<name>.json (published, and
// defined by the shell at boot), or world_docview_define. Built in: "spread" (two facing pages), "single" (one page)
// and "scroll" (one tall window), on a procedural paper until a project's own arrive.
//   * world_docview_open(layout, markup, page): rich markup (rich_text.h: <i>, <b>, <p ...>, a blank
//     line a paragraph); `page` where to open (a spread: any page of it). false: no such layout.
//   * world_docview_turn(+1 / -1): a spread two pages, a single one, a scroll most of a window. Returns 1 when it
//     turned, 0 when there is nothing more that way (a closed view, the first or last spread, a scroll at an end).
//   * PAST THE END: world_docview_on_end(fn, user) is called by a turn (and so by world_docview_drive) that asks for
//     a page past the first or last, with the direction (-1 / +1), before the turn returns 0. It may open another
//     text (world_docview_open, with a page past the end to open at the last: INT_MAX) or close the view.
//   * THE PAGE MARK: a small "n / m" under the page, in the layout's ink, while the text runs to more than one
//     spread (a single: page); a text that fits shows none. world_docview_page_mark(fmt) sets its two %d (the
//     view now and the views in all), "" for none; it holds for every view opened after it, and the one open.
//   * world_docview_drive(), once a frame while open: Left/Right/LB/RB turn (keys, D-pad), Up/Down
//     scroll a scroll, a click on the left / right half of the page turns (unless the pointer is
//     locked). Returns 1 when it turned, -1 when the player pressed Back (close if you agree), 0.
//   * world_docview_page() (a spread: its left page; a scroll: its scroll, ref px) to keep a bookmark,
//     world_docview_goto(page) to return to it; world_docview_page_count().
//   * The pointer lock is the game's: release it on open if pages should take clicks.
//   * HELD: world_docview_placement() says where the document is on screen this frame (it sways), and
//     where its left and right grips are, for a game whose hands hold it.
//   * Presentation only: never sim state, never hashed, never sent.
enum : int { DOCVIEW_SPREAD = 0, DOCVIEW_SINGLE = 1, DOCVIEW_SCROLL = 2 };
enum : int { DOCVIEW_FIT_CONTAIN = 0, DOCVIEW_FIT_COVER = 1, DOCVIEW_FIT_HELD = 2 };
struct DocviewLayoutDef {
    const char* name = nullptr;
    int kind = DOCVIEW_SPREAD;
    const char* image = nullptr;       // the background's sprite name (assets/sprites/<image>.png)
    float image_w = 0, image_h = 0;    // its pixels: the rects and the type are in them
    float rect[2][4] = {};             // text rects x, y, w, h: a spread's left and right, else one
    const char* font = nullptr;        // a font family list; null or "" = a plain serif
    float size = 0;                    // type size, image px (0 = 22)
    float line_height = 0;             // x the size (0 = 1.45)
    float para_space = -1, indent = -1;   // px (-1 = 8, 22)
    float margin = 0;                  // px inside each rect
    int align = 3;                     // 0 left 1 centre 2 right 3 justify
    int drop_cap = 3;                  // lines (0 none)
    float ink[4] = { 0, 0, 0, 0 };     // rgba 0..1 (alpha 0 = the default dark brown)
    bool multiply = true;              // the ink multiplies the paper
    float backdrop[4] = { 0, 0, 0, -1 };  // what is around the page (alpha < 0 = the default dim)
    int fit = DOCVIEW_FIT_CONTAIN;     // CONTAIN: the whole image on screen; COVER: it fills the screen,
                                       // as far as every text rect stays on it (cropping only the rest)
    float rule_pitch[2] = { 0, 0 };    // a RULED page: its rules' spacing, image px, per page
    float rule_first[2] = { 0, 0 };    // ...and the y of a rule on it; baselines then sit on the rules
    // fit DOCVIEW_FIT_HELD: the document held in front of the
    // camera, the world going on behind it. The image (a cut-out with alpha) keeps its aspect.
    float hold = 0;                    // its height, a fraction of the screen's (0 = 0.8)
    float hold_y = -1;                 // its centre below the screen's, a fraction of the screen's height (< 0 = 0.04)
    float scale = 0;                   // the form's size, x hold (0 = 1): a pocket form less, a large one more
    float blur = -1;                   // the world behind, blurred: px at 1080 lines (< 0 = 2.5; 0 none)
    float sway = -1;                   // the idle sway and breathing bob, x the default (< 0 = 1; 0 still)
    float grip[2][2] = { { -1, -1 }, { -1, -1 } };   // the hands' grips, fractions of the image (x, y)
};
// HELD, where the document is this frame, for the hands that hold it (UI px, the screen's top-left origin):
// its rect x, y, w, h and the left / right grips (x, y). false when no view is open. A full-screen
// view answers too (held false): its image's rect.
struct DocviewPlacement {
    bool held = false;
    float rect[4] = {};
    float grip[2][2] = {};
};
bool world_docview_placement(DocviewPlacement& out);
// HELD, RAISED: the held document stands this fraction of the screen's height higher than its layout's hold_y puts it (0..0.2,
// 0 = as laid out; never past the screen's top): room under it for a key bar and a caption. Presentation only; kept while one view
// replaces another (an open over an open), 0 again when the view closes
void world_docview_lift(float frac);
bool world_docview_define(const DocviewLayoutDef& layout);
bool world_docview_open(const char* layout, const char* markup, int page);
// THE TEXT CHANGED IN PLACE: the open view's text replaced, its layout, page (clamped to the new text's last), place,
// sway and blur kept, nothing closed or opened again (the end hook does not fire). false when no view is open
bool world_docview_set_text(const char* markup);
void world_docview_close();
bool world_docview_is_open();
int  world_docview_turn(int dir);
using DocviewEndFn = void (*)(int dir, void* user);
void world_docview_on_end(DocviewEndFn fn, void* user);
void world_docview_page_mark(const char* fmt);
int  world_docview_drive();
int  world_docview_page();
int  world_docview_page_count();
void world_docview_goto(int page);

// KEYBOARD FOCUS. Exactly one node holds it, a UiInput or a UiTextArea. Game code
// asks before treating a key as a binding — with a field focused, WASD is a
// word — and sets it to open a dialog with the cursor already in the box.
// -1 clears.
int  world_ui_focus();
void world_ui_set_focus(int entity);

// WHAT THE POINTER IS ON. The interactive UI node under the pointer (the
// topmost one hit testing found), or -1 — so game code can tell a pointer over
// one of its windows from a pointer over the world, and not turn a character
// toward a button. The node a left press is HOLDING DOWN, or -1: a drag (a window by
// its title bar) is that node plus the cursor's travel, and the press itself
// already went to the UI, so the world never saw a click.
int  world_ui_hover();
int  world_ui_pressed();
// The node a left press landed on since the LAST FRAME, or -1, even if it was released again before
// this frame (a fast tap at a low frame rate, which world_ui_pressed() no longer shows). Holds for the
// whole frame. A menu that acts on a press reads world_ui_pressed() >= 0 ? it : world_ui_pressed_since().
int  world_ui_pressed_since();
// A UI node's rectangle as last solved, CSS px {x, y, w, h}. False if the
// node is not a solved UI node.
bool world_ui_rect(int entity, float* out4);
// A CANVAS BESIDE AN EXCLUSIVE ONE (the document view lays out and draws only its own canvas): this canvas is drawn with it,
// after it, while one is set (a key bar under a held document). -1 none
void world_ui_beside_exclusive(int canvas);

// ESCAPE, FIRST REFUSAL. A game with windows of its own wants Escape to close
// the top one before the shell's pause menu opens — the rule every MMO keeps.
// The shell asks bliss_game_escape() first; the handler returns 1 when it used
// the key. Null (the default) means Escape is the shell's.
void world_set_escape_handler(int (*fn)());

// ---- render visibility ------------------------------------------------------
// The RUNTIME half of visibility. `MeshRenderer.visible` / `SpriteRenderer.
// visible` are AUTHORED level data — what the object does when the scene opens,
// saved in the .bscene, edited by hand or through the op protocol. These set
// what the renderer actually draws right now, and are never serialized as
// authored data, so a scene saved mid-play cannot persist what LOD decided.
// (Unity's split: activeSelf is serialized, activeInHierarchy is computed.)
void world_mesh_shown(int entity, bool on);
void world_sprite_shown(int entity, bool on);
// Tint the INSTANCED copy (milli 0..1000/2000 per the component's FieldDef
// range). The authored tint — the level data saying what colour the thing IS —
// is left alone, so a team colour applied at runtime never edits the scene.
void world_mesh_tint(int entity, int r, int g, int b);
void world_sprite_tint(int entity, int r, int g, int b);
// Swap the MATERIAL a MeshRenderer draws with (a material asset's name, as the authored
// `material` field takes it — a prop that darkens when damaged). Runtime only, like the
// tint: "" goes back to the authored one. 2026-11-25.
void world_mesh_material(int entity, const char* name);
// ONE MATERIAL AHEAD (2026-12-13; a held book's sharp cover): a material nothing draws yet, asked for before a
// world_mesh_material swap to it, so the swap never shows it bare. world_material_prefetch: wanted now (its .bmat
// and its maps, near), for 4 s from the last call (call it again while aiming or hovering). world_material_ready:
// its maps are in (swap now). world_material_published: the page can fetch it (it is in the published index; a
// name art has not published yet: false, so the game keeps the authored material). Native shells load every
// material with the project: both true there. Presentation only.
void world_material_prefetch(const char* name);
// ...and no longer (the aim moved off before a pick-up): out of the wants now; its maps go as any unwanted material's
// (rhi_lighting's release time, or the budget's eviction first), not at once
void world_material_prefetch_end(const char* name);
bool world_material_ready(const char* name);
bool world_material_published(const char* name);
// IS THE VIEW IN? (2026-12-15; a title held up until a loaded game can be shown; docs/lighting.md > Is the view in?)
// True: the frames just drawn had every mesh the camera sees, and none of them without its base map (finer maps and
// sharper levels may still be coming). False at the first call, while a scene load, a world_deserialize or a
// world_snapshot_restore is waiting, and after one of them or a jump of the camera until a few frames of the new view
// have been drawn and judged. So ask EVERY FRAME while waiting (the judging runs only while someone asks), and give up
// after a few seconds: a file that failed is not waited for, a slow one is. It answers under a full-screen UI too.
// A shell that loads everything first (native, the editor) and the WebGL2 fallback: true. Presentation only.
bool world_view_ready();
// ARE THE REGIONS IN? (2026-12-16; docs/lighting.md > Are the regions in?) The same, for ALL of the regions that are drawn, whichever way the
// camera looks: every mesh in them, and every material's base map. For a player about to be let into a place, who will turn
// round. Asked the same way: every frame while waiting, false at first and while a load waits, and give up after a while.
// done and total (either may be null): how many of the meshes and materials wanted are in, for a progress line; 0 and 0 until
// they have been counted, and the total can change as regions wake. A shell that does not judge: true, 0 and 0.
bool world_regions_ready(int* done, int* total);
// NOTHING OF THE WORLD SHOWS (2026-12-16): a full-screen, opaque UI covers it. Call it EVERY FRAME while that is so,
// from the game's frame hook; the page then leaves out drawing the 3D view for that frame. The UI is drawn, ticks run and
// textures go on arriving. The first frame without the call draws the world again, so a menu that is fading out must
// stop calling before any of the world shows. Presentation only.
void world_view_covered();
// Which lighting model this project renders with: 0 simple (one sun), 1 advanced
// (project.json "lighting_model"; docs/decisions.md ▸ Lighting models). Presentation: a game
// may choose what to spawn by it, but nothing it decides from it may reach the simulation.
int world_lighting_model();
// THE TIME A SCENE IS DRAWN AT (docs/atmosphere.md): milli hours (0..24000) and milli seasons
// (0 winter, 1000 spring, 2000 summer, 3000 autumn; wrapping). Presentation only: a game keeps
// its clock in its own sim (ticks, never the wall) and hands the VALUE over, every frame or
// when it changes. The scene's Atmosphere keys decide what that time looks like.
void world_atmosphere_set(int milli_hours, int milli_season);
// A one-off puff from a ParticleEmitter (a spell, an impact, a magic effect): `count` particles.
void world_particles_burst(int entity, int count);
// SPELL AND MAGIC EFFECTS (2026-11-28, docs/atmosphere.md ▸ Spell and magic effects). Presentation
// only (the display clock; nothing hashed): call them from the sim when the thing happens.
// ...the same puff thrown along a WORLD direction this once (an object drawn to you, pushed away,
// fleeing), in a cone of `spread_deg` (< 0: the emitter's own spread).
void world_particles_burst_toward(int entity, int count, float dx, float dy, float dz, float spread_deg = -1.f);
// ...and from a WORLD POINT instead of the emitter, this once: one cue emitter (a room's, the
// player's) can stream particles from any object toward any other without moving anything.
void world_particles_burst_at(int entity, int count, float x, float y, float z,
                              float dx, float dy, float dz, float spread_deg = -1.f);
// A FLASH: a point light that swells over attack_ms and dies over decay_ms by itself (a cast, a
// dispel). At (x, y, z), or riding `entity` (-1: none) offset by (x, y, z). Colour display-space,
// intensity as a PointLight's, range in metres. Returns a handle (unused for now). Advanced model.
int world_light_flash(int entity, float x, float y, float z, float r, float g, float b,
                      float intensity, float range, int attack_ms, int decay_ms);
// A GUTTER: the PointLight / SpotLight on `entity` sputters and dips by up to `depth` (0..1),
// easing back to steady over `ms` (a spell that drinks the light). Again: it starts over.
void world_light_gutter(int entity, float depth, int ms);
// A GLOW (2026-12-13): a STEADY point light, at (x, y, z) or riding `entity` (-1: none) offset by (x, y, z), on until
// world_light_glow_off, eased in and out over fade_ms (a shelf a held book goes home to, warm inside its compartment).
// Pass the handle it returned to move or recolour the same glow (-1: a new one); returns -1 when all 16 are burning.
// Colour display-space, intensity as a PointLight's, range in metres; no shadow. Presentation only. Advanced model.
int world_light_glow(int handle, int entity, float x, float y, float z, float r, float g, float b,
                     float intensity, float range, int fade_ms = 250);
void world_light_glow_off(int handle);
// MOMENTS (2026-11-28, docs/lighting.md ▸ Moments). PRESENTATION ONLY: never read these back into
// the sim (they run on the presentation clock, and a peer may be a frame apart).
// The screen grade, eased from where it is to `value` over `ms`. Keys: "saturation" (1; 0 grey),
// "exposure" (1, a multiplier; 0 black), "tint_r"/"tint_g"/"tint_b" (1), "edge" (0..1: the frame's
// edges darken, a soft rectangle), "ghost" (0..1: a fainter second image, offset "ghost_dx" /
// "ghost_dy", a share of the screen's height), "particle_time" (1; 0 freezes every particle).
void world_grade(const char* key, float value, int ms);
void world_grade_reset(int ms);                       // every key home over ms
float world_grade_get(const char* key);               // where it is now (-1 unknown key)
// The lamp wave: every point / spot light dims to `level` (0 out) in a wave over distance from
// (x, y, z): those from_m away or more first, those to_m or nearer last, duration_ms apart, each
// over fade_ms. world_light_wave_delay_ms is the pure schedule (when it reaches a point; -1 no
// wave): game code switches a lamp's own state (its flame, its glow) on that beat, in ticks.
void world_light_wave(float x, float y, float z, float from_m, float to_m, int duration_ms, int fade_ms, float level);
void world_light_wave_clear(int ms);                  // every light back to full over ms
int world_light_wave_delay_ms(float x, float y, float z);
float world_light_wave_level(int entity);              // a light's multiplier now (1 untouched)
// GRAPHICS QUALITY (docs/lighting.md ▸ Graphics quality): what this machine draws. Presentation only
// (never hashed, never in a save); the shell keeps them per game and picks the tier from the device.
// Tiers: 0 Low, 1 Medium, 2 High, 3 Ultra. Keys (ints), all readable: "preset" (the lighting tier),
// "render_scale" (milli 250..2000), "dynamic_res" (0/1), "dyn_min" (milli), "lighting_model" (0 simple,
// 1 advanced, -1 the project's), "shadow_lights" (0..32, -1 project), "shadow_size" (px, -1),
// "cascade_size" (px, -1), "shafts" (march steps 0..32, -1), "particles" (milli density 0..2000),
// "frame_cap" (fps; 0 the display's rate), "shading" (1 full, 0 simple), "ssao" (1 ambient occlusion, 0 none),
// "wear" (1 the materials' wear layers, 0 none: docs/lighting.md ▸ Wear).
// THE LIGHTING IS THE ENGINE'S CHOICE (2026-12-02): the preset (the lighting tier) and the lighting keys
// (lighting_model, shadow_lights, shadow_size, cascade_size, shafts, shading, ssao, wear) are set by the shell's
// auto-detect and first-run benchmark only. world_graphics_set refuses them; there is no world_graphics_preset.
// A game's Settings screen may set the DISPLAY keys: render_scale, dynamic_res, dyn_min, particles, frame_cap.
void world_graphics_set(const char* key, int value);       // display keys only (a lighting key is ignored)
int  world_graphics_get(const char* key);                // -2 for an unknown key
int  world_graphics_detected();                          // the auto-detected preset (-1 not yet)
const char* world_graphics_preset_name(int preset);      // "Low" .. "Ultra", "Custom"
// Swap the ART a SpriteRenderer draws, by the same name the authored `sprite`
// field takes (a frame of a walk cycle, a door open/shut). Runtime only, like
// the tint: the authored sprite is untouched, and "" / -1 goes back to it.
// The name is interned into the PRESENTATION side table (never the sim's: a name only
// this peer draws must not take a sim string index; engine/core/datatable.h ▸
// DATATABLE_SIDE_BIT). A script flipping frames resolves each name once with
// W_table().add_str_side and calls world_sprite_set_index with the index.
// (world_anim_play, world_attach, world_mesh_material and the UI's font, image and
// label setters intern the same way, so all of them are safe from a frame hook.)
void world_sprite_set(int entity, const char* name);
void world_sprite_set_index(int entity, int name_idx);
// THE HIGHLIGHT: the one entity whose sprite the shell draws with an outline (what the
// player can use right now). -1 for none. Presentation; read by bliss_render_highlight.
void world_set_highlight(int entity);
// AN OUTLINE: a bright line of constant width round an object's silhouette (its meshes and those of
// everything under it, as one shape), drawn over the finished picture so its colour is exactly the one
// asked for (docs/lighting.md > Outlines). Colour 0..1 as displayed; width in CSS pixels, up to 8. Where
// something stands in front, only the part in view is outlined, unless OUTLINE_THROUGH. OUTLINE_PULSE
// breathes between 45 % and full (still under reduced motion). Presentation: not saved, not hashed, gone
// with the object. Costs nothing while nothing is outlined. WebGPU only.
enum : int { OUTLINE_PULSE = 1, OUTLINE_THROUGH = 2 };
void world_outline_set(int entity, float r, float g, float b, float a, float width_px, int flags);
void world_outline_clear(int entity);
void world_outline_clear_all();
bool world_outlined(int entity);

// ---- pointing at the world (BE-54) ------------------------------------------
// "WHAT IS UNDER THIS SCREEN POINT?" — the question every engine answers and
// this one could not. Before these calls the answer had to be computed inside
// one game's controller, so a second game wanting to know where a click landed
// had to include the first game's header or add a branch to its action table.
// Neither is a thing an engine should make anyone do.
//
// THE REFERENCES. Unity splits it in two: `Camera.ScreenPointToRay` turns a
// screen point into a world ray, and `Physics.Raycast` intersects that ray with
// COLLIDERS — a renderer alone is not hit by a raycast. Godot is the same shape
// (`Camera3D.project_ray_origin/normal` + `PhysicsDirectSpaceState3D`). Bliss
// follows both: world_screen_ray is the projection, world_raycast is the
// physics query, and an object needs a Collider to be found by it.
//
// WHERE BLISS DELIBERATELY DIFFERS: the 2D case. Unity answers a sprite click
// through a SECOND system (Physics2D colliders, or GraphicRaycaster for uGUI),
// and Godot through `_input_event` on a CollisionObject2D — in both, a sprite
// that has not been given a collider is unclickable. Bliss has ONE scene graph
// and one sprite renderer, and a 2D board is hundreds of sprites nobody wants
// to give hundreds of colliders. So world_pick_sprite tests the sprite's DRAWN
// SCREEN RECTANGLE directly, and answers with the TOPMOST one — topmost meaning
// last in the draw order the renderer just used, which is the order the
// SpriteRenderer.order field defines. What you see on top is what you pick.
//
// PRESENTATION, ALL OF IT. These are floats and they depend on this peer's
// camera, window and cursor. Nothing here may be hashed or put on the wire; a
// click becomes simulation only when game code quantizes the answer into a
// command. (engine/scene/raycast.h says the same thing at more length.)
struct WorldPick {
    int   entity;        // -1 when nothing was hit
    float x, y, z;       // world point of the hit
    float distance;      // along the ray from the eye
};

// Screen point (CSS px, origin top-left, y down) -> world ray. Unity's
// Camera.ScreenPointToRay. False only when there is no camera yet.
bool world_screen_ray(float px_css, float py_css, float* origin3, float* dir3);

// The ground query, and the one nearly every game actually wants: where does a
// click land on the horizontal plane y = plane_y? False when the ray is
// parallel to the plane or the plane is behind the camera.
bool world_screen_to_plane(float px_css, float py_css, float plane_y,
                           float* out3);

// Nearest Collider along a ray. `max_dist` <= 0 means unbounded. Unity's
// Physics.Raycast: an object with no Collider is not found, however visible.
bool world_raycast(const float* origin3, const float* dir3, float max_dist,
                   WorldPick* out);

// Topmost SPRITE whose drawn rectangle contains the screen point. The hit
// point is the sprite's own world position; `distance` is its distance from
// the eye, so two picks can be compared.
bool world_pick_sprite(float px_css, float py_css, WorldPick* out);

// "What did the user click on?" — sprites first because the shells composite
// them over the 3D pass, then colliders. The convenience call; the two above
// are there for a game that wants only one of them.
bool world_pick(float px_css, float py_css, WorldPick* out);

// Where the pointer is, in CSS pixels. The engine already tracks it (the input
// system's cursor); this is simply the game-visible name for it, so a script
// asking "what is under the cursor" needs no help from another game's
// controller to find the cursor.
void world_cursor(float* x_css, float* y_css);

// THE CAMERA'S CLIP PLANES (2026-11-25): near and far, world units. The project's are set from
// project.json ("camera": {"near": 0.05, "far": 500}) before the first scene; game code may
// change them (a close-up, a vista). false = refused (see player_set_clip), nothing changes.
// Presentation: never hashed.
bool world_camera_set_clip(float near_plane, float far_plane);
void world_camera_clip(float* near_plane, float* far_plane);
// ---- physics: the ADVANCED model (2026-11-25) ------------------------------------------------
// project.json "physics_model": "advanced" replaces the simple positional response with
// deterministic fixed-point rigid bodies (engine/sim/rigid.h): a RigidBody component makes an
// object — and every Collider at or below it, down to the next RigidBody — one simulated body;
// a Collider with no RigidBody above it is part of the world. Shapes: Collider.shape sphere,
// box, or capsule (2000). Joints: the Joint component (hinge / slider / fixed).
//
// EVERYTHING HERE IS SIMULATION: fp in, fp out, metres / seconds / kilograms, safe to call from
// on_tick and game commands, hashed and saved. Forces, impulses and velocities set here take
// effect in the NEXT physics pass (the one at the start of the next tick) and wake the body; a
// force lasts that one pass, so a steady push is re-applied every tick. With "simple" the
// RigidBody calls do nothing and the queries see every collider as part of the world.
int  world_physics_model();                       // 0 simple, 1 advanced
// The SIM bus, for contact listeners: CH_COLLISION carries CollisionEvent in both models;
// the advanced model adds PhysicsContactEvent on CH_PHYSICS_CONTACT (3; use the name, the number
// is the engine's to move) — bodies, the tick's
// normal impulse, the deepest point and the normal. Both drained once per tick, in order.
bliss::EventBus& W_sim_bus();
// Gravity, m/s² (default 0, -9.81, 0). Project configuration, not saved: set it at scene start.
void world_phys_set_gravity(const bliss::Vec3fp& g);
bliss::Vec3fp world_phys_gravity();

void world_rb_add_force(int entity, const bliss::Vec3fp& newtons);                    // at the COM
void world_rb_add_force_at(int entity, const bliss::Vec3fp& newtons, const bliss::Vec3fp& world_point);
void world_rb_add_torque(int entity, const bliss::Vec3fp& newton_metres);
void world_rb_add_impulse(int entity, const bliss::Vec3fp& newton_seconds);           // at the COM
void world_rb_add_impulse_at(int entity, const bliss::Vec3fp& newton_seconds, const bliss::Vec3fp& world_point);
void world_rb_set_velocity(int entity, const bliss::Vec3fp& v);
void world_rb_set_angular_velocity(int entity, const bliss::Vec3fp& w);
bliss::Vec3fp world_rb_velocity(int entity);
bliss::Vec3fp world_rb_angular_velocity(int entity);
// KINEMATIC: moved by its transform (game code writes world_local each tick, the engine works out
// its velocity), pushes dynamic bodies, is never pushed. A carried lamp, a moving platform, the
// player's own capsule. Saved (RigidBody.kinematic is SERIALIZED).
void world_rb_set_kinematic(int entity, bool on);
bool world_rb_kinematic(int entity);
// FREEZE / THAW: an item snapped into a slot (a ledge, a rack, an inventory socket) is
// collidable but not movable. Freeze puts the body at a
// WORLD pose (a teleport, never a sweep) and makes it kinematic at rest — velocities zeroed, the
// hold let go; thaw makes it dynamic again where it stands, at rest and awake (a pick-up, a
// scripted event knocking it loose). A frozen body is never in a dynamic island, so neither call wakes its
// neighbours, and both are saved state (hash-exact across a snapshot, a save, a late join).
void world_rb_freeze(int entity, const bliss::Vec3fp& world_pos, const bliss::Quatfp& world_rot);
void world_rb_unfreeze(int entity);
bool world_rb_frozen(int entity);
bool world_rb_asleep(int entity);
void world_rb_wake(int entity);

// THE HOLD: carrying. A soft spring from a point on the body to a target the game moves every
// tick (a hand in front of the camera). The body stays a body: it collides with the world, is
// stopped by racks and walls — contacts outrank the hold every substep — swings, and can be
// dropped or thrown. `max_force` is what the hand can pull with: a held item can be pinned
// against a wall but never pulled through it, and furniture heavier than the hand can lift sags.
struct WorldHold {
    bliss::fp stiffness = bliss::fp::from_int(2000);      // N/m
    bliss::fp angular_stiffness = bliss::fp::from_int(200);   // N m / rad (with rotate)
    bliss::fp damping = bliss::fp::from_int(10);          // per second: velocity matched to the target's
    bliss::fp max_force = bliss::fp::from_int(150);       // N; 0 = unlimited
    bool rotate = true;                                   // drive orientation to the target too
};
// Grab `entity` at `grab_world_point` (where the ray hit it), pulling that point to `target`
// (and its orientation to *target_rot, when given and h.rotate). False for an object with no
// dynamic RigidBody, or in the simple model.
bool world_rb_hold(int entity, const bliss::Vec3fp& grab_world_point, const bliss::Vec3fp& target,
                   const bliss::Quatfp* target_rot, const WorldHold& h);
void world_rb_hold_move(int entity, const bliss::Vec3fp& target, const bliss::Quatfp* target_rot);
void world_rb_release(int entity);                              // drop: keeps its velocity
void world_rb_throw(int entity, const bliss::Vec3fp& velocity); // release at this velocity
bool world_rb_held(int entity);
// How far the grab point is from the target now (m): a game drops what got stuck too far behind.
bliss::fp world_rb_hold_error(int entity);

// QUERIES, against colliders as the last physics pass left them (a query made before the first
// pass of a scene, or in the simple model, gathers the scene itself). `mask` is a layer bit set
// (RigidBody.layer; a collider with no RigidBody above it is on layer 0). Triggers are skipped
// unless asked for; `ignore_body` (an entity carrying a RigidBody, or -1) skips one body's
// colliders — the player's own capsule, the item being carried.
struct WorldPhysHit {
    int collider = -1;            // the entity carrying the Collider that was hit
    int body = -1;                // the RigidBody it belongs to, or -1 (the world)
    bliss::fp t;                  // ray: distance; sweep: fraction of the move travelled
    bliss::Vec3fp point, normal;  // world; the normal faces the query
};
bool world_phys_raycast(const bliss::Vec3fp& origin, const bliss::Vec3fp& unit_dir, bliss::fp max_dist,
                        unsigned mask, WorldPhysHit* out, int ignore_body = -1, bool triggers = false);
// Sweep a shape from `from` to `to` (orientation fixed): the first thing it would touch. A shape that
// starts overlapping something is hit by it at t = 0; with `leaving_free`, only by what the move goes
// into, never by what it leaves or slides along (a walking body touching a step's edge, a chair's back
// or a low ceiling: rb_sweep).
bool world_phys_sweep_sphere(const bliss::Vec3fp& from, const bliss::Vec3fp& to, bliss::fp radius,
                             unsigned mask, WorldPhysHit* out, int ignore_body = -1, bool leaving_free = false);
bool world_phys_sweep_box(const bliss::Vec3fp& from, const bliss::Quatfp& rot, const bliss::Vec3fp& half,
                          const bliss::Vec3fp& to, unsigned mask, WorldPhysHit* out, int ignore_body = -1,
                          bool leaving_free = false);
bool world_phys_sweep_capsule(const bliss::Vec3fp& from, const bliss::Quatfp& rot, bliss::fp radius,
                              bliss::fp half_segment, const bliss::Vec3fp& to, unsigned mask,
                              WorldPhysHit* out, int ignore_body = -1, bool leaving_free = false);
// Colliders overlapping a sphere / box: the count, and up to `cap` collider entities into out.
int  world_phys_overlap_sphere(const bliss::Vec3fp& centre, bliss::fp radius, unsigned mask,
                               int* out, int cap, int ignore_body = -1, bool triggers = false);
int  world_phys_overlap_box(const bliss::Vec3fp& centre, const bliss::Quatfp& rot, const bliss::Vec3fp& half,
                            unsigned mask, int* out, int cap, int ignore_body = -1, bool triggers = false);

// ---- regions: rooms that sleep (2026-11-26, the design ruling; docs/regions.md) -------------------
// A Region component makes its object's subtree one ROOM. Only awake rooms exist: everything
// under a DORMANT one is skipped by physics (both models: no integration, broad phase or
// contacts — every body keeps its exact state), by component start/enable/on_tick/on_frame, and
// by every presentation list (meshes, sprites, lights and the shadow budget, particles, decals,
// audio). Waking resumes from the exact bits it stopped at. Physics queries do not see dormant
// rooms. Objects under no Region are always in the world.
//
// WHICH ROOMS ARE AWAKE IS SIMULATION: decided once a tick at the REGION BOUNDARY (after game
// motion, before physics), hashed and saved in the Region, lockstep-safe. Region.control says how:
//   REGION_AUTO     awake while any enabled, active RegionOccupant is inside the Region's box
//                   (center/half fields, in the region object's own frame) or anywhere under it;
//   REGION_AWAKE    held awake;   REGION_DORMANT  held dormant   (engine/scene/region.h).
// A change made during a tick applies at the next boundary. Each change is published on the SIM
// bus, CH_REGION (4; use the name), as a RegionEvent { region, awake, occupants, tick }.
int  world_region_of(int entity);                  // the nearest Region at or above it, or -1
bool world_region_awake(int region);               // true for anything that is not a Region
// Is this object out of the world right now (under a dormant Region)? A game system iterating its
// own pools (not components the engine ticks) skips these, exactly as the engine does.
bool world_region_frozen(int entity);
void world_region_set_control(int region, int control);       // REGION_AUTO / _AWAKE / _DORMANT
// PHYSICS RESIDENCY (docs/residency.md; off by default): only rooms with a player keep their physics.
// The last player out of a room stores its physics after `grace_ticks` (the room's Colliders, their
// offsets and hulls, RigidBodies, Joints: out of the pools, the objects parked); the first one in
// loads it on the tick the room wakes. Set before the scene loads. world_region_resident: the room's
// physics is in the pools (always true with residency off, or for a room never stored).
void world_residency_set(bool on, int grace_ticks);
bool world_residency_on();
bool world_region_resident(int region);
// TEXTURE STREAMING HINT (presentation only: never hashed, per peer). The renderer fetches the
// materials of awake rooms, and of rooms one engine `Portal` away. A game whose doors are its
// own components names the rooms worth having ready instead (the room behind the door the
// player is near): `on` keeps the region's materials streamed in at low priority, the first named
// before the second. A new scene forgets them all. Docs: docs/lighting.md > Rooms ahead.
void world_render_prefetch_region(int region, bool on);
// SKELETAL ANIMATION (docs/animation.md). An object whose MeshRenderer names a skinned mesh plays
// the mesh's clips by name through an Animator (attached by world_anim_play if it has none).
// PRESENTATION: the clock runs on the display frames and is never hashed, so pick the clip from
// your own hashed state (walking, sitting, petted) and never read the playback back into the sim.
// loop false holds the clip's last frame; crossfade_ms < 0 keeps the Animator's own (200 ms).
void world_anim_play(int entity, const char* clip, bool loop = true, int crossfade_ms = -1);
void world_anim_restart(int entity);                     // the current clip again from its start
void world_anim_set_speed(int entity, int speed_milli);  // 1000 normal, 0 hold, < 0 backwards
// ATTACHING (docs/animation.md ▸ Attaching): DRAW `entity` at a socket or joint of `target`'s
// skinned mesh ("SOCKET_Mouth", a joint's name; "" = its origin), following the posed joint every
// frame. PRESENTATION: the entity's own transform (hashed) stays the game's; only its drawn
// instance moves. Offset in the socket's frame, metres and degrees (about X, then Y, then Z).
void world_attach(int entity, int target, const char* socket);
void world_attach_offset(int entity, float x, float y, float z, float rx_deg = 0, float ry_deg = 0, float rz_deg = 0);
void world_detach(int entity);                           // drawn at its own transform again
int  world_attached_to(int entity);                      // its target, or -1
int  world_region_control(int region);
int  world_region_occupants(int region);           // occupants inside at the last boundary
// Mark an object as an occupant (attaches RegionOccupant) or stop it counting. Saved.
void world_region_set_occupant(int entity, bool on);
// THE PORTAL: move `entity` and its subtree to a WORLD pose under `dest_parent` (a room's Region
// object, or anything in it; -1 = the scene root) in one step — a teleport, never a sweep. With
// keep_velocity a RigidBody's motion is turned with it (by the change in its world orientation),
// otherwise stopped; a body arrives awake with no trajectory charged for the jump, and a hold on
// it is carried across. The drawn object arrives rather than sliding there. False for a dead id
// or a destination inside the object itself. Simulation: call from a command or on_tick.
bool world_teleport(int entity, int dest_parent, const bliss::Vec3fp& world_pos,
                    const bliss::Quatfp& world_rot, bool keep_velocity);

// ---- scene lifecycle --------------------------------------------------------
// Building a scene is authoring, and authoring is not the engine's job. These
// are the two calls that bracket it.
void world_scene_new(const char* name);
void world_scene_finish();

// ---- scene flow -------------------------------------------------------------
// ASK FOR A DIFFERENT SCENE. This is the call that lets a game be more than one
// screen: a main menu, a shop and a level are separate scenes, and the button
// that says PLAY has to be able to say so. Until this existed, game code could
// AUTHOR a scene (the two calls above) and never LOAD one, so a multi-screen
// game had to be one scene with its screens switched by `active` — which works,
// and stops working the moment two screens want the same entity budget, the
// same camera, or their own music.
//
// IT IS A REQUEST, NOT A LOAD, and both halves of that matter.
//
//   * A scene load is I/O. The bytes live in a file, an HTTP response or a
//     base64 blob inside the page, and only the SHELL knows which. So the
//     engine describes what is wanted and the shell performs it — the same
//     split as the audio event queue (bliss_audio_events), the UI event FIFO
//     (world_ui_poll_event) and the persistence mirror (world_persist_set).
//     Nothing here opens a file, and the engine never learns what a scene
//     NAME means.
//
//   * It is applied at a FRAME BOUNDARY, never inside the tick that asked.
//     Loading a scene destroys every entity and every component instance in
//     the world, and the caller is a component method executing out of exactly
//     that memory. The shell drains this immediately after bliss_frame()
//     returns, by which point no game code is on the stack.
//
// LAST REQUEST WINS. Two components asking in one frame is a bug in the game,
// not a queue to preserve — a scene change is not an event stream, it is a
// destination, and honouring both would mean loading a scene in order to throw
// it away. `name` is the scene's id with no extension and no path (the shell
// resolves it exactly as it resolves an embedded scene key or a map id);
// a name longer than the engine's slot is refused rather than truncated,
// because a truncated name silently means a different scene.
//
// DETERMINISM: THIS IS FLOW, NOT SIMULATION, AND IT IS DELIBERATELY OFF THE
// LOCKSTEP WIRE. The reasoning is worth stating because the opposite choice is
// defensible until you look at how a session actually starts. A lockstep
// session in this engine is opened over ONE WORLD: the host's, which every
// joiner receives as a snapshot and then runs in step (docs/networking.md ▸
// Drop-in sessions). A scene change therefore does not happen INSIDE a session — it
// ends one and begins another. Putting it on the command channel would agree
// about the request and still not agree about the moment, because the shell
// has to fetch bytes and two peers' fetches do not land on the same tick; the
// command would be deterministic and its effect would not, which is the worst
// of both. So a shell that holds a live net session leaves it when a scene
// request is honoured, loudly, rather than letting two peers drift apart in
// different worlds.
//
// What that means for a game: single-player flow (menu → shop → level) is what
// this call is for. Multiplayer starts when the peers are already in the level
// scene together, and everything inside it still takes the wire.
void world_scene_go(const char* name);

// LOAD A SCENE BESIDE THE ONE ALREADY THERE, and unload it again. This is the
// structural half of scene flow, and the reason it exists is that
// world_scene_go alone cannot express a game that is more than a slideshow:
// replacing the world destroys everything in it, including the things that were
// never about one screen — the camera, the audio listener, a manager object
// holding the session. A game built only on GO either re-authors those five
// times, once per screen, or keeps everything in one scene and switches
// `active`, which is the arrangement this call exists to retire.
//
// The model is Unity's, because it is the one that has been converged on:
// scenes are a SET; one is the base and the rest are additive; DontDestroyOnLoad
// is what you reach for when you have no additive scene, and an always-loaded
// MANAGER scene is what you reach for when you do. Here there is no
// DontDestroyOnLoad — an always-loaded scene is strictly better, because what
// survives is then a thing a designer can open, look at and edit rather than a
// flag on an object that happens to have been created first.
//
// UNLOADING TARGETS A SCENE BY THE ID IT WAS LOADED UNDER — the string passed
// to world_scene_load, not the name inside the file, which is a designer's
// label and may be anything. Loading the same id twice is refused rather than
// duplicated: two scenes under one id could not be told apart by an unload, so
// the ambiguity is rejected at the point it is created rather than resolved
// arbitrarily later. Unloading an id that is not loaded is a no-op that returns
// quietly, because "make sure the shop is not up" is a reasonable thing to ask
// twice.
//
// WHAT AN UNLOAD REMOVES: the objects that scene's file created, and nothing
// else. Objects a script has since REPARENTED under another scene's object go
// with their new parent, which is the same answer Unity gives and is stated
// here so it is a decision rather than a surprise.
//
// AN ENTITY ID IS NOT A CROSS-SCENE HANDLE. Ids are recycled, so a FIELD_ENTITY
// or a cached i32 pointing into a scene that has been unloaded may later name a
// different object. Anything that must outlive a screen belongs in the manager
// scene, and anything that must be FOUND across scenes should be found by name
// on the way in, which is what every component in this repo already does.
//
// Both are requests, deferred and ordered exactly like world_scene_go, and for
// the same reason: an unload destroys component instances, and the caller is
// one.
void world_scene_load(const char* name);
void world_scene_unload(const char* name);
// IN A DROP-IN SESSION ("one scene, many rooms"): additive loads and unloads are simulation —
// every peer must apply them at the same tick. Ask from inside a tick (a component's on_tick,
// a game command's handler, a peer hook): every peer asks at the same tick, and the engine
// holds that peer's next tick until its shell has performed the request, however long its
// fetch takes. Asked from outside a tick (on_frame, a UI click), only this peer asked, so it
// is REFUSED: send a game command and ask from its handler. world_scene_go still ends the
// session (decisions.md). A join snapshot carries the loaded rooms and their registry.
// Is a scene loaded right now? Answered immediately from the engine's registry
// rather than deferred — it is a question, not a change. Note that it reports
// what is loaded NOW, so it is false for a load requested earlier this frame
// and not yet performed.
bool world_scene_loaded(const char* name);
// The ids of the scenes loaded now, in load order ("" past the last): what a game's save system
// records so a load can build the same world again (world_scene_go with the first).
const char* world_scene_id(int i);

// ---- drop-in multiplayer (docs/networking.md ▸ Drop-in sessions) -------------
// A session has up to four SLOTS. Slot 0 is the HOST: the peer whose game it is, whose
// world joiners receive, and whose save it is. Slots 1..3 are joiners; they arrive and
// leave while the game runs, at ticks every peer agrees on (game_register_peer_hook in
// game_registry.h is where a game spawns and removes their avatars).
//
// Everything here is answered from the lockstep session, so the roster questions are
// DETERMINISTIC inside a tick — every peer gets the same answer at the same tick — and
// safe to branch simulation on. Out of a session this is a one-player game: the local
// slot is 0, it is the host, and slot 0 is the only one present.
bool world_net_active();
// LOCAL PREDICTION (presentation only; docs/networking.md ▸ Local prediction). What a game needs to draw its
// own player ahead of the sim: the tick the world is at, how far the frame is into the next one (0..1),
// the session's input delay in ticks (0 out of a session: a command runs at the next tick), the project's
// switch (project.json "predict_local", default on), and a per-frame draw offset for what rides the body.
unsigned long long world_current_tick();
float world_interp_alpha();
int  world_net_input_delay();
bool world_predict_local();
void world_render_nudge(int entity, float dx, float dy, float dz);   // this frame only; up to 8, subtree included
int  world_net_local_slot();          // this peer's slot (0 out of a session)
bool world_net_is_host();             // true out of a session too: a solo game is its own host
bool world_net_slot_present(int slot);   // in the roster as of this tick (slot 0 always)
int  world_net_present_count();       // 1 out of a session
int  world_net_slot_count();          // the most a session can hold (4)
// Has THIS peer been admitted yet? A joiner first replays the host's command stream up to the
// present as a spectator (its world is the host's; it can see but not command), then is
// admitted and its slot joins. Its local input only reaches the sim once this is true.
bool world_net_local_present();

// THE SAVE BELONGS TO THE HOST. A joiner's world is a copy of the host's, received in a join
// package; while that is so this is true, and the file store (world_file_write/delete)
// refuses writes, so an autosave timer on a joiner cannot write the host's game over the
// joiner's own save. It stays true after the session ends, until this peer builds a world of
// its own again (any scene load or New Scene). A game whose joiners keep files of their own
// (a profile, a character) opts in. world_persist_* (preferences) is never refused.
bool world_net_foreign_world();
void world_net_allow_joiner_files(bool allow);

// SESSION RULES (docs/networking.md ▸ Session rules), the engine's generic half:
//
// WHO MAY SAVE: true for a solo game and a host; false on a joiner, whose world is the host's
// (its file writes are refused anyway), unless the game opted in with world_net_allow_joiner_files.
// A game gates its save menu and autosave on this rather than on is_host. Everything a joiner
// does is in the host's world, so the host's save has it.
bool world_net_may_save();
// PAUSE HOLDS ONLY ALONE (world_set_sim_paused, below): with others in the session nobody's pause
// stops the clock, so this is false in any session with joiners. It is true only on a host that
// holds with nobody joined yet. Kept for older callers; a game needs no "paused by the host" banner.
bool world_net_host_paused();
// WHY A PEER LEFT, for the game's peer hook (game_register_peer_hook, joined == false) and the
// CH_NET_PEER event (NetPeerEvent::reason): it rides in the leave command, so every peer reads the
// same reason at the same tick. Read it inside the hook; outside, it is that slot's last leave.
enum NetLeaveReason : int {
    NET_LEFT_GOODBYE = 0,   // the player left (a menu's Leave, a closed session)
    NET_LEFT_LOST = 1,      // its connection was lost: closed, failed or silent too long
};
int world_net_leave_reason(int slot);

// Ask the shell to host, join or leave a session. Requests, performed after the frame like a
// scene request, because only the shell holds a network. `room` is any short name both sides
// agree on (letters, digits, - and _; at most 20). Hosting opens THIS running game to joiners
// — nothing reloads and the tick does not reset. Joining replaces this peer's world with the
// host's. Leaving: a joiner keeps running its copy locally; a host ends the session for all.
void world_net_request_host(const char* room);
void world_net_request_join(const char* room);
void world_net_request_leave();

// CO-OP BY ROOM CODE (a game on a static page, no dev server; docs/signaling.md). With
// project.json export.signal_url the shell signals through that server (server/signal_server.py):
// world_net_request_host("") asks it for a fresh ROOM CODE, which world_net_room_code() gives
// once the status is NET_HOSTING; the other players type it in and world_net_request_join(code)
// joins (case, spaces and dashes do not matter). Without a signal_url, or when it cannot be
// reached from a page on the dev server, the dev server's own mailbox is used and the code is
// made up on the page; a named room ("ab12", ?host=<room>) still works there as before.
// THE NETWORK'S STATE, NOT THE SIMULATION'S: different on every peer, so never branch the sim on
// these (show them; the roster questions above are the deterministic ones).
enum NetStatus : int {
    NET_IDLE = 0,       // no session asked for (or it ended normally: this peer left)
    NET_OPENING = 1,    // host: asking the server for a code
    NET_HOSTING = 2,    // host: open, world_net_room_code() is the code to show; joiners come and go
    NET_JOINING = 3,    // joiner: the code looked up, connecting, loading the host's world, catching up
    NET_PLAYING = 4,    // joiner: admitted, playing in the host's world
    NET_FAILED = 5,     // world_net_error() says why (kept until the next request)
};
enum NetError : int {
    NET_OK = 0,
    NET_ERR_NO_SERVER = 1,   // the signaling server cannot be reached (and there is no dev server)
    NET_ERR_BAD_CODE = 2,    // no room has that code (mistyped, or the host has gone)
    NET_ERR_FULL = 3,        // the room has its 4 players
    NET_ERR_VERSION = 4,     // the host runs another build of the game: both need the same one
    NET_ERR_NO_ANSWER = 5,   // the room exists but its host did not answer (closed, asleep, offline)
    NET_ERR_LOST = 6,        // the connection to the host was lost (closed, failed, silent too long)
    NET_ERR_REFUSED = 7,     // the host's world could not be loaded here (world_net_error_text says why)
    NET_ERR_HOST_LEFT = 8,   // the host ended the session (left, or closed the game). No host
                             // migration: the joiner keeps a copy of the world, running alone
};
int world_net_status();               // NetStatus
int world_net_error();                // NetError
const char* world_net_room_code();    // "" until a code is known
const char* world_net_error_text();   // the shell's English line for the error ("" when none)

// ---- transforms: the engine's, for game code to write ----------------------
// The engine owns transforms, the tick and determinism. It does not own what
// moves or why — game code reads and writes these directly.
bliss::Transform& world_local(int entity);          // mutable LOCAL transform
// Move `entity` under `new_parent` WITHOUT it moving in the world: local pose
// recomputed from the world pose, collider history carried across so the
// hand-off is not a trajectory. This is how a character crosses from one
// physics grid into another. -1 = the scene root. False on a cycle.
bool world_reparent_keep_world(int entity, int new_parent);
bool world_active(int entity);                      // effectively active in world
void world_set_local_rot(int entity, const bliss::Quatfp& q);
// world-space milli point -> this entity's parent-local space
bliss::Vec3fp world_to_local_milli(int entity, int xm, int ym, int zm);
int  world_sim_speed_milli();                       // sim speed scalar (1000 = ×1)
// The project's sim tick rate (Engine::sim_hz). Game code that integrates its
// own motion divides by this; game code that hardcodes "10 Hz" is stating its
// own project's setting and will be wrong in another project.
int  world_sim_hz();
// Rename an object (the name its scene and find-by-name use). Presentation-side naming, e.g. a
// player's chosen name; the name is not part of the sim hash.
void world_set_object_name(int entity, const char* name);

// ---- ROOMS: portals (shell/portals.inc, docs/portals.md; regions are above, docs/regions.md) ----
// The room an object is IN: its Region in the tree, else the Region whose box holds it (an
// avatar at the scene root standing in a room), else -1.
int  world_region_containing(int entity);
// PORTALS. A Portal component names the door you come out of (`target`) and how far in front of
// it you arrive (`spawn`, milli, along the target's local -Z, which faces into its room).
// TRAVERSE: `body` goes through `portal` now, with up to `n` objects it carries (they keep their
// pose relative to it; a held rigid body keeps its hold). Deterministic: call it from a tick or
// a game command. An object that belongs to a room is moved under the destination's Region.
// False if the portal is disabled or has no target.
bool world_portal_traverse(int body, int portal, const int* carried = nullptr, int n = 0);
// The same, QUEUED as an engine command (CMD_PORTAL): what a player's input sends (at most six
// carried). In a session it rides the lockstep stream, so every peer applies it at one tick.
void world_cmd_portal(int body, int portal, const int* carried = nullptr, int n = 0);
int  world_portal_target(int portal);
void world_portal_set_enabled(int portal, bool on);      // a locked door (saved)
// FOLLOWERS: a companion or a pet comes through every door its leader takes, placed beside where
// the leader arrives (Follower: offset_x right, offset_z behind). How it follows between doors is
// the game's own on_tick (fixed point, so it is the same on every peer and in every join package).
void world_set_follower(int entity, int leader);         // attaches a Follower; -1 = stops following
int  world_follower_leader(int entity);                  // -1 when none

// ---- positions (milli) ------------------------------------------------------
int  world_get_world_pos_milli(int entity, int axis);
int  world_get_pos_milli(int entity, int axis);                  // local
void world_set_pos_milli(int entity, int xm, int ym, int zm);    // local (+sync)
void world_set_world_pos_milli(int entity, int xm, int ym, int zm);
// PRESENTATION, from a frame hook: where an object of this player's own view stands THIS frame (what hangs at the eye),
// world position in metres and rotation x y z w, to a micrometre. It is drawn there in the same frame, not blended
// between ticks (docs/agent-api.md). Never for an object the sim reads or hashes: the floats are this machine's.
void world_set_world_pose_frame(int entity, const float* pos3, const float* quat4);

// ---- runtime instantiate/destroy (the prefab primitives) --------------------
int  world_instantiate(int src_entity, int parent);   // deep copy, -1 on fail
void world_destroy_object(int entity);                // subtree + components

// ---- presentation reads (floats — never feed the sim) -----------------------
const float* world_entity_view();          // 10 floats/entity: pos fwd quat (world)
// Where an object is drawn this frame (x, y, z): its pose blended between the last two
// sim ticks, exactly as the sprite list or the mesh instances draw it. A follow camera placed here moves
// with what it follows instead of stepping at the sim rate against it.
const float* world_render_pos(int entity);
// ...and how it is TURNED this frame (x, y, z, w): the rotation blended between the last two
// sim ticks the same way, for a camera that turns with what it follows (a deck seen from the
// person walking it). Raw world rotation for an object that draws nothing.
const float* world_render_quat(int entity);
double world_now_ms();

// TODAY, as the player's calendar reads it. Presentation, not simulation, and
// a separate call rather than something a model reaches for: a rule that asks
// what day it is deep inside itself cannot be tested and cannot be lockstepped,
// so the VIEW asks and passes the answer down as a parameter.
//
// Local time, not UTC — "has this reset today" has to agree with the wall the
// player is looking at. Every game with a daily anything wants this: a daily
// quest, a login streak, a shop that rotates at midnight.
void world_today(int* year, int* month, int* day);

// ---- persistence ------------------------------------------------------------
// A SAVE GAME, AND THE ENGINE NEVER LEARNS WHAT IS IN IT. The engine holds a
// string under a name; the shell decides where the bytes go — localStorage in a
// browser, a file in a native shell, nothing at all in a test harness. That is
// the whole contract, and it is deliberately the SMALLEST one that works:
// "would a platformer want this?" is yes, and one game's save has nothing in
// common with another's beyond being a string somebody wants back tomorrow.
//
// Encoding is the caller's business: one-line key=value text, JSON, base64, or
// a game's own binary in hex.
//
// world_persist_get returns the number of characters written, 0 when the slot
// has never been written or the shell had nowhere to keep it. A shell with
// storage switched off is not an error condition — the game must still play,
// it simply forgets — so nothing here can fail loudly.
//
// SLOT NAMES ARE THE GAME'S. The shell namespaces them under its own prefix
// before they reach storage, so two games in one build cannot collide and a
// slot name is never a path.
int  world_persist_get(const char* slot, char* out, int cap);
void world_persist_set(const char* slot, const char* text);

// THIS IS THE ENGINE'S PlayerPrefs, and naming it that is useful rather than
// glib: it is the same contract (named strings, shell-owned storage, survives
// everything) and the same set of verbs, so the four calls below are the ones
// whose absence would send a game off to invent its own.
//
// IT SURVIVES A SCENE CHANGE, AND THAT IS THE POINT. The slots live in the
// engine's own statics, not in the scene — no part of scene_new, bliss_bsb_load
// or an additive unload touches them — so a coin count written in one scene is
// readable in the next, and the shell's mirror carries the same bytes across
// a page reload. bliss_smoke proves the scene half with a negative control.
//
// (The other half of "state that outlives a scene" needs no engine feature at
// all: a C++ static outlives the objects that read it, because destroying an
// entity is not a program restart. The trap there is never the engine — it is a scene's own start hook RESETTING the
// record, which is a bug that reads like teardown and is not.)

// Is there anything under this name? False for a slot never written and for one
// that has been cleared, which is what a caller means by "have I saved yet".
bool world_persist_has(const char* slot);
// Delete it. The value becomes empty and the shell removes it from storage on
// the next flush, so a cleared slot does not come back after a reload — which
// is the difference between a delete and writing "".
void world_persist_clear(const char* slot);
// Walk what is held. For a shell or a tool that wants to show, export or wipe a
// profile without knowing which game wrote it.
int  world_persist_count();
const char* world_persist_name(int i);
// WRITE IT NOW, rather than whenever the shell next notices. The shell watches
// one revision integer and writes when it moves, which is the right default —
// it costs nothing and cannot be forgotten. This is for the moments a game
// KNOWS are worth not losing: a purchase, a level completed, a quit. It marks
// the store dirty; the write still happens at the shell's frame boundary,
// because a synchronous storage call inside a tick is exactly what the mirror
// exists to avoid.
void world_persist_flush();

// ---- services a game's own screens call -------------------------------------
// The engine has NO title screen, main menu, new-game form, pause menu, settings
// or save dialog. A game builds every screen it wants with the UI system, in its
// own scenes, and calls these to do the things only the engine and the shell
// can: hold the sim, keep save games, set the mixer, rebind keys. What a screen
// looks like, when it appears and what it says are the game's.

// HOLD THE SIM. While held, frames keep running — input, frame hooks, UI,
// rendering, audio — but no sim tick runs, so a game's menu can sit over a
// frozen world (or a frozen menu scene) and still be clicked. Commands sent
// while held wait for the first tick after release. The shell also holds the
// voice bus while the sim is held. Not saved, not hashed: presentation.
// A PAUSE HOLDS ONLY ALONE (design ruling, 2026-11-29). With another player in the session, host or
// joiner, the hold is refused: the pause menu overlays a running world (show it with world_ui_set),
// and nobody else stops. Alone (no session, or hosting with nobody joined yet) it is a real pause.
// A hold made alone is released the moment someone starts joining, so world_sim_paused() turns
// false under an open menu; read it each frame. world_sim_hold_allowed() says beforehand which
// you get (for the card's line, and to hold again when the last joiner leaves with the menu up).
void world_set_sim_paused(bool on);
// Is the page hidden right now (game_registry.h ▸ the page)? Presentation state, this peer only:
// never decide anything the sim hashes from it.
bool world_page_hidden();
// THE GAME'S ANSWER, inside a PAGE_SAVE_ASKED hook (game_registry.h ▸ the page): the player pressed save.
// ok: the save was made (the file or persist writes are done; the shell waits until they are on storage
// before it tells the player so). Not ok: it was not, and `why` (a sentence, optional) is shown to the player.
// No answer at all counts as not saved.
void world_page_saved(bool ok, const char* why = nullptr);
void world_page_nothing_to_save();                      // a title screen: the page just reloads
// THE PAGE'S BUILD IS NO LONGER SERVED (docs/shipping.md ▸ A page open across a release): a release replaced it, so
// what is not loaded yet will not load. The shell has told the player, with a button that saves and reloads; a
// game may also say it on a screen of its own. Once true it stays true; never sim state, this peer only.
bool world_build_gone();
bool world_sim_paused();
bool world_sim_hold_allowed();         // true alone; false while anyone else is in the session

// SERIALIZATION: what a game keeps across sessions (engine/scene/serialize.h). A component's
// members marked SERIALIZED are what a player or a system changed and nothing else can rebuild;
// everything else comes back from the build. world_serialize writes the CHANGES this session made
// to the world its scenes built — marked fields that differ (by name), objects copied, moved or
// removed — and returns the length (0 on failure); world_serialized is where the bytes are, valid
// until the next call. What a save IS to a game (slots, names, autosaves, metadata) is the game's;
// it keeps the bytes with the file calls.
int  world_serialize();
const unsigned char* world_serialized();
// LOADING lays such bytes over a world FRESHLY BUILT from the same scenes: the game loads them
// (world_scene_go — the scene ids the data was made in: world_serial_scene), then calls
// world_deserialize, a REQUEST performed at the start of the next frame (the world cannot be
// rebuilt from inside one of its own hooks) — AFTER the scene requests made before it have been
// performed: a shell that fetches a scene builds it frames later, and the bytes wait for that
// build (2026-11-28; before, they were laid over the old world and the build replaced them, so a
// quick load gave the scene as built). Its outcome once that frame ran: 1 applied,
// -1 refused (world_serial_error says why; the world may be partly changed — build the scenes
// again), 0 none yet. A field the data lacks keeps the build's value; one the build no longer
// has is dropped; SERIALIZED_WAS reads a renamed one; a type's version and migrate handle a
// changed meaning.
void world_deserialize(const unsigned char* bytes, int len);
int  world_deserialize_status();
// Can this build read these bytes? Touches nothing (a save list can mark what it cannot load).
bool world_deserialize_check(const unsigned char* bytes, int len);
const char* world_serial_error();
// the i-th scene the data was made in ("" past the last)
const char* world_serial_scene(const unsigned char* bytes, int len, int i);
// STABLE KEYS (2026-12-11: the director, "saves are not backwards compatible"): an object's stable id is the path of
// names with a count among same-named siblings, so when a game's scene has many siblings of one name (a house's 30,000
// "Book"s, its "Shelf Slot"s) a book added, removed or reordered moves every later sibling's saved state onto another.
// A game may name an object's identity itself: the function returns a key unique among its siblings ("item:<catalogue
// id>"), or "" / nullptr for none, and is asked as a scene's stable ids are made (its components are on by then). A keyed
// object's id is its parent's and its key; unkeyed siblings are counted as before (their ids do not change), and a key
// two siblings share is ignored for both. A save written before an object was keyed still finds it: while one is applied,
// each keyed object's old id (the path of names and the count) is known too. Set it once, before the first scene.
void world_set_uid_key_fn(const char* (*key_of)(int e));
// A RENAME, ONCE (2026-12-11: art numbered a house's 117 same-named "Lamp"s "Lamp 1".."Lamp N"): an object renamed
// in a later build has a new id, and a save from before names it by its old one. The function returns, for an object that
// was renamed, its OLD name and its OLD count among its same-named siblings (*old_count), or nullptr. While any save is
// applied (either format), that old id -- under the object's parent's id now -- is entered too, unless another object
// has it. Set it once, before the first load; the renames it knows are the game's own table.
void world_set_uid_alias_fn(const char* (*old_name_of)(int e, int* old_count));
// A TAKEOVER, NOT A RENAME (2026-12-21): an object that now carries the components of a SIBLING a later build no longer has. The function
// returns, for such an object, the gone sibling's name and its count among its same-named siblings, or nullptr; it is asked about every
// object, a scene's roots too. While a save is applied, the gone sibling's component records are laid on this object, and a saved
// reference to it finds this object. Nothing else of it is: not its placement, name or active flag, nor its removal, its copies or a type
// taken off it. This object's own record of a type wins, and a type it does not have is not attached. But a save
// writes a component only once it has changed: for a type BOTH objects had, a survivor whose own was unchanged has no record, and takes
// the gone one's. So use this for types that moved, not for shared ones. Like a rename, it does not reach
// descendants: what stood UNDER the gone object has ids made from its id, and is not found. Set it once, before the first load.
void world_set_uid_takeover_fn(const char* (*took_over)(int e, int* old_count));

// SNAPSHOTS: an EXACT copy of this running world — every object, every byte of every component,
// the UI, the tick — for debugging: capture the state a bug happened in, rewind to it, compare
// two runs. Only the build that took it can restore it, and it is as big as the world: it is NOT
// a save system (that is world_serialize). world_snapshot_take writes one and returns its length;
// world_snapshot_restore puts one back at the start of the next frame, all or nothing (a snapshot
// this build cannot restore leaves the world as it was): its status 1 restored, -1 refused, 0 none yet.
int  world_snapshot_take();
const unsigned char* world_snapshot_buffer();
void world_snapshot_restore(const unsigned char* bytes, int len);
int  world_snapshot_restore_status();
const char* world_snapshot_error();

// FILES: named byte blobs the shell keeps in the browser (IndexedDB) and loads back into
// the engine before the game's first frame, so reading is immediate. Writes and deletes
// reach storage at the shell's frame boundary. Names are the game's ("saves/slot1.bin",
// "saves/index.txt"); the shell namespaces them per page.
bool world_file_write(const char* name, const unsigned char* data, int len);
int  world_file_size(const char* name);                    // -1 when there is no such file
int  world_file_read(const char* name, unsigned char* out, int cap);   // bytes copied
void world_file_delete(const char* name);
int  world_file_count();
const char* world_file_name(int i);

// ---- SAVES THAT SURVIVE (2026-11-28; docs/saves.md) --------------------------------------------
// SLOTS on top of the file store, for a long game: each save is PACKED (about a third of its size),
// CHECKSUMMED, labelled, and written WRITE-VERIFY-SWAP — to a .tmp, committed to the browser's
// storage and read back, and only then swapped in as one atomic transaction, with the PREVIOUS
// good save kept beside it. A reload, a crash or a closed tab at any moment leaves a readable save:
// an interrupted save is finished at the next boot, and a damaged one falls back to the previous.
// Slot names: 1..32 of A-Z a-z 0-9 _ - ("slot1", "autosave", "chapter3"). A joiner of a drop-in
// session cannot write saves (the save is the host's), as with world_file_write.
//
// WRITE. world_save_write keeps any bytes; world_save_world keeps the world (world_serialize's
// changes) — what an autosave calls. `label` is the game's, for its load screen ("Chapter 3 ·
// 12 h 04 m", <= 1024 bytes). false: refused at once (a bad slot, a joiner, nothing to save; the
// reason in world_save_error). true: on its way; world_save_status says how it went.
bool world_save_write(const char* slot, const unsigned char* data, int len, const char* label);
bool world_save_world(const char* slot, const char* label);
// 0 not saved this session, 1 SAVING (written, not yet confirmed on storage), 2 SAVED (on storage,
// read back and checked), -1 FAILED: world_save_error is a sentence to show the player — the
// browser's storage is full, say, with how much is needed and how much is free. On a failure the
// previous save is untouched, and the shell keeps retrying: a later success turns it to 2.
int  world_save_status(const char* slot);
const char* world_save_error(const char* slot);
// READ. The slot's latest good save: world_save_size is its length (-1 none); world_save_read
// copies it (its length; -1 no save, -2 damaged and no good backup, -3 `cap` too small). When the
// latest was damaged and the previous one was read instead, world_save_recovered is true (tell the
// player they lost a little).
bool world_save_exists(const char* slot);
int  world_save_size(const char* slot);
int  world_save_read(const char* slot, unsigned char* out, int cap);
bool world_save_recovered(const char* slot);
// The world's own load, in one call: checks the save can be read by this build, goes to the scene
// it was made in (world_scene_go) and asks for it to be applied (world_deserialize: its outcome in
// world_deserialize_status). false, with world_save_error, when it cannot be loaded.
bool world_save_load_world(const char* slot);
// THE LOAD SCREEN: the saved slots, and each one's label, when (wall-clock ms since 1970), size.
int  world_save_count();
const char* world_save_slot(int i);
bool world_save_info(const char* slot, char* label, int label_cap, double* saved_at_ms, int* bytes);
void world_save_delete(const char* slot);                  // the save, its backup and anything pending
// EXPORT / IMPORT: a save as a FILE the player keeps — another browser, another machine. Export
// downloads the slot's save as "<file_name>.bsave". Import asks the player for a file (call it from
// a button press: browsers open a file picker only right after one) and, when it is a good save of
// THIS game, writes it into `slot` (write-verify-swap; the slot's old save becomes its backup).
// world_save_import_status: 0 waiting, 1 imported, -1 refused (world_save_import_error: not a save,
// damaged, another game's, newer), -2 the player chose nothing.
bool world_save_export(const char* slot, const char* file_name);
void world_save_import(const char* slot);
int  world_save_import_status();
const char* world_save_import_error();
// THE IMPORT OFFERED (2026-12-11: a new browser's title could not bring a save in -- the first key on a fresh page
// reached the game too late or not at all, and a browser opens its file picker only inside the press itself). A game calls
// world_save_import_offer(slot, action) each frame an import is welcome (its title, its pause card; "" / nullptr: none):
// the web shell then opens the file picker itself, inside the trusted key press of that action's key (the project's own
// binding, before or after the player's are applied), and that press goes no further. world_save_import_taken() is true
// once after the shell did so: the import is under way, its outcome in world_save_import_status as for world_save_import.
void world_save_import_offer(const char* slot, const char* action);
bool world_save_import_taken();
// THE BROWSER'S STORAGE for this site (navigator.storage.estimate, refreshed by the shell every few
// seconds; false while unknown), and whether the browser agreed to keep it under pressure (the
// first save asks: navigator.storage.persist).
bool world_storage_estimate(double* used_bytes, double* quota_bytes);

// ---- THE DATA PACK (2026-11-28; docs/shipping.md ▸ The data pack) --------------------------------
// A game's data files (its catalogue's JSON, text), shipped BESIDE the wasm rather than compiled
// into it: the build names the pack (CMake BLISS_DATA_PACK, written by tools/data_pack.py), the shell
// fetches it and hands it over before bliss_init, so these answer from a component's registration
// on. The files are in the order the pack was written, each text NUL-terminated and valid for the
// life of the process. No pack: count 0 (world_data_pack_error says why).
int  world_data_file_count();
const char* world_data_file_name(int i);
const char* world_data_file_text(int i, int* len);
const char* world_data_file(const char* name, int* len);     // by name, nullptr when absent
const char* world_data_pack_error();
bool world_storage_persisted();


// ---- cameras: which one THIS CLIENT renders (2026-11-25, the director's camera ruling) --------------
// A world may hold many Camera objects — one per player, a security monitor, a cut-scene rig —
// and each client renders exactly one. `Camera.player` says which player's view a camera is
// (0..3); every peer simulates all of them and each looks through its own:
//     game::world_camera_follow(game::world_camera_for_player(game::world_local_player()));
// Switching cameras (a cut-scene, a vehicle) is following another; -1 returns to the player
// layer's own camera (the viewer, or a frame hook's player_camera_look_at). Presentation: the
// choice is never hashed or sent. Authoring (the editor) drops it.
int  world_local_player();                 // this client's player index: the session's, 0 alone
int  world_player_count();                 // players in the session, 1 alone
int  world_camera_for_player(int player);  // the first enabled, active Camera whose `player` is that, or -1
void world_camera_follow(int entity);      // look through this object; -1 = the player layer's camera
int  world_camera_followed();              // -1 when none
// A CAMERA'S LENS (Camera.fov / near / far): vertical field of view in degrees and the clip
// planes in world units, 0 = inherit (the player layer's 50 degrees, the project's planes). The
// followed camera's lens is the view's. Presentation, OUTSIDE the tick hash, so each client may
// set its own and on_frame may zoom. set: false when the object has no Camera; nonsense planes
// (near <= 0, far <= 2 x near) fall back to the project's when the view is built.
bool world_camera_lens(int entity, float* fov_deg, float* near_plane, float* far_plane);
bool world_camera_set_lens(int entity, float fov_deg, float near_plane, float far_plane);
// THE MIXER: bus volumes 0..2 (1 = as authored). Buses: 0 master, 1 music,
// 2 effects, 3 voice, 4 interface, 5 ambience (room tones and beds: an AudioSource on
// bus 4000). This is the PLAYER's mix: the shell applies a change (ramped over ramp_ms, so
// a slider never zips) and keeps it in the browser for next time; reading gives what is in
// effect. A game ducking a bus under a cue uses world_audio_duck_bus, which is not saved.
enum : int { BUS_MASTER = 0, BUS_MUSIC = 1, BUS_SFX = 2, BUS_VOICE = 3, BUS_UI = 4, BUS_AMBIENCE = 5, BUS_COUNT = 6 };
float world_audio_bus_volume(int bus);
void  world_audio_set_bus_volume(int bus, float v, int ramp_ms = 0);
// DUCKING: the game's own gain on a mixer bus (1 = none), ramped, multiplied with the
// player's mix and never saved: pull the music down under a stinger, let it back up.
void  world_audio_duck_bus(int bus, float gain, int ramp_ms);

// KEY BINDINGS of the project's input actions (project.json "actions"; the ones
// that carry a "label" — an unlabelled action is not the player's to rebind). The
// list, each action's label (the project's words) and its current key or
// button code ("KeyW", "MouseLeft", "Wheel"); a CAPTURE asks the shell to take
// the next key or button press as that action's new binding (Escape cancels),
// and reset puts every action back to the project's defaults. Bindings the
// player chose are kept in the browser.
int  world_input_action_count();
const char* world_input_action_name(int i);
const char* world_input_action_label(int i);
const char* world_input_action_key(int i);
void world_input_capture_key(int i);
bool world_input_capturing();
void world_input_reset_keys();
// The action's GAMEPAD binding ("PadA", "PadLStickUp"; "" none), and a capture that takes the
// next pad button instead of a key. Keyboard and pad bindings are kept apart: capturing one
// never removes the other.
const char* world_input_action_pad(int i);
void world_input_capture_pad(int i);
// An action's first binding of a device class (0 keyboard/mouse, 2 pad) BY NAME, for prompts
// that name the button to press ("" when it has none or the action is unlabelled).
const char* world_input_code_of(const char* action, int device_class);

// ---- pointer lock and axes: mouse-look (2026-11-25; input.h ▸ AXES, POINTER LOCK) ----
// ASK for the pointer (true) or give it back (false). The shell performs it: a browser grants a
// lock only just after the player pressed something on the page, so a game asks on a click (or
// keeps asking while it wants it) and the lock arrives within a frame or two. The cursor is
// hidden and stands still while locked; "MouseX"/"MouseY" axes keep counting.
void world_pointer_lock(bool on);
bool world_pointer_lock_wanted();
bool world_pointer_locked();
// The lock ENDED WITHOUT THE GAME ASKING — Escape, a tab switch, a blur, or the browser refusing
// — during the last frame. The request is cleared with it: show the pause screen, and ask again
// when the pointer should come back (a fresh press is needed; the shell waits for one).
bool world_pointer_lock_lost();
// An AXIS action's signed amount this frame (input.h): mouse motion x per_count, a stick's
// position x per_second x the frame's seconds, x the player's sensitivity, negated when
// inverted. 0 for an unknown name or an action with no axis bound.
float world_input_axis(const char* action);
// Raw relative mouse motion over the last frame (CSS px), bound or not.
void world_input_mouse_delta(float* dx, float* dy);
// THE SETTINGS PATH for axes (the labelled actions, world_input_action_*): whether action i is
// an axis, and the player's sensitivity (a multiplier, 0..100, default 1) and invert. Setting
// them takes effect at once; the shell keeps them in the browser, and world_input_reset_keys
// puts them back to 1 / not inverted with the keys.
bool  world_input_action_is_axis(int i);
float world_input_axis_sensitivity(int i);
bool  world_input_axis_inverted(int i);
void  world_input_set_axis(int i, float sensitivity, bool invert);
// REBIND WITHOUT A CAPTURE (2026-11-28): labelled action i gets `code` — a DOM key code ("KeyE",
// "Space"), "MouseLeft" / "MouseMiddle" / "MouseRight", "Wheel", a pad code ("PadA" .. "PadRight",
// "PadLB" "PadRB" "PadLT" "PadRT", "PadLStickUp" ..) or an axis code ("MouseX", "PadRStickY") —
// as its binding OF THAT CODE'S CLASS (pad or keyboard/mouse; the other class is kept), taken off
// whichever action had it. For presets, a "swap sticks" option, tests. The shell performs and
// KEEPS it in the browser (with the captured ones), at the next frame boundary; it is never sim
// state and never on the wire, so peers with different bindings stay in lockstep.
void  world_input_bind_code(int i, const char* code);

// ---- THE PLAYER'S PAD TUNING (2026-11-28; input.h ▸ THE PLAYER'S PAD TUNING) -------------------
// Settings, not defaults: the defaults are the behaviour before they existed. Kept by the shell in
// the browser like key rebinds, reset by world_input_reset_keys, never sim state.
// A stick (`which` 0 left, 1 right):
//   deadzone      0..0.9, default 0.20: radial; inside it the stick is centred
//   outer         deadzone+0.05..1, default 1: the throw that counts as fully pushed
//   curve         0.2..5, default 1: the response (magnitude^curve; 2 fine aim, 0.5 eager)
//   sensitivity   0..20, default 1: this stick's AXIS output only (look), on top of the action's
//   invert_x/_y   default off: this stick's axis output only (the pad's look apart from the mouse)
void  world_input_stick_tuning(int which, float* deadzone, float* outer, float* curve, float* sensitivity,
                               bool* invert_x, bool* invert_y);
void  world_input_set_stick_tuning(int which, float deadzone, float outer, float curve, float sensitivity,
                                   bool invert_x, bool invert_y);
// The triggers (both): deadzone 0..0.9 (default 0: a resting trigger's drift), and press, the
// travel at which "PadLT" / "PadRT" press (default 0.5; they release 0.15 below it).
void  world_input_trigger_tuning(float* deadzone, float* press);
void  world_input_set_trigger_tuning(float deadzone, float press);
// A trigger's analog travel after its deadzone, 0..1, pressed or not (0 left, 1 right): a throttle.
float world_input_trigger(int which);

// ---- devices, touch, controller navigation (2026-10-05) ---------------------
// THE DEVICE IN USE: the last one that did something real (input.h). A game switches what it
// shows on it — touch controls, prompts, the focus ring. The serial bumps on every change.
enum : int { INPUT_KBM = 0, INPUT_TOUCH = 1, INPUT_PAD = 2 };
int  world_input_device();
unsigned world_input_device_serial();
int  world_input_pad_family();                 // 0 generic/Xbox, 1 PlayStation, 2 Nintendo
// The screen's SAFE AREA insets, CSS px {left, top, right, bottom} (a notch, rounded corners).
void world_safe_area(float* out4);
// Move the cursor (a pad-driven reticle over the world).
void world_cursor_set(float x_css, float y_css);
// Rumble the pad last used (strong and weak motors 0..1), or a phone's vibration.
void world_pad_rumble(float strong, float weak, int ms);

// THE NAVIGATION LAYER (input.h): its own verbs and table, never gameplay actions. Verbs:
// 0 Up 1 Down 2 Left 3 Right 4 Accept 5 Back 6 TabPrev 7 TabNext 8 Alt1 9 Alt2 10 Leave.
// Active, the codes it reads stop producing actions.
enum : int { NAV_UP_V = 0, NAV_DOWN_V, NAV_LEFT_V, NAV_RIGHT_V, NAV_ACCEPT_V, NAV_BACK_V,
             NAV_TAB_PREV_V, NAV_TAB_NEXT_V, NAV_ALT1_V, NAV_ALT2_V, NAV_LEAVE_V, NAV_VERBS };
void world_nav_set_active(bool on);
bool world_nav_active();
bool world_nav_pressed(int verb);              // this frame; directions also on auto-repeat
bool world_nav_held(int verb);
const char* world_nav_code(int verb, int device_class);   // its first code of that class, for prompts

// UI NAVIGATION HOOKS (ui.h) and spatial navigation (ui_nav.h). Focus snaps between stops;
// nav_hover makes a node the hover (every hover style lights), activate is its click.
bool world_ui_navigable(int entity);
bool world_ui_visible_rect(int entity, float* out4);
void world_ui_nav_hover(int entity);           // -1 clears
int  world_ui_nav_hovered();
bool world_ui_activate(int entity);
// THE PLAYER'S UI SCALE (2026-11-28, accessibility): every UI canvas, its offsets, sizes, text,
// borders and radii, multiplied by it (0.5..3, default 1; hit-testing follows). The player's:
// kept by the shell in the browser, never sim state, never saved with the world.
float world_ui_scale();
void  world_ui_set_scale(float s);

// ---- ACCESSIBILITY (2026-11-28; docs/accessibility.md) ------------------------------------------
// All of it the PLAYER'S and presentation: kept by the shell in the browser, never sim state, never
// hashed, never sent — peers with different settings stay in lockstep.
//
// CAPTIONS for sound events. A game captions what it plays: world_caption("[a whisper from the held
// item]", CAPTION_KEY, 4000, item_entity). KEY events show by default; DETAIL ones (ambience,
// footsteps, far sounds) only when the player asks for every sound. `source` (an object, or -1)
// marks where it came from: left, right or behind the camera. A caption already showing is
// refreshed, not repeated; at most a few show (project.json "captions": { "max_lines": 3 }),
// oldest first, in a band ABOVE the bottom edge (its lower edge at "y": 0.72 of the height).
// Returns the caption's id (world_caption_end fades it early: a loop that stopped), 0 when the
// player's mode does not show it. Up to 160 bytes; ms 0 = 3.5 s.
// SPEECH is a speaker's words (world_caption_next makes them): shown as KEY is, drawn in the project's
// speech style ("captions": { "speech": {...} }; docs/accessibility.md).
enum : int { CAPTION_KEY = 0, CAPTION_DETAIL = 1, CAPTION_SPEECH = 2 };
int  world_caption(const char* text, int kind, int ms, int source);
void world_caption_end(int id);
// The next words of one speaker: caption `id` says `text` now, where it stood, for `ms` -- no second line over a fading first.
// A caption that has gone is asked for afresh. Returns its id, 0 when the player's mode does not show it.
int  world_caption_next(int id, const char* text, int ms);
void world_captions_clear();
// the band's lower edge for now, a fraction of the height (a full-screen menu moves it off what it shows); 0: the project's
void world_captions_band(float y);
// the highest a stack of captions may reach for now, a fraction of the height (the lower edge of a game's top overlay):
// a stack taller than the band between it and the lower edge is drawn smaller to fit, down to the text's floors; 0: the
// project's (project.json "captions": { "top" }), or no limit
void world_captions_top(float y);
// the player's setting: 0 off, 1 key events (the default), 2 every sound
int  world_captions_mode();
void world_captions_set_mode(int mode);
// REDUCED MOTION, the player's (default: their OS's prefers-reduced-motion). On, the engine calms
// its own motion — lights flicker a quarter as deep and under half as fast, particles move at half
// speed and a burst comes out over a third of a second. What only the game moves it must leave
// out itself when this is true: head-bob, camera shake, screen-edge pulses, flashing.
bool world_reduced_motion();
void world_set_reduced_motion(bool on);
// READABLE TEXT, the player's: a minimum drawn size for every label, button and text field (CSS px,
// grown with the UI scale; 0..48, default 0 = none), and text contrast: 0 as authored (default),
// 1 enhanced (4.5:1 against what it is drawn on, WCAG AA), 2 high (7:1, AAA) — a label without a
// plate gets one, and its colour moves toward white or black until the ratio holds.
float world_ui_min_text_px();
void  world_ui_set_min_text_px(float px);
// A PRESENTATION FLOOR, the game's (not the player's): no label, button, text field or caption is drawn
// under `px` CSS px on screen (not grown by the UI scale; 0..48, 0 = none, the default). Never saved, never
// shown as a setting, and it never changes world_ui_min_text_px: the drawn floor is the larger of the two
// (the player's grown by the UI scale). For a small screen: 15 below 900 px tall, 0 otherwise.
float world_ui_min_text_floor();
void  world_ui_set_min_text_floor(float px);
int   world_ui_text_contrast();
void  world_ui_set_text_contrast(int mode);
void world_ui_scroll_into_view(int entity);
// dir 0 up 1 down 2 left 3 right; roots = the scope's subtrees (n 0 = the whole UI)
int  world_ui_nav_step(const int* roots, int nroots, int from, int dir, bool wrap);
int  world_ui_nav_first(const int* roots, int nroots, int prefer);
int  world_ui_nav_count(const int* roots, int nroots);
void world_ui_nav_link(int entity, int dir, int to);
void world_ui_nav_exclude(int entity, bool on);
void world_ui_nav_include(int entity, bool on);
// THE D-PAD DRIVER (2026-11-28): call once a frame while a screen is open, with its scope. While
// the UI holds the controller (world_nav_set_active): focus goes to the scope's first stop if it
// is on none of them; Up/Down/Left/Right snap it (wrapping when asked) and scroll it into view;
// Accept activates it (its click event, as a mouse click would). Back, the tabs (LB/RB), Alt1/2 and
// Leave are left to the game (world_nav_pressed). Returns the focused node, -1 for none.
// THE CLICK IS QUEUED IN THIS FRAME: read world_ui_poll_event AFTER this call, in the same frame —
// a player shell drains the events a game's frame leaves behind (world_ui_poll_event ▸ ONE
// CONSUMER), and a poll before the drive sees only next frame's.
int  world_ui_nav_drive(const int* roots, int nroots, bool wrap);
// Type into the focused text field through the same door the shell uses (an on-screen keyboard).
bool world_ui_insert_text(const char* utf8);
bool world_ui_key(int uikey);                  // UiKey (ui.h): UIK_BACKSPACE, UIK_ENTER, UIK_UP, ...

// ---- game hooks the shim calls ----------------------------------------------
void game_sim_tick(bliss::u64 tick);       // combat + strategic systems
void game_on_scene_finish();               // scene built/loaded: capture baselines

} // namespace game
