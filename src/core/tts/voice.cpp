#include "core/tts/voice.hpp"

#include "core/text.hpp"

namespace ulana {

std::string_view voice_source_name(VoiceSource s) {
  switch (s) {
    case VoiceSource::User: return "user";
    case VoiceSource::Designed: return "designed";
  }
  return "user";
}

Gender parse_gender(std::string_view s) {
  const std::string g = ascii_lower(trim(s));
  if (g == "male" || g == "m" || g == "man") return Gender::Male;
  if (g == "female" || g == "f" || g == "woman") return Gender::Female;
  return Gender::Unknown;
}

std::string_view gender_name(Gender g) {
  switch (g) {
    case Gender::Male: return "male";
    case Gender::Female: return "female";
    case Gender::Unknown: return "unknown";
  }
  return "unknown";
}

std::string_view voice_step_name(VoiceChoiceStep s) {
  switch (s) {
    case VoiceChoiceStep::Player: return "player";
    case VoiceChoiceStep::Narrator: return "narrator";
    case VoiceChoiceStep::Named: return "named";
    case VoiceChoiceStep::Hint: return "hint";
    case VoiceChoiceStep::Designed: return "designed";
    case VoiceChoiceStep::CharacterName: return "character_name";
    case VoiceChoiceStep::RaceGender: return "race_gender";
    case VoiceChoiceStep::Default: return "default";
    case VoiceChoiceStep::RetryDefault: return "retry_default";
    case VoiceChoiceStep::None: return "none";
  }
  return "none";
}

}  // namespace ulana
