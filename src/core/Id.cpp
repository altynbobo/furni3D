#include "Id.h"

#include <cstdint>
#include <cstdio>
#include <random>

namespace f3d {

static std::string format128(uint64_t hi, uint64_t lo, int version) {
    hi = (hi & 0xFFFFFFFFFFFF0FFFULL) | (uint64_t(version) << 12);
    lo = (lo & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
    char buf[40];
    std::snprintf(buf, sizeof buf, "%08x-%04x-%04x-%04x-%012llx",
                  unsigned(hi >> 32), unsigned((hi >> 16) & 0xFFFF), unsigned(hi & 0xFFFF),
                  unsigned(lo >> 48), (unsigned long long)(lo & 0xFFFFFFFFFFFFULL));
    return buf;
}

Id newId() {
    static thread_local std::mt19937_64 rng{std::random_device{}() ^ (uint64_t(std::random_device{}()) << 32)};
    return format128(rng(), rng(), 4);
}

static uint64_t fnv1a(const std::string& s, uint64_t seed) {
    uint64_t h = 1469598103934665603ULL ^ seed;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    // перемешивание (splitmix64), чтобы близкие ключи давали далёкие ID
    h += 0x9E3779B97F4A7C15ULL;
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ULL;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBULL;
    return h ^ (h >> 31);
}

Id derivedId(const Id& ns, const std::string& key) {
    const std::string s = ns + "|" + key;
    return format128(fnv1a(s, 0x51ED270B27C1A3F1ULL), fnv1a(s, 0x2545F4914F6CDD1DULL), 5);
}

bool isValidId(const std::string& s) {
    if (s.size() != 36) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != '-') return false; }
        else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

}  // namespace f3d
