// BlendChooser: the Kokoro blend of a missing voice name, chosen
// deterministically so the same name (and character data) gives the same voice on every machine,
// compiler and standard library:
//   seed = FNV-1a 64 of the folded voice name; std::mt19937_64 (its output is fixed by the standard);
//   the distributions are written here (std::uniform_*_distribution differs between libraries).
// Presets: same gender and design language (preferred presets of the profile first); German, Dutch
// and other languages without presets use the English ones; no preset of that gender in the
// language -> the other gender. Both fallbacks are recorded.
#pragma once

#include <optional>

#include <string>
#include <vector>

#include "core/games/profile.hpp"
#include "core/tts/voice_designer.hpp"

namespace ulana {

// Kokoro preset ids encode language and gender: "af_bella" = American English, female.
KokoroPreset preset_from_id(std::string_view id);

BlendSpec choose_blend(const std::string& voice_name, const CharacterVoiceFacts& facts, const LanguageCode& language,
                       const std::vector<KokoroPreset>& presets, const ProfileVoices& profile,
                       std::optional<std::uint64_t> seed = std::nullopt);

// Seed of a voice's first design: from its name only, so the same name gives the same voice on
// every machine.
std::uint64_t design_seed(std::string_view voice_name);
// Seed of a regenerate: the name mixed with a time stamp, so each regenerate is a new voice
// (before, it rebuilt the same voice). Saved in the .json like any seed.
std::uint64_t regenerate_seed(std::string_view voice_name, std::int64_t stamp_ns);

}  // namespace ulana
