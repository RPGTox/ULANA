// GamePhonemes: the "phonemes" lip
// data of the game output. For each clip given to the game it asks the LipsyncService for the line's .ulana.ls,
// sends line_phonemes (file or reason) as soon as it is known, says "late" at the line's turn when the file is not
// there yet, and removes the file with its line. A file is only ever given for its own line. UI thread only.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

#include "core/audio/playback_queue.hpp"
#include "core/fs/fs.hpp"
#include "core/lipsync/lipsync_service.hpp"

namespace ulana {

class GamePhonemes {
 public:
  struct Deps {
    IFileSystem& fs;
    std::function<lipsync::LipsyncService*()> service;                       // null = no aligner
    std::function<std::optional<std::uint64_t>(std::uint64_t queue_id)> line_id;  // the line's protocol id
    std::function<void(const nlohmann::json& data)> send;                     // one line_phonemes message
    std::function<void(const LanguageCode& lang)> no_model;                   // told once per connection and language
    // The line's phoneme data is known (file written, or why not), before its turn: the line may start. Not called
    // for "late" or for a dropped line. May be called from inside clip_ready (no model): defer queue calls.
    std::function<void(std::uint64_t queue_id)> ready;
  };
  explicit GamePhonemes(Deps d) : d_(std::move(d)) {}
  ~GamePhonemes() { stop_all(); }
  GamePhonemes(const GamePhonemes&) = delete;
  GamePhonemes& operator=(const GamePhonemes&) = delete;

  // A mod connected (or reconnected): nothing pending, every "no model" notice may be given again.
  void reset();
  // The clip of line `l` is complete; `folder` is where its wav is (or would be); `wav_name` empty = no wav.
  void clip_ready(const VoiceLine& l, std::shared_ptr<const AudioBuffer> audio, const std::filesystem::path& folder,
                  const std::string& wav_name);
  // The line's turn: no file yet -> "late" (sent once), the job cancelled.
  void turn(std::uint64_t queue_id);
  // The line is over or dropped: its job is cancelled and its file removed.
  void done(std::uint64_t queue_id);
  // The game output stops: every job cancelled, every file removed.
  void stop_all();
  // The "phonemes" field of the line's npc_line / player_line; nullopt when the line has no phoneme data.
  std::optional<nlohmann::json> field(std::uint64_t queue_id) const;
  bool tracking(std::uint64_t queue_id) const { return clips_.count(queue_id) > 0; }

 private:
  struct Clip {
    std::string file;    // the line's .ulana.ls, once written
    std::string reason;  // "no_model", "failed", "late"
  };
  void on_result(const lipsync::LipsyncResult& r);
  void send(std::uint64_t queue_id, const Clip& c);

  Deps d_;
  std::map<std::uint64_t, Clip> clips_;
  std::set<LanguageCode> told_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);  // results posted after destruction are ignored
};

}  // namespace ulana
