#include "core/paths.hpp"

#include "core/config/ini_codec.hpp"
#include "core/text.hpp"

namespace ulana {

Root::Root(std::filesystem::path root, std::filesystem::path user_root)
    : root_(WritePolicy::normalize(root)), user_root_(WritePolicy::normalize(user_root)) {}

std::filesystem::path Root::user_game_dir(std::string_view game_id) const {
  return user_games_dir() / path_from_utf8(game_id);
}

WritePolicy Root::write_policy(bool case_insensitive) const { return WritePolicy({root_, user_root_}, case_insensitive); }

Expected<Root, std::string> resolve_root(IFileSystem& fs, const std::filesystem::path& exe_dir) {
  const auto root = WritePolicy::normalize(exe_dir);
  std::filesystem::path user = root / "user";
  const auto ini_path = root / "portable.ini";
  auto text = fs.read_text(ini_path);
  if (text) {
    auto doc = parse_ini(*text);
    if (!doc) {
      return unexpected(std::string("portable.ini cannot be read (line ") + std::to_string(doc.error().line) +
                        "): " + doc.error().reason);
    }
    if (auto v = doc->get("Portable", "user_folder"); v && !trim(*v).empty()) {
      const auto p = path_from_utf8(trim(*v));
      user = p.is_absolute() ? p : root / p;
    }
  } else if (text.error().code != FsError::Code::NotFound) {
    return unexpected("portable.ini cannot be read: " + text.error().detail);
  }
  return Root(root, user);
}

}  // namespace ulana
