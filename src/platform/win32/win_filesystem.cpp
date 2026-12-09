#include "platform/win32/win_filesystem.hpp"

#include <windows.h>

#include "core/text.hpp"
#include "platform/win32/win_util.hpp"

namespace ulana::win32 {

namespace {

FsError error_from(DWORD code, const std::filesystem::path& p) {
  FsError e;
  switch (code) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: e.code = FsError::Code::NotFound; break;
    case ERROR_ACCESS_DENIED:
    case ERROR_WRITE_PROTECT:
    case ERROR_SHARING_VIOLATION: e.code = FsError::Code::AccessDenied; break;
    default: e.code = FsError::Code::Io; break;
  }
  e.detail = to_utf8(p) + ": " + last_error_text(code);
  return e;
}

struct Handle {
  HANDLE h = INVALID_HANDLE_VALUE;
  ~Handle() {
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
  explicit operator bool() const { return h != INVALID_HANDLE_VALUE; }
};

bool write_all(HANDLE h, std::string_view data) {
  size_t done = 0;
  while (done < data.size()) {
    const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - done, 1u << 30));
    DWORD written = 0;
    if (!WriteFile(h, data.data() + done, chunk, &written, nullptr)) return false;
    done += written;
  }
  return true;
}

// Final path of the nearest existing ancestor of `p` + the not-yet-existing remainder.
std::filesystem::path resolve_existing_prefix(const std::filesystem::path& p) {
  std::filesystem::path existing = p.lexically_normal();
  std::filesystem::path rest;
  while (!existing.empty()) {
    const DWORD attrs = GetFileAttributesW(long_path(existing).c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) break;
    rest = rest.empty() ? existing.filename() : existing.filename() / rest;
    if (existing == existing.parent_path()) return p;
    existing = existing.parent_path();
  }
  Handle h{CreateFileW(long_path(existing).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                       OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr)};
  if (!h) return p;
  wchar_t buf[32768];
  const DWORD n = GetFinalPathNameByHandleW(h.h, buf, 32768, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
  if (n == 0 || n >= 32768) return p;
  std::wstring final_path(buf, n);
  if (final_path.starts_with(L"\\\\?\\UNC\\")) final_path = L"\\\\" + final_path.substr(8);
  else if (final_path.starts_with(L"\\\\?\\")) final_path = final_path.substr(4);
  std::filesystem::path resolved(final_path);
  return rest.empty() ? resolved : resolved / rest;
}

}  // namespace

bool RealFileSystem::allowed(const std::filesystem::path& p) const {
  if (!write_policy().allows(p)) return false;
  // A junction or symlink inside the root may point outside: check the resolved path too.
  const auto resolved = resolve_existing_prefix(p);
  if (resolved == p) return true;
  // Resolve the roots the same way (the ULANA folder itself may sit behind a junction).
  WritePolicy resolved_policy({}, write_policy().case_insensitive());
  for (const auto& r : write_policy().roots()) resolved_policy.add_root(resolve_existing_prefix(r));
  return resolved_policy.allows(resolved);
}

