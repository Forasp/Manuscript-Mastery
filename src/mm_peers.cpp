// PEERS: who this peer is, and simulacra coming and going with the lockstep roster (GDD §4.9).
//
// The engine's drop-in sessions (engine branch mm/mp-latejoin) add `world_net_*` and a peer
// hook that fires INSIDE the sim tick a join or leave executes, on every peer — the joiner
// replaying its way up included. That is exactly where a simulacrum must be made and unmade, so
// that it has the same entity id everywhere and is in the next snapshot a later joiner gets:
//
//   joined(slot)  -> simulacrum_join(slot): a body; every host curse copied into it
//   left(slot)    -> simulacrum_leave(slot): its curses flow back into the host; the body goes
//
// Everything a join must carry is component state (bodies, curses, the library's knowledge),
// never a C++ static. This file is the only place that knows whether the engine has sessions:
// CMake defines MM_HAVE_NET when bliss/game/world_api.h declares them. Without it the game is a
// one-player game (slot 0, the host), and simulacra come from the debug summon command, which
// takes the very same path.
#include "mm_world.h"

#include "../bliss/game/game_registry.h"
#include "../bliss/game/world_api.h"

namespace mm {

#if MM_HAVE_NET

int net_local_slot() { return game::world_net_local_slot(); }
bool net_is_host() { return game::world_net_is_host(); }
int net_present_count() { return game::world_net_present_count(); }   // (the roster as of this tick: every peer agrees)

namespace {
void on_peer(int slot, bool joined, unsigned long long) {
    if (!library() || slot <= 0) return;              // slot 0 is the host, present all session
    if (joined) simulacrum_join(slot);
    else simulacrum_leave(slot);
}
bool g_peer_hook = (game::game_register_peer_hook(&on_peer), true);
} // namespace

#else

int net_local_slot() { return 0; }
bool net_is_host() { return true; }
int net_present_count() { return 1; }

#endif

} // namespace mm
