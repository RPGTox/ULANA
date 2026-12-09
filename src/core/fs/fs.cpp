#include "core/fs/fs.hpp"

#include "core/text.hpp"

namespace ulana {

FsResult<void> GuardedFileSystem::refuse(const std::filesystem::path& p, std::string_view caller) {
  if (refusal_) refusal_(p, caller);
  return unexpected(FsError{FsError::Code::OutsideRoot, "write outside the ULANA folder refused: " + to_utf8(p)});
}

// A file is never written into a folder that does not exist yet (Windows refuses it: e.g. a new
// character in a new character_overrides folder, a download in a new models folder). The folder is under the
// same write roots as the file.
void GuardedFileSystem::make_parent(const std::filesystem::path& p) {
  const auto parent = p.parent_path();
  if (!parent.empty() && parent != p && allowed(parent)) (void)do_create_directories(parent);
}

FsResult<void> GuardedFileSystem::write_atomic(const std::filesystem::path& p, std::string_view data, std::string_view caller) {
  if (!allowed(p)) return refuse(p, caller);
  make_parent(p);
  return do_write_atomic(p, data);
}

FsResult<void> GuardedFileSystem::append(const std::filesystem::path& p, std::string_view data, std::string_view caller) {
  if (!allowed(p)) return refuse(p, caller);
  make_parent(p);
  return do_append(p, data);
}

FsResult<void> GuardedFileSystem::rename(const std::filesystem::path& from, const std::filesystem::path& to, std::string_view caller) {
  if (!allowed(from)) return refuse(from, caller);
  if (!allowed(to)) return refuse(to, caller);
  make_parent(to);
  return do_rename(from, to);
}

FsResult<void> GuardedFileSystem::remove(const std::filesystem::path& p, std::string_view caller) {
  if (!allowed(p)) return refuse(p, caller);
  return do_remove(p);
}

FsResult<void> GuardedFileSystem::create_directories(const std::filesystem::path& p, std::string_view caller) {
  if (!allowed(p)) return refuse(p, caller);
  return do_create_directories(p);
}

FsResult<std::unique_ptr<IWriteHandle>> GuardedFileSystem::open_append(const std::filesystem::path& p, std::string_view caller) {
  if (!allowed(p)) {
    auto r = refuse(p, caller);
    return unexpected(r.error());
  }
  make_parent(p);
  return do_open_append(p);
}

namespace {
class MemoryReadHandle final : public IReadHandle {
 public:
  explicit MemoryReadHandle(std::string data) : data_(std::move(data)) {}
  FsResult<std::string> read_at(std::uint64_t offset, std::size_t n) override {
    if (offset >= data_.size()) return std::string{};
    return data_.substr(static_cast<std::size_t>(offset), n);
  }
  std::uint64_t size() const override { return data_.size(); }

 private:
  std::string data_;
};
}  // namespace

FsResult<std::unique_ptr<IReadHandle>> IFileSystem::open_read(const std::filesystem::path& p) {
  auto bytes = read_bytes(p);
  if (!bytes) return unexpected(bytes.error());
  return std::unique_ptr<IReadHandle>(std::make_unique<MemoryReadHandle>(std::move(*bytes)));
}

FsResult<void> remove_tree(IFileSystem& fs, const std::filesystem::path& p, std::string_view caller) {
  auto info = fs.stat(p);
  if (!info) return info.error().code == FsError::Code::NotFound ? FsResult<void>{} : FsResult<void>{unexpected(info.error())};
  if (info->is_directory) {
    auto entries = fs.list(p);
    if (!entries) return unexpected(entries.error());
    for (const auto& e : *entries) {
      if (auto r = remove_tree(fs, e.path, caller); !r) return r;
    }
  }
  return fs.remove(p, caller);
}

}  // namespace ulana
