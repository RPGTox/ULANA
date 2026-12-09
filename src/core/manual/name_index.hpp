// Suggestions of the participants panel: every name of the
// game's characters list (shipped and user overrides, personal characters included) and the characters
// already met in the world (memory folders). Matching ignores case and common Latin accents; ranking:
// prefix of the name, then prefix of a word, then anywhere; ties by source (list first) then alphabet.
// Rows with the same name stay together, so the panel can ask which one is meant.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "core/characters/character.hpp"

namespace ulana::manual {

enum class NameSource { List, Met };

struct NameRow {  // one characters-list row behind a name
  std::string unique_id, template_id, race, gender;
};

struct Suggestion {
  std::string name;
  NameSource source = NameSource::List;
  std::vector<NameRow> rows;  // empty for a character only met (no list row)
};

// Lower case without accents (é -> e, ß -> ss...), for matching only.
std::string search_fold(std::string_view s);

class NameIndex {
 public:
  static NameIndex build(const std::vector<characters::CharacterRow>& rows, const std::vector<std::string>& met);

  // Ranked suggestions for what the user typed (empty text: none).
  std::vector<Suggestion> query(std::string_view typed, std::size_t max = 8) const;
  // The entry whose name equals `name` (case-insensitive), nullptr when unknown.
  const Suggestion* find(std::string_view name) const;
  std::size_t size() const { return entries_.size(); }

 private:
  struct Entry {
    Suggestion s;
    std::string folded;                // search_fold(name)
    std::vector<std::size_t> words;    // start offsets of the words in `folded`
  };
  std::vector<Entry> entries_;  // sorted by folded name
};

}  // namespace ulana::manual
