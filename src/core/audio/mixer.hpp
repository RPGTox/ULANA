// Mixer: plays voice lines on the audio thread.
// The UI thread sends commands through a lock-free ring; render() (audio thread) never locks,
// allocates or frees. Buffers stay owned by the UI thread until the mixer reports the line
// finished, so the audio thread only holds raw pointers.
// Gains are smoothed per sample (one-pole), so position updates never click; stop fades out.
#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include "core/audio/audio_output.hpp"
#include "core/audio/spatializer.hpp"
#include "core/util/spsc_ring.hpp"

namespace ulana {

struct MixerEvent {
  enum class Kind { Started, Finished };
  Kind kind = Kind::Started;
  std::uint64_t id = 0;
  bool interrupted = false;  // Finished because of stop()
};

class Mixer final : public IRenderSource {
 public:
  static constexpr int kMaxVoices = 8;
  static constexpr float kStopFadeMs = 20.0f;

  Mixer();

  // --- UI thread ---
  // `samples` (mono, at the output device's rate) must stay alive until Finished is reported.
  bool play(std::uint64_t id, const float* samples, std::size_t count, StereoGains gains);
  bool set_gains(std::uint64_t id, StereoGains target);
  bool stop(std::uint64_t id);
  bool stop_all();
  // Holds a line where it is (a short fade, then silence; its position stops) or lets it go on (fade in).
  // A paused line still stops with stop() / stop_all().
  bool pause(std::uint64_t id);
  bool resume(std::uint64_t id);
  void set_volume(float volume);  // master x voice volume, smoothed
  void set_smoothing_ms(float ms) { smoothing_ms_.store(ms); }
  // Events reported by the audio thread since the last call.
  std::vector<MixerEvent> poll_events();
  int playing() const { return playing_.load(std::memory_order_acquire); }

  // --- audio thread ---
  void render(float* stereo, int frames, int sample_rate) override;

 private:
  struct Command {
    enum class Type { Play, Gains, Stop, StopAll, Pause, Resume } type = Type::Play;
    std::uint64_t id = 0;
    const float* samples = nullptr;
    std::size_t count = 0;
    float left = 1, right = 1;
  };
  struct Slot {
    bool active = false;
    std::uint64_t id = 0;
    const float* samples = nullptr;
    std::size_t count = 0, pos = 0;
    float gl = 1, gr = 1, tl = 1, tr = 1;  // current and target gains
    bool stopping = false;
    int fade_total = 0, fade_left = 0;  // stop fade, in frames (set at the first rendered frame)
    bool paused = false;
    float hold = 1;  // 1 = playing, 0 = held (pause / resume fade)
  };
  void apply(const Command& c);
  void finish(Slot& s, bool interrupted);

  SpscRing<Command> commands_{256};
  SpscRing<MixerEvent> events_{256};
  Slot slots_[kMaxVoices];
  std::atomic<float> volume_{1.0f};
  std::atomic<float> smoothing_ms_{50.0f};
  float volume_now_ = 1.0f;
  std::atomic<int> playing_{0};
};

}  // namespace ulana
