// In-memory file system for tests. Same policy checks as the real
// one (GuardedFileSystem). Paths are compared after lexical normalization, case-insensitively
// when the policy says so. Thread-safe (one lock), like the real file system.
#pragma once

#include <map>
#include <mutex>
#include <set>
#include <string>

#include "core/fs/fs.hpp"

namespace ulana {

class FakeFileSystem final : public GuardedFileSystem {
 public:
  // Path comparison of the fake itself (independent of the write policy set later).
  explicit FakeFileSystem(bool case_insensitive = false) : case_insensitive_(case_insensitive) {}

  FsResult<std::string> read_text(const std::filesystem::path& p) override;
  FsResult<std::vector<DirEntry>> list(const std::filesystem::path& dir) override;
  FsResult<FileInfo> stat(const std::filesystem::path& p) override;

  // Test helpers: bypass the policy.
  void seed(const std::filesystem::path& p, std::string_view content);
  // Makes every write under `prefix` fail with AccessDenied (read-only folder scenario).
  void make_read_only(const std::filesystem::path& prefix) {
    std::lock_guard lock(mu_);
    read_only_.insert(key(prefix));
  }
  std::vector<std::filesystem::path> files() const;
  // Like the real file systems, the platform layer cannot write a file in a folder that does not exist
  // (default on; GuardedFileSystem creates the folder first). Off: the fake creates the folders itself.
  void set_strict_parents(bool strict) {
    std::lock_guard lock(mu_);
    strict_parents_ = strict;
  }
  // Free space reported by free_space(); streamed writes beyond it fail ("disk full"). nullopt = unknown / unlimited.
  void set_free_space(std::optional<std::uint64_t> bytes) {
    std::lock_guard lock(mu_);
    free_space_ = bytes;
  }
  std::optional<std::uint64_t> free_space(const std::filesystem::path& p) override;

 protected:
  FsResult<void> do_write_atomic(const std::filesystem::path& p, std::string_view data) override;
  FsResult<void> do_append(const std::filesystem::path& p, std::string_view data) override;
  FsResult<void> do_rename(const std::filesystem::path& from, const std::filesystem::path& to) override;
  FsResult<void> do_remove(const std::filesystem::path& p) override;
  FsResult<void> do_create_directories(const std::filesystem::path& p) override;
  FsResult<std::unique_ptr<IWriteHandle>> do_open_append(const std::filesystem::path& p) override;

 private:
  friend class FakeWriteHandle;
  struct File {
    std::filesystem::path path;
    std::string data;
    std::filesystem::file_time_type time{};
  };
  std::string key(const std::filesystem::path& p) const;
  bool read_only(const std::filesystem::path& p) const;
  void add_parent_dirs(const std::filesystem::path& p);
  std::filesystem::file_time_type tick() { return std::filesystem::file_time_type(std::chrono::seconds(++ticks_)); }

  // Worker threads (TTS, design, STT) read through the file system too.
  mutable std::recursive_mutex mu_;
  std::map<std::string, File> files_;
  std::map<std::string, std::filesystem::path> dirs_;
  std::set<std::string> read_only_;
  long long ticks_ = 1000;
  bool case_insensitive_ = false;
  std::optional<std::uint64_t> free_space_;
  bool strict_parents_ = true;  // like Windows: every test catches a file written into a missing folder
  bool missing_parent(const std::filesystem::path& p) const;
};

}  // namespace ulana