FsResult<std::string> RealFileSystem::read_text(const std::filesystem::path& p) {
  Handle h{CreateFileW(long_path(p).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
  if (!h) return unexpected(error_from(GetLastError(), p));
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(h.h, &size)) return unexpected(error_from(GetLastError(), p));
  if (size.QuadPart > (256ll << 20)) return unexpected(FsError{FsError::Code::Io, to_utf8(p) + ": file too large"});
  std::string data(static_cast<size_t>(size.QuadPart), '\0');
  size_t done = 0;
  while (done < data.size()) {
    DWORD got = 0;
    if (!ReadFile(h.h, data.data() + done, static_cast<DWORD>(data.size() - done), &got, nullptr))
      return unexpected(error_from(GetLastError(), p));
    if (got == 0) break;
    done += got;
  }
  data.resize(done);
  return data;
}

FsResult<std::vector<DirEntry>> RealFileSystem::list(const std::filesystem::path& dir) {
  WIN32_FIND_DATAW fd{};
  HANDLE h = FindFirstFileExW(long_path(dir / "*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
  if (h == INVALID_HANDLE_VALUE) return unexpected(error_from(GetLastError(), dir));
  std::vector<DirEntry> out;
  do {
    const std::wstring_view name(fd.cFileName);
    if (name == L"." || name == L"..") continue;
    out.push_back({dir / std::filesystem::path(std::wstring(name)), (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return out;
}

FsResult<FileInfo> RealFileSystem::stat(const std::filesystem::path& p) {
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExW(long_path(p).c_str(), GetFileExInfoStandard, &data)) return unexpected(error_from(GetLastError(), p));
  FileInfo info;
  info.size = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
  info.is_directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
  const auto ticks = (static_cast<std::int64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
  info.write_time = std::filesystem::file_time_type(std::filesystem::file_time_type::duration(ticks));
  return info;
}

FsResult<void> RealFileSystem::do_write_atomic(const std::filesystem::path& p, std::string_view data) {
  const auto tmp = p.parent_path() / (p.filename().wstring() + L".tmp-" + std::to_wstring(GetCurrentProcessId()));
  {
    Handle h{CreateFileW(long_path(tmp).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (!h) return unexpected(error_from(GetLastError(), tmp));
    if (!write_all(h.h, data) || !FlushFileBuffers(h.h)) {
      const DWORD e = GetLastError();
      CloseHandle(h.h);
      h.h = INVALID_HANDLE_VALUE;
      DeleteFileW(long_path(tmp).c_str());
      return unexpected(error_from(e, tmp));
    }
  }
  if (!MoveFileExW(long_path(tmp).c_str(), long_path(p).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD e = GetLastError();
    DeleteFileW(long_path(tmp).c_str());
    return unexpected(error_from(e, p));
  }
  return {};
}

FsResult<void> RealFileSystem::do_append(const std::filesystem::path& p, std::string_view data) {
  Handle h{CreateFileW(long_path(p).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, nullptr)};
  if (!h) return unexpected(error_from(GetLastError(), p));
  if (!write_all(h.h, data)) return unexpected(error_from(GetLastError(), p));
  return {};
}

FsResult<void> RealFileSystem::do_rename(const std::filesystem::path& from, const std::filesystem::path& to) {
  if (!MoveFileExW(long_path(from).c_str(), long_path(to).c_str(), MOVEFILE_WRITE_THROUGH))
    return unexpected(error_from(GetLastError(), from));
  return {};
}

FsResult<void> RealFileSystem::do_remove(const std::filesystem::path& p) {
  const DWORD attrs = GetFileAttributesW(long_path(p).c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) return unexpected(error_from(GetLastError(), p));
  const BOOL ok = (attrs & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(long_path(p).c_str()) : DeleteFileW(long_path(p).c_str());
  if (!ok) return unexpected(error_from(GetLastError(), p));
  return {};
}

FsResult<void> RealFileSystem::do_create_directories(const std::filesystem::path& p) {
  std::filesystem::path current;
  for (const auto& part : p.lexically_normal()) {
    current /= part;
    if (!current.has_relative_path()) continue;  // drive root
    if (CreateDirectoryW(long_path(current).c_str(), nullptr)) continue;
    const DWORD e = GetLastError();
    if (e == ERROR_ALREADY_EXISTS) continue;
    return unexpected(error_from(e, current));
  }
  return {};
}

namespace {

class WinWriteHandle final : public IWriteHandle {
 public:
  WinWriteHandle(HANDLE h, std::filesystem::path p, std::uint64_t size) : h_(h), path_(std::move(p)), size_(size) {}
  ~WinWriteHandle() override { (void)close(); }
  FsResult<void> write(std::string_view data) override {
    if (h_ == INVALID_HANDLE_VALUE) return unexpected(FsError{FsError::Code::Io, "closed: " + to_utf8(path_)});
    if (!write_all(h_, data)) return unexpected(error_from(GetLastError(), path_));
    size_ += data.size();
    return {};
  }
  FsResult<void> flush() override {
    if (h_ != INVALID_HANDLE_VALUE && !FlushFileBuffers(h_)) return unexpected(error_from(GetLastError(), path_));
    return {};
  }
  std::uint64_t size() const override { return size_; }
  FsResult<void> close() override {
    if (h_ == INVALID_HANDLE_VALUE) return {};
    const BOOL ok = FlushFileBuffers(h_);
    const DWORD e = GetLastError();
    CloseHandle(h_);
    h_ = INVALID_HANDLE_VALUE;
    if (!ok) return unexpected(error_from(e, path_));
    return {};
  }

 private:
  HANDLE h_;
  std::filesystem::path path_;
  std::uint64_t size_;
};

class WinReadHandle final : public IReadHandle {
 public:
  WinReadHandle(HANDLE h, std::filesystem::path p, std::uint64_t size) : h_(h), path_(std::move(p)), size_(size) {}
  ~WinReadHandle() override { CloseHandle(h_); }
  FsResult<std::string> read_at(std::uint64_t offset, std::size_t n) override {
    std::string out;
    if (offset >= size_) return out;
    n = static_cast<std::size_t>(std::min<std::uint64_t>(n, size_ - offset));
    out.resize(n);
    std::size_t done = 0;
    while (done < n) {
      OVERLAPPED ov{};
      const std::uint64_t at = offset + done;
      ov.Offset = static_cast<DWORD>(at & 0xFFFFFFFFu);
      ov.OffsetHigh = static_cast<DWORD>(at >> 32);
      const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(n - done, 1u << 30));
      DWORD got = 0;
      if (!ReadFile(h_, out.data() + done, chunk, &got, &ov)) return unexpected(error_from(GetLastError(), path_));
      if (got == 0) break;
      done += got;
    }
    out.resize(done);
    return out;
  }
  std::uint64_t size() const override { return size_; }

 private:
  HANDLE h_;
  std::filesystem::path path_;
  std::uint64_t size_;
};

}  // namespace

FsResult<std::unique_ptr<IWriteHandle>> RealFileSystem::do_open_append(const std::filesystem::path& p) {
  HANDLE h = CreateFileW(long_path(p).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return unexpected(error_from(GetLastError(), p));
  LARGE_INTEGER size{};
  GetFileSizeEx(h, &size);
  return std::unique_ptr<IWriteHandle>(std::make_unique<WinWriteHandle>(h, p, static_cast<std::uint64_t>(size.QuadPart)));
}

FsResult<std::unique_ptr<IReadHandle>> RealFileSystem::open_read(const std::filesystem::path& p) {
  HANDLE h = CreateFileW(long_path(p).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (h == INVALID_HANDLE_VALUE) return unexpected(error_from(GetLastError(), p));
  LARGE_INTEGER size{};
  GetFileSizeEx(h, &size);
  return std::unique_ptr<IReadHandle>(std::make_unique<WinReadHandle>(h, p, static_cast<std::uint64_t>(size.QuadPart)));
}

std::optional<std::uint64_t> RealFileSystem::free_space(const std::filesystem::path& p) {
  auto dir = p;
  while (!dir.empty() && GetFileAttributesW(long_path(dir).c_str()) == INVALID_FILE_ATTRIBUTES) {
    if (dir == dir.parent_path()) return std::nullopt;
    dir = dir.parent_path();
  }
  ULARGE_INTEGER free_bytes{};
  if (!GetDiskFreeSpaceExW(long_path(dir).c_str(), &free_bytes, nullptr, nullptr)) return std::nullopt;
  return static_cast<std::uint64_t>(free_bytes.QuadPart);
}

}  // namespace ulana::win32
