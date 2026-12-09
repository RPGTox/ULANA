// Where a game profile's files are (also games made in ULANA and imported games). Shipped
// profiles are in games/<id>/; a game the user made with "New game..." or imported is in user/profiles/<id>/ (ULANA
// only writes in the user folder). Same layout in both: game.json, characters.csv, characters_csv_attribution.txt,
// lore.txt, prompts/, actions/. A profile in user/profiles with a shipped id replaces the shipped one for this user
//, as ProfileRegistry does: a user folder whose game.json is not a JSON object with that id is
// ignored here too, so the files always follow the profile that was loaded. OS-free.
#pragma once

#include <filesystem>
#include <string_view>

#include <nlohmann/json.hpp>

#include "core/fs/fs.hpp"
#include "core/paths.hpp"
#include "core/text.hpp"

namespace ulana {

// True when <dir>/game.json is a JSON object whose "id" is `id` (the registry's first checks).
inline bool profile_folder_has_id(IFileSystem& fs, const std::filesystem::path& dir, std::string_view id) {
  auto text = fs.read_text(dir / "game.json");
  if (!text) return false;
  const auto j = nlohmann::json::parse(*text, nullptr, false);
  return j.is_object() && j.contains("id") && j["id"].is_string() && j["id"].get<std::string>() == id;
}

inline std::filesystem::path profile_dir(IFileSystem& fs, const Root& root, std::string_view id) {
  const auto mine = root.user_profiles_dir() / path_from_utf8(id);
  if (fs.exists(mine / "game.json") && profile_folder_has_id(fs, mine, id)) return mine;
  return root.profiles_dir() / path_from_utf8(id);
}

}  // namespace ulana
