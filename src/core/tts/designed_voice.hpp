// Designed voice description file: user/games/<id>/voices/designed/<Name>.json, written
// before <Name>.wav.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/tts/voice.hpp"
#include "core/tts/voice_designer.hpp"

namespace ulana {

struct DesignedVoiceDescription {
  std::string voice_name;
  std::string designer;        // "kokoro" | "qwen3"
  std::string model_id, model_revision;
  std::uint64_t seed = 0;
  LanguageCode language = "en";
  std::optional<BlendSpec> blend;            // kokoro
  std::optional<std::string> description;    // qwen3
  std::vector<std::string> fallbacks_used;
  std::string kind = "missing";              // missing | regenerate | blend_editor
  std::string created;                       // ISO 8601 UTC
  CharacterVoiceFacts first_character;
  std::string ulana_version;
};

std::string designed_to_json(const DesignedVoiceDescription& d);
std::optional<DesignedVoiceDescription> designed_from_json(std::string_view text);

// File name of a voice name: characters Windows or Linux refuse (<>:"/\|?* and controls) become '_'.
std::string voice_file_stem(std::string_view voice_name);

}  // namespace ulana
