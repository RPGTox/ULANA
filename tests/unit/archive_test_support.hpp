// Helpers for the profile archive tests: archives built in memory with the product's zip writer, raw
// patches of their headers for the hostile cases (link, encryption, lying sizes, CRC), and a rig with a fake ULANA
// folder holding the shipped Generic and BG3 profiles.
#pragma once

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "core/config/catalog.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/games/profile_archive.hpp"
#include "core/games/profile_import.hpp"
#include "core/games/profile_registry.hpp"
#include "core/games/zip_io.hpp"
#include "test_support.hpp"

namespace archive_test {

inline std::string repo_file(const std::string& rel) {
  std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / rel, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

inline std::string make_zip(const std::vector<ulana::zip::Entry>& entries) {
  auto z = ulana::zip::write(entries);
  REQUIRE(z);
  return *z;
}

// A valid BG3-like profile archive (files at the root unless `prefix`).
inline std::vector<ulana::zip::Entry> bg3_entries(const std::string& prefix = "") {
  return {{prefix + "game.json", repo_file("games/bg3/game.json")},
          {prefix + "characters.csv", "name,race,gender,bio\nAstarion,High Elf,Male,A vampire\nGale,Human,Male,A wizard\n"},
          {prefix + "characters_csv_attribution.txt", "\xEF\xBB\xBF" "Bios written by me.\r\nShare freely.\r\n"},
          {prefix + "lore.txt", "The Sword Coast.\n"},
          {prefix + "prompts/main_group.txt", "shared group prompt"},
          {prefix + "actions/follow.json", repo_file("games/bg3/actions/follow.json")}};
}

inline std::string game_json_with(const std::string& id, const std::string& name) {
  std::string g = repo_file("games/generic/game.json");
  g.replace(g.find("\"generic\""), 9, "\"" + id + "\"");
  const auto at = g.find("\"display_name\"");
  const auto q1 = g.find('"', g.find(':', at) + 1);
  const auto q2 = g.find('"', q1 + 1);
  g.replace(q1, q2 - q1 + 1, "\"" + name + "\"");
  return g;
}

inline void put16(std::string& b, std::size_t at, std::uint16_t v) {
  b[at] = static_cast<char>(v & 0xFF);
  b[at + 1] = static_cast<char>(v >> 8);
}
inline void put32(std::string& b, std::size_t at, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) b[at + i] = static_cast<char>((v >> (8 * i)) & 0xFF);
}
inline std::uint32_t get32(const std::string& b, std::size_t at) {
  std::uint32_t v = 0;
  for (int i = 3; i >= 0; --i) v = (v << 8) | static_cast<unsigned char>(b[at + i]);
  return v;
}
inline std::uint16_t get16(const std::string& b, std::size_t at) {
  return static_cast<std::uint16_t>(static_cast<unsigned char>(b[at]) | (static_cast<unsigned char>(b[at + 1]) << 8));
}

// Calls `central(offset)` for the central directory header of `name` and `local(offset)` for its local header.
inline void patch_entry(std::string& b, const std::string& name, const std::function<void(std::size_t)>& central,
                        const std::function<void(std::size_t)>& local = nullptr) {
  bool found = false;
  for (std::size_t i = 0; i + 46 <= b.size(); ++i) {
    if (get32(b, i) != 0x02014b50u) continue;
    const std::uint16_t len = get16(b, i + 28);
    if (b.compare(i + 46, len, name) != 0) continue;
    found = true;
    if (central) central(i);
    if (local) local(get32(b, i + 42));
  }
  REQUIRE(found);
}

// Central header fields: version made by +4, flags +8, crc +16, compressed +20, uncompressed +24, external attr +38.
// Local header fields: flags +6, crc +14, compressed +18, uncompressed +22.
inline void make_symlink(std::string& b, const std::string& name) {
  patch_entry(b, name, [&](std::size_t c) {
    put16(b, c + 4, 0x031E);  // made by Unix
    put32(b, c + 38, 0xA1FFu << 16);
  });
}
inline void make_encrypted(std::string& b, const std::string& name) {
  patch_entry(b, name, [&](std::size_t c) { put16(b, c + 8, get16(b, c + 8) | 1u); },
              [&](std::size_t l) { put16(b, l + 6, get16(b, l + 6) | 1u); });
}
inline void declare_size(std::string& b, const std::string& name, std::uint32_t size) {
  patch_entry(b, name, [&](std::size_t c) { put32(b, c + 24, size); }, [&](std::size_t l) { put32(b, l + 22, size); });
}
inline void break_crc(std::string& b, const std::string& name) {
  patch_entry(b, name, [&](std::size_t c) { put32(b, c + 16, get32(b, c + 16) ^ 0x5A5A5A5Au); },
              [&](std::size_t l) { put32(b, l + 14, get32(b, l + 14) ^ 0x5A5A5A5Au); });
}
// Renames an entry in both headers to a name of the same length (names the zip writer itself refuses).
inline void rename_entry(std::string& b, const std::string& from, const std::string& to) {
  REQUIRE(from.size() == to.size());
  patch_entry(b, from, [&](std::size_t c) { b.replace(c + 46, to.size(), to); },
              [&](std::size_t l) { b.replace(l + 30, to.size(), to); });
}
// Clears the UTF-8 flag of an entry (names written by old tools).
inline void clear_utf8_flag(std::string& b, const std::string& name) {
  patch_entry(b, name, [&](std::size_t c) { put16(b, c + 8, get16(b, c + 8) & ~(1u << 11)); },
              [&](std::size_t l) { put16(b, l + 6, get16(b, l + 6) & ~(1u << 11)); });
}

struct Rig {
  ulana::FakeFileSystem fs{true};
  ulana::Root root{P("D:/ulana"), P("D:/ulana/user")};
  std::vector<std::filesystem::path> denied{P("C:/Windows"), P("C:/Program Files")};
  std::string platform = "windows";  // the profiles' target platform (transport folders are read for it)
  Rig() {
    fs.set_write_policy(ulana::WritePolicy({P("D:/ulana/user")}, true));
    fs.seed(P("D:/ulana/games/generic/game.json"), repo_file("games/generic/game.json"));
    fs.seed(P("D:/ulana/games/bg3/game.json"), repo_file("games/bg3/game.json"));
  }
  ulana::ProfileRegistry registry() {
    return ulana::ProfileRegistry::load(fs, root.profiles_dir(), root.user_profiles_dir(), platform, ulana::ulana_catalog(),
                                        env(), nullptr);
  }
  static ulana::EnvLookup env() {
    return [](std::string_view name) -> std::optional<std::string> {
      if (name == "LOCALAPPDATA") return "C:/Users/me/AppData/Local";
      if (name == "WINDIR") return "C:/Windows";
      return std::nullopt;
    };
  }
  ulana::ArchiveInspection inspect(const std::string& bytes, ulana::ArchiveLimits limits = {}) {
    return ulana::inspect_profile_archive(bytes, fs, root, registry(), platform, ulana::ulana_catalog(), env(), denied, limits);
  }
  // Every file under the fake folder (for "nothing was written").
  std::vector<std::filesystem::path> snapshot() const { return fs.files(); }
};

}  // namespace archive_test
