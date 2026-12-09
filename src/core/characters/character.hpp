// Characters: rows of a game's characters list
// (+ overrides), and the resolved character the engine works with.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ulana::characters {

// One row of characters.csv (or an override).
struct CharacterRow {
  std::string name, unique_id, template_id, race, gender, voice, bio;
  std::map<std::string, std::string> extra;  // other columns -> {csv_<column>}
};

// A character as the engine sees it.
struct Character {
  std::string key;        // stable in-engine key: normalised unique id, else folded name
  std::string name;       // display name; numbered for duplicates ("Goblin 2")
  std::string base_name;  // without the number: memory folder key
  std::string unique_id;  // normalised (profile id rule)
  std::string template_id;
  std::string race;       // list first, the game fills empty / unclear values
  std::string gender;     // "male", "female", "other" or "" (never crashes)
  std::string bio;        // list bio with {name} replaced; empty when generic_bio
  bool generic_bio = false;  // not in the list: the generic_bio part is used
  std::string voice;  // the list's voice column
  std::string voice_hint;
  std::optional<double> distance_m;
  std::map<std::string, std::string> csv_extra;
  bool matched = false;  // found in the characters list or the overrides
};

}  // namespace ulana::characters
