// Prompt parts: every text ULANA sends to the
// model is a part read from a file - user override, else the game profile's, else the generic
// profile's. The catalog below holds ids, groups, descriptions and allowed variables only: no prompt
// text lives in code. A missing part is reported once and reads as empty text.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "core/fs/fs.hpp"
#include "core/prompts/template.hpp"

namespace ulana::prompts {

struct PartDef {
  std::string id;
  std::string group;        // Main prompts, Characters, Memories, Context, Events, Switching, Actions, Spoken
  std::string description;  // shown in the Prompts tab
  std::vector<std::string> variables;  // besides the common ones (game, game_name, world_name, language)
};

// Every prompt part, in display order. Action parts (`action_<id>`) are
// added at run time from the loaded actions.
const std::vector<PartDef>& part_catalog();
const PartDef* find_part(std::string_view id);
// Variables every part accepts.
const std::vector<std::string>& common_variables();
// Allowed variables of a part (its own + the common ones); action parts allow name, player_name, key.
AllowedVars allowed_variables(std::string_view id);

enum class PartSource { User, Profile, Generic, Missing };

class PromptParts {
 public:
  struct Folders {
    std::filesystem::path generic;  // games/generic/prompts
    std::filesystem::path profile;  // games/<id>/prompts (may equal generic)
    std::filesystem::path user;     // user/games/<id>/prompts
  };

  PromptParts(IFileSystem& fs, Folders folders, std::function<void(const std::string&)> notify = nullptr);

  // Game switch: other folders, cache cleared, missing-part notices reset.
  void set_folders(Folders folders);
  // Defaults that come from elsewhere than a part file (each action's prompt, `action_<id>`): used when
  // no file has the part; a user file still overrides them (editable like any part).
  void set_runtime_defaults(std::map<std::string, std::string> defaults);
  // Unsaved text of a part, used before any file (the Prompts tab's preview); nullopt removes it.
  void set_override(std::string_view id, std::optional<std::string> text);

  // Current text of a part (thread-safe; re-read when the file's date changed).
  std::string text(std::string_view id);
  PartSource source(std::string_view id);
  // The text without the user override (profile, else generic): "Reset to default" shows it.
  std::string default_text(std::string_view id);

  // Prompts tab: write / remove the user override (atomic write through IFileSystem).
  bool write_user(std::string_view id, std::string_view text);
  bool reset_to_default(std::string_view id);

 private:
  struct Cached {
    std::filesystem::path path;
    std::filesystem::file_time_type time{};
    PartSource source = PartSource::Missing;
    std::string text;
  };
  Cached load(std::string_view id);
  std::filesystem::path file(const std::filesystem::path& dir, std::string_view id) const;

  IFileSystem& fs_;
  Folders folders_;
  std::function<void(const std::string&)> notify_;
  std::mutex mutex_;
  std::map<std::string, Cached, std::less<>> cache_;
  std::map<std::string, bool, std::less<>> missing_told_;
  std::map<std::string, std::string, std::less<>> runtime_;
  std::map<std::string, std::string, std::less<>> overrides_;
};

}  // namespace ulana::prompts
