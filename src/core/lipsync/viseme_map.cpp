#include "core/lipsync/viseme_map.hpp"

#include <format>

#include "core/lipsync/lip_timings.hpp"

namespace ulana::lipsync {

namespace {
std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}
}  // namespace

std::string normalize_phone(std::string_view phone) {
  std::string out;
  for (char c : phone) {
    if (c >= '0' && c <= '9') continue;
    out += (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
  }
  return out;
}

Expected<VisemeMap, std::string> VisemeMap::parse(std::string_view tsv) {
  VisemeMap m;
  std::size_t pos = 0, n = 0;
  while (pos < tsv.size()) {
    const auto nl = tsv.find('\n', pos);
    auto line = trim(tsv.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos));
    pos = nl == std::string_view::npos ? tsv.size() : nl + 1;
    ++n;
    if (line.empty() || line.front() == '#') continue;
    const auto tab = line.find('\t');
    if (tab == std::string_view::npos) return unexpected(std::format("visemes.tsv line {}: no tab", n));
    const auto phone = normalize_phone(trim(line.substr(0, tab)));
    const auto cls = std::string(trim(line.substr(tab + 1)));
    if (phone.empty()) return unexpected(std::format("visemes.tsv line {}: no phone", n));
    if (cls != "next" && !is_viseme_class(cls)) return unexpected(std::format("visemes.tsv line {}: unknown class '{}'", n, cls));
    m.map_[phone] = cls;
  }
  if (m.map_.empty()) return unexpected(std::string("visemes.tsv is empty"));
  return m;
}

bool VisemeMap::knows(std::string_view phone) const { return map_.count(normalize_phone(phone)) > 0; }

std::string VisemeMap::classify(std::string_view phone, std::string_view next) const {
  const auto it = map_.find(normalize_phone(phone));
  if (it == map_.end()) return "sil";
  if (it->second != "next") return it->second;
  if (next.empty()) return "sil";
  const auto n = map_.find(normalize_phone(next));
  if (n == map_.end() || n->second == "next") return "sil";
  return n->second;
}

}  // namespace ulana::lipsync
