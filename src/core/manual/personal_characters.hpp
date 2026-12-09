// Personal characters: characters the user created in
// manual mode, saved to user/games/<id>/character_overrides/manual.csv with the override columns (name, race,
// gender, voice). The characters list reads that folder as the user's overrides, so a saved
// character is suggested, matched and voiced like any other. One row per name (case-insensitive); written
// atomically; a damaged file is quarantined, never overwritten.
#pragma once

#include <filesystem>
#include <string>

#include "core/clock.hpp"
#include "core/expected.hpp"
#include "core/fs/fs.hpp"
#include "core/manual/manual_panel.hpp"

namespace ulana::manual {

struct SaveResult {
  bool ok = false;
  std::string message;  // what went wrong, or that a damaged file was moved aside
};

SaveResult save_personal_character(IFileSystem& fs, const IClock& clock, const std::filesystem::path& file,
                                   const PersonalCharacter& c);

}  // namespace ulana::manual
