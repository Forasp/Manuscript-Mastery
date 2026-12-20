#pragma once
// ANONYMOUS PLAY COUNTS (docs/metrics.md): how many books were shelved and read, which rooms were unlocked, hints, endings,
// how a visit began and roughly how long it lasted. No IDs, no cookies, nothing about the player's device; the counts live
// in memory only (never in storage) and go to the site's /api/m in a small batch about every five minutes of play and when
// the page closes. Only a release build (a "vX.Y.Z" version) sends; a dev or test build counts nothing.
// Presentation only: it POLLS what the simulation says, like the room's moments (mm_play_moments.h), and takes a baseline on
// a world's first frame, so loading a save counts nothing.

namespace mm {
namespace metrics {

// once a frame, beside moments::frame (mm_hud.cpp). `body`: the keeper this screen follows
void frame(float dt_ms, int body);

// how the world now loading began, from the title (mm_player.cpp): "new", "continue" or "ngplus"
void visit(const char* how);

// for the tests: the batch as it would be sent now ("" when there is nothing to send)
const char* debug_batch();

} // namespace metrics
} // namespace mm
