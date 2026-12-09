#include "core/games/profile_import.hpp"

#include <nlohmann/json.hpp>

#include "core/games/new_game.hpp"
#include "core/games/zip_io.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

namespace {
constexpr std::string_view kStagingPrefix = "import_";
}

Expected<ImportResult, std::string> install_profile_archive(IFileSystem& fs, const Root& root, const ProfileRegistry& profiles,
                                                            std::string_view zip_bytes, const ArchiveInspection& checked,
                                                            ImportChoice choice, ArchiveLimits limits) {
  if (!checked.ok()) return unexpected(checked.refusal);
  if (checked.conflict == ProfileConflict::ReplacesOwn && choice == ImportChoice::Confirm)
    return unexpected("You already have " + checked.conflict_name + ": replace it or keep both.");

  ImportResult res{checked.target_id, checked.display_name};
  const bool keep_both = checked.conflict == ProfileConflict::ReplacesOwn && choice == ImportChoice::KeepBoth;
  if (keep_both) {
    res.id = unique_game_id(fs, root, profiles, checked.target_id);
    const auto us = res.id.rfind('_');
    res.display_name = checked.display_name + " (" + (us == std::string::npos ? std::string("2") : res.id.substr(us + 1)) + ")";
  }

  // A free staging folder in user/temp.
  std::filesystem::path staging;
  for (int n = 1;; ++n) {
    staging = root.temp_dir() / (std::string(kStagingPrefix) + std::to_string(n));
    if (!fs.exists(staging)) break;
  }
  const auto stage = staging / path_from_utf8(res.id);
  auto fail = [&](std::string why) -> Expected<ImportResult, std::string> {
    (void)remove_tree(fs, staging, "import game");
    log::warn("profiles", "import of {} failed: {}", checked.target_id, why);
    return unexpected(std::move(why));
  };
  if (auto r = fs.create_directories(stage, "import game"); !r) return fail("Could not prepare the import (" + r.error().detail + ").");

  zip::Reader zr;
  if (!zr.open(zip_bytes)) return fail("This file is not a game profile archive (not a readable .zip).");
  for (const auto& f : checked.files) {
    auto bytes = zr.extract(f.index, std::min<std::uint64_t>(f.size, limits.max_file));
    if (!bytes || bytes->size() != f.size) return fail("This archive is damaged (" + f.entry + ").");
    std::string data = std::move(*bytes);
    if (f.rel == "game.json" && (res.id != checked.original_id || keep_both)) {
      // The id must match the folder; keep both also renames the game. Other keys and their order are kept.
      auto j = nlohmann::ordered_json::parse(data, nullptr, false);
      if (!j.is_object()) return fail("This archive is damaged (" + f.entry + ").");
      j["id"] = res.id;
      if (keep_both) j["display_name"] = res.display_name;
      data = j.dump(2) + "\n";
    }
    if (auto w = fs.write_atomic(stage / path_from_utf8(f.rel), data, "import game"); !w)
      return fail("Could not write the game's files (" + w.error().detail + ").");
  }

  // Into place: one rename; a previous profile with this id is set aside first and put back if the swap fails.
  const auto dest = root.user_profiles_dir() / path_from_utf8(res.id);
  const auto previous = staging / "previous";
  const bool had_previous = fs.exists(dest);
  if (auto r = fs.create_directories(root.user_profiles_dir(), "import game"); !r)
    return fail("Could not prepare the import (" + r.error().detail + ").");
  if (had_previous) {
    if (auto r = fs.rename(dest, previous, "import game"); !r) return fail("Could not replace the game (" + r.error().detail + ").");
  }
  if (auto r = fs.rename(stage, dest, "import game"); !r) {
    if (had_previous && !fs.rename(previous, dest, "import game"))
      log::error("profiles", "import: the previous {} could not be put back from {}", res.id, to_utf8(previous));
    return fail("Could not install the game (" + r.error().detail + ").");
  }
  if (auto r = remove_tree(fs, staging, "import game"); !r) log::warn("profiles", "import: {} left behind ({})", to_utf8(staging), r.error().detail);
  log::info("profiles", "profile {} imported ({} files, {} skipped){}", res.id, checked.files.size(), checked.skipped.size(),
            had_previous ? ", replacing the previous one" : "");
  return res;
}

void clean_import_leftovers(IFileSystem& fs, const Root& root) {
  auto entries = fs.list(root.temp_dir());
  if (!entries) return;
  for (const auto& e : *entries) {
    if (!e.is_directory || !to_utf8(e.path.filename()).starts_with(kStagingPrefix)) continue;
    if (auto r = remove_tree(fs, e.path, "import game"); r) log::info("profiles", "unfinished import removed: {}", to_utf8(e.path));
    else log::warn("profiles", "unfinished import {} could not be removed ({})", to_utf8(e.path), r.error().detail);
  }
}

}  // namespace ulana
