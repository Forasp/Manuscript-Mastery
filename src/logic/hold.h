#pragma once
// HOW A THING THAT IS NOT A BOOK IS HELD, by its size alone (its collider, mm), so a new thing can never end up in a book's hold: every
// carried key, cup and pillow once lay across two palms as an octavo would. A thing whose collider says too little of it states its own
// (an item's "hold" in the data). Books keep their forms' holds (mm_player.cpp hold_form)
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace mm {

enum HoldKind : uint8_t { HOLD_AUTO = 0, HOLD_SMALL, HOLD_FLAT, HOLD_WIDE };   // one hand; a sheet or a card; two hands, apart

inline HoldKind hold_of_size(int x, int y, int z, bool bulky) {
    int s[3] = { x, y, z };
    std::sort(s, s + 3);
    if (bulky) return HOLD_WIDE;
    if ((s[0] <= 16 && s[1] >= 60) || (s[0] <= 20 && s[1] >= 150)) return HOLD_FLAT;
    return s[1] <= 165 && s[2] <= 400 ? HOLD_SMALL : HOLD_WIDE;
}
inline bool hold_parse(const char* s, uint8_t* out) {
    static const char* const NAMES[] = { "", "small", "flat", "wide" };
    for (int k = 0; k < 4; ++k) if (!std::strcmp(s, NAMES[k])) { *out = uint8_t(k); return true; }
    return false;
}

// WHERE IT SITS ON ITS SOCKET: an offset in metres and a turn in degrees. Its origin is the middle of its foot. The one-handed socket stands
// at the grip, +Y up and -Z away from the eye: a thing as tall as it is long is gripped at its middle, a long thin one near its lower end,
// its length upright. The sheet's socket has the sheet's middle, its face along +Y and its top away from the eye
struct Seat { float x = 0, y = 0, z = 0, rx = 0, ry = 0, rz = 0; };
inline Seat hold_seat(HoldKind kind, float w, float h, float d) {
    Seat s;
    if (kind == HOLD_FLAT) {
        if (h <= w && h <= d) s.y = -h / 2;                                     // lying
        else if (d <= w) { s.rx = -90; s.z = h / 2; }                           // standing, its face along its depth
        else { s.rx = -90; s.ry = 90; s.z = h / 2; }                            // standing edge on
        return s;
    }
    const float along = std::max(w, d);
    if (along <= h * 1.6f || along < 0.08f) { s.y = -h / 2; return s; }
    s.y = along * 0.25f;
    if (d >= w) { s.rx = -90; s.z = -h / 2; }
    else { s.rz = 90; s.x = h / 2; }
    return s;
}

}  // namespace mm
