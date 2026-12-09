// Character matching and resolution.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/characters/character.hpp"
#include "core/engine/requests.hpp"
#include "core/games/profile.hpp"

namespace ulana::characters {

// A game id normalised by the profile's rule (keep after the last separator, lower case, trimmed).
std::string normalize_id(std::string_view id, const IdRule& rule);

// The part of an id compared with the characters list: normalize_id, then its last `len` characters
// (0 = all), leading zeros dropped. "" when nothing is left.
std::string id_tail(std::string_view id, const IdRule& rule, std::size_t len);

// Index of the matching row, in this order: name + ID + race -> name + ID -> name + partial ID + race -> name +
// partial ID -> name + race -> name -> ID; the first step with exactly one candidate wins. "ID" = the
// unique id or the template id matches (on the rule's compare_last tail); "partial ID" = the longest of
// the rule's partial_lengths tails that matches any row. Players whose ids are shared (Skyrim) are
// matched by name + race -> name only. nullopt = no single match.
std::optional<std::size_t> match(const std::vector<CharacterRow>& rows, const engine::CharacterFacts& facts,
                                 const IdRule& rule, bool by_name_only);

// A race as the game sends it, made readable: "[Race <DarkElfRace
// (00013742)>]" -> "Dark Elf", "NordRaceVampire" -> "Nord vampire", "Unknown Race" -> "".
std::string readable_race(std::string_view race);

// "", "radiant", "nan", "none", "either", "unknown" (any case) = no usable race / gender in the list.
bool unclear_value(std::string_view v);
// "male" / "female" / "other" from free text ("m", "Female", "0", "1" accepted), "" when unknown.
std::string normalize_gender(std::string_view v);

// Resolves a character from the game's facts and the list: the list's race, gender
// and voice win; the game fills unclear values; a game race with "vampire" adds it to the list's
// race; {name} in the bio replaced by the in-game name. No match: generic bio flag.
Character resolve(const engine::CharacterFacts& facts, const std::vector<CharacterRow>& rows, const GameProfile& profile,
                  bool is_player);

}  // namespace ulana::characters
