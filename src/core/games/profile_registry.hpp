// Loads games/<id>/game.json. Invalid profiles are skipped with a reason; the client
// keeps running.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/catalog.hpp"
#include "core/fs/fs.hpp"
#include "core/games/profile.hpp"

namespace ulana {

using EnvLookup = std::function<std::optional<std::string>(std::string_view name)>;

class ProfileRegistry {
 public:
  // `games_dir`: the shipped profiles; `user_dir`: the games made in ULANA (user/profiles, may be empty or absent).
  // A user profile whose id is a shipped one replaces it (replaces_shipped).
  static ProfileRegistry load(IFileSystem& fs, const std::filesystem::path& games_dir, const std::filesystem::path& user_dir,
                              std::string_view platform_key, const Catalog& catalog, const EnvLookup& env,
                              std::vector<std::string>* problems);

  const std::vector<GameProfile>& all() const { return profiles_; }
  const GameProfile* find(std::string_view id) const;

 private:
  std::vector<GameProfile> profiles_;
};

// Parses one profile (exposed for tests). Empty optional + `problem` when invalid.
std::optional<GameProfile> parse_game_profile(std::string_view json_text, std::string_view folder_name,
                                              std::string_view platform_key, const Catalog& catalog,
                                              const EnvLookup& env, std::vector<std::string>* warnings,
                                              std::string* problem);

}  // namespace ulana
