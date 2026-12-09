#include "core/manual/personal_characters.hpp"

#include "core/characters/csv_reader.hpp"
#include "core/fs/quarantine.hpp"
#include "core/memory/file_name_rule.hpp"
#include "core/text.hpp"

namespace ulana::manual {

SaveResult save_personal_character(IFileSystem& fs, const IClock& clock, const std::filesystem::path& file,
                                   const PersonalCharacter& c) {
  SaveResult r;
  const std::string name(trim(c.name));
  if (const std::string why = memory::name_refusal(name); !why.empty() || name.empty()) {
    r.message = why.empty() ? std::string("The character has no name.") : why;
    return r;
  }
  characters::CsvTable table;
  table.header = {"name", "race", "gender", "voice"};
  if (auto text = fs.read_text(file)) {
    auto parsed = characters::parse_csv(*text);
    if (!parsed) {
      auto moved = quarantine(fs, clock, file, "personal characters");
      r.message = "Your characters file was damaged" +
                  (moved ? " and was moved to " + to_utf8(moved->filename()) : std::string()) + "; it starts again.";
    } else {
      // Keep every existing row (and column), in the file's own columns.
      table = std::move(*parsed);
      for (const char* col : {"name", "race", "gender", "voice"}) {
        if (!table.column(col)) {
          table.header.push_back(col);
          for (auto& row : table.rows) row.push_back("");
        }
      }
    }
  }
  const auto col = [&](const char* n) { return *table.column(n); };
  std::vector<std::string>* target = nullptr;
  for (auto& row : table.rows)
    if (fold_name(row[col("name")]) == fold_name(name)) target = &row;
  if (!target) {
    table.rows.emplace_back(table.header.size());
    target = &table.rows.back();
  }
  (*target)[col("name")] = name;
  (*target)[col("race")] = std::string(trim(c.race));
  (*target)[col("gender")] = std::string(trim(c.gender));
  (*target)[col("voice")] = std::string(trim(c.voice));
  if (auto w = fs.write_atomic(file, characters::write_csv(table), "personal characters"); !w) {
    r.message = "Could not save " + name + ": " + w.error().detail;
    return r;
  }
  r.ok = true;
  return r;
}

}  // namespace ulana::manual
