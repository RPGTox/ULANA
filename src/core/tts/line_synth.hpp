// ILineSynthesizer: what the playback queue asks of the TTS service: synthesise a
// line with a voice, post-processed and converted to the output rate, result delivered on the UI
// thread. TtsService implements it; tests use a scripted fake.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "core/audio/audio_buffer.hpp"
#include "core/audio/post_process.hpp"
#include "core/tts/tts.hpp"
#include "core/tts/voice.hpp"

namespace ulana {

struct SynthRequest {
  std::uint64_t line_id = 0;
  std::string text;
  VoiceRef voice;
  int target_rate = 48000;  // output device rate
  PostProcessSettings post;
};

struct SynthStats {
  std::string engine;
  LanguageCode language;
  bool voice_prepared_now = false;  // the voice was cloned for this line
  bool voice_from_disk_cache = false;
  double prepare_ms = 0;
  double synth_ms = 0;
  double audio_s = 0;               // after post-processing
};

struct SynthOutcome {
  std::optional<TtsError> error;              // set when the line could not be synthesised
  std::shared_ptr<const AudioBuffer> audio;   // at target_rate; empty buffer = nothing to say
  SynthStats stats;
};

using SynthTicket = std::uint64_t;

class ILineSynthesizer {
 public:
  virtual ~ILineSynthesizer() = default;
  // `done` is called once, on the UI thread (also after cancel: error Cancelled).
  virtual SynthTicket synthesize(SynthRequest request, std::function<void(SynthOutcome)> done) = 0;
  virtual void cancel(SynthTicket ticket) = 0;
};

}  // namespace ulana
