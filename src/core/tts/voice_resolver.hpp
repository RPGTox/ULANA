// VoiceResolver: which voice
// a character speaks with, and which step chose it. Pure function, tested exhaustively.
//   narrator / player settings -> voice named by the character data (missing: designed under that name)
//   -> clip named like the character -> voice hint of the game mod (missing: designed)
//   -> race + gender table of the profile -> gendered default.
// No voices are shipped: the narrator / player settings, the first matching table row and the gendered
// default name a voice; when it has no clip and design is on, it is designed under that name from the row's (or the
// default's) race and gender (VoiceChoice::design_facts). Design off: the next rows, as before.
#pragma once

#include <string>

#include "core/games/profile.hpp"
#include "core/tts/voice.hpp"
#include "core/tts/voice_library.hpp"

namespace ulana {

struct ResolverSettings {
  std::string narrator_voice, player_voice;
  std::string default_male, default_female;
  Gender unknown_gender_uses = Gender::Male;
  bool design_enabled = true;
};

VoiceChoice choose_voice(const CharacterVoiceFacts& facts, const VoiceLibrary& library, const ProfileVoices& profile,
                         const ResolverSettings& settings);

// The step-6 default voice for a gender (used for the "retry with the default voice" rule).
std::optional<VoiceRef> default_voice_for(Gender gender, const VoiceLibrary& library, const ResolverSettings& settings);

}  // namespace ulana
