// RealFileSystem for Windows: wide long-path APIs, atomic replace with
// MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH), write guard that also resolves junctions and
// symlinks of the nearest existing parent (GetFinalPathNameByHandleW).
#pragma once

#include "core/fs/fs.hpp"

namespace ulana::win32 {

class RealFileSystem final : public GuardedFileSystem {
 public:
  FsResult<std::string> read_text(const std::filesystem::path& p) override;
  FsResult<std::vector<DirEntry>> list(const std::filesystem::path& dir) override;
  FsResult<FileInfo> stat(const std::filesystem::path& p) override;
  FsResult<std::unique_ptr<IReadHandle>> open_read(const std::filesystem::path& p) override;
  std::optional<std::uint64_t> free_space(const std::filesystem::path& p) override;

 protected:
  bool allowed(const std::filesystem::path& p) const override;
  FsResult<void> do_write_atomic(const std::filesystem::path& p, std::string_view data) override;
  FsResult<void> do_append(const std::filesystem::path& p, std::string_view data) override;
  FsResult<void> do_rename(const std::filesystem::path& from, const std::filesystem::path& to) override;
  FsResult<void> do_remove(const std::filesystem::path& p) override;
  FsResult<void> do_create_directories(const std::filesystem::path& p) override;
  FsResult<std::unique_ptr<IWriteHandle>> do_open_append(const std::filesystem::path& p) override;
};

}  // namespace ulana::win32
