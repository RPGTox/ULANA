#include "core/stt/vad.hpp"

#include <algorithm>
#include <cmath>

namespace ulana {

Vad::Vad(VadSettings s, int sample_rate) : s_(s), rate_(sample_rate), frame_(static_cast<std::size_t>(sample_rate / 50)) {}

void Vad::reset() {
  state_ = State::Listening;
  partial_.clear();
  pre_roll_.clear();
  capture_.clear();
  loud_run_ = silent_run_ = speech_frames_ = listen_frames_ = 0;
}

void Vad::begin_manual() {
  reset();
  state_ = State::Manual;
}

std::vector<Vad::Event> Vad::end_manual() {
  std::vector<Event> out;
  if (state_ != State::Manual) return out;
  if (!partial_.empty()) {
    capture_.insert(capture_.end(), partial_.begin(), partial_.end());
    partial_.clear();
  }
  out.push_back(finish());
  return out;
}

std::vector<Vad::Event> Vad::feed(const float* samples, std::size_t n) {
  std::vector<Event> out;
  for (std::size_t i = 0; i < n; ++i) {
    partial_.push_back(samples[i]);
    if (partial_.size() == frame_) {
      on_frame(partial_.data(), out);
      partial_.clear();
    }
  }
  return out;
}

Vad::Event Vad::finish() {
  Event e;
  const double speech_s = static_cast<double>(speech_frames_) * 0.02;
  const double total_s = static_cast<double>(capture_.size()) / rate_;
  // Push-to-talk counts the whole recording as speech; open mic counts the loud frames.
  const double counted = state_ == State::Manual ? total_s : speech_s;
  if (counted < s_.min_speech_s) {
    e.kind = Event::Kind::Discarded;
  } else {
    e.kind = Event::Kind::Utterance;
    e.audio.sample_rate = rate_;
    e.audio.samples = std::move(capture_);
    e.speech_s = counted;
  }
  const bool manual = state_ == State::Manual;
  reset();
  if (manual) state_ = State::Listening;
  return e;
}

void Vad::on_frame(const float* f, std::vector<Event>& out) {
  double sum = 0;
  for (std::size_t i = 0; i < frame_; ++i) sum += static_cast<double>(f[i]) * f[i];
  const double rms = std::sqrt(sum / static_cast<double>(frame_));
  last_db_ = rms <= 1e-10 ? -100.0 : 20.0 * std::log10(rms);
  const bool loud = last_db_ >= s_.audio_threshold_db;
  const auto max_samples = static_cast<std::size_t>(s_.max_utterance_s * rate_);

  switch (state_) {
    case State::TimedOut: return;
    case State::Manual: {
      capture_.insert(capture_.end(), f, f + frame_);
      if (loud) ++speech_frames_;
      if (capture_.size() >= max_samples) out.push_back(finish());
      return;
    }
    case State::Listening: {
      ++listen_frames_;
      for (std::size_t i = 0; i < frame_; ++i) pre_roll_.push_back(f[i]);
      const auto keep = static_cast<std::size_t>(s_.pre_roll_ms / 1000.0 * rate_) + frame_ * (loud_run_ + 1);
      while (pre_roll_.size() > keep) pre_roll_.pop_front();
      loud_run_ = loud ? loud_run_ + 1 : 0;
      const auto start_frames = static_cast<std::size_t>(std::max(1.0, std::ceil(s_.start_ms / 20.0)));
      if (loud_run_ >= start_frames) {
        state_ = State::Capturing;
        capture_.assign(pre_roll_.begin(), pre_roll_.end());
        pre_roll_.clear();
        speech_frames_ = loud_run_;
        silent_run_ = 0;
        loud_run_ = 0;
        out.push_back({Event::Kind::SpeechStarted, {}, 0});
        return;
      }
      if (s_.listen_timeout_s > 0 && static_cast<double>(listen_frames_) * 0.02 >= s_.listen_timeout_s) {
        state_ = State::TimedOut;
        pre_roll_.clear();
        out.push_back({Event::Kind::TimedOut, {}, 0});
      }
      return;
    }
    case State::Capturing: {
      capture_.insert(capture_.end(), f, f + frame_);
      if (loud) {
        ++speech_frames_;
        silent_run_ = 0;
      } else {
        ++silent_run_;
      }
      const bool paused = static_cast<double>(silent_run_) * 0.02 >= s_.pause_threshold_s;
      if (paused) {
        // Keep 0.2 s of the trailing silence, drop the rest of the pause.
        const auto tail = static_cast<std::size_t>(0.2 * rate_);
        const auto silence = silent_run_ * frame_;
        if (silence > tail) capture_.resize(capture_.size() - (silence - tail));
        out.push_back(finish());
      } else if (capture_.size() >= max_samples) {
        out.push_back(finish());
      }
      return;
    }
  }
}

}  // namespace ulana
