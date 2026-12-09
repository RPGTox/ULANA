// VoiceLibrary: index of the voice clips of the active
// game, from the voice folders in priority order (user > user designed; never a profile folder). A
// voice name is the file stem (a designed voice's real name comes from its .json), compared after
// case folding. Rebuilt on game switch, after a design and on "Rescan voices".
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/fs/fs.hpp"
#include "core/tts/voice.hpp"

namespace ulana {

struct VoiceFolders {
  std::filesystem::path user;      // user/games/<id>/voices
  std::filesystem::path designed;  // user/games/<id>/voices/designed
};

class VoiceLibrary {
 public:
  explicit VoiceLibrary(IFileSystem& fs) : fs_(fs) {}

  void rescan(const VoiceFolders& folders);
  const VoiceFolders& folders() const { return folders_; }

  // Highest-priority clip with this name, nullptr when none.
  const VoiceRef* find(std::string_view name) const;
  // Every voice (one per name, the highest priority), sorted by name.
  std::vector<VoiceRef> all() const;
  std::vector<std::string> names() const;
  std::size_t size() const { return index_.size(); }

  static bool is_audio_file(const std::filesystem::path& p);

 private:
  void scan(const std::filesystem::path& dir, VoiceSource source);

  IFileSystem& fs_;
  VoiceFolders folders_;
  std::map<std::string, VoiceRef> index_;  // folded name -> voice
};

}  // namespace ulana
