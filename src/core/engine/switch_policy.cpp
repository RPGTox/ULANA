#include "core/engine/switch_policy.hpp"

namespace ulana::engine {

bool switch_is_near(const CharacterFacts& new_player, std::optional<bool> hint, double earshot_m, bool default_near) {
  if (new_player.distance_m) return *new_player.distance_m <= earshot_m;  // positions first
  if (hint) return *hint;                                                 // then the game's hint
  return default_near;                                                    // then the per-game default
}

SwitchKind decide_switch(bool is_current_player, bool participant, bool near) {
  if (is_current_player) return SwitchKind::None;
  if (participant) return SwitchKind::Swap;
  return near ? SwitchKind::StepIn : SwitchKind::Far;
}

}  // namespace ulana::engine
