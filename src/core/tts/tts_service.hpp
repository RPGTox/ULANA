// TtsService: owns the speaking
// engine on its own worker thread (below-normal priority), prepares voices once (content-addressed
// disk cache in folders approved by IFileSystem), synthesises whole lines, post-processes them and
// converts them to the output rate. Results go back to the UI thread through PostToUi.
// Engine switching and the Qwen3-TTS -> PocketTTS.cpp fallback: see load().
#pragma once

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/app/messages.hpp"
#include "core/fs/fs.hpp"
#include "core/platform/services.hpp"
#include "core/tts/line_synth.hpp"
#include "core/tts/tts.hpp"
#include "core/tts/voice_cache_key.hpp"

namespace ulana {

enum class EngineStatus { Unloaded, Loading, Ready, Failed };

struct EngineState {
  EngineStatus status = EngineStatus::Unloaded;
  std::string engine_id;        // engine actually loaded ("pocket" / "qwen3")
  std::string requested_id;     // engine the settings ask for
  LanguageCode language;
  int threads = 0;
  bool fallback = false;        // Qwen3-TTS could not start: PocketTTS.cpp speaks
  std::string error;            // why loading failed (or why the fallback happened)
  double load_ms = 0;
};

// tts_threads setting -> threads: 0 = 2 while a game is present, half the cores otherwise.
int resolve_tts_threads(std::int64_t setting, bool game_present, unsigned hardware_threads);

class TtsService final : public ILineSynthesizer {
 public:
  using Factory = std::function<std::unique_ptr<ITts>(std::string_view engine_id)>;
  struct Deps {
    IFileSystem& fs;
    PostToUi post;
    Factory factory;
    IThreadControl* threads = nullptr;
    std::filesystem::path user_root;
    std::function<void(const std::string&)> notify;  // UI thread
  };

  explicit TtsService(Deps deps);
  ~TtsService() override;

  struct LoadRequest {
    std::string engine_id;
    TtsLoadOptions options;
    std::string model_id;
    // When the requested engine cannot start, this one is loaded instead (Qwen3 -> Pocket).
    std::optional<std::string> fallback_engine_id;
    TtsLoadOptions fallback_options;
    std::string fallback_model_id;
  };
  // (Re)loads the engine on the worker (no client restart); pending lines are cancelled.
  void load(LoadRequest request);
  void unload();  // "Voice output" off: the engine is freed, the state becomes Unloaded
  void set_state_listener(std::function<void(const EngineState&)> listener) { on_state_ = std::move(listener); }
  const EngineState& state() const { return state_; }

  SynthTicket synthesize(SynthRequest request, std::function<void(SynthOutcome)> done) override;
  void cancel(SynthTicket ticket) override;
  void cancel_all();

  // "Pre-clone all voices": progress(done, total) and done(ok, failed) on the UI thread.
  SynthTicket prepare_all(std::vector<VoiceRef> voices, std::function<void(int, int)> progress,
                          std::function<void(int, int)> done);

  // Tests: blocks until the worker has nothing left to do.
  void wait_idle();

 private:
  struct Job {
    SynthTicket ticket = 0;
    CancelToken cancel;
    std::function<void()> run;  // runs on the worker
  };
  void worker_loop();
  void push_job(Job job);
  void post(std::function<void()> fn);
  // Worker side.
  Expected<PreparedVoice, TtsError> prepare_on_worker(const VoiceRef& voice, const CancelToken& cancel, SynthStats& stats);
  void load_on_worker(const LoadRequest& r);
  static bool engine_failure_is_fatal(const TtsError& e);
  void publish_state();

  Deps deps_;
  std::function<void(const EngineState&)> on_state_;
  EngineState state_;  // UI thread copy

  // Worker-owned.
  std::unique_ptr<ITts> engine_;
  EngineState worker_state_;
  std::string model_id_;
  std::map<std::string, PreparedVoice> prepared_;  // key -> voice
  ClipHasher hasher_;
  bool cache_warned_ = false;
  std::optional<LoadRequest> fallback_;

  // Queue.
  std::mutex mu_;
  std::condition_variable cv_;
  std::condition_variable idle_cv_;
  std::deque<Job> jobs_;
  bool running_job_ = false;
  bool stop_ = false;
  std::map<SynthTicket, CancelToken> tokens_;  // UI thread
  SynthTicket next_ticket_ = 1;
  std::thread worker_;
};

}  // namespace ulana
