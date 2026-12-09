// ITts and IVoiceDesigner over our qwen3-tts.cpp fork: Base 0.6B
// Q8_0 speaks (voice cloned from a speaker embedding, cached per voice), VoiceDesign 1.7B Q8_0 is
// loaded only for a design and freed right after. GPU through GGML Vulkan; no usable GPU -> NoDevice,
// so the TtsService falls back to PocketTTS.cpp.
#pragma once

#include <filesystem>
#include <functional>
#include <string>

#include "core/tts/tts.hpp"
#include "core/tts/voice_designer.hpp"

struct Qwen3Tts;

namespace ulana::engines {

// qwen3-tts.cpp chooses its backend from the QWEN3_TTS_BACKEND variable ("auto" = GPU first, "cpu");
// setting a process variable is platform code, so it is given by the entry point.
using SetEnv = std::function<void(const char* name, const char* value)>;

class QwenTtsEngine final : public ITts {
 public:
  explicit QwenTtsEngine(SetEnv set_env) : set_env_(std::move(set_env)) {}
  ~QwenTtsEngine() override;

  std::string_view engine_id() const override { return "qwen3"; }
  std::string precision() const override { return "q8_0"; }
  Expected<void, TtsError> load(const TtsLoadOptions& options) override;
  Expected<PreparedVoice, TtsError> prepare_voice(const VoiceRef& voice, const std::string& key,
                                                 const std::filesystem::path& cache_dir, const CancelToken& cancel) override;
  Expected<AudioBuffer, TtsError> synthesize(std::string_view text, const PreparedVoice& voice, const CancelToken& cancel) override;
  void unload() override;

 private:
  Qwen3Tts* tts_ = nullptr;
  TtsLoadOptions options_;
  int language_id_ = 2050;
  int width_ = 0;
  SetEnv set_env_;
};

class QwenVoiceDesigner final : public IVoiceDesigner {
 public:
  QwenVoiceDesigner(std::filesystem::path models_dir, SetEnv set_env)
      : models_dir_(std::move(models_dir)), set_env_(std::move(set_env)) {}
  std::string_view designer_id() const override { return "qwen3"; }
  std::string model_id() const override { return "Qwen/Qwen3-TTS-12Hz-1.7B-VoiceDesign-q8_0@5ecdb67"; }
  Expected<AudioBuffer, TtsError> design(const DesignRequest& request, const CancelToken& cancel) override;

 private:
  std::filesystem::path models_dir_;
  SetEnv set_env_;
};

// Error text of qwen3-tts.cpp -> error code (out of memory is told apart).
TtsError qwen_error(const std::string& text, TtsError::Code fallback = TtsError::Code::Internal);

// Audio-token cap for one line of `text` (see qwen_tts_engine.cpp).
int32_t audio_token_cap(std::string_view text);

}  // namespace ulana::engines
