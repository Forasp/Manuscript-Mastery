#pragma once
// HOW A THING THAT IS NOT A BOOK IS HELD, by its size alone (its collider, mm), so a new thing can never end up in a book's hold: every
// carried key, cup and pillow once lay across two palms as an octavo would. A thing whose collider says too little of it states its own
// (an item's "hold" in the data). Books keep their forms' holds (mm_player.cpp hold_form)
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace mm {

enum HoldKind : uint8_t { HOLD_AUTO = 0, HOLD_THIN, HOLD_SMALL, HOLD_FIST, HOLD_FLAT, HOLD_WIDE, HOLD_KINDS };
// pinched (a key); in the cupped palm (a cup); the hand closed round it (a candle); a sheet or a card; two open hands, apart (a pillow)
inline constexpr const char* HOLD_NAMES[HOLD_KINDS] = { "", "thin", "small", "fist", "flat", "wide" };

inline HoldKind hold_of_size(int x, int y, int z, bool bulky) {
    int s[3] = { x, y, z };
    std::sort(s, s + 3);
    if (bulky) return HOLD_WIDE;
    if ((s[0] <= 16 && s[1] >= 60) || (s[0] <= 20 && s[1] >= 150)) return HOLD_FLAT;
    if (s[1] > 165 || s[2] > 400) return HOLD_WIDE;
    if (s[0] <= 45 && s[1] <= 60) return HOLD_THIN;
    return s[2] >= 160 && s[2] * 10 >= s[1] * 15 ? HOLD_FIST : HOLD_SMALL;      // (tall or long for its girth)
}
inline bool hold_parse(const char* s, uint8_t* out) {
    for (int k = 0; k < HOLD_KINDS; ++k) if (!std::strcmp(s, HOLD_NAMES[k])) { *out = uint8_t(k); return true; }
    return false;
}

// WHERE IT SITS ON ITS SOCKET: an offset in metres and a turn in degrees, for a thing w x h x d whose origin is the middle of its foot.
// The one-handed sockets: +Y up, -Z away from the eye. Thin: its near end in the fingers, the rest of it running away; small: its foot in
// the palm; fist: the bar or the neck through the hand along +Y. The sheet's socket has the sheet's middle, its face toward the eye along +Y, its top up the view along +Z
struct Seat { float x = 0, y = 0, z = 0, rx = 0, ry = 0, rz = 0; };
inline Seat hold_seat(HoldKind kind, float w, float h, float d) {
    Seat s;
    const float along = std::max(w, d);
    switch (kind) {
    case HOLD_FLAT:
        if (h <= w && h <= d) s.y = -h / 2;                                     // lying
        else if (d <= w) { s.rx = 90; s.z = -h / 2; }                           // standing, its face along its depth
        else { s.rx = 90; s.rz = 90; s.z = -h / 2; }                            // standing edge on
        break;
    case HOLD_THIN:
        if (h > along) { s.rx = -90; s.z = 0; }                                 // standing: laid over, its foot in the fingers
        else { s.y = -h / 2; s.z = -along / 2; if (w > d) s.ry = 90; }
        break;
    case HOLD_FIST:
        if (h >= along) s.y = -h * 0.6f;                                        // by its neck
        else if (d >= w) { s.rx = -90; s.z = -h / 2; s.y = along * 0.2f; }
        else { s.rz = 90; s.x = h / 2; s.y = along * 0.2f; }
        break;
    default: break;                                                             // (its foot on the socket)
    }
    return s;
}

}  // namespace mm
