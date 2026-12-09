// Lore: the game profile's lore.txt, replaced by the user's lore.txt when
// present, then every lore.d/*.txt of the user and the game mod appended, in file name order.
// Read through a cache checked by file dates, so each prompt build gets the current text.
#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "core/fs/fs.hpp"

namespace ulana::characters {

class Lore {
 public:
  struct Sources {
    std::filesystem::path profile_file;           // games/<id>/lore.txt
    std::filesystem::path user_file;              // user/games/<id>/lore.txt
    std::vector<std::filesystem::path> extra_dirs;  // user/games/<id>/lore.d, <game mod>/lore.d
  };

  explicit Lore(IFileSystem& fs) : fs_(fs) {}
  void set_sources(Sources s);
  // The lore text, trimmed; "" when there is none.
  std::string text();

 private:
  using Stamp = std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>>;
  Stamp files();

  IFileSystem& fs_;
  Sources sources_;
  std::mutex mu_;
  Stamp stamp_;
  std::string text_;
  bool loaded_ = false;
};

}  // namespace ulana::characters
