#include "core/llm/line_guard.hpp"

#include "core/text.hpp"

namespace ulana::llm {

std::vector<std::string> player_stop_strings(const std::string& player_name) {
  std::vector<std::string> out;
  const std::string name(trim(player_name));
  if (name.empty()) return out;
  out.push_back(name + ":");
  if (const auto sp = name.find(' '); sp != std::string::npos && sp >= 3) out.push_back(name.substr(0, sp) + ":");
  return out;
}

}  // namespace ulana::llm
