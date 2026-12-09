// Reading a shared game profile archive before anything is written. The whole archive is checked from its central
// directory and every profile file is decompressed in memory with its declared size as a hard cap; a
// refused archive writes nothing. OS-free.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/config/catalog.hpp"
#include "core/fs/fs.hpp"
#include "core/games/profile.hpp"
#include "core/games/profile_registry.hpp"
#include "core/paths.hpp"

namespace ulana {

struct ArchiveLimits {
  std::size_t max_entries = 2000;
  std::uint64_t max_total = 50ull << 20;  // declared uncompressed bytes, all entries
  std::uint64_t max_file = 8ull << 20;    // one profile file
};

enum class ProfileConflict { None, ReplacesShipped, ReplacesOwn };

struct ArchiveInspection {
  std::string refusal;      // empty = the archive can be installed; else the one reason shown to the user
  std::string root_prefix;  // top-level folder stripped ("bg3/"), empty when the files are at the root
  std::optional<nlohmann::json> manifest;
  std::optional<GameProfile> profile;  // game.json parsed for this platform and machine (id = target_id)
  std::vector<std::string> warnings;
  int characters = 0, prompts = 0, actions = 0;
  std::string attribution;  // characters_csv_attribution.txt, if any
  std::vector<std::filesystem::path> transport_folders;
  struct File {
    std::uint32_t index = 0;  // entry in the archive
    std::string entry;        // name in the archive (UTF-8)
    std::string rel;          // profile-relative path to install ("prompts/x.txt")
    std::uint64_t size = 0;
  };
  std::vector<File> files;
  struct Skipped {
    std::string entry;
    std::string why;  // "voices are not imported", "not a profile file"
  };
  std::vector<Skipped> skipped;
  ProfileConflict conflict = ProfileConflict::None;
  std::string conflict_name;  // display name of the game it would replace
  std::string original_id;    // "id" of the archive's game.json as written
  std::string target_id;      // id it installs under (before "keep both" numbering)
  std::string display_name;

  bool ok() const { return refusal.empty(); }
};

// `denied_roots`: folders a transport folder may never be in (the platform's OS folders).
ArchiveInspection inspect_profile_archive(std::string_view zip_bytes, IFileSystem& fs, const Root& root, const ProfileRegistry& profiles,
                                          std::string_view platform_key, const Catalog& catalog, const EnvLookup& env,
                                          const std::vector<std::filesystem::path>& denied_roots, ArchiveLimits limits = {});

// The relative path a profile archive entry installs to, or nullopt when it is not a profile file (exposed for tests).
std::optional<std::string> profile_file_path(std::string_view rel);

}  // namespace ulana
