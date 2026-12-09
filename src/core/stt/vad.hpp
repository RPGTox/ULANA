// Energy voice activity detection. Pure: fed with 16 kHz
// mono samples, timed by the sample count (deterministic in tests). Frames of 20 ms.
//   open mic: speech starts after `start_ms` above the threshold (with `pre_roll_ms` kept from before),
//             ends after `pause_threshold_s` below it; < `min_speech_s` of speech is discarded;
//             cut at `max_utterance_s`; nothing for `listen_timeout_s` (0 = never) -> timed out.
//   push-to-talk (manual): everything between begin_manual() and end_manual() is the utterance,
//             with the same min / max rules.
#pragma once

#include <cstddef>
#include <deque>
#include <vector>

#include "core/audio/audio_buffer.hpp"

namespace ulana {

struct VadSettings {
  double audio_threshold_db = -40;
  double start_ms = 60;
  double pause_threshold_s = 1.0;
  double pre_roll_ms = 300;
  double min_speech_s = 0.3;
  double max_utterance_s = 25;
  double listen_timeout_s = 30;  // 0 = never
};

class Vad {
 public:
  enum class State { Listening, Capturing, Manual, TimedOut };
  struct Event {
    enum class Kind { SpeechStarted, Utterance, Discarded, TimedOut };
    Kind kind = Kind::SpeechStarted;
    AudioBuffer audio;      // Utterance only
    double speech_s = 0;    // speech frames in the utterance
  };

  explicit Vad(VadSettings s = {}, int sample_rate = kMicSampleRate);
  void set_settings(const VadSettings& s) { s_ = s; }

  std::vector<Event> feed(const float* samples, std::size_t n);
  // Back to listening (open mic armed again; the listen timeout restarts). Drops any capture.
  void reset();
  void begin_manual();
  std::vector<Event> end_manual();

  State state() const { return state_; }
  double last_frame_db() const { return last_db_; }

 private:
  void on_frame(const float* f, std::vector<Event>& out);
  Event finish();

  VadSettings s_;
  int rate_;
  std::size_t frame_;  // samples per 20 ms frame
  State state_ = State::Listening;
  std::vector<float> partial_;     // incomplete frame
  std::deque<float> pre_roll_;     // listening: last pre_roll_ms of audio
  std::vector<float> capture_;
  std::size_t loud_run_ = 0;       // listening: consecutive loud frames
  std::size_t silent_run_ = 0;     // capturing: consecutive quiet frames
  std::size_t speech_frames_ = 0;
  std::size_t listen_frames_ = 0;  // frames since listening started (timeout)
  double last_db_ = -100;
};

}  // namespace ulana
