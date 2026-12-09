// IStt over whisper.cpp v1.9.1: model loaded on the STT worker, CPU by default (the
// game keeps the graphics card), greedy decoding, no context between sentences, non-speech tokens
// suppressed, cancellable through whisper's abort callback.
#pragma once

#include <string>

#include "core/stt/stt.hpp"

struct whisper_context;

namespace ulana::engines {

class WhisperStt final : public IStt {
 public:
  WhisperStt() = default;
  ~WhisperStt() override;

  Expected<void, SttError> load(const SttOptions& options) override;
  Expected<std::string, SttError> transcribe(const AudioBuffer& pcm16k, const CancelToken& cancel) override;
  void set_language(std::string language, bool translate) override;

 private:
  whisper_context* ctx_ = nullptr;
  SttOptions options_;
};

}  // namespace ulana::engines
