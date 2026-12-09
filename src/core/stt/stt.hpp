// IStt: speech recognition. Real: whisper.cpp in src/engines;
// fake: core/stt/fake_stt.hpp. Called only from the STT worker thread.
#pragma once

#include <filesystem>
#include <string>

#include "core/audio/audio_buffer.hpp"
#include "core/expected.hpp"
#include "core/util/cancel.hpp"

namespace ulana {

struct SttError {
  enum class Code { ModelMissing, Cancelled, Internal };
  Code code = Code::Internal;
  std::string detail;
};

struct SttOptions {
  std::filesystem::path model;  // models/whisper/ggml-<model>.bin
  std::filesystem::path root;   // GGML backends folder
  std::string language = "en";  // ISO 639-1 or "auto"
  bool translate = false;
  int threads = 4;
  bool use_gpu = false;
};

class IStt {
 public:
  virtual ~IStt() = default;
  virtual Expected<void, SttError> load(const SttOptions& options) = 0;
  // Input: 16 kHz mono. Returns the trimmed text (may be empty).
  virtual Expected<std::string, SttError> transcribe(const AudioBuffer& pcm16k, const CancelToken& cancel) = 0;
  // Language / translate change without reloading the model.
  virtual void set_language(std::string language, bool translate) = 0;
};

}  // namespace ulana
