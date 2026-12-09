// WritePolicy: where ULANA may write.
// Lexical check only; the platform file system adds junction/symlink resolution.
#pragma once

#include <filesystem>
#include <vector>

namespace ulana {

class WritePolicy {
 public:
  WritePolicy() = default;
  WritePolicy(std::vector<std::filesystem::path> roots, bool case_insensitive);

  void add_root(const std::filesystem::path& root);
  // True when `p` is absolute and, after lexical normalization, inside one allowed root
  // (on a path component boundary). Relative paths are always refused.
  bool allows(const std::filesystem::path& p) const;

  const std::vector<std::filesystem::path>& roots() const { return roots_; }
  bool case_insensitive() const { return case_insensitive_; }

  static std::filesystem::path normalize(const std::filesystem::path& p);

 private:
  bool inside(const std::filesystem::path& p, const std::filesystem::path& root) const;

  std::vector<std::filesystem::path> roots_;
  bool case_insensitive_ = false;
};

}  // namespace ulana
