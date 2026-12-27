// THE ECONOMY LEDGER (PLAN §4.5): the lore currency, consumables and library renown.
//
// One key space so every cost, reward and condition names an amount the same way:
//   keys 0..7   the lore currency's facets ("wahyu" by default; PLAN leaves one-vs-facets open,
//               so up to eight are supported and the data names them)
//   keys 8..19  consumables (candle, lamp oil, ink, binding thread, wax, salt, -, paste, ...: the data names them; key 14 was
//               chalk, cut 2026-12-26 and left unnamed, so later keys and older saves keep their places)
//   key  16     renown
// Integers, saturating, never negative. A spend is all-or-nothing.
#pragma once

#include <cstdint>

namespace mm {

enum : int { LEDGER_ASPECTS = 8, LEDGER_CONSUMABLES = 12, LEDGER_KEYS = 21,
             LK_ASPECT0 = 0, LK_CONSUMABLE0 = 8, LK_RENOWN = 20, LK_NONE = -1 };
inline constexpr int32_t LEDGER_MAX = 1000000000;

struct Ledger {
    int32_t v[LEDGER_KEYS] = {};
};

// A bundle of (key, amount) pairs: a cost or a reward.
struct Amounts {
    static constexpr int CAP = 8;
    int8_t key[CAP] = {};
    int32_t amount[CAP] = {};
    int n = 0;
    bool add(int k, int32_t a);       // merges a repeated key; false when full or bad key
};

// The names the data uses for each key. Defaults are the PLAN's: aspect "wahyu"; the seven
// consumables; "renown". A data file may rename or add aspect facets (ledger_set_names).
struct LedgerNames {
    char name[LEDGER_KEYS][24] = {};
    int aspects = 1, consumables = 7;
};
void ledger_default_names(LedgerNames& n);
int ledger_key(const LedgerNames& n, const char* name);   // LK_NONE when unknown

int32_t ledger_get(const Ledger& l, int key);
void ledger_earn(Ledger& l, int key, int32_t amount);          // saturating; negative ignored
void ledger_earn_all(Ledger& l, const Amounts& a);
bool ledger_can_afford(const Ledger& l, const Amounts& cost);
bool ledger_spend(Ledger& l, const Amounts& cost);             // all or nothing

// A yield scaled for how it was earned (PLAN §4.11: wrong guesses yield less). Milli scale:
// 1000 = full, 250 = a quarter. Rounds down, never below zero.
int32_t ledger_scaled(int32_t base, int32_t scale_milli);

} // namespace mm
