#include "core/fs/quarantine.hpp"

#include <format>

#include "core/text.hpp"

namespace ulana {

std::filesystem::path quarantine_name(const std::filesystem::path& file, const LocalTime& t, int attempt) {
  std::string name = to_utf8(file.stem());
  name += std::format(".corrupt-{:04}{:02}{:02}-{:02}{:02}{:02}", t.year, t.month, t.day, t.hour, t.minute, t.second);
  if (attempt > 1) name += std::format("-{}", attempt);
  name += to_utf8(file.extension());
  return file.parent_path() / path_from_utf8(name);
}

FsResult<std::filesystem::path> quarantine(IFileSystem& fs, const IClock& clock, const std::filesystem::path& file,
                                           std::string_view caller) {
  const LocalTime now = clock.local_now();
  for (int attempt = 1; attempt < 100; ++attempt) {
    const auto target = quarantine_name(file, now, attempt);
    if (fs.exists(target)) continue;
    auto r = fs.rename(file, target, caller);
    if (!r) return unexpected(r.error());
    return target;
  }
  return unexpected(FsError{FsError::Code::Io, "no free quarantine name for " + to_utf8(file)});
}

}  // namespace ulana
