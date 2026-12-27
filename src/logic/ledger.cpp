#include "ledger.h"

#include <cstdio>
#include <cstring>

namespace mm {

bool Amounts::add(int k, int32_t a) {
    if (k < 0 || k >= LEDGER_KEYS) return false;
    for (int i = 0; i < n; ++i)
        if (key[i] == k) {
            const int64_t s = int64_t(amount[i]) + a;
            amount[i] = int32_t(s > LEDGER_MAX ? LEDGER_MAX : (s < -LEDGER_MAX ? -LEDGER_MAX : s));
            return true;
        }
    if (n >= CAP) return false;
    key[n] = int8_t(k);
    amount[n] = a;
    ++n;
    return true;
}

void ledger_default_names(LedgerNames& n) {
    std::memset(&n, 0, sizeof(n));
    std::snprintf(n.name[LK_ASPECT0], sizeof(n.name[0]), "wahyu");
    // (key 14 was chalk: cut, 2026-12-26. Its key stays, unnamed, so the keys after it and every older save keep their places)
    static const char* const CONS[9] = { "candle", "lamp_oil", "ink", "binding_thread", "wax", "salt", "", "paste", "leather" };
    for (int i = 0; i < 9; ++i) std::snprintf(n.name[LK_CONSUMABLE0 + i], sizeof(n.name[0]), "%s", CONS[i]);
    std::snprintf(n.name[LK_RENOWN], sizeof(n.name[0]), "renown");
    n.aspects = 1;
    n.consumables = 7;
}

int ledger_key(const LedgerNames& n, const char* name) {
    if (!name || !*name) return LK_NONE;
    if (!std::strcmp(name, "$lore")) return LK_ASPECT0;      // "the lore currency", whatever the economy names it
    for (int k = 0; k < LEDGER_KEYS; ++k)
        if (n.name[k][0] && !std::strcmp(n.name[k], name)) return k;
    return LK_NONE;
}

int32_t ledger_get(const Ledger& l, int key) { return (key >= 0 && key < LEDGER_KEYS) ? l.v[key] : 0; }

void ledger_earn(Ledger& l, int key, int32_t amount) {
    if (key < 0 || key >= LEDGER_KEYS || amount <= 0) return;
    const int64_t s = int64_t(l.v[key]) + amount;
    l.v[key] = int32_t(s > LEDGER_MAX ? LEDGER_MAX : s);
}

void ledger_earn_all(Ledger& l, const Amounts& a) {
    for (int i = 0; i < a.n; ++i) ledger_earn(l, a.key[i], a.amount[i]);
}

bool ledger_can_afford(const Ledger& l, const Amounts& cost) {
    for (int i = 0; i < cost.n; ++i) {
        if (cost.amount[i] <= 0) continue;
        if (ledger_get(l, cost.key[i]) < cost.amount[i]) return false;
    }
    return true;
}

bool ledger_spend(Ledger& l, const Amounts& cost) {
    if (!ledger_can_afford(l, cost)) return false;
    for (int i = 0; i < cost.n; ++i)
        if (cost.amount[i] > 0) l.v[cost.key[i]] -= cost.amount[i];
    return true;
}

int32_t ledger_scaled(int32_t base, int32_t scale_milli) {
    if (base <= 0 || scale_milli <= 0) return 0;
    return int32_t(int64_t(base) * scale_milli / 1000);
}

} // namespace mm
