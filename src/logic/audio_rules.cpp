#include "audio_rules.h"
#include "catalog.h"

namespace mm {

bool AudioCooldowns::allow(uint32_t event, int32_t cooldown_ms, int64_t now_ms) {
    if (cooldown_ms <= 0) return true;
    for (int i = 0; i < n; ++i)
        if (hash[i] == event) {
            if (now_ms - at[i] < cooldown_ms) return false;
            at[i] = now_ms;
            return true;
        }
    int slot = n < CAP ? n++ : 0;
    if (slot == 0 && n == CAP)                      // full: reuse the oldest
        for (int i = 1; i < CAP; ++i) if (at[i] < at[slot]) slot = i;
    hash[slot] = event;
    at[slot] = now_ms;
    return true;
}

void AudioMix::duck(int bus, int gain_milli, int ramp_ms, int hold_ms, int release_ms) {
    if (bus < 0 || bus >= BUSES) return;
    if (timed_left_ms[bus] <= 0.f || gain_milli <= timed_gain[bus]) {
        timed_gain[bus] = gain_milli;
        timed_ramp[bus] = ramp_ms;
    }
    if (float(hold_ms) > timed_left_ms[bus]) timed_left_ms[bus] = float(hold_ms);
    timed_release[bus] = release_ms;
    next_ramp[bus] = ramp_ms;
}

bool AudioMix::state_on(uint32_t name) const {
    for (int i = 0; i < nstate; ++i) if (state[i] == name) return true;
    return false;
}

bool AudioMix::set_state(const AudioCues& cues, uint32_t name, bool on) {
    const AudioMixState* ms = cues.mix_state(name);
    if (!ms) return false;
    for (int i = 0; i < nstate; ++i)
        if (state[i] == name) {
            if (on) return true;
            for (int b = 0; b < BUSES; ++b) if (state_gain[i][b] < 1000) next_ramp[b] = state_release[i];
            --nstate;                                   // keep the rest in order
            for (int j = i; j < nstate; ++j) {
                state[j] = state[j + 1];
                for (int b = 0; b < BUSES; ++b) state_gain[j][b] = state_gain[j + 1][b];
                state_ramp[j] = state_ramp[j + 1];
                state_release[j] = state_release[j + 1];
            }
            return true;
        }
    if (!on || nstate >= STATES) return true;
    state[nstate] = name;
    for (int b = 0; b < BUSES; ++b) {
        state_gain[nstate][b] = ms->gain_milli[b];
        if (ms->gain_milli[b] < 1000) next_ramp[b] = ms->ramp_ms;
    }
    state_ramp[nstate] = ms->ramp_ms;
    state_release[nstate] = ms->release_ms;
    ++nstate;
    return true;
}

int AudioMix::target(int bus) const {
    int g = timed_left_ms[bus] > 0.f ? timed_gain[bus] : 1000;
    for (int i = 0; i < nstate; ++i) if (state_gain[i][bus] < g) g = state_gain[i][bus];
    return g;
}

int AudioMix::update(float dt_ms, AudioMixChange* out) {
    int k = 0;
    for (int b = 0; b < BUSES; ++b) {
        if (timed_left_ms[b] > 0.f && (timed_left_ms[b] -= dt_ms) <= 0.f) {
            timed_left_ms[b] = 0.f;
            timed_gain[b] = 1000;
            next_ramp[b] = timed_release[b] > 0 ? timed_release[b] : 1500;
        }
        const int t = target(b);
        if (t == applied[b]) continue;
        out[k++] = { b, t, next_ramp[b] };
        applied[b] = t;
    }
    return k;
}

AudioLoop* AudioLoops::start(uint32_t event, int entity) {
    for (int i = 0; i < n; ++i) if (loop[i].event == event && loop[i].entity == entity) return nullptr;
    if (n >= CAP) return nullptr;
    loop[n] = AudioLoop{};
    loop[n].event = event;
    loop[n].entity = entity;
    return &loop[n++];
}

int AudioLoops::stop(uint32_t event, int entity, AudioLoop* out, int cap) {
    int k = 0, keep = 0;
    for (int i = 0; i < n; ++i) {
        const bool hit = loop[i].event == event && (entity < 0 || loop[i].entity == entity);
        if (hit && k < cap) { out[k++] = loop[i]; continue; }
        if (hit) continue;
        loop[keep++] = loop[i];
    }
    n = keep;
    return k;
}

bool tone_season_wanted(int season_now, int day_of_season, int days_per_season, int s) {
    if (s == season_now) return true;
    const bool last_day = days_per_season > 0 && day_of_season >= days_per_season - 1;
    return last_day && s == (season_now + 1) % 4;
}

int stems_leave_fade_ms(const AudioCues& cues, const AudioRoomDef* from, const AudioRoomDef* to) {
    const AudioRestoration& r = cues.restoration;
    if (from && to && from->key && to->key && from->key != to->key) return r.wing_change_leave_fade_ms;
    return r.leave_fade_ms;
}

} // namespace mm
