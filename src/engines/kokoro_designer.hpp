// IVoiceDesigner with Kokoro-82M voice merging: the blend of
// preset voices (weighted average of their style vectors) speaks a fixed reference paragraph in the
// design language; the clip is what the speaking engine then clones. Kokoro is not a speaking engine.
#pragma once

#include <filesystem>
#include <memory>

#include "core/tts/voice_designer.hpp"

namespace ulana::engines {

namespace kokoro {
class Kokoro;
}

class KokoroDesigner final : public IVoiceDesigner {
 public:
  // `models_dir`: models/kokoro (onnx/model_quantized.onnx, voices/*.bin, tokenizer.json).
  explicit KokoroDesigner(std::filesystem::path models_dir);
  ~KokoroDesigner() override;

  std::string_view designer_id() const override { return "kokoro"; }
  std::string model_id() const override { return "onnx-community/Kokoro-82M-v1.0-ONNX/model_quantized@1939ad2"; }
  Expected<AudioBuffer, TtsError> design(const DesignRequest& request, const CancelToken& cancel) override;
  std::vector<KokoroPreset> presets() const override { return presets_; }

  // The reference paragraph spoken by a designed voice, per design language.
  static const char* reference_text(std::string_view language);

 private:
  std::filesystem::path models_dir_;
  std::vector<KokoroPreset> presets_;
  std::unique_ptr<kokoro::Kokoro> model_;
};

}  // namespace ulana::engines
