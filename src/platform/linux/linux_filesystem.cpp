#include "platform/linux/linux_filesystem.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#include <system_error>

#include "core/text.hpp"

namespace ulana::linux_platform {
namespace {

FsError fs_error(int code, const std::filesystem::path& path) {
  FsError e;
  if (code == ENOENT || code == ENOTDIR) e.code = FsError::Code::NotFound;
  else if (code == EACCES || code == EPERM || code == EROFS) e.code = FsError::Code::AccessDenied;
  else e.code = FsError::Code::Io;
  e.detail = to_utf8(path) + ": " + std::strerror(code);
  return e;
}

bool write_all(int fd, std::string_view bytes) {
  std::size_t done = 0;
  while (done < bytes.size()) {
    const ssize_t n = ::write(fd, bytes.data() + done, bytes.size() - done);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    done += static_cast<std::size_t>(n);
  }
  return true;
}

std::filesystem::path canonical_or_normal(const std::filesystem::path& path) {
  std::error_code ec;
  auto result = std::filesystem::weakly_canonical(path, ec);
  if (!ec) return result;
  ec.clear();
  auto absolute = std::filesystem::absolute(path, ec);
  return ec ? path.lexically_normal() : absolute.lexically_normal();
}

class LinuxWriteHandle final : public IWriteHandle {
 public:
  LinuxWriteHandle(int fd, std::filesystem::path path, std::uint64_t size)
      : fd_(fd), path_(std::move(path)), size_(size) {}
  ~LinuxWriteHandle() override { (void)close(); }

  FsResult<void> write(std::string_view bytes) override {
    if (fd_ < 0) return unexpected(FsError{FsError::Code::Io, "closed: " + to_utf8(path_)});
    if (!write_all(fd_, bytes)) return unexpected(fs_error(errno, path_));
    size_ += bytes.size();
    return {};
  }
  FsResult<void> flush() override {
    if (fd_ >= 0 && ::fsync(fd_) != 0) return unexpected(fs_error(errno, path_));
    return {};
  }
  std::uint64_t size() const override { return size_; }
  FsResult<void> close() override {
    if (fd_ < 0) return {};
    const int fd = std::exchange(fd_, -1);
    if (::fsync(fd) != 0) {
      const int saved = errno;
      ::close(fd);
      return unexpected(fs_error(saved, path_));
    }
    if (::close(fd) != 0) return unexpected(fs_error(errno, path_));
    return {};
  }

 private:
  int fd_ = -1;
  std::filesystem::path path_;
  std::uint64_t size_ = 0;
};

class LinuxReadHandle final : public IReadHandle {
 public:
  LinuxReadHandle(int fd, std::filesystem::path path, std::uint64_t size)
      : fd_(fd), path_(std::move(path)), size_(size) {}
  ~LinuxReadHandle() override { if (fd_ >= 0) ::close(fd_); }

  FsResult<std::string> read_at(std::uint64_t offset, std::size_t count) override {
    if (offset >= size_) return std::string{};
    count = static_cast<std::size_t>(std::min<std::uint64_t>(count, size_ - offset));
    std::string out(count, '\0');
    std::size_t done = 0;
    while (done < count) {
      const ssize_t n = ::pread(fd_, out.data() + done, count - done, static_cast<off_t>(offset + done));
      if (n < 0 && errno == EINTR) continue;
      if (n < 0) return unexpected(fs_error(errno, path_));
      if (n == 0) break;
      done += static_cast<std::size_t>(n);
    }
    out.resize(done);
    return out;
  }
  std::uint64_t size() const override { return size_; }

 private:
  int fd_ = -1;
  std::filesystem::path path_;
  std::uint64_t size_ = 0;
};

}  // namespace

bool RealFileSystem::allowed(const std::filesystem::path& path) const {
  std::error_code ec;
  const auto candidate = std::filesystem::absolute(path, ec).lexically_normal();
  if (ec || !write_policy().allows(candidate)) return false;

  // Resolve symlinks in the existing path prefix so an internal symlink cannot redirect a write
  // outside the approved root.
  const auto resolved = canonical_or_normal(candidate);
  WritePolicy resolved_policy({}, write_policy().case_insensitive());
  for (const auto& root : write_policy().roots())
    resolved_policy.add_root(canonical_or_normal(root));
  return resolved_policy.allows(resolved);
}

FsResult<std::string> RealFileSystem::read_text(const std::filesystem::path& path) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return unexpected(fs_error(errno, path));
  struct stat st {};
  if (::fstat(fd, &st) != 0) {
    const int saved = errno;
    ::close(fd);
    return unexpected(fs_error(saved, path));
  }
  if (st.st_size < 0 || static_cast<std::uint64_t>(st.st_size) > (256ull << 20)) {
    ::close(fd);
    return unexpected(FsError{FsError::Code::Io, to_utf8(path) + ": file too large"});
  }
  std::string data(static_cast<std::size_t>(st.st_size), '\0');
  std::size_t done = 0;
  while (done < data.size()) {
    const ssize_t n = ::read(fd, data.data() + done, data.size() - done);
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) {
      const int saved = errno;
      ::close(fd);
      return unexpected(fs_error(saved, path));
    }
    if (n == 0) break;
    done += static_cast<std::size_t>(n);
  }
  ::close(fd);
  data.resize(done);
  return data;
}

