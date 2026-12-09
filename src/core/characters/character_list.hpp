// A game's characters list: games/<id>/characters.csv, then the override folders in
// priority order (profile, game mod, user: the last applied wins). An override row matching
// exactly one row replaces its non-empty fields; otherwise it adds a row. Files are checked for
// changes before each use (hot reload). Matching and character resolution: matcher.hpp.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "core/characters/character.hpp"
#include "core/fs/fs.hpp"
#include "core/games/profile.hpp"

namespace ulana::characters {

class CharacterList {
 public:
  struct Sources {
    std::filesystem::path list;                          // games/<id>/characters.csv (may be absent)
    std::vector<std::filesystem::path> override_dirs;    // applied in this order (later wins)
  };

  CharacterList(IFileSystem& fs, IdRule id_rule, std::function<void(const std::string&)> warn = nullptr);

  void set_sources(Sources s, IdRule id_rule);
  // Re-reads when a file changed (cheap stat of each file otherwise). True when reloaded.
  bool refresh();
  const std::vector<CharacterRow>& rows();  // refreshes first
  std::vector<std::string> names();         // for the conversation panel suggestions

  const IdRule& id_rule() const { return id_rule_; }

 private:
  void load();
  std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> snapshot();

  IFileSystem& fs_;
  IdRule id_rule_;
  std::function<void(const std::string&)> warn_;
  Sources sources_;
  std::mutex mu_;
  std::vector<CharacterRow> rows_;
  std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> stamps_;
  bool loaded_ = false;
};

// Rows of one CSV text (unknown columns -> extra).
std::vector<CharacterRow> rows_from_csv(std::string_view text, std::string* error = nullptr);
// Rows of one JSON override (an object or a list of objects with the same keys).
std::vector<CharacterRow> rows_from_json(std::string_view text, std::string* error = nullptr);

// Export: rows back to CSV text. Columns: `column_order` first (lower-case keys, e.g. the
// profile's header), then the known columns that are not in it and that some row uses, then
// the other (extra) columns some row uses, sorted. LF line endings, no BOM, RFC 4180 quoting.
std::string rows_to_csv(const std::vector<CharacterRow>& rows, const std::vector<std::string>& column_order);
// Lower-case column keys of a CSV text's header (empty when it has none).
std::vector<std::string> csv_column_keys(std::string_view csv_text);

}  // namespace ulana::characters
