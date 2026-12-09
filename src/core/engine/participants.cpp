#include "core/engine/participants.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace ulana::engine {

std::optional<std::size_t> find_character(const std::vector<characters::Character>& present, const std::string& who,
                                          const std::string& normalized_id) {
  if (!normalized_id.empty())
    for (std::size_t i = 0; i < present.size(); ++i)
      if (present[i].unique_id == normalized_id) return i;
  const std::string f = fold_name(trim(who));
  if (f.empty()) return std::nullopt;
  for (std::size_t i = 0; i < present.size(); ++i)
    if (fold_name(present[i].name) == f) return i;
  std::optional<std::size_t> found;
  for (std::size_t i = 0; i < present.size(); ++i) {
    if (fold_name(present[i].base_name) != f) continue;
    if (found) return std::nullopt;  // "Goblin" with two goblins: ambiguous
    found = i;
  }
  return found;
}

}  // namespace ulana::engine
