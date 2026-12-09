#include "core/app/startup.hpp"

#include "core/text.hpp"

namespace ulana {

namespace {
void remove_tree(IFileSystem& fs, const std::filesystem::path& dir, int& count) {
  auto entries = fs.list(dir);
  if (!entries) return;
  for (const auto& e : *entries) {
    if (e.is_directory) {
      remove_tree(fs, e.path, count);
      if (fs.remove(e.path, "startup")) ++count;
    } else if (fs.remove(e.path, "startup")) {
      ++count;
    }
  }
}

bool is_leftover_tmp(const std::filesystem::path& p) {
  const std::string name = to_utf8(p.filename());
  const auto pos = name.rfind(".tmp-");
  if (pos == std::string::npos || pos + 5 >= name.size()) return false;
  for (std::size_t i = pos + 5; i < name.size(); ++i) {
    if (name[i] < '0' || name[i] > '9') return false;
  }
  return true;
}

int remove_tmp_in(IFileSystem& fs, const std::filesystem::path& dir) {
  int count = 0;
  auto entries = fs.list(dir);
  if (!entries) return 0;
  for (const auto& e : *entries) {
    if (!e.is_directory && is_leftover_tmp(e.path) && fs.remove(e.path, "startup")) ++count;
  }
  return count;
}
}  // namespace

bool check_user_folder_writable(IFileSystem& fs, const Root& root) {
  const auto probe = root.temp_dir() / "write-probe.tmp";
  const bool ok = fs.create_directories(root.temp_dir(), "startup").has_value() &&
                  fs.write_atomic(probe, "ok", "startup").has_value();
  if (ok) (void)fs.remove(probe, "startup");
  return ok;
}

int clear_temp(IFileSystem& fs, const Root& root) {
  int count = 0;
  remove_tree(fs, root.temp_dir(), count);
  return count;
}

int remove_leftover_tmp_files(IFileSystem& fs, const Root& root) {
  int count = remove_tmp_in(fs, root.user_root());
  if (auto games = fs.list(root.user_games_dir())) {
    for (const auto& g : *games) {
      if (g.is_directory) count += remove_tmp_in(fs, g.path);
    }
  }
  return count;
}

}  // namespace ulana
