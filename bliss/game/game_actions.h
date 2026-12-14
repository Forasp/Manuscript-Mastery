// The game's public function surface for input binding.
//
// An ACTION is a named game function a player input can drive: name,
// description, an optional handler, default bindings. The engine's
// InputSystem maps device codes to actions; this layer decides which actions
// exist and what their default keys are.
//
// THE TABLE IS THE PROJECT'S. A project declares its own actions in project.json
// ("actions": [{ "name", "desc", "keys": [...], "handler"? }]); the shell hands that table to the
// engine (bliss_actions_begin / _add / _commit). The engine declares none of its own.
//
// Ids are STABLE: an action name is registered with the InputSystem once and
// keeps its id for the life of the page, whichever table is active, so a game
// may cache game_action_id("Name") any time after boot (bliss_init) — even
// before its project's table arrives (the name is registered on first ask and
// simply has no keys until a table binds some). Before boot it returns 0xFFFF.
//
// Handlers receive only generic PRESSED/RELEASED events; held-state actions
// (camera movement, modifiers, a person's walk keys) have no handler and are
// polled by whichever controller owns the frame. A project row may name a
// handler some game code registered (game_register_action_handler).
#pragma once

#include "../engine/input/input.h"

namespace game {

using GameActionFn = void (*)(const bliss::InputEvent&);

void game_actions_register(bliss::InputSystem& in);       // the input system the table binds into
void game_actions_bind_defaults(bliss::InputSystem& in);  // the ACTIVE table's
void game_actions_dispatch(const bliss::InputEvent& e);   // the ACTIVE table's handlers
unsigned short game_action_id(const char* name);          // stable; registers on first ask
const char* game_actions_json();                          // the ACTIVE table, for the shells

// ---- a project's own table (project.json "actions") ----
// begin() clears the pending table; add() appends one row (keys: comma-
// separated DOM codes, "" for none; handler: a registered handler name or
// ""); commit() makes the pending rows the active table and binds their
// defaults. reset() clears it (no actions). add() returns false when
// the row is refused (table full, empty or over-long name).
void game_actions_project_begin(const char* project);
bool game_actions_project_add(const char* name, const char* desc,
                              const char* keys_csv, const char* handler);
// An AXIS row (project.json "axis": {"per_count", "per_second"}; input.h ▸ AXES): call after
// add() for the same name, before commit(). False when no pending row has that name.
bool game_actions_project_axis(const char* name, float per_count, float per_second);
void game_actions_project_commit();
void game_actions_project_reset();
int  game_actions_project_active();                       // 1 = a project table is active

// A C++ handler a project row may name. Registration is idempotent by name; up to 64.
void game_register_action_handler(const char* name, GameActionFn fn);

} // namespace game
