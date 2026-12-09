// Export of a game profile: one .zip with the
// profile as the user sees it - the profile's files with the user's prompt edits, own characters, lore and actions
// merged in - and never voices, settings, memories or secrets. Exception: every overlay
// setting of the game is written into game.json's default_settings.Overlay. Written to user/exports. OS-free; all file access
// through IFileSystem, the archive is built in memory.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "core/clock.hpp"
#include "core/expected.hpp"
#include "core/fs/fs.hpp"
#include "core/games/profile.hpp"
#include "core/games/zip_io.hpp"
#include "core/paths.hpp"

namespace ulana {

inline constexpr std::string_view kProfileManifestName = "ulana_profile.json";
inline constexpr std::string_view kProfileArchiveKind = "ulana-game-profile";
inline constexpr int kProfileArchiveFormat = 1;

// The files of the archive (profile-relative names, sorted, manifest included).
Expected<std::vector<zip::Entry>, std::string> collect_profile_export(IFileSystem& fs, const IClock& clock, const Root& root,
                                                                     const GameProfile& profile, std::string_view ulana_version);
// The archive's bytes, without writing (tests).
Expected<std::string, std::string> build_profile_archive(IFileSystem& fs, const IClock& clock, const Root& root,
                                                         const GameProfile& profile, std::string_view ulana_version);
// Writes user/exports/<id>_<YYYY-MM-DD>_<HH-MM-SS>[_N].zip (local time) (never overwrites an earlier export). The file written, or why not.
Expected<std::filesystem::path, std::string> export_profile(IFileSystem& fs, const IClock& clock, const Root& root,
                                                            const GameProfile& profile, std::string_view ulana_version);

}  // namespace ulana
