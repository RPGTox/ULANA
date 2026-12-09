// Scripted ILineSynthesizer for the playback queue tests: requests wait until the test completes them.
#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <vector>

#include "core/tts/line_synth.hpp"

namespace ulana::test {

class FakeLineSynth final : public ulana::ILineSynthesizer {
 public:
  struct Pending {
    ulana::SynthTicket ticket;
    ulana::SynthRequest request;
    std::function<void(ulana::SynthOutcome)> done;
  };
  std::deque<Pending> pending;
  std::vector<ulana::SynthTicket> cancelled;
  int requests = 0;

  ulana::SynthTicket synthesize(ulana::SynthRequest r, std::function<void(ulana::SynthOutcome)> done) override {
    ++requests;
    pending.push_back({++next_, std::move(r), std::move(done)});
    return next_;
  }
  void cancel(ulana::SynthTicket t) override {
    cancelled.push_back(t);
    for (auto it = pending.begin(); it != pending.end(); ++it) {
      if (it->ticket == t) {
        auto done = std::move(it->done);
        pending.erase(it);
        done(ulana::SynthOutcome{ulana::TtsError{ulana::TtsError::Code::Cancelled, ""}, nullptr, {}});
        return;
      }
    }
  }

  // Completes the oldest request with `seconds` of audio at its target rate (constant 0.5).
  void complete(double seconds) {
    auto p = std::move(pending.front());
    pending.pop_front();
    auto a = std::make_shared<ulana::AudioBuffer>();
    a->sample_rate = p.request.target_rate;
    a->samples.assign(static_cast<std::size_t>(seconds * p.request.target_rate), 0.5f);
    p.done(ulana::SynthOutcome{std::nullopt, a, {}});
  }
  void fail(ulana::TtsError::Code code) {
    auto p = std::move(pending.front());
    pending.pop_front();
    p.done(ulana::SynthOutcome{ulana::TtsError{code, "scripted"}, nullptr, {}});
  }

 private:
  ulana::SynthTicket next_ = 0;
};

}  // namespace ulana::test
