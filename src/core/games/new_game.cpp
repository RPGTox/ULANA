#include "core/games/new_game.hpp"

#include <nlohmann/json.hpp>

#include "core/log/log.hpp"
#include "core/manual/name_index.hpp"
#include "core/text.hpp"

namespace ulana {

namespace {
constexpr std::size_t kMaxName = 60;
}

std::string game_id_from_name(std::string_view name) {
  const std::string folded = manual::search_fold(name);  // lower case, accents dropped
  std::string id;
  for (char c : folded) {
    const bool keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    if (keep) id += c;
    else if (!id.empty() && id.back() != '_') id += '_';
  }
  while (!id.empty() && id.back() == '_') id.pop_back();
  return id.empty() ? std::string("game") : id;
}

std::string unique_game_id(IFileSystem& fs, const Root& root, const ProfileRegistry& profiles, const std::string& base) {
  std::string id = base;
  for (int n = 2; profiles.find(id) || fs.exists(root.user_game_dir(id)) || fs.exists(root.user_profiles_dir() / path_from_utf8(id)) ||
                  fs.exists(root.profiles_dir() / path_from_utf8(id));
       ++n)
    id = base + "_" + std::to_string(n);
  return id;
}

Expected<std::string, std::string> create_user_game(IFileSystem& fs, const Root& root, const ProfileRegistry& profiles,
                                                    const NewGame& game) {
  const std::string name(trim(game.name));
  if (name.empty()) return unexpected(std::string("Give the game a name."));
  if (name.size() > kMaxName) return unexpected(std::string("The name is too long (60 characters at most)."));
  for (const auto& p : profiles.all())
    if (manual::search_fold(p.display_name) == manual::search_fold(name))
      return unexpected("A game is already called " + p.display_name + ".");

  // A free id: no profile and no settings folder have it.
  const std::string id = unique_game_id(fs, root, profiles, game_id_from_name(name));

  // Generic's game.json with the new names: same hotkeys, voices and language.
  nlohmann::json j = nlohmann::json::object();
  if (auto text = fs.read_text(root.profiles_dir() / "generic" / "game.json")) {
    j = nlohmann::json::parse(*text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) j = nlohmann::json::object();
  }
  const std::string world = trim(game.world_name).empty() ? "the world of " + name : std::string(trim(game.world_name));
  j["format"] = 1;
  j["id"] = id;
  j["display_name"] = name;
  j["game_name"] = name;
  j["world_name"] = world;
  j.erase("setting_sentence");  // older field
  j.erase("window");    // no window rule: the overlay is attached from the tray, as for Generic
  j.erase("game_mod");  // a game made here has no ULANA game mod

  const auto file = root.user_profiles_dir() / id / "game.json";
  if (auto w = fs.write_atomic(file, j.dump(2) + "\n", "new game"); !w)
    return unexpected("The game could not be saved (" + w.error().detail + ").");
  log::info("profiles", "new game {} ({}) in {}", id, name, to_utf8(file.parent_path()));
  return id;
}

std::string remove_user_game(IFileSystem& fs, const Root& root, const ProfileRegistry& profiles, std::string_view id) {
  const GameProfile* p = profiles.find(id);
  if (!p || !p->user_made) return "Only a game made with \"New game...\" or imported can be removed.";
  // An imported game that replaced a shipped one: only the import goes; what ULANA keeps for the
  // game (user/games/<id>: settings, memories, own characters, voices) stays with the shipped game.
  std::vector<std::filesystem::path> dirs{root.user_profiles_dir() / path_from_utf8(id)};
  if (!p->replaces_shipped) dirs.push_back(root.user_game_dir(id));
  for (const auto& dir : dirs) {
    if (!fs.exists(dir)) continue;
    if (auto r = remove_tree(fs, dir, "remove game"); !r) return "Could not remove " + to_utf8(dir) + " (" + r.error().detail + ").";
  }
  if (p->replaces_shipped) log::info("profiles", "imported game {} ({}) removed: the shipped one is used again", std::string(id), p->display_name);
  else log::info("profiles", "game {} ({}) removed", std::string(id), p->display_name);
  return {};
}

}  // namespace ulana
