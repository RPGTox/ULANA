#include "core/prompts/token_estimate.hpp"

#include <cmath>

namespace ulana::prompts {

std::size_t utf8_length(std::string_view text) {
  std::size_t n = 0;
  for (unsigned char c : text)
    if ((c & 0xC0) != 0x80) ++n;  // count lead bytes only
  return n;
}

int TokenCounter::estimate(std::string_view text) const {
  return static_cast<int>(std::ceil(static_cast<double>(utf8_length(text)) / ratio_));
}

int TokenCounter::count(const std::string& text) const {
  if (exact_) {
    if (auto n = exact_(text)) return *n;
  }
  return estimate(text);
}

}  // namespace ulana::prompts
