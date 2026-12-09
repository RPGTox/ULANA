// Switch policy: what a player change does to a running
// conversation, decided after the debounce delay with the last stable character only.
//   - the current player: nothing (a switch and back within the delay changes nothing);
//   - a participant: swap (the old player becomes a participant, the new one stops being one);
//   - someone else, near the conversation: steps in as the player (the old player stays);
//   - someone else, far from it: the conversation ends at once, with no reason.
// Near or far: positions when the game reports them (the new player's distance to the
// conversation against the earshot distance), else the game's hint, else the per-game default.
#pragma once

#include <optional>

#include "core/engine/requests.hpp"

namespace ulana::engine {

enum class SwitchKind { None, Swap, StepIn, Far };

bool switch_is_near(const CharacterFacts& new_player, std::optional<bool> hint, double earshot_m, bool default_near);

// `participant`: whether the new player is a current NPC participant; `is_current_player`: whether
// it already is the player.
SwitchKind decide_switch(bool is_current_player, bool participant, bool near);

}  // namespace ulana::engine
