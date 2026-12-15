// THE TEACHING (writing/teaching.yaml; writing/onboarding.md gap 1): the first hour's one-line prompts, each at its
// moment, its line or two, then never again on that save (PlayerState.taught, two bits a prompt, by OP_TAUGHT).
// Presentation: the moments are read off the frame and the sim's state; the words are writing's ("teach.<name>", the
// second time "teach.<name>.2"), {key:<Action>} filled at import. A line shows on the HUD Status box's spare line
// (not the toast, so a prompt never hides a story line, nor the reverse), one at a time, a few seconds each.
#pragma once

#include <initializer_list>

namespace mm {

struct FrameView;
struct PlayerState;

// APPEND ONLY: the index is the save's bit position
enum TeachId : int {
    TEACH_first_look_loose, TEACH_first_hold, TEACH_first_look_row, TEACH_right_row_wrong_slot, TEACH_first_shelved,
    TEACH_wrong_row, TEACH_first_volume, TEACH_first_document, TEACH_primer_waiting, TEACH_first_progress,
    TEACH_first_steps, TEACH_first_sprint, TEACH_first_look_readable, TEACH_first_call_number, TEACH_first_pages,
    TEACH_first_noted, TEACH_first_read_hard, TEACH_first_look_lamp, TEACH_first_relight, TEACH_first_teja,
    TEACH_first_stack, TEACH_first_thing_home, TEACH_first_edge_mark, TEACH_first_curse, TEACH_first_hint,
    TEACH_first_run_panel, TEACH_key_waiting, TEACH_first_part, TEACH_first_dud, TEACH_first_working,
    TEACH_first_upgrade, TEACH_first_pamor, TEACH_first_station, TEACH_first_bag, TEACH_first_hint_normal,
    TEACH_learned_mark,                       // (the "learned" popup's: shown once, mm_settings.cpp learned_popup_frame)
    TEACH_COUNT
};
static_assert(TEACH_COUNT <= 64, "PlayerState.taught holds 64 prompts");

void teach(TeachId id, std::initializer_list<const char*> kv = {});   // its moment came: its line queues, if it has one left
void teach_frame(const FrameView& v, float dt_ms);                     // the moments read off the frame; the queue advances
const char* teach_state_text();                                       // (tests) the queue, the counts: mm_debug_teach_state
const char* teach_line();                                              // the line showing now ("" none)
int teach_count(TeachId id);                                           // tests: how often it has shown this body (saved)
// tests that run the sim through presentation frames and compare it with itself (the slice's late-join snapshots: one
// process plays host and joiner in turn) switch the teaching off: its OP_TAUGHT is presentation's own command
void teach_set_enabled(bool on);

} // namespace mm