FsResult<std::vector<DirEntry>> RealFileSystem::list(const std::filesystem::path& dir) {
  std::error_code ec;
  std::filesystem::directory_iterator it(dir, ec), end;
  if (ec) return unexpected(fs_error(ec.value(), dir));
  std::vector<DirEntry> entries;
  for (; it != end; it.increment(ec)) {
    if (ec) return unexpected(fs_error(ec.value(), dir));
    std::error_code type_ec;
    const bool is_dir = it->is_directory(type_ec);
    if (type_ec) return unexpected(fs_error(type_ec.value(), it->path()));
    entries.push_back({it->path(), is_dir});
  }
  return entries;
}

FsResult<FileInfo> RealFileSystem::stat(const std::filesystem::path& path) {
  std::error_code ec;
  const auto status = std::filesystem::status(path, ec);
  if (ec) return unexpected(fs_error(ec.value(), path));
  if (!std::filesystem::exists(status))
    return unexpected(FsError{FsError::Code::NotFound, to_utf8(path) + ": not found"});

  FileInfo info;
  info.is_directory = std::filesystem::is_directory(status);
  if (!info.is_directory) {
    info.size = std::filesystem::file_size(path, ec);
    if (ec) return unexpected(fs_error(ec.value(), path));
  }
  info.write_time = std::filesystem::last_write_time(path, ec);
  if (ec) return unexpected(fs_error(ec.value(), path));
  return info;
}

FsResult<void> RealFileSystem::do_write_atomic(const std::filesystem::path& path, std::string_view bytes) {
  const auto tmp = path.parent_path() / (path.filename().string() + ".tmp-" + std::to_string(::getpid()));
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return unexpected(fs_error(errno, tmp));
  if (!write_all(fd, bytes) || ::fsync(fd) != 0) {
    const int saved = errno;
    ::close(fd);
    std::error_code ignored;
    std::filesystem::remove(tmp, ignored);
    return unexpected(fs_error(saved, tmp));
  }
  if (::close(fd) != 0) return unexpected(fs_error(errno, tmp));
  if (::rename(tmp.c_str(), path.c_str()) != 0) {
    const int saved = errno;
    std::error_code ignored;
    std::filesystem::remove(tmp, ignored);
    return unexpected(fs_error(saved, path));
  }

  const auto parent = path.parent_path().empty() ? std::filesystem::path(".") : path.parent_path();
  const int dirfd = ::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (dirfd >= 0) {
    (void)::fsync(dirfd);
    ::close(dirfd);
  }
  return {};
}

FsResult<void> RealFileSystem::do_append(const std::filesystem::path& path, std::string_view bytes) {
  const int fd = ::open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) return unexpected(fs_error(errno, path));
  const bool ok = write_all(fd, bytes);
  const int saved = errno;
  ::close(fd);
  if (!ok) return unexpected(fs_error(saved, path));
  return {};
}

FsResult<void> RealFileSystem::do_rename(const std::filesystem::path& from, const std::filesystem::path& to) {
  std::error_code ec;
  std::filesystem::rename(from, to, ec);
  if (ec) return unexpected(fs_error(ec.value(), from));
  return {};
}

FsResult<void> RealFileSystem::do_remove(const std::filesystem::path& path) {
  std::error_code ec;
  const bool removed = std::filesystem::remove(path, ec);
  if (ec) return unexpected(fs_error(ec.value(), path));
  if (!removed) return unexpected(FsError{FsError::Code::NotFound, to_utf8(path) + ": not found"});
  return {};
}

FsResult<void> RealFileSystem::do_create_directories(const std::filesystem::path& path) {
  std::error_code ec;
  std::filesystem::create_directories(path, ec);
  if (ec) return unexpected(fs_error(ec.value(), path));
  return {};
}

FsResult<std::unique_ptr<IWriteHandle>> RealFileSystem::do_open_append(const std::filesystem::path& path) {
  const int fd = ::open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) return unexpected(fs_error(errno, path));
  struct stat st {};
  if (::fstat(fd, &st) != 0) {
    const int saved = errno;
    ::close(fd);
    return unexpected(fs_error(saved, path));
  }
  return std::unique_ptr<IWriteHandle>(
      std::make_unique<LinuxWriteHandle>(fd, path, static_cast<std::uint64_t>(st.st_size)));
}

FsResult<std::unique_ptr<IReadHandle>> RealFileSystem::open_read(const std::filesystem::path& path) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return unexpected(fs_error(errno, path));
  struct stat st {};
  if (::fstat(fd, &st) != 0) {
    const int saved = errno;
    ::close(fd);
    return unexpected(fs_error(saved, path));
  }
  return std::unique_ptr<IReadHandle>(
      std::make_unique<LinuxReadHandle>(fd, path, static_cast<std::uint64_t>(st.st_size)));
}

std::optional<std::uint64_t> RealFileSystem::free_space(const std::filesystem::path& path) {
  std::error_code ec;
  auto probe = path;
  for (;;) {
    ec.clear();
    if (std::filesystem::exists(probe, ec)) break;
    if (ec || probe.empty() || probe == probe.parent_path()) return std::nullopt;
    probe = probe.parent_path();
  }
  const auto space = std::filesystem::space(probe, ec);
  if (ec) return std::nullopt;
  return static_cast<std::uint64_t>(space.available);
}

}  // namespace ulana::linux_platform
