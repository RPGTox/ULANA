#include "core/models/numerics.hpp"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>

namespace ulana::models {

float bf16_to_f32(std::uint16_t v) { return std::bit_cast<float>(static_cast<std::uint32_t>(v) << 16); }

float f16_to_f32(std::uint16_t h) {
  const std::uint32_t sign = (static_cast<std::uint32_t>(h) & 0x8000u) << 16;
  const std::uint32_t exp = (h >> 10) & 0x1F;
  std::uint32_t mant = h & 0x3FF;
  std::uint32_t bits;
  if (exp == 0) {
    if (mant == 0) {
      bits = sign;
    } else {  // subnormal: normalise
      int e = -1;
      do {
        ++e;
        mant <<= 1;
      } while ((mant & 0x400) == 0);
      mant &= 0x3FF;
      bits = sign | static_cast<std::uint32_t>(127 - 15 - e) << 23 | mant << 13;
    }
  } else if (exp == 31) {
    bits = sign | 0x7F800000u | mant << 13;
  } else {
    bits = sign | (exp + 127 - 15) << 23 | mant << 13;
  }
  return std::bit_cast<float>(bits);
}

std::uint16_t f32_to_f16(float f) {
  const std::uint32_t x = std::bit_cast<std::uint32_t>(f);
  const std::uint16_t sign = static_cast<std::uint16_t>((x >> 16) & 0x8000u);
  const std::uint32_t abs = x & 0x7FFFFFFFu;
  if (abs >= 0x7F800000u) {  // inf / nan
    return static_cast<std::uint16_t>(sign | 0x7C00u | (abs > 0x7F800000u ? 0x200u | ((abs >> 13) & 0x3FFu) : 0u));
  }
  if (abs >= 0x477FF000u) return static_cast<std::uint16_t>(sign | 0x7C00u);  // rounds to infinity (>= 65520)
  if (abs < 0x38800000u) {  // below the smallest normal half: subnormal or zero, round half to even
    if (abs < 0x33000000u) return sign;  // < 2^-25: rounds to zero (2^-25 itself is a tie with 0, even = 0)
    const std::uint32_t exp = abs >> 23;
    const std::uint32_t mant = (abs & 0x7FFFFFu) | 0x800000u;
    const std::uint32_t shift = 126 - exp;  // value = mant * 2^(exp-150); half subnormal unit = 2^-24
    const std::uint32_t q = mant >> shift;
    const std::uint32_t rem = mant & ((1u << shift) - 1);
    const std::uint32_t halfway = 1u << (shift - 1);
    std::uint32_t r = q;
    if (rem > halfway || (rem == halfway && (q & 1))) ++r;
    return static_cast<std::uint16_t>(sign | r);
  }
  // Normal: rebias, round the 13 dropped bits half to even (a carry into the exponent is correct).
  std::uint32_t h = ((abs >> 13) - ((127 - 15) << 10));
  const std::uint32_t rem = abs & 0x1FFFu;
  if (rem > 0x1000u || (rem == 0x1000u && (h & 1))) ++h;
  return static_cast<std::uint16_t>(sign | h);
}

float ort_int8_scale(std::span<const float> w) {
  float rmin = 0.0f, rmax = 0.0f;
  for (float v : w) {
    rmin = std::min(rmin, v);
    rmax = std::max(rmax, v);
  }
  const float absmax = std::max(std::fabs(rmin), std::fabs(rmax));
  const double scale = (static_cast<double>(absmax) - static_cast<double>(-absmax)) / 254.0;
  if (scale < static_cast<double>(FLT_MIN)) return 1.0f;
  return static_cast<float>(scale);
}

void ort_int8_quantize(std::span<const float> w, float scale, std::span<std::int8_t> out) {
  for (std::size_t i = 0; i < w.size(); ++i) {
    float q = std::nearbyint(w[i] / scale);  // default rounding: to nearest, ties to even (numpy round)
    q = std::clamp(q, -128.0f, 127.0f);
    out[i] = static_cast<std::int8_t>(q);
  }
}

std::vector<std::uint8_t> quantize_q8_0(std::span<const float> x) {
  constexpr std::size_t kBlock = 32;
  const std::size_t blocks = x.size() / kBlock;
  std::vector<std::uint8_t> out(blocks * (2 + kBlock));
  for (std::size_t b = 0; b < blocks; ++b) {
    const float* p = x.data() + b * kBlock;
    float amax = 0.0f;
    for (std::size_t i = 0; i < kBlock; ++i) amax = std::max(amax, std::fabs(p[i]));
    const float d = amax / 127.0f;
    std::uint8_t* o = out.data() + b * (2 + kBlock);
    const std::uint16_t dh = f32_to_f16(d);
    o[0] = static_cast<std::uint8_t>(dh & 0xFF);
    o[1] = static_cast<std::uint8_t>(dh >> 8);
    // gguf-py: id = 1 / d (0 when d == 0), q = np_roundf(x * id) - round half away from zero, like std::round.
    const float id = d == 0.0f ? 0.0f : 1.0f / d;
    for (std::size_t i = 0; i < kBlock; ++i) {
      const float r = std::round(p[i] * id);
      o[2 + i] = static_cast<std::uint8_t>(static_cast<std::int8_t>(std::clamp(r, -128.0f, 127.0f)));
    }
  }
  return out;
}

std::vector<float> transpose2d(std::span<const float> src, std::size_t rows, std::size_t cols) {
  std::vector<float> out(rows * cols);
  for (std::size_t r = 0; r < rows; ++r)
    for (std::size_t c = 0; c < cols; ++c) out[c * rows + r] = src[r * cols + c];
  return out;
}

}  // namespace ulana::models
