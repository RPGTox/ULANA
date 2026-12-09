#include "core/stt/mic_session.hpp"

#include <vector>

namespace ulana {

using namespace std::chrono_literals;

namespace {
constexpr auto kPttTail = 200ms;  // push-to-talk keeps 200 ms after the release
constexpr auto kPoll = 40ms;      // audio is drained this often while listening / recording
}  // namespace

std::string_view mic_indicator_text(MicIndicator i) {
  switch (i) {
    case MicIndicator::Off: return "";
    case MicIndicator::Muted: return "Muted";
    case MicIndicator::Listening: return "Listening";
    case MicIndicator::Recording: return "Recording";
    case MicIndicator::Recognizing: return "Recognising\xE2\x80\xA6";
  }
  return "";
}

MicSession::MicSession(const IClock& clock, SpscRing<float>& ring) : clock_(clock), ring_(ring) {}

void MicSession::configure(InputMode mode, const VadSettings& vad, bool listen_while_speaking, bool no_input_sound) {
  const bool mode_changed = mode != mode_;
  mode_ = mode;
  vad_.set_settings(vad);
  listen_while_speaking_ = listen_while_speaking;
  no_input_sound_ = no_input_sound;
  if (mode_changed) {
    muted_ = false;
    if (state_ != State::Recognizing) enter(resting_state());
  }
}

MicSession::State MicSession::resting_state() const {
  if (!available_ || mode_ == InputMode::TypeOnly) return State::Off;
  if (mode_ == InputMode::PushToTalk) return State::Idle;
  if (muted_) return State::Muted;
  return open_mic_paused() ? State::Paused : State::Listening;
}

bool MicSession::open_mic_paused() const { return textbox_open_ || (voices_speaking_ && !listen_while_speaking_); }

void MicSession::enter(State s, bool force) {
  if (s == state_ && !force) return;
  // Leaving a capture or (re)arming open mic starts from a clean detector and fresh audio.
  if (s == State::Listening || s == State::Idle || s == State::Off || s == State::Muted || s == State::Paused) {
    vad_.reset();
    stop_at_.reset();
  }
  if (s == State::Listening && state_ != State::Capturing) ring_.clear();
  state_ = s;
  changed_ = true;
}

void MicSession::set_available(bool available) {
  available_ = available;
  if (state_ != State::Recognizing) enter(resting_state());
}

void MicSession::set_textbox_open(bool open) {
  textbox_open_ = open;
  if (mode_ != InputMode::OpenMic) return;
  if (open && (state_ == State::Listening || state_ == State::Capturing)) enter(State::Paused);  // the line is dropped
  else if (!open && state_ == State::Paused) enter(resting_state());
}

void MicSession::set_voices_speaking(bool speaking) {
  voices_speaking_ = speaking;
  if (mode_ != InputMode::OpenMic || listen_while_speaking_) return;
  if (speaking && state_ == State::Listening) enter(State::Paused);  // ULANA never transcribes its own voices
  else if (!speaking && state_ == State::Paused) enter(resting_state());
}

void MicSession::start_recording() {
  if (mode_ != InputMode::PushToTalk || state_ != State::Idle) return;
  ring_.clear();  // nothing from before the press
  vad_.begin_manual();
  state_ = State::Capturing;
  changed_ = true;
}

void MicSession::stop_recording() {
  if (!recording() || stop_at_) return;
  stop_at_ = clock_.now() + kPttTail;
}

void MicSession::cancel() {
  if (state_ == State::Capturing || state_ == State::Recognizing) enter(resting_state(), true);
}

void MicSession::toggle_mute() {
  if (mode_ != InputMode::OpenMic || !available_) return;
  muted_ = !muted_;
  if (state_ != State::Recognizing) enter(resting_state(), true);  // a sentence being captured is dropped
}

void MicSession::recognition_finished() {
  if (state_ == State::Recognizing) enter(resting_state());
}

MicSession::Output MicSession::poll() {
  Output out;
  float buf[1024];
  const bool feeding = state_ == State::Listening || state_ == State::Capturing;
  std::size_t n;
  while ((n = ring_.pop_n(buf, 1024)) > 0) {
    if (!feeding || out.utterance) continue;  // drained and dropped
    for (const auto& e : vad_.feed(buf, n)) {
      switch (e.kind) {
        case Vad::Event::Kind::SpeechStarted:
          if (state_ == State::Listening) {
            state_ = State::Capturing;
            changed_ = true;
          }
          break;
        case Vad::Event::Kind::Utterance:  // end of sentence (open mic) or max length
          out.utterance = e.audio;
          out.speech_s = e.speech_s;
          state_ = State::Recognizing;
          stop_at_.reset();
          changed_ = true;
          break;
        case Vad::Event::Kind::Discarded: enter(resting_state(), true); break;
        case Vad::Event::Kind::TimedOut:
          out.no_input_sound = no_input_sound_;
          muted_ = true;  // listening stops; the Talk key arms it again
          enter(resting_state(), true);
          break;
      }
    }
  }
  if (stop_at_ && clock_.now() >= *stop_at_ && state_ == State::Capturing) {
    stop_at_.reset();
    for (auto& e : vad_.end_manual()) {
      if (e.kind == Vad::Event::Kind::Utterance) {
        out.utterance = std::move(e.audio);
        out.speech_s = e.speech_s;
        state_ = State::Recognizing;
        changed_ = true;
      } else {
        enter(resting_state(), true);
      }
    }
  }
  out.changed = changed_;
  changed_ = false;
  return out;
}

std::optional<SteadyTime> MicSession::deadline() const {
  const SteadyTime now = clock_.now();
  std::optional<SteadyTime> d;
  if (state_ == State::Listening || state_ == State::Capturing) d = now + kPoll;
  if (stop_at_ && (!d || *stop_at_ < *d)) d = stop_at_;
  return d;
}

MicIndicator MicSession::indicator() const {
  switch (state_) {
    case State::Off:
    case State::Idle: return MicIndicator::Off;
    case State::Listening:
    case State::Paused: return MicIndicator::Listening;
    case State::Capturing: return MicIndicator::Recording;
    case State::Recognizing: return MicIndicator::Recognizing;
    case State::Muted: return MicIndicator::Muted;
  }
  return MicIndicator::Off;
}

}  // namespace ulana
