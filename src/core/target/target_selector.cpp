#include "core/target/target_selector.hpp"

#include <algorithm>
#include <map>
#include <regex>

#include "core/text.hpp"

namespace ulana {

namespace {
bool eligible(const WindowInfo& w, std::uint32_t self_pid) {
  return !w.is_console && !w.is_tool && w.pid != self_pid && (w.visible || w.minimized);
}

bool same_exe(std::string_view a, std::string_view b, bool ci) { return ci ? iequals_ascii(a, b) : a == b; }
}  // namespace

bool TargetSelector::matches(const WindowRule& rule, const WindowInfo& w, bool ci) {
  const bool exe_ok = std::any_of(rule.exe.begin(), rule.exe.end(), [&](const std::string& e) { return same_exe(e, w.exe_name, ci); });
  if (!exe_ok) return false;
  if (rule.window_class && *rule.window_class != w.class_name) return false;
  if (rule.title_regex) {
    try {
      if (!std::regex_search(w.title, std::regex(*rule.title_regex, std::regex::ECMAScript))) return false;
    } catch (const std::regex_error&) {
      return false;  // invalid pattern in the profile: never matches
    }
  }
  return true;
}

TargetSelector::Result TargetSelector::find(const std::vector<WindowInfo>& all, const std::vector<GameProfile>& profiles,
                                            std::string_view active_game, std::string_view target_exe,
                                            std::uint32_t self_pid, bool ci) {
  std::map<std::string, WindowInfo> best;  // game id -> largest matching window
  auto consider = [&](const std::string& game, const WindowInfo& w) {
    auto it = best.find(game);
    if (it == best.end() || w.restored_rect.area() > it->second.restored_rect.area()) best[game] = w;
  };
  for (const auto& w : all) {
    if (!eligible(w, self_pid)) continue;
    if (!target_exe.empty() && same_exe(target_exe, w.exe_name, ci)) consider(std::string(active_game), w);
    for (const auto& p : profiles) {
      if (p.window && matches(*p.window, w, ci)) consider(p.id, w);
    }
  }
  Result r;
  if (best.empty()) return r;
  if (best.size() == 1) {
    r.match = TargetMatch{best.begin()->second, best.begin()->first};
    return r;
  }
  if (auto it = best.find(std::string(active_game)); it != best.end()) {
    r.match = TargetMatch{it->second, it->first};
    return r;
  }
  for (const auto& [game, w] : best) r.ambiguous_games.push_back(game);
  return r;
}

std::vector<WindowInfo> TargetSelector::candidates(const std::vector<WindowInfo>& all, std::uint32_t self_pid) {
  std::vector<WindowInfo> out;
  for (const auto& w : all) {
    if (w.is_console || w.is_tool || !w.visible || w.title.empty() || w.pid == self_pid) continue;
    out.push_back(w);
  }
  return out;
}

}  // namespace ulana
