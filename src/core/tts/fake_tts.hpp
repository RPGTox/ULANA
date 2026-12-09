// Fake speaking engine and voice designer: deterministic audio, scripted failures,
// call counters. Thread-safe enough for the TTS / design worker threads (counters are atomic, the
// scripted state is set before use).
#pragma once

#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>

#include "core/tts/tts.hpp"
#include "core/tts/voice_designer.hpp"
#include "core/util/fnv.hpp"

namespace ulana {

class FakeTts final : public ITts {
 public:
  explicit FakeTts(std::string id = "pocket") : id_(std::move(id)) {}

  // --- scripting ---
  std::optional<TtsError> load_error;                   // load() fails with this
  std::set<std::string> failing_voices;                 // prepare_voice fails (BadClip) for these names
  std::optional<TtsError> synth_error;                  // every synthesize() fails with this
  int fail_synth_after = -1;                            // synthesize() fails once this many calls succeeded
  double seconds_per_char = 0.05;                       // audio length of a line
  std::chrono::milliseconds synth_delay{0};             // simulated synthesis time
  std::shared_ptr<std::set<std::string>> disk_cache = std::make_shared<std::set<std::string>>();

  // --- observations ---
  std::atomic<int> loads{0}, prepares{0}, encodes{0}, synths{0}, unloads{0};
  TtsLoadOptions last_options;
  std::string last_text;
  std::string last_voice;  // name of the voice of the last synthesized line

  std::string_view engine_id() const override { return id_; }

  Expected<void, TtsError> load(const TtsLoadOptions& o) override {
    ++loads;
    last_options = o;
    if (load_error) return unexpected(*load_error);
    loaded_ = true;
    return {};
  }

  Expected<PreparedVoice, TtsError> prepare_voice(const VoiceRef& v, const std::string& key,
                                                 const std::filesystem::path& cache_dir, const CancelToken& cancel) override {
    ++prepares;
    if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
    if (failing_voices.contains(v.name)) return unexpected(TtsError{TtsError::Code::BadClip, "bad clip " + v.name});
    PreparedVoice p{id_, key, v, cache_dir, nullptr, false};
    std::lock_guard lock(mu_);
    if (!cache_dir.empty() && disk_cache->contains(key)) {
      p.from_cache = true;
    } else {
      ++encodes;
      if (!cache_dir.empty()) disk_cache->insert(key);
    }
    return p;
  }

  Expected<AudioBuffer, TtsError> synthesize(std::string_view text, const PreparedVoice& voice, const CancelToken& cancel) override {
    if (synth_delay.count() > 0) {
      const auto until = std::chrono::steady_clock::now() + synth_delay;
      while (std::chrono::steady_clock::now() < until) {
        if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
    if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
    if (synth_error) return unexpected(*synth_error);
    if (fail_synth_after >= 0 && synths.load() >= fail_synth_after) {
      fail_synth_after = -1;
      return unexpected(TtsError{TtsError::Code::OutOfMemory, "scripted failure"});
    }
    ++synths;
    {
      std::lock_guard lock(mu_);
      last_text = std::string(text);
      last_voice = voice.voice.name;
    }
    AudioBuffer a;
    a.sample_rate = kTtsSampleRate;
    const auto n = static_cast<std::size_t>(seconds_per_char * static_cast<double>(text.size()) * kTtsSampleRate);
    a.samples.resize(n);
    const double freq = 200.0 + static_cast<double>(fnv1a64(voice.voice.name) % 200);
    for (std::size_t i = 0; i < n; ++i) a.samples[i] = 0.3f * static_cast<float>(std::sin(2.0 * 3.14159265 * freq * static_cast<double>(i) / kTtsSampleRate));
    return a;
  }

  void unload() override {
    ++unloads;
    loaded_ = false;
  }
  bool loaded() const { return loaded_; }

 private:
  std::string id_;
  bool loaded_ = false;
  std::mutex mu_;
};

class FakeVoiceDesigner final : public IVoiceDesigner {
 public:
  explicit FakeVoiceDesigner(std::string id = "kokoro") : id_(std::move(id)) {}

  std::optional<TtsError> design_error;
  std::vector<KokoroPreset> preset_list;
  std::chrono::milliseconds delay{0};
  std::atomic<int> designs{0};
  DesignRequest last_request;

  std::string_view designer_id() const override { return id_; }
  std::string model_id() const override { return "fake-" + id_; }
  std::vector<KokoroPreset> presets() const override { return preset_list; }

  Expected<AudioBuffer, TtsError> design(const DesignRequest& r, const CancelToken& cancel) override {
    const auto until = std::chrono::steady_clock::now() + delay;
    while (std::chrono::steady_clock::now() < until) {
      if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (cancel.cancelled()) return unexpected(TtsError{TtsError::Code::Cancelled, ""});
    {
      std::lock_guard lock(mu_);
      last_request = r;
    }
    if (design_error) return unexpected(*design_error);
    ++designs;
    AudioBuffer a;
    a.samples.resize(kTtsSampleRate * 2);
    const double freq = 150.0 + static_cast<double>(r.seed % 300);
    for (std::size_t i = 0; i < a.samples.size(); ++i)
      a.samples[i] = 0.3f * static_cast<float>(std::sin(2.0 * 3.14159265 * freq * static_cast<double>(i) / kTtsSampleRate));
    return a;
  }

 private:
  std::string id_;
  std::mutex mu_;
};

}  // namespace ulana
