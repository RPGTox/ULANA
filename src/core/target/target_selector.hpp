// Target window picking: profile rules for
// the current platform, largest window of the process at restored size, never a console window.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/games/profile.hpp"
#include "core/target/window.hpp"

namespace ulana {

struct TargetMatch {
  WindowInfo window;
  std::string game_id;
};

class TargetSelector {
 public:
  struct Result {
    std::optional<TargetMatch> match;
    std::vector<std::string> ambiguous_games;  // >1 game matched and none is the active game
  };

  // `target_exe`: remembered manual pick of the active game ([Game] target_exe).
  static Result find(const std::vector<WindowInfo>& all, const std::vector<GameProfile>& profiles,
                     std::string_view active_game, std::string_view target_exe, std::uint32_t self_pid,
                     bool case_insensitive);

  // Windows offered for a manual pick: visible, titled, not console, not tool, not ULANA's own.
  static std::vector<WindowInfo> candidates(const std::vector<WindowInfo>& all, std::uint32_t self_pid);

  static bool matches(const WindowRule& rule, const WindowInfo& w, bool case_insensitive);
};

}  // namespace ulana
