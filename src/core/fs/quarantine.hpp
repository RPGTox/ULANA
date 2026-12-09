// Quarantine of corrupt files: a damaged file is renamed
// <stem>.corrupt-YYYYMMDD-HHMMSS<ext>, never deleted or overwritten.
#pragma once

#include <filesystem>
#include <string_view>

#include "core/clock.hpp"
#include "core/fs/fs.hpp"

namespace ulana {

std::filesystem::path quarantine_name(const std::filesystem::path& file, const LocalTime& t, int attempt = 1);

// Renames `file` to its quarantine name (adding -2, -3... if that name is taken) and returns it.
FsResult<std::filesystem::path> quarantine(IFileSystem& fs, const IClock& clock, const std::filesystem::path& file,
                                           std::string_view caller);

}  // namespace ulana
