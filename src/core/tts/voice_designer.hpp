// IVoiceDesigner: makes the reference clip of a
// brand new original voice. Kokoro (blend of preset voices) or Qwen3-TTS VoiceDesign (description).
// Called only from the design worker thread.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/audio/audio_buffer.hpp"
#include "core/tts/language.hpp"
#include "core/tts/tts.hpp"
#include "core/tts/voice.hpp"

namespace ulana {

struct KokoroPreset {
  std::string id;          // "af_bella"
  Gender gender = Gender::Unknown;
  std::string prefix;      // language prefix letter(s) of the id ("a", "b", "f", ...)
};

// A blend: 2-3 presets, weights > 0 summing to 1.
struct BlendPart {
  std::string preset;
  double weight = 0;
};
struct BlendSpec {
  std::vector<BlendPart> presets;
  LanguageCode language = "en";  // language the reference clip is spoken in
  std::vector<std::string> fallbacks_used;  // "english_presets", "other_gender"
};

struct DesignRequest {
  std::string voice_name;
  CharacterVoiceFacts facts;
  LanguageCode language = "en";
  std::optional<BlendSpec> blend;           // Kokoro
  std::optional<std::string> description;   // Qwen3 VoiceDesign (filled template)
  std::uint64_t seed = 0;
  std::filesystem::path root;               // ULANA's root (espeak-ng data, backends)
  std::filesystem::path model_dir;
};

class IVoiceDesigner {
 public:
  virtual ~IVoiceDesigner() = default;
  virtual std::string_view designer_id() const = 0;  // "kokoro" | "qwen3"
  virtual std::string model_id() const = 0;          // recorded in the description file
  virtual Expected<AudioBuffer, TtsError> design(const DesignRequest& request, const CancelToken& cancel) = 0;
  // Kokoro: the preset voices available (empty for Qwen3).
  virtual std::vector<KokoroPreset> presets() const { return {}; }
};

}  // namespace ulana
