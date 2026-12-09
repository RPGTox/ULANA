// FNV-1a 64-bit hash: the seed of a designed voice comes from its name, the same
// on every machine, compiler and standard library (never std::hash).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace ulana {

constexpr std::uint64_t fnv1a64(std::string_view s) {
  std::uint64_t h = 0xcbf29ce484222325ull;
  for (char c : s) {
    h ^= static_cast<std::uint8_t>(c);
    h *= 0x100000001b3ull;
  }
  return h;
}

inline std::string hex64(std::uint64_t v) {
  static constexpr char digits[] = "0123456789abcdef";
  std::string out(16, '0');
  for (int i = 15; i >= 0; --i) {
    out[static_cast<std::size_t>(i)] = digits[v & 15];
    v >>= 4;
  }
  return out;
}

}  // namespace ulana
