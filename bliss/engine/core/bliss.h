// Bliss Engine — common definitions.
// Rules: no exceptions, no RTTI, no STL containers in sim-hot code.
#pragma once

#include <cstdint>
#include <cstddef>
#include <cstring>

#define BLISS_VERSION_MAJOR 0
#define BLISS_VERSION_MINOR 1

// How many component types a BUILD can register (every game compiled into it
// registers at boot). Set by CMake (BLISS_MAX_COMPONENT_TYPES cache variable);
// a build that compiles another game in raises it there.
#ifndef BLISS_MAX_COMPONENT_TYPES
#define BLISS_MAX_COMPONENT_TYPES 64
#endif

// ---- Assertions -------------------------------------------------------------
// Loud in dev, compiled out in release (BLISS_RELEASE).
#ifndef BLISS_RELEASE
void bliss_assert_fail(const char* expr, const char* file, int line);
#define BLISS_ASSERT(expr) \
    do { if (!(expr)) bliss_assert_fail(#expr, __FILE__, __LINE__); } while (0)
#else
#define BLISS_ASSERT(expr) ((void)0)
#endif

namespace bliss {

using u8  = uint8_t;   using i8  = int8_t;
using u16 = uint16_t;  using i16 = int16_t;
using u32 = uint32_t;  using i32 = int32_t;
using u64 = uint64_t;  using i64 = int64_t;
using usize = size_t;

inline constexpr usize KB = 1024;
inline constexpr usize MB = 1024 * KB;

inline usize align_up(usize v, usize a) { return (v + (a - 1)) & ~(a - 1); }

// ---- Handles ----------------------------------------------------------------
// 32-bit generational handle: 16-bit index, 16-bit generation.
// Serializable, catches use-after-free, enables asset-heap eviction.
struct Handle {
    u32 value = 0;
    static Handle make(u16 index, u16 gen) { return { (u32(gen) << 16) | index }; }
    u16 index() const { return u16(value & 0xFFFF); }
    u16 gen()   const { return u16(value >> 16); }
    bool is_null() const { return value == 0; }
    bool operator==(const Handle& o) const { return value == o.value; }
};

} // namespace bliss
