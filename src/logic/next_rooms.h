#pragma once
// WHICH ROOMS TO FETCH BEFORE THE KEEPER GETS THERE (docs: bliss/docs/lighting.md > Rooms ahead). A room's shapes and colours
// used to be asked for when the keeper stood in it. The rooms behind this room's doors, the likeliest first: a door that opens
// now (its lock holds, or what opening it needs is there to be paid) before one that does not, and the nearer before the
// further. A door that will not open counts only from close by: its lock may give at any moment. Presentation only
#include <algorithm>

namespace mm {

struct DoorAhead {
    int room = -1;                  // the room beyond it
    bool opens = false;             // it would open if it were tried now
    float dist = 0.f;               // metres to it
};

struct NextRooms {
    static constexpr int CAP = 8;
    static constexpr float NEAR_M = 6.f, KEEP_M = 8.f;       // a shut door: from here on, and until there
    int room[CAP] = {};
    int n = 0;
    bool has(int r) const { for (int k = 0; k < n; ++k) if (room[k] == r) return true; return false; }
    bool same(const NextRooms& o) const { return n == o.n && std::equal(room, room + n, o.room); }
};

// `was`: the answer before this one. d is put in order
inline NextRooms next_rooms(DoorAhead* d, int n, const NextRooms& was) {
    std::stable_sort(d, d + n, [](const DoorAhead& a, const DoorAhead& b) { return a.opens != b.opens ? a.opens : a.dist < b.dist; });
    NextRooms out;
    for (int k = 0; k < n && out.n < NextRooms::CAP; ++k) {
        if (d[k].room < 0 || out.has(d[k].room)) continue;
        if (!d[k].opens && d[k].dist > (was.has(d[k].room) ? NextRooms::KEEP_M : NextRooms::NEAR_M)) continue;
        out.room[out.n++] = d[k].room;
    }
    return out;
}

} // namespace mm
