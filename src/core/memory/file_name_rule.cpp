#include "core/memory/file_name_rule.hpp"

#include "core/text.hpp"

namespace ulana::memory {

std::string safe_file_name(std::string_view name) {
  std::string s;
  for (char c : trim(name)) {
    const auto u = static_cast<unsigned char>(c);
    if (u < 0x20 || u == 0x7F || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos)
      s += '_';
    else
      s += c;
  }
  while (!s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();
  if (s.empty()) return "_";
  // Reserved device names, also with an extension ("CON.txt").
  const std::string stem = ascii_lower(s.substr(0, s.find('.')));
  static const char* const kReserved[] = {"con", "prn", "aux", "nul"};
  bool reserved = false;
  for (const char* r : kReserved) reserved = reserved || stem == r;
  if (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '1' && stem[3] <= '9')
    reserved = true;
  return reserved ? "_" + s : s;
}

std::string forbidden_in_name(std::string_view name) {
  std::string found;
  for (const char c : name) {
    const bool control = static_cast<unsigned char>(c) < 0x20;
    if (!control && std::string_view("\\/:*?\"<>|").find(c) == std::string_view::npos) continue;
    const char shown = control ? '^' : c;  // control characters are reported once, as '^'
    if (found.find(shown) == std::string::npos) found += shown;
  }
  return found;
}

std::string name_refusal(std::string_view name) {
  const std::string bad = forbidden_in_name(name);
  if (bad.empty()) return {};
  std::string shown;
  for (const char c : bad) shown += (shown.empty() ? "" : " ") + (c == '^' ? std::string("control characters") : std::string(1, c));
  return "The name \"" + std::string(name) + "\" cannot be used: names cannot contain " + shown +
         " (characters not allowed in folder names).";
}

}  // namespace ulana::memory
