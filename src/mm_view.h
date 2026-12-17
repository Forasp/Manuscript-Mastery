// What this frame's hands are aimed at — presentation, written by the frame hook (mm_player.cpp)
// and read by the HUD (mm_hud.cpp). Never read by the simulation.
#pragma once

#include "mm_physics.h"

namespace mm {

struct FrameView {
    int player = -1;             // the local body
    int target = -1;             // what the crosshair is on (an item, a slot, a lamp), -1
    u32 what = 0;                // QueryMask bit of target
    int looked_at = -1;          // the nearest thing hit, static geometry included (prompts)
    int holding = -1;
    int reading = -1;
    const char* look_mode = "";
    // the spell selection (presentation: which spell Q casts, which words compose)
    int spell = -1;              // catalogue spell index, -1 none
    int verb = -1, object = -1;  // catalogue part indices being composed
    bool journal_open = false;   // the Commonplace Book (J)
    bool run_open = false;       // the run panel (L): categories, progress, splits
    float mark_top = -1.f;       // the shelf marker's top on screen, a fraction of the height from the top (-1 none shown)
    float fade = 0.f;            // 1 = black: a portal journey just happened (the frame fades it out)
};

const FrameView& frame_view();
bool shelving_taught();
const char* examine_text(int entity);  // F on a prompt object: its examine line ("" none)              // a book has been shelved this run: the holding line stops teaching how
const char* display_name(int entity);   // what the hover calls a thing
const char* place_name(int slot, char* out, size_t cap);   // ...and a place for one
bool is_authoring_id(const char* name); // a name the player should never see
bool is_prompt_object(int entity);     // an unsolved puzzle's prompt object, or a part of one
bool view_debug();
void g_view_debug_toggle();
void journal_set_open(bool on);      // tests and tools: the journal open or shut, as its key leaves it
float look_yaw_now();                // tests: the local look's yaw, radians (it grows to the LEFT)
void run_panel_set_open(bool on);    // tests and tools: the run panel open or shut, as L leaves it
const char* display_name(int e);     // a thing's name to a player (mm_hud.cpp)
bool text_quick();                   // the settings menu's Text: Quick, or Auto in NG+ (messages go sooner, the fade is short)

} // namespace mm
