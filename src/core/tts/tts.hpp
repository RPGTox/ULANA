// ITts: a speaking engine. Real implementations in
// src/engines (PocketTTS.cpp, Qwen3-TTS); FakeTts in core/tts/fake_tts.hpp. Called only from the
// TTS worker thread.
#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include "core/audio/audio_buffer.hpp"
#include "core/expected.hpp"
#include "core/tts/language.hpp"
#include "core/tts/voice.hpp"
#include "core/util/cancel.hpp"

namespace ulana {

struct TtsError {
  enum class Code { ModelMissing, NoDevice, OutOfMemory, BadClip, Cancelled, Internal };
  Code code = Code::Internal;
  std::string detail;
};
std::string_view tts_error_name(TtsError::Code c);

struct TtsLoadOptions {
  LanguageCode language = "en";
  std::filesystem::path model_dir;   // PocketTTS.cpp: models/pocket_tts/<language>; Qwen3: models/qwen3_tts
  std::filesystem::path root;        // ULANA's root (GGML backends, espeak-ng data)
  // The engine's own cache folder (user/voice_cache/<engine>/engine), approved by IFileSystem and
  // created by TtsService; empty = no disk cache (folder not writable).
  std::filesystem::path engine_cache_dir;
  int threads = 2;
  std::string precision = "fp32";    // PocketTTS.cpp model files: fp32 (clean) or int8 (faster, may crackle)
  float temperature = 0;             // 0 = model default
  float eos_threshold = -4.0f;
  int eos_extra_frames = 1;
  float noise_clamp = 0;
  bool use_gpu = true;
};

// A voice prepared by one engine (cloned once). `data` is engine-specific.
struct PreparedVoice {
  std::string engine_id;
  std::string key;                    // VoiceCacheKey
  VoiceRef voice;
  std::filesystem::path cache_dir;    // empty = kept in memory only
  std::shared_ptr<const void> data;
  bool from_cache = false;            // restored from the disk cache (no encoding)
};

class ITts {
 public:
  virtual ~ITts() = default;
  virtual std::string_view engine_id() const = 0;  // "pocket" | "qwen3"
  virtual std::string precision() const { return "int8"; }
  // Loads the model and warms it up.
  virtual Expected<void, TtsError> load(const TtsLoadOptions& options) = 0;
  // Prepares (clones) a voice; `cache_dir` was approved by IFileSystem::check_write or is empty.
  virtual Expected<PreparedVoice, TtsError> prepare_voice(const VoiceRef& voice, const std::string& key,
                                                         const std::filesystem::path& cache_dir,
                                                         const CancelToken& cancel) = 0;
  // Synthesises one whole line at 24 kHz (no streaming playback).
  virtual Expected<AudioBuffer, TtsError> synthesize(std::string_view text, const PreparedVoice& voice,
                                                     const CancelToken& cancel) = 0;
  virtual void unload() = 0;
};

}  // namespace ulana
