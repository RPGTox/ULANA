#include "core/fs/write_policy.hpp"

#include "core/text.hpp"

namespace ulana {

WritePolicy::WritePolicy(std::vector<std::filesystem::path> roots, bool case_insensitive)
    : case_insensitive_(case_insensitive) {
  for (auto& r : roots) add_root(r);
}

void WritePolicy::add_root(const std::filesystem::path& root) { roots_.push_back(normalize(root)); }

std::filesystem::path WritePolicy::normalize(const std::filesystem::path& p) {
  std::filesystem::path n = p.lexically_normal();
  // Drop a trailing separator ("D:/root/" -> "D:/root"), keep a bare root ("D:/", "/").
  if (!n.has_filename() && n.has_relative_path()) n = n.parent_path();
  return n;
}

bool WritePolicy::inside(const std::filesystem::path& p, const std::filesystem::path& root) const {
  auto pi = p.begin();
  for (auto ri = root.begin(); ri != root.end(); ++ri, ++pi) {
    if (ri->empty()) continue;  // trailing empty element
    if (pi == p.end()) return false;
    const std::string a = to_utf8(*ri);
    const std::string b = to_utf8(*pi);
    if (case_insensitive_ ? !iequals_ascii(a, b) : a != b) {
      // root names like "D:" vs "D:" are covered above; '/' vs '\' root directory elements
      // compare equal through to_utf8's generic format.
      return false;
    }
  }
  return true;
}

bool WritePolicy::allows(const std::filesystem::path& p) const {
  // Relative paths depend on a current directory: always refused (on Windows "/x" without a
  // drive is not absolute either).
  if (!p.is_absolute()) return false;
  const std::filesystem::path n = normalize(p);
  // After normalization a path must not still climb above its root.
  for (const auto& part : n.relative_path()) {
    if (part == "..") return false;
  }
  for (const auto& r : roots_) {
    if (inside(n, r)) return true;
  }
  return false;
}

}  // namespace ulana
