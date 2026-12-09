// MicSession: the microphone's state on the UI thread. Fed by the capture ring (16 kHz mono) and the clock;
// commanded by the Talk key, the tray, the text box and the voices. Pure logic: no device, no
// engine (the utterances it produces go to SttService).
#pragma once

#include <optional>

#include "core/audio/audio_buffer.hpp"
#include "core/clock.hpp"
#include "core/stt/talk_key_controller.hpp"
#include "core/stt/vad.hpp"
#include "core/util/spsc_ring.hpp"

namespace ulana {

enum class MicIndicator { Off, Muted, Listening, Recording, Recognizing };
std::string_view mic_indicator_text(MicIndicator i);

class MicSession {
 public:
  enum class State { Off, Idle, Listening, Capturing, Recognizing, Paused, Muted };

  struct Output {
    std::optional<AudioBuffer> utterance;  // to recognise
    double speech_s = 0;
    bool no_input_sound = false;           // listen timeout ended with nothing heard
    bool changed = false;                  // indicator / state changed
  };

  MicSession(const IClock& clock, SpscRing<float>& ring);

  void configure(InputMode mode, const VadSettings& vad, bool listen_while_speaking, bool no_input_sound);
  void set_available(bool available);  // mic enabled and a device open
  void set_textbox_open(bool open);
  void set_voices_speaking(bool speaking);

  void start_recording();  // push-to-talk press
  void stop_recording();   // push-to-talk release: 200 ms tail, then recognise
  void cancel();           // tray off, target lost, Speak during push-to-talk, engine request: no line
  void toggle_mute();
  void recognition_finished();

  Output poll();
  std::optional<SteadyTime> deadline() const;

  State state() const { return state_; }
  MicIndicator indicator() const;
  InputMode mode() const { return mode_; }
  bool recording() const { return state_ == State::Capturing && mode_ == InputMode::PushToTalk; }
  double level_db() const { return vad_.last_frame_db(); }

 private:
  State resting_state() const;  // where the session rests when nothing happens
  void enter(State s, bool force = false);
  bool open_mic_paused() const;

  const IClock& clock_;
  SpscRing<float>& ring_;
  Vad vad_;
  InputMode mode_ = InputMode::PushToTalk;
  bool listen_while_speaking_ = false;
  bool no_input_sound_ = true;
  bool available_ = false;
  bool textbox_open_ = false;
  bool voices_speaking_ = false;
  bool muted_ = false;
  State state_ = State::Off;
  std::optional<SteadyTime> stop_at_;  // push-to-talk tail end
  bool changed_ = false;
};

}  // namespace ulana
