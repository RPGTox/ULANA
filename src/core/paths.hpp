// Portable root: every path derives from the
// executable's folder and the user folder declared in portable.ini.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "core/expected.hpp"
#include "core/fs/fs.hpp"

namespace ulana {

class Root {
 public:
  Root(std::filesystem::path root, std::filesystem::path user_root);

  const std::filesystem::path& root() const { return root_; }
  const std::filesystem::path& user_root() const { return user_root_; }

  std::filesystem::path logs_dir() const { return user_root_ / "logs"; }
  std::filesystem::path temp_dir() const { return user_root_ / "temp"; }
  std::filesystem::path secrets_dir() const { return user_root_ / "secrets"; }
  std::filesystem::path user_games_dir() const { return user_root_ / "games"; }
  std::filesystem::path user_game_dir(std::string_view game_id) const;
  std::filesystem::path app_ini() const { return user_root_ / "app.ini"; }
  std::filesystem::path imgui_ini() const { return user_root_ / "imgui.ini"; }
  std::filesystem::path profiles_dir() const { return root_ / "games"; }               // shipped game profiles
  std::filesystem::path user_profiles_dir() const { return user_root_ / "profiles"; }  // games made in ULANA or imported
  std::filesystem::path exports_dir() const { return user_root_ / "exports"; }         // exported game profiles (.zip)
  std::filesystem::path fonts_dir() const { return root_ / "fonts"; }

  // Root and user root (transport folders are added by the active game profile).
  WritePolicy write_policy(bool case_insensitive) const;

 private:
  std::filesystem::path root_;
  std::filesystem::path user_root_;
};

// Reads <exe_dir>/portable.ini (optional). Error text names the problem for the message box.
Expected<Root, std::string> resolve_root(IFileSystem& fs, const std::filesystem::path& exe_dir);

}  // namespace ulana
