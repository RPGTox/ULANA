// IFileSystem: the only file API of ULANA.
// Every mutating call is checked against the WritePolicy; refusals return OutsideRoot and are
// reported (logged) with the path and the caller tag.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/expected.hpp"
#include "core/fs/write_policy.hpp"

namespace ulana {

struct FsError {
  enum class Code { OutsideRoot, NotFound, AccessDenied, Io };
  Code code = Code::Io;
  std::string detail;
};

template <class T>
using FsResult = Expected<T, FsError>;

struct DirEntry {
  std::filesystem::path path;
  bool is_directory = false;
};

struct FileInfo {
  std::uint64_t size = 0;
  std::filesystem::file_time_type write_time{};
  bool is_directory = false;
};

using RefusalHandler = std::function<void(const std::filesystem::path&, std::string_view caller)>;

// Streamed writes for multi-GB downloads and converted models. A handle appends
// to one file (created if missing); it was checked against the write policy when opened.
class IWriteHandle {
 public:
  virtual ~IWriteHandle() = default;
  virtual FsResult<void> write(std::string_view data) = 0;
  virtual FsResult<void> flush() = 0;  // data on disk (FlushFileBuffers / fsync)
  virtual std::uint64_t size() const = 0;  // bytes in the file now
  virtual FsResult<void> close() = 0;
};

// random-access reads of large files (safetensors tensors) without loading them whole.
class IReadHandle {
 public:
  virtual ~IReadHandle() = default;
  // Reads `n` bytes at `offset` (fewer only at the end of the file).
  virtual FsResult<std::string> read_at(std::uint64_t offset, std::size_t n) = 0;
  virtual std::uint64_t size() const = 0;
};

class IFileSystem {
 public:
  virtual ~IFileSystem() = default;

  virtual FsResult<std::string> read_text(const std::filesystem::path& p) = 0;
  // Raw bytes (audio clips, models' small files). read_text already returns the bytes unchanged.
  virtual FsResult<std::string> read_bytes(const std::filesystem::path& p) { return read_text(p); }
  virtual FsResult<void> write_atomic(const std::filesystem::path& p, std::string_view data, std::string_view caller) = 0;
  virtual FsResult<void> append(const std::filesystem::path& p, std::string_view data, std::string_view caller) = 0;
  virtual FsResult<void> rename(const std::filesystem::path& from, const std::filesystem::path& to, std::string_view caller) = 0;
  virtual FsResult<void> remove(const std::filesystem::path& p, std::string_view caller) = 0;
  virtual FsResult<void> create_directories(const std::filesystem::path& p, std::string_view caller) = 0;
  virtual FsResult<std::vector<DirEntry>> list(const std::filesystem::path& dir) = 0;
  virtual FsResult<FileInfo> stat(const std::filesystem::path& p) = 0;

  virtual void set_write_policy(WritePolicy policy) = 0;
  virtual const WritePolicy& write_policy() const = 0;
  virtual void set_refusal_handler(RefusalHandler handler) = 0;
  // Non-mutating policy check: true when ULANA may write `p`. Used before a
  // third-party library is given a folder to write its own cache files in. Never logs a refusal.
  virtual bool check_write(const std::filesystem::path& p) const = 0;

  // open_append: policy-checked like every write. open_read: the default reads
  // the whole file once (fine for tests); the real file system reads on demand.
  virtual FsResult<std::unique_ptr<IWriteHandle>> open_append(const std::filesystem::path& p, std::string_view caller) = 0;
  virtual FsResult<std::unique_ptr<IReadHandle>> open_read(const std::filesystem::path& p);
  // Free bytes on the volume holding `p` (nullopt when unknown).
  virtual std::optional<std::uint64_t> free_space(const std::filesystem::path& p) = 0;

  bool exists(const std::filesystem::path& p) { return stat(p).has_value(); }
};

// Removes a file or a whole folder tree (file by file through `fs`, every removal policy-checked).
FsResult<void> remove_tree(IFileSystem& fs, const std::filesystem::path& p, std::string_view caller);

// Shared policy check for the real and the fake file system: derived classes implement do_*.
class GuardedFileSystem : public IFileSystem {
 public:
  FsResult<void> write_atomic(const std::filesystem::path& p, std::string_view data, std::string_view caller) final;
  FsResult<void> append(const std::filesystem::path& p, std::string_view data, std::string_view caller) final;
  FsResult<void> rename(const std::filesystem::path& from, const std::filesystem::path& to, std::string_view caller) final;
  FsResult<void> remove(const std::filesystem::path& p, std::string_view caller) final;
  FsResult<void> create_directories(const std::filesystem::path& p, std::string_view caller) final;
  FsResult<std::unique_ptr<IWriteHandle>> open_append(const std::filesystem::path& p, std::string_view caller) final;

  void set_write_policy(WritePolicy policy) override { policy_ = std::move(policy); }
  const WritePolicy& write_policy() const override { return policy_; }
  void set_refusal_handler(RefusalHandler handler) override { refusal_ = std::move(handler); }
  bool check_write(const std::filesystem::path& p) const override { return allowed(p); }

 protected:
  // Platform hook: true when `p` (absolute) may be written. The default uses the lexical policy;
  // the real file system also resolves junctions/symlinks of the existing parent.
  virtual bool allowed(const std::filesystem::path& p) const { return policy_.allows(p); }

  virtual FsResult<void> do_write_atomic(const std::filesystem::path& p, std::string_view data) = 0;
  virtual FsResult<void> do_append(const std::filesystem::path& p, std::string_view data) = 0;
  virtual FsResult<void> do_rename(const std::filesystem::path& from, const std::filesystem::path& to) = 0;
  virtual FsResult<void> do_remove(const std::filesystem::path& p) = 0;
  virtual FsResult<void> do_create_directories(const std::filesystem::path& p) = 0;
  void make_parent(const std::filesystem::path& p);  // the file's folder, created when missing
  virtual FsResult<std::unique_ptr<IWriteHandle>> do_open_append(const std::filesystem::path& p) = 0;

 private:
  FsResult<void> refuse(const std::filesystem::path& p, std::string_view caller);

  WritePolicy policy_;
  RefusalHandler refusal_;
};

}  // namespace ulana
