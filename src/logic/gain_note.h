#pragma once
// THE "+1" BESIDE A COUNTER: what a resource has gained or lost just now, read from its balance alone, so it can never say
// anything the counter does not. Changes close together add up in place and start the fade again; a change the other way starts
// a new sum. Presentation only
#include <cstdint>

namespace mm {

struct GainNote {
    static constexpr float HOLD_MS = 700.f, LIFE_MS = 1600.f;   // full, then fading to nothing
    int32_t last = 0, sum = 0;
    float age_ms = 0.f;
    bool known = false;

    void forget() { *this = GainNote{}; }                       // another world: its first balance is no gain
    void step(int32_t balance, float dt_ms) {
        if (!known) { known = true; last = balance; return; }
        const int64_t d = int64_t(balance) - last;
        last = balance;
        if (d) {
            sum = ((d > 0) == (sum > 0) && sum) ? int32_t(sum + d) : int32_t(d);
            age_ms = 0.f;
        } else if (sum && (age_ms += dt_ms) >= LIFE_MS) sum = 0;
    }
    float alpha() const { return !sum ? 0.f : age_ms <= HOLD_MS ? 1.f : 1.f - (age_ms - HOLD_MS) / (LIFE_MS - HOLD_MS); }
    float drift() const { const float t = age_ms / LIFE_MS; return t * (2.f - t); }   // 0 at first, 1 as it goes
};

}  // namespace mm
