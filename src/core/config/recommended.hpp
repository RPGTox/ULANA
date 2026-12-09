// "Apply recommended settings" and "Apply recommended prompts".
// Settings: every tuning setting of the game takes its recommended value: the validated
// one, else its default. The user's own choices never change: LLM connection and keys, player name, world,
// languages, game exe, text input mode, hotkeys, devices, volumes, chosen voices, on/off switches (the whole
// Overlay tab, its switches included, is recommended: the game's defaults)
// (kept_by_recommended); nor do the prompts. Prompts: every user override of the game's prompt parts is
// removed, so each part reads its recommended (default) text again; no setting changes.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "core/config/settings_store.hpp"
#include "core/fs/fs.hpp"

namespace ulana {

struct RecommendedChange {
  std::string id;
  std::string name;         // the setting's display name
  std::string current;      // as written in config.ini
  std::string recommended;
  std::string reason;       // the validated reason, or "Default value."
  SettingValue value;       // what will be set
};

// A setting that is the user's own choice: "Apply recommended settings" leaves it as it is.
bool kept_by_recommended(const SettingDefinition& d);

// Settings of `game` whose value differs from its recommended value (empty: everything is already recommended).
std::vector<RecommendedChange> recommended_changes(const SettingsStore& game);
// Sets each listed setting to its recommended value; returns how many changed.
int apply_recommended_settings(SettingsStore& game, const std::vector<RecommendedChange>& changes);

// The user's prompt overrides of a game (user/games/<id>/prompts/*.txt).
std::vector<std::filesystem::path> prompt_overrides(IFileSystem& fs, const std::filesystem::path& user_prompts_dir);
// Removes them; returns how many were removed (errors are skipped and counted out).
int apply_recommended_prompts(IFileSystem& fs, const std::filesystem::path& user_prompts_dir);

}  // namespace ulana
