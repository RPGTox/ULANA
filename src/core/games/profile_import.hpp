// Installing a checked profile archive: unpacked into user/temp/import_<n>/, then moved into user/profiles/<id>/ by
// one rename (the previous profile set aside first and put back if the swap fails), so the game list never sees a
// half profile. Never touches user/games/<id> nor the shipped games/. OS-free.
#pragma once

#include <string>
#include <string_view>

#include "core/expected.hpp"
#include "core/fs/fs.hpp"
#include "core/games/profile_archive.hpp"
#include "core/games/profile_registry.hpp"
#include "core/paths.hpp"

namespace ulana {

// Confirm: a new id or a shipped one (replaced for this user). Replace / KeepBoth: the user's own game with that id.
enum class ImportChoice { Confirm, Replace, KeepBoth };

struct ImportResult {
  std::string id;            // installed under
  std::string display_name;  // " (2)" added for keep both
};

// `zip_bytes` must be the archive `checked` was made from. Every file is decompressed again with its declared size as
// the cap (a damaged entry fails the install cleanly).
Expected<ImportResult, std::string> install_profile_archive(IFileSystem& fs, const Root& root, const ProfileRegistry& profiles,
                                                            std::string_view zip_bytes, const ArchiveInspection& checked,
                                                            ImportChoice choice, ArchiveLimits limits = {});

// Start-up: removes user/temp/import_* left by a crash during an install (logged).
void clean_import_leftovers(IFileSystem& fs, const Root& root);

}  // namespace ulana
