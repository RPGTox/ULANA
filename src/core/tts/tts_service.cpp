#include "core/tts/tts_service.hpp"

#include <algorithm>
#include <chrono>

#include "core/audio/clip_rules.hpp"
#include "core/audio/post_process.hpp"
#include "core/audio/wav.hpp"
#include "core/audio/resample.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

namespace {
double ms_since(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
}  // namespace

int resolve_tts_threads(std::int64_t setting, bool game_present, unsigned hardware_threads) {
  if (setting > 0) return static_cast<int>(setting);
  if (game_present) return 2;  // 2 threads keep a CPU-bound game within ~10 % FPS
  return std::max(2, static_cast<int>(hardware_threads / 2));
}

TtsService::TtsService(Deps deps) : deps_(std::move(deps)), hasher_(deps_.fs) {
  worker_ = std::thread([this] { worker_loop(); });
}

TtsService::~TtsService() {
  {
    std::lock_guard lock(mu_);
    stop_ = true;
    for (auto& j : jobs_) j.cancel.cancel();
  }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
}

void TtsService::post(std::function<void()> fn) {
  if (deps_.post) deps_.post(UiTask{std::move(fn)});
}

void TtsService::push_job(Job job) {
  {
    std::lock_guard lock(mu_);
    jobs_.push_back(std::move(job));
  }
  cv_.notify_one();
}

void TtsService::worker_loop() {
  if (deps_.threads) deps_.threads->lower_current_thread_priority();
  for (;;) {
    Job job;
    {
      std::unique_lock lock(mu_);
      cv_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
      if (stop_ && jobs_.empty()) break;
      job = std::move(jobs_.front());
      jobs_.pop_front();
      running_job_ = true;
    }
    if (job.run) job.run();
    {
      std::lock_guard lock(mu_);
      running_job_ = false;
    }
    idle_cv_.notify_all();
  }
  if (engine_) engine_->unload();
}

void TtsService::wait_idle() {
  std::unique_lock lock(mu_);
  idle_cv_.wait(lock, [this] { return jobs_.empty() && !running_job_; });
}

void TtsService::publish_state() {
  const EngineState s = worker_state_;
  post([this, s] {
    state_ = s;
    if (on_state_) on_state_(state_);
  });
}

bool TtsService::engine_failure_is_fatal(const TtsError& e) {
  return e.code == TtsError::Code::NoDevice || e.code == TtsError::Code::OutOfMemory || e.code == TtsError::Code::ModelMissing;
}

// --- loading ------------------------------------------------------------------------------------

void TtsService::load(LoadRequest request) {
  cancel_all();
  state_.status = EngineStatus::Loading;
  state_.requested_id = request.engine_id;
  if (on_state_) on_state_(state_);
  Job job;
  job.run = [this, request] { load_on_worker(request); };
  push_job(std::move(job));
}

void TtsService::unload() {
  cancel_all();
  Job job;
  job.run = [this] {
    if (engine_) {
      log::info("tts", "freeing {}", engine_->engine_id());
      engine_->unload();
    }
    engine_.reset();
    prepared_.clear();
    fallback_.reset();
    worker_state_ = EngineState{};
    publish_state();
  };
  push_job(std::move(job));
}

void TtsService::load_on_worker(const LoadRequest& r) {
  const auto t0 = std::chrono::steady_clock::now();
  if (engine_) {
    log::info("tts", "freeing {}", engine_->engine_id());
    engine_->unload();
  }
  engine_.reset();
  prepared_.clear();
  worker_state_ = EngineState{EngineStatus::Loading, r.engine_id, r.engine_id, r.options.language, r.options.threads, false, {}, 0};
  publish_state();
  fallback_.reset();
  if (r.fallback_engine_id && *r.fallback_engine_id != r.engine_id) {
    LoadRequest fb;
    fb.engine_id = *r.fallback_engine_id;
    fb.options = r.fallback_options;
    fb.model_id = r.fallback_model_id;
    fallback_ = fb;
  }

  auto try_load = [&](const std::string& id, TtsLoadOptions o) -> Expected<void, TtsError> {
    engine_ = deps_.factory ? deps_.factory(id) : nullptr;
    if (!engine_) return unexpected(TtsError{TtsError::Code::Internal, "no engine '" + id + "'"});
    // The engine's own cache folder, only where ULANA may write.
    o.engine_cache_dir = deps_.user_root / "voice_cache" / id / "engine";
    if (!deps_.fs.check_write(o.engine_cache_dir) || !deps_.fs.create_directories(o.engine_cache_dir, "tts")) o.engine_cache_dir.clear();
    auto res = engine_->load(o);
    if (!res) engine_.reset();
    return res;
  };

  auto res = try_load(r.engine_id, r.options);
  model_id_ = r.model_id;
  if (!res && fallback_) {
    // Qwen3-TTS cannot start (models missing, no usable GPU, not enough memory, init
    // error): PocketTTS.cpp speaks for the session, and the user is told once.
    const std::string why = std::string(tts_error_name(res.error().code)) + (res.error().detail.empty() ? "" : ": " + res.error().detail);
    log::warn("tts", "{} could not start ({}); falling back to {}", r.engine_id, why, fallback_->engine_id);
    auto fb = try_load(fallback_->engine_id, fallback_->options);
    if (fb) {
      model_id_ = fallback_->model_id;
      worker_state_.engine_id = fallback_->engine_id;
      worker_state_.language = fallback_->options.language;
      worker_state_.threads = fallback_->options.threads;
      worker_state_.fallback = true;
      worker_state_.error = why;
      const std::string msg = "Qwen3-TTS could not start (" + why + "). Using PocketTTS.cpp for this session.";
      post([this, msg] {
        if (deps_.notify) deps_.notify(msg);
      });
      fallback_.reset();
      res = {};
    } else {
      res = fb;
    }
  }
  worker_state_.load_ms = ms_since(t0);
  if (res) {
    worker_state_.status = EngineStatus::Ready;
    log::info("tts", "{} ready ({}, {} threads) in {:.0f} ms", worker_state_.engine_id, worker_state_.language,
              worker_state_.threads, worker_state_.load_ms);
  } else {
    worker_state_.status = EngineStatus::Failed;
    worker_state_.error = std::string(tts_error_name(res.error().code)) + (res.error().detail.empty() ? "" : ": " + res.error().detail);
    log::error("tts", "{} could not start: {}", r.engine_id, worker_state_.error);
  }
  publish_state();
}

// --- voices -------------------------------------------------------------------------------------

Expected<PreparedVoice, TtsError> TtsService::prepare_on_worker(const VoiceRef& voice, const CancelToken& cancel, SynthStats& stats) {
  if (!engine_) return unexpected(TtsError{TtsError::Code::ModelMissing, "voices are not loaded"});
  auto sha = hasher_.sha256_of(voice.path);
  if (!sha) return unexpected(TtsError{TtsError::Code::BadClip, "cannot read " + to_utf8(voice.path)});
  const std::string key = voice_cache_key(engine_->engine_id(), model_id_, engine_->precision(), *sha);
  if (auto it = prepared_.find(key); it != prepared_.end()) return it->second;
  // Clip length rules: 1.5 s to 60 s. WAV is checked here; FLAC / MP3 by the engine.
  if (ascii_lower(to_utf8(voice.path.extension())) == ".wav") {
    if (auto bytes = deps_.fs.read_bytes(voice.path)) {
      if (auto wav = decode_wav(*bytes)) {
        const ClipCheck c = check_clip_duration(wav->duration_s());
        if (!c.ok) return unexpected(TtsError{TtsError::Code::BadClip, voice.name + ": " + c.reason});
        if (c.warn) log::warn("tts", "voice {}: {}", voice.name, c.reason);
      }
    }
  }

  // Disk cache in the user folder, only where ULANA may write.
  std::filesystem::path dir = voice_cache_dir(deps_.user_root, engine_->engine_id(), key);
  if (!deps_.fs.check_write(dir) || !deps_.fs.create_directories(dir, "tts")) {
    dir.clear();
    if (!cache_warned_) {
      cache_warned_ = true;
      post([this] {
        if (deps_.notify) deps_.notify("The voice cache cannot be written; voices are prepared again each session.");
      });
    }
  }
  const auto t0 = std::chrono::steady_clock::now();
  auto p = engine_->prepare_voice(voice, key, dir, cancel);
  if (!p) return p;
  stats.prepare_ms = ms_since(t0);
  stats.voice_prepared_now = !p->from_cache;
  stats.voice_from_disk_cache = p->from_cache;
  prepared_[key] = *p;
  return p;
}

// --- lines --------------------------------------------------------------------------------------

SynthTicket TtsService::synthesize(SynthRequest request, std::function<void(SynthOutcome)> done) {
  const SynthTicket ticket = next_ticket_++;
  Job job;
  job.ticket = ticket;
  tokens_[ticket] = job.cancel;
  const CancelToken cancel = job.cancel;
  job.run = [this, request = std::move(request), done = std::move(done), cancel, ticket]() mutable {
    SynthOutcome out;
    auto finish = [&] {
      post([this, done, out, ticket] {
        tokens_.erase(ticket);
        done(out);
      });
    };
    if (cancel.cancelled()) {
      out.error = TtsError{TtsError::Code::Cancelled, ""};
      return finish();
    }
    auto attempt = [&]() -> std::optional<TtsError> {
      out.stats = SynthStats{};
      out.stats.engine = engine_ ? std::string(engine_->engine_id()) : std::string();
      out.stats.language = worker_state_.language;
      auto voice = prepare_on_worker(request.voice, cancel, out.stats);
      if (!voice) return voice.error();
      const auto t0 = std::chrono::steady_clock::now();
      auto audio = engine_->synthesize(request.text, *voice, cancel);
      if (!audio) return audio.error();
      out.stats.synth_ms = ms_since(t0);
      auto processed = post_process(*audio, request.post);
      auto converted = std::make_shared<AudioBuffer>(resample(processed.audio, request.target_rate));
      out.stats.audio_s = converted->duration_s();
      out.audio = std::move(converted);
      return std::nullopt;
    };
    auto err = attempt();
    if (err && fallback_ && engine_failure_is_fatal(*err) && !cancel.cancelled()) {
      // Mid-session failure of Qwen3-TTS (e.g. out of video memory): switch to PocketTTS.cpp and
      // speak this line with it.
      const std::string why = std::string(tts_error_name(err->code));
      LoadRequest fb = *fallback_;
      const EngineState before = worker_state_;
      load_on_worker(fb);
      worker_state_.requested_id = before.requested_id;
      worker_state_.fallback = true;
      worker_state_.error = why;
      publish_state();
      post([this, why] {
        if (deps_.notify) deps_.notify("Qwen3-TTS stopped working (" + why + "). Using PocketTTS.cpp for this session.");
      });
      if (engine_) err = attempt();
    }
    if (err) out.error = *err;
    finish();
  };
  push_job(std::move(job));
  return ticket;
}

void TtsService::cancel(SynthTicket ticket) {
  if (auto it = tokens_.find(ticket); it != tokens_.end()) it->second.cancel();
}

void TtsService::cancel_all() {
  for (auto& [t, token] : tokens_) token.cancel();
}

SynthTicket TtsService::prepare_all(std::vector<VoiceRef> voices, std::function<void(int, int)> progress,
                                    std::function<void(int, int)> done) {
  const SynthTicket ticket = next_ticket_++;
  Job job;
  job.ticket = ticket;
  tokens_[ticket] = job.cancel;
  const CancelToken cancel = job.cancel;
  job.run = [this, voices = std::move(voices), progress, done, cancel, ticket] {
    int ok = 0, failed = 0;
    const int total = static_cast<int>(voices.size());
    for (const auto& v : voices) {
      if (cancel.cancelled()) break;
      SynthStats stats;
      if (prepare_on_worker(v, cancel, stats)) ++ok;
      else ++failed;
      const int n = ok + failed;
      post([progress, n, total] {
        if (progress) progress(n, total);
      });
    }
    post([this, done, ok, failed, ticket] {
      tokens_.erase(ticket);
      if (done) done(ok, failed);
    });
  };
  push_job(std::move(job));
  return ticket;
}

}  // namespace ulana
