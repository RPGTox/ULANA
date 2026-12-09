#include "core/lipsync/ipa_map.hpp"

#include <algorithm>
#include <format>

#include "core/lipsync/viseme_map.hpp"

namespace ulana::lipsync {

namespace {
std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}

// Length of the UTF-8 sequence starting with `c`.
std::size_t utf8_len(unsigned char c) {
  if (c < 0x80) return 1;
  if ((c >> 5) == 0x6) return 2;
  if ((c >> 4) == 0xE) return 3;
  if ((c >> 3) == 0x1E) return 4;
  return 1;
}
char32_t decode(std::string_view s, std::size_t i, std::size_t len) {
  const auto b = [&](std::size_t k) { return static_cast<unsigned char>(s[i + k]); };
  if (len == 1) return b(0);
  if (len == 2) return ((b(0) & 0x1F) << 6) | (b(1) & 0x3F);
  if (len == 3) return ((b(0) & 0x0F) << 12) | ((b(1) & 0x3F) << 6) | (b(2) & 0x3F);
  return ((b(0) & 0x07) << 18) | ((b(1) & 0x3F) << 12) | ((b(2) & 0x3F) << 6) | (b(3) & 0x3F);
}
bool ignored(char32_t c) {
  return c == U'ˈ' || c == U'ˌ' || c == U'ː' || c == U'ˑ' || c == U' ' || c == U'_' || c == U'-' || c == U'\t' ||
         (c >= 0x0300 && c <= 0x036F) ||  // combining diacritics (syllabic, tie, ...)
         c == 0x200D || c == 0x200C;
}
// The IPA string without the ignored symbols.
std::string strip(std::string_view ipa) {
  std::string out;
  for (std::size_t i = 0; i < ipa.size();) {
    const auto len = std::min(utf8_len(static_cast<unsigned char>(ipa[i])), ipa.size() - i);
    if (!ignored(decode(ipa, i, len))) out.append(ipa.substr(i, len));
    i += len;
  }
  return out;
}
}  // namespace

Expected<IpaMap, std::string> IpaMap::parse(std::string_view tsv) {
  IpaMap m;
  std::size_t pos = 0, n = 0;
  while (pos < tsv.size()) {
    const auto nl = tsv.find('\n', pos);
    auto line = trim(tsv.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos));
    pos = nl == std::string_view::npos ? tsv.size() : nl + 1;
    ++n;
    if (line.empty() || line.front() == '#') continue;
    const auto tab = line.find('\t');
    if (tab == std::string_view::npos) return unexpected(std::format("ipa_map.tsv line {}: no tab", n));
    auto key = strip(trim(line.substr(0, tab)));
    std::vector<std::string> phones;
    auto rest = trim(line.substr(tab + 1));
    while (!rest.empty()) {
      const auto sp = rest.find(' ');
      const auto p = normalize_phone(rest.substr(0, sp));
      if (!p.empty()) phones.push_back(p);
      rest = sp == std::string_view::npos ? std::string_view{} : trim(rest.substr(sp + 1));
    }
    if (key.empty() || phones.empty()) return unexpected(std::format("ipa_map.tsv line {}: empty side", n));
    m.entries_.emplace_back(std::move(key), std::move(phones));
  }
  if (m.entries_.empty()) return unexpected(std::string("ipa_map.tsv is empty"));
  std::stable_sort(m.entries_.begin(), m.entries_.end(),
                   [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
  return m;
}

std::vector<std::string> IpaMap::to_model_phones(std::string_view ipa) const {
  const auto s = strip(ipa);
  std::vector<std::string> out;
  for (std::size_t i = 0; i < s.size();) {
    bool found = false;
    for (const auto& [key, phones] : entries_) {
      if (s.compare(i, key.size(), key) == 0) {
        out.insert(out.end(), phones.begin(), phones.end());
        i += key.size();
        found = true;
        break;
      }
    }
    if (!found) return {};
  }
  return out;
}

}  // namespace ulana::lipsync
