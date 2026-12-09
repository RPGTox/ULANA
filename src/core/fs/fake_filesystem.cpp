#include "core/fs/fake_filesystem.hpp"

#include "core/text.hpp"

namespace ulana {

std::string FakeFileSystem::key(const std::filesystem::path& p) const {
  std::string k = to_utf8(WritePolicy::normalize(p));
  return case_insensitive_ ? ascii_lower(k) : k;
}

bool FakeFileSystem::read_only(const std::filesystem::path& p) const {
  const std::string k = key(p);
  for (const auto& ro : read_only_) {
    if (k == ro || starts_with(k, ro + "/")) return true;
  }
  return false;
}

bool FakeFileSystem::missing_parent(const std::filesystem::path& p) const {
  if (!strict_parents_) return false;
  const auto parent = WritePolicy::normalize(p).parent_path();
  if (!parent.has_relative_path()) return false;
  return !dirs_.contains(key(parent));
}

void FakeFileSystem::add_parent_dirs(const std::filesystem::path& p) {
  for (auto d = WritePolicy::normalize(p).parent_path(); d.has_relative_path(); d = d.parent_path()) {
    dirs_.emplace(key(d), d);
  }
}

void FakeFileSystem::seed(const std::filesystem::path& p, std::string_view content) {
  std::lock_guard lock(mu_);
  files_[key(p)] = File{WritePolicy::normalize(p), std::string(content), tick()};
  add_parent_dirs(p);
}

std::vector<std::filesystem::path> FakeFileSystem::files() const {
  std::lock_guard lock(mu_);
  std::vector<std::filesystem::path> out;
  for (const auto& [k, f] : files_) out.push_back(f.path);
  return out;
}

FsResult<std::string> FakeFileSystem::read_text(const std::filesystem::path& p) {
  std::lock_guard lock(mu_);
  auto it = files_.find(key(p));
  if (it == files_.end()) return unexpected(FsError{FsError::Code::NotFound, "not found: " + to_utf8(p)});
  return it->second.data;
}

FsResult<std::vector<DirEntry>> FakeFileSystem::list(const std::filesystem::path& dir) {
  std::lock_guard lock(mu_);
  const std::string d = key(dir);
  if (!dirs_.contains(d)) return unexpected(FsError{FsError::Code::NotFound, "not found: " + to_utf8(dir)});
  std::vector<DirEntry> out;
  const auto direct_child = [&](const std::string& k) {
    if (!starts_with(k, d + "/")) return false;
    return k.find('/', d.size() + 1) == std::string::npos;
  };
  for (const auto& [k, f] : files_) {
    if (direct_child(k)) out.push_back({f.path, false});
  }
  for (const auto& [k, p] : dirs_) {
    if (direct_child(k)) out.push_back({p, true});
  }
  return out;
}

FsResult<FileInfo> FakeFileSystem::stat(const std::filesystem::path& p) {
  std::lock_guard lock(mu_);
  const std::string k = key(p);
  if (auto it = files_.find(k); it != files_.end()) {
    return FileInfo{it->second.data.size(), it->second.time, false};
  }
  if (dirs_.contains(k)) return FileInfo{0, {}, true};
  return unexpected(FsError{FsError::Code::NotFound, "not found: " + to_utf8(p)});
}

FsResult<void> FakeFileSystem::do_write_atomic(const std::filesystem::path& p, std::string_view data) {
  std::lock_guard lock(mu_);
  if (read_only(p)) return unexpected(FsError{FsError::Code::AccessDenied, "read-only: " + to_utf8(p)});
  if (missing_parent(p)) return unexpected(FsError{FsError::Code::NotFound, "no folder for " + to_utf8(p)});
  files_[key(p)] = File{WritePolicy::normalize(p), std::string(data), tick()};
  add_parent_dirs(p);
  return {};
}

FsResult<void> FakeFileSystem::do_append(const std::filesystem::path& p, std::string_view data) {
  std::lock_guard lock(mu_);
  if (read_only(p)) return unexpected(FsError{FsError::Code::AccessDenied, "read-only: " + to_utf8(p)});
  auto& f = files_[key(p)];
  f.path = WritePolicy::normalize(p);
  f.data += data;
  f.time = tick();
  add_parent_dirs(p);
  return {};
}

FsResult<void> FakeFileSystem::do_rename(const std::filesystem::path& from, const std::filesystem::path& to) {
  std::lock_guard lock(mu_);
  if (read_only(from) || read_only(to)) return unexpected(FsError{FsError::Code::AccessDenied, "read-only"});
  if (missing_parent(to)) return unexpected(FsError{FsError::Code::NotFound, "no folder for " + to_utf8(to)});
  auto it = files_.find(key(from));
  if (it == files_.end()) {
    // Folders move with everything under them (model install).
    const std::string fk = key(from);
    if (!dirs_.contains(fk)) return unexpected(FsError{FsError::Code::NotFound, "not found: " + to_utf8(from)});
    const std::string tk = key(to);
    if (dirs_.contains(tk) || files_.contains(tk)) return unexpected(FsError{FsError::Code::AccessDenied, "exists: " + to_utf8(to)});
    const auto to_n = WritePolicy::normalize(to);
    const auto from_n = WritePolicy::normalize(from);
    auto moved = [&](const std::filesystem::path& old_path) { return to_n / old_path.lexically_relative(from_n); };
    std::map<std::string, File> new_files;
    for (auto f_it = files_.begin(); f_it != files_.end();) {
      if (starts_with(f_it->first, fk + "/")) {
        File f = std::move(f_it->second);
        f.path = moved(f.path);
        new_files[key(f.path)] = std::move(f);
        f_it = files_.erase(f_it);
      } else {
        ++f_it;
      }
    }
    std::map<std::string, std::filesystem::path> new_dirs;
    for (auto d_it = dirs_.begin(); d_it != dirs_.end();) {
      if (d_it->first == fk || starts_with(d_it->first, fk + "/")) {
        const auto np = d_it->first == fk ? to_n : moved(d_it->second);
        new_dirs[key(np)] = np;
        d_it = dirs_.erase(d_it);
      } else {
        ++d_it;
      }
    }
    for (auto& [k, f] : new_files) files_[k] = std::move(f);
    for (auto& [k, d] : new_dirs) dirs_[k] = d;
    add_parent_dirs(to_n / "x");
    return {};
  }
  File f = std::move(it->second);
  files_.erase(it);
  f.path = WritePolicy::normalize(to);
  files_[key(to)] = std::move(f);
  add_parent_dirs(to);
  return {};
}

FsResult<void> FakeFileSystem::do_remove(const std::filesystem::path& p) {
  std::lock_guard lock(mu_);
  if (read_only(p)) return unexpected(FsError{FsError::Code::AccessDenied, "read-only: " + to_utf8(p)});
  if (files_.erase(key(p)) > 0) return {};
  if (dirs_.erase(key(p)) > 0) return {};
  return unexpected(FsError{FsError::Code::NotFound, "not found: " + to_utf8(p)});
}

FsResult<void> FakeFileSystem::do_create_directories(const std::filesystem::path& p) {
  std::lock_guard lock(mu_);
  if (read_only(p)) return unexpected(FsError{FsError::Code::AccessDenied, "read-only: " + to_utf8(p)});
  const auto n = WritePolicy::normalize(p);
  dirs_.emplace(key(n), n);
  add_parent_dirs(n);
  return {};
}

class FakeWriteHandle final : public IWriteHandle {
 public:
  FakeWriteHandle(FakeFileSystem& fs, std::filesystem::path p) : fs_(fs), path_(std::move(p)) {}
  FsResult<void> write(std::string_view data) override {
    std::lock_guard lock(fs_.mu_);
    if (closed_) return unexpected(FsError{FsError::Code::Io, "closed"});
    if (fs_.free_space_) {
      if (data.size() > *fs_.free_space_) return unexpected(FsError{FsError::Code::Io, "disk full: " + to_utf8(path_)});
      *fs_.free_space_ -= data.size();
    }
    auto& f = fs_.files_[fs_.key(path_)];
    f.path = WritePolicy::normalize(path_);
    f.data += data;
    f.time = fs_.tick();
    return {};
  }
  FsResult<void> flush() override { return {}; }
  std::uint64_t size() const override {
    std::lock_guard lock(fs_.mu_);
    auto it = fs_.files_.find(fs_.key(path_));
    return it == fs_.files_.end() ? 0 : it->second.data.size();
  }
  FsResult<void> close() override {
    closed_ = true;
    return {};
  }

 private:
  FakeFileSystem& fs_;
  std::filesystem::path path_;
  bool closed_ = false;
};

FsResult<std::unique_ptr<IWriteHandle>> FakeFileSystem::do_open_append(const std::filesystem::path& p) {
  std::lock_guard lock(mu_);
  if (read_only(p)) return unexpected(FsError{FsError::Code::AccessDenied, "read-only: " + to_utf8(p)});
  if (missing_parent(p)) return unexpected(FsError{FsError::Code::NotFound, "no folder for " + to_utf8(p)});
  auto& f = files_[key(p)];
  f.path = WritePolicy::normalize(p);
  f.time = tick();
  add_parent_dirs(p);
  return std::unique_ptr<IWriteHandle>(std::make_unique<FakeWriteHandle>(*this, p));
}

std::optional<std::uint64_t> FakeFileSystem::free_space(const std::filesystem::path&) {
  std::lock_guard lock(mu_);
  return free_space_;
}

}  // namespace ulana
