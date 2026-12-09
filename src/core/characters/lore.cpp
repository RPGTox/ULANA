#include "core/characters/lore.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace ulana::characters {

void Lore::set_sources(Sources s) {
  std::lock_guard lock(mu_);
  sources_ = std::move(s);
  loaded_ = false;
}

Lore::Stamp Lore::files() {
  Stamp out;
  auto add = [&](const std::filesystem::path& p) {
    if (p.empty()) return;
    if (auto st = fs_.stat(p); st && !st->is_directory) out.emplace_back(p, st->write_time);
  };
  // The user's lore.txt replaces the profile's.
  if (auto st = sources_.user_file.empty() ? FsResult<FileInfo>(unexpected(FsError{})) : fs_.stat(sources_.user_file);
      st && !st->is_directory)
    add(sources_.user_file);
  else
    add(sources_.profile_file);
  for (const auto& dir : sources_.extra_dirs) {
    auto entries = fs_.list(dir);
    if (!entries) continue;
    std::vector<std::filesystem::path> txt;
    for (const auto& e : *entries)
      if (!e.is_directory && ascii_lower(to_utf8(e.path.extension())) == ".txt") txt.push_back(e.path);
    std::sort(txt.begin(), txt.end());
    for (const auto& p : txt) add(p);
  }
  return out;
}

std::string Lore::text() {
  std::lock_guard lock(mu_);
  Stamp now = files();
  if (loaded_ && now == stamp_) return text_;
  stamp_ = std::move(now);
  std::string all;
  for (const auto& [path, time] : stamp_) {
    auto t = fs_.read_text(path);
    if (!t) continue;
    std::string piece = *t;
    if (piece.starts_with("\xEF\xBB\xBF")) piece.erase(0, 3);
    std::erase(piece, '\r');
    const std::string trimmed(trim(piece));
    if (trimmed.empty()) continue;
    if (!all.empty()) all += "\n";
    all += trimmed;
  }
  text_ = std::move(all);
  loaded_ = true;
  return text_;
}

}  // namespace ulana::characters
