#include "core/memory/remember_queue.hpp"

#include "core/text.hpp"

namespace ulana::memory {

namespace {
char32_t upper_of(char32_t c) {
  if (c >= U'a' && c <= U'z') return c - 32;
  if ((c >= 0xE0 && c <= 0xFE && c != 0xF7)) return c - 0x20;                 // Latin-1
  if (c == 0xFF) return 0x178;
  if (c >= 0x100 && c <= 0x17F && c != 0x130 && c != 0x131 && c != 0x138) {   // Latin Extended-A pairs
    const bool odd_lower = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E);
    if (odd_lower) return (c % 2 == 0) ? c - 1 : c;
    return (c % 2 == 1) ? c - 1 : c;
  }
  if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) return c - 0x20;                 // Greek
  if (c == 0x3AC) return 0x386;                                                // Greek with tonos
  if (c >= 0x3AD && c <= 0x3AF) return c - 0x25;
  if (c == 0x3CC) return 0x38C;
  if (c == 0x3CD || c == 0x3CE) return c - 0x3F;
  if (c >= 0x430 && c <= 0x44F) return c - 0x20;                               // Cyrillic
  if (c >= 0x450 && c <= 0x45F) return c - 0x50;
  return c;
}
}  // namespace

std::string to_upper_utf8(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (std::size_t i = 0; i < text.size();) append_utf8(out, upper_of(decode_utf8(text, i)));
  return out;
}

std::string remember_text(std::string_view text, bool uppercase) {
  const std::string one_line = collapse_whitespace(text);
  return uppercase ? to_upper_utf8(one_line) : one_line;
}

bool remember_now(MemoryStore& store, Summarizer& summarizer, const std::vector<std::string>& names, const std::string& text) {
  if (trim(text).empty()) return false;
  std::vector<std::pair<std::string, std::vector<std::string>>> by_name;
  for (const auto& n : names)
    if (!trim(n).empty()) by_name.emplace_back(std::string(trim(n)), std::vector<std::string>{text});
  if (by_name.empty() || !store.add_entries(by_name)) return false;
  for (const auto& [name, unused] : by_name) {
    auto entries = store.entries(name);
    auto condensed = summarizer.condense_if_needed(entries, name, "the player", "");
    if (condensed != entries) store.replace_entries(name, condensed);
  }
  return true;
}

}  // namespace ulana::memory
