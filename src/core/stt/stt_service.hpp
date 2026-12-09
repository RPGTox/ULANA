// SttService: speech recognition on its own worker
// (below-normal priority). The model is loaded lazily (never in type_only). Results are filtered
// for the usual whisper hallucinations on near-silence, then delivered on the UI thread.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "core/app/messages.hpp"
#include "core/fs/fs.hpp"
#include "core/stt/stt.hpp"
#include "core/util/worker.hpp"

namespace ulana {

// Drops tags ([BLANK_AUDIO], (music), *sighs*) and, for short utterances, the phrases whisper
// invents on near-silence ("Thank you.", "Thanks for watching!"...). Returns the cleaned text.
std::string filter_hallucinations(std::string_view text, std::string_view language, double speech_s);

struct RecognitionResult {
  std::string text;               // empty: nothing usable was heard
  double duration_s = 0;          // audio length
  double recognize_ms = 0;
  std::optional<SttError> error;
  std::filesystem::path saved;    // stt_save_mic_input
};

class SttService {
 public:
  using Factory = std::function<std::unique_ptr<IStt>()>;
  struct Deps {
    IFileSystem& fs;
    PostToUi post;
    Factory factory;
    IThreadControl* threads = nullptr;
    std::filesystem::path mic_save_dir;  // user/temp/mic
    std::function<void(const std::string&)> notify;
    std::function<std::string()> timestamp;  // file names of saved recordings
  };
  using Ticket = std::uint64_t;

  explicit SttService(Deps deps);
  ~SttService();

  // Loads (or reloads, when the model file changes) on the worker; otherwise only the language.
  void configure(const SttOptions& options);
  bool loaded() const { return loaded_; }

  Ticket recognize(AudioBuffer pcm16k, double speech_s, bool save, std::function<void(RecognitionResult)> done);
  void cancel(Ticket t);
  void wait_idle() { worker_.wait_idle(); }

 private:
  Deps deps_;
  bool loaded_ = false;           // UI copy
  SttOptions options_;            // UI copy (last configured)
  std::map<Ticket, CancelToken> tokens_;
  Ticket next_ = 1;
  // Worker-owned.
  std::unique_ptr<IStt> engine_;
  std::filesystem::path loaded_model_;
  int loaded_threads_ = 0;
  bool loaded_gpu_ = false;
  Worker worker_;  // last: joined first
};

}  // namespace ulana
