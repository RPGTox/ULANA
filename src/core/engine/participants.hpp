// Participants helpers. Duplicate names are refused by the conversation (no numbering); a request names a
// character by unique id or by name.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/characters/character.hpp"

namespace ulana::engine {

// Index of the character `who` names: its unique id (normalised), its display name, or its base
// name when only one character has it (case-insensitive). nullopt when none or ambiguous.
std::optional<std::size_t> find_character(const std::vector<characters::Character>& present, const std::string& who,
                                          const std::string& normalized_id);

}  // namespace ulana::engine
