// SHA-256 (FIPS 180-4), small self-contained implementation: voice cache keys.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace ulana {

class Sha256 {
 public:
  Sha256();
  void update(std::string_view data);
  std::array<std::uint8_t, 32> finish();

 private:
  void block(const std::uint8_t* p);
  std::array<std::uint32_t, 8> h_;
  std::array<std::uint8_t, 64> buf_{};
  std::uint64_t total_ = 0;
  std::size_t used_ = 0;
};

std::array<std::uint8_t, 32> sha256(std::string_view data);
// Lower-case hex of the digest, cut to `hex_chars` (64 = full).
std::string sha256_hex(std::string_view data, std::size_t hex_chars = 64);
std::string to_hex(const std::uint8_t* bytes, std::size_t n);

}  // namespace ulana
