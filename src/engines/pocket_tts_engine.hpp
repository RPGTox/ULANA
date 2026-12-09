// ITts over our PocketTTS.cpp fork: one engine
// handle per language model folder, warmed up at load, whole-line synthesis.
//
// Voice cache: PocketTTS.cpp caches each voice (.emb Mimi embedding, .kv conditioned
// state) in one folder, named from a hash of the clip's absolute path. ULANA keeps a copy of those
// two files in its content-addressed folder user/voice_cache/pocket/<key>/, and restores them into
// PocketTTS.cpp's folder when they are missing there (the ULANA folder was copied or moved): a voice is
// never cloned twice for the same clip content and model.
#pragma once

#include <filesystem>
#include <string>

#include "core/tts/tts.hpp"

namespace ulana::engines {

class PocketTtsEngine final : public ITts {
 public:
  PocketTtsEngine() = default;
  ~PocketTtsEngine() override;

  std::string_view engine_id() const override { return "pocket"; }
  std::string precision() const override { return precision_; }
  Expected<void, TtsError> load(const TtsLoadOptions& options) override;
  Expected<PreparedVoice, TtsError> prepare_voice(const VoiceRef& voice, const std::string& key,
                                                 const std::filesystem::path& cache_dir, const CancelToken& cancel) override;
  Expected<AudioBuffer, TtsError> synthesize(std::string_view text, const PreparedVoice& voice, const CancelToken& cancel) override;
  void unload() override;

  // PocketTTS.cpp's cache file of a voice (same naming as pocket_tts.cpp cache::get_cache_path).
  std::filesystem::path pocket_cache_file(const std::filesystem::path& voice, const char* ext) const;

 private:
  Expected<AudioBuffer, TtsError> run(std::string_view text, const std::string& voice_utf8, const CancelToken& cancel);

  void* handle_ = nullptr;
  std::filesystem::path engine_cache_;
  std::string models_dir_, tokenizer_, cache_s_, voices_s_;
  std::string precision_ = "fp32";
  TtsLoadOptions options_;
};

}  // namespace ulana::engines
