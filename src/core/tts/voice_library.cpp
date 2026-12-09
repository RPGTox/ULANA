#include "core/tts/voice_library.hpp"

#include <algorithm>

#include <nlohmann/json.hpp>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

bool VoiceLibrary::is_audio_file(const std::filesystem::path& p) {
  const std::string ext = ascii_lower(to_utf8(p.extension()));
  return ext == ".wav" || ext == ".flac" || ext == ".mp3";
}

void VoiceLibrary::rescan(const VoiceFolders& folders) {
  folders_ = folders;
  index_.clear();
  scan(folders.user, VoiceSource::User);
  scan(folders.designed, VoiceSource::Designed);
  log::info("tts", "voice library: {} voice(s)", index_.size());
}

void VoiceLibrary::scan(const std::filesystem::path& dir, VoiceSource source) {
  if (dir.empty()) return;
  auto entries = fs_.list(dir);
  if (!entries) return;
  std::sort(entries->begin(), entries->end(), [](const DirEntry& a, const DirEntry& b) { return a.path < b.path; });
  for (const auto& e : *entries) {
    if (e.is_directory || !is_audio_file(e.path)) continue;
    std::string name = to_utf8(e.path.stem());
    if (name.empty() || name[0] == '.' || ends_with(name, ".new") || name.find(".tmp-") != std::string::npos) continue;
    if (source == VoiceSource::Designed) {
      // The real voice name (file names replace characters Windows / Linux refuse).
      auto meta = e.path;
      meta.replace_extension(".json");
      if (auto text = fs_.read_text(meta)) {
        const auto j = nlohmann::json::parse(*text, nullptr, false);
        if (j.is_object() && j.contains("voice_name") && j["voice_name"].is_string()) name = j["voice_name"].get<std::string>();
      }
    }
    const std::string key = fold_name(name);
    if (index_.contains(key)) continue;  // a higher-priority folder already has this voice
    index_.emplace(key, VoiceRef{name, e.path, source});
  }
}

const VoiceRef* VoiceLibrary::find(std::string_view name) const {
  if (trim(name).empty()) return nullptr;
  auto it = index_.find(fold_name(name));
  return it == index_.end() ? nullptr : &it->second;
}

std::vector<VoiceRef> VoiceLibrary::all() const {
  std::vector<VoiceRef> out;
  out.reserve(index_.size());
  for (const auto& [k, v] : index_) out.push_back(v);
  return out;
}

std::vector<std::string> VoiceLibrary::names() const {
  std::vector<std::string> out;
  out.reserve(index_.size());
  for (const auto& [k, v] : index_) out.push_back(v.name);
  return out;
}

}  // namespace ulana
