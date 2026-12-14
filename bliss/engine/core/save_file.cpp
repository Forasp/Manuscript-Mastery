#include "save_file.h"
#include "lz.h"
#include <cstring>

namespace bliss {

const char* save_file_error_text(int e) {
    switch (e) {
    case SAVEF_OK: return "";
    case SAVEF_NOT_A_SAVE: return "this is not a save file";
    case SAVEF_DAMAGED: return "this save file is damaged (cut short or corrupted)";
    case SAVEF_NEWER: return "this save was made by a newer version of the game";
    case SAVEF_TOO_LARGE: return "this save file is too large to load";
    case SAVEF_OTHER_GAME: return "this save belongs to a different game";
    default: return "this save cannot be read";
    }
}

u32 crc32_ieee(const u8* p, usize n, u32 crc) {
    static u32 table[256];
    static bool built = false;
    if (!built) {
        for (u32 i = 0; i < 256; ++i) {
            u32 c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        built = true;
    }
    crc = ~crc;
    for (usize i = 0; i < n; ++i) crc = table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

namespace {
void put16(std::vector<u8>& o, u32 v) { o.push_back(u8(v)); o.push_back(u8(v >> 8)); }
void put32(std::vector<u8>& o, u32 v) { for (int k = 0; k < 4; ++k) o.push_back(u8(v >> (8 * k))); }
void put64(std::vector<u8>& o, u64 v) { for (int k = 0; k < 8; ++k) o.push_back(u8(v >> (8 * k))); }
u32 get16(const u8* p) { return u32(p[0]) | (u32(p[1]) << 8); }
u32 get32(const u8* p) { return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24); }
u64 get64(const u8* p) { return u64(get32(p)) | (u64(get32(p + 4)) << 32); }
void put_str(std::vector<u8>& o, const char* s, usize cap) {
    usize n = s ? std::strlen(s) : 0;
    if (n > cap) n = cap;
    put16(o, u32(n));
    for (usize i = 0; i < n; ++i) o.push_back(u8(s[i]));
}
} // namespace

std::vector<u8> save_file_encode(const u8* payload, usize n, const char* game, const char* label, u64 saved_at_ms) {
    std::vector<u8> packed;
    bool pack = false;
    if (n > 64) {
        packed.resize(lz_bound(n));
        const usize pn = lz_compress(payload, n, packed.data(), packed.size());
        if (pn > 0 && pn < n) { packed.resize(pn); pack = true; }
    }
    const u8* body = pack ? packed.data() : payload;
    const usize body_n = pack ? packed.size() : n;
    std::vector<u8> o;
    o.reserve(body_n + 64 + (label ? std::strlen(label) : 0));
    o.push_back('B'); o.push_back('S'); o.push_back('V'); o.push_back('1');
    put16(o, SAVE_FILE_VERSION);
    put16(o, pack ? 1u : 0u);
    put64(o, saved_at_ms);
    put32(o, u32(n));
    put32(o, u32(body_n));
    put_str(o, game, 255);
    put_str(o, label, SAVE_MAX_LABEL);
    o.insert(o.end(), body, body + body_n);
    put32(o, crc32_ieee(o.data(), o.size()));
    return o;
}

int save_file_decode(const u8* f, usize n, SaveFileInfo* info, std::vector<u8>* payload) {
    if (!f || n < 4 || std::memcmp(f, "BSV1", 4) != 0) return SAVEF_NOT_A_SAVE;
    if (n < 24 + 2 + 2 + 4) return SAVEF_DAMAGED;
    // the checksum first: nothing in a damaged file is trusted, its lengths least of all
    if (crc32_ieee(f, n - 4) != get32(f + n - 4)) return SAVEF_DAMAGED;
    SaveFileInfo h;
    h.version = u16(get16(f + 4));
    if (h.version > SAVE_FILE_VERSION) return SAVEF_NEWER;
    if (h.version == 0) return SAVEF_DAMAGED;
    h.packed = (get16(f + 6) & 1u) != 0;
    h.saved_at_ms = get64(f + 8);
    h.raw_len = get32(f + 16);
    h.body_len = get32(f + 20);
    if (h.raw_len > SAVE_MAX_RAW) return SAVEF_TOO_LARGE;
    usize p = 24;
    auto str = [&](std::string& out, usize cap) {
        if (p + 2 > n - 4) return false;
        const usize len = get16(f + p); p += 2;
        if (len > cap || p + len > n - 4) return false;
        out.assign(reinterpret_cast<const char*>(f + p), len); p += len;
        return true;
    };
    if (!str(h.game, 255) || !str(h.label, SAVE_MAX_LABEL)) return SAVEF_DAMAGED;
    if (p + h.body_len != n - 4) return SAVEF_DAMAGED;
    if (!h.packed && h.body_len != h.raw_len) return SAVEF_DAMAGED;
    if (payload) {
        payload->resize(h.raw_len);
        if (h.packed) {
            if (!lz_decompress(f + p, h.body_len, payload->data(), h.raw_len)) { payload->clear(); return SAVEF_DAMAGED; }
        } else if (h.raw_len) {
            std::memcpy(payload->data(), f + p, h.raw_len);
        }
    }
    if (info) *info = h;
    return SAVEF_OK;
}

int save_check_game(const SaveFileInfo& info, const char* game) {
    if (!game || !*game || info.game.empty()) return SAVEF_OK;
    return info.game == game ? SAVEF_OK : SAVEF_OTHER_GAME;
}

} // namespace bliss
