// Voice cache keys: content-addressed, so a
// copied or moved ULANA folder keeps its prepared voices, and a changed clip is prepared again.
//   key = hex16(SHA-256(engine_id | model_id | precision | SHA-256(clip bytes)))
//   folder = <user>/voice_cache/<engine_id>/<key>/
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>

#include "core/fs/fs.hpp"

namespace ulana {

std::string voice_cache_key(std::string_view engine_id, std::string_view model_id, std::string_view precision,
                            std::string_view clip_sha256_hex);
std::filesystem::path voice_cache_dir(const std::filesystem::path& user_root, std::string_view engine_id, std::string_view key);

// SHA-256 of clip files, memoised per session by (path, size, write time). Used on one thread
// (the TTS worker).
class ClipHasher {
 public:
  explicit ClipHasher(IFileSystem& fs) : fs_(fs) {}
  // Hex SHA-256 of the file's bytes; nullopt when it cannot be read.
  std::optional<std::string> sha256_of(const std::filesystem::path& clip);

 private:
  struct Entry {
    std::uint64_t size = 0;
    std::filesystem::file_time_type time{};
    std::string sha;
  };
  IFileSystem& fs_;
  std::map<std::filesystem::path, Entry> memo_;
};

}  // namespace ulana
