// Voices: what the voice library
// indexes, what the resolver is given about a character, and what it answers.
#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace ulana {

// Priority order of voice folders: user > user designed. No game profile, profile archive or game mod ships voices, so there is no other source.
enum class VoiceSource { User, Designed };
std::string_view voice_source_name(VoiceSource s);

struct VoiceRef {
  std::string name;              // the voice name (file stem, or the designed voice's real name)
  std::filesystem::path path;    // the clip file
  VoiceSource source = VoiceSource::User;

  bool operator==(const VoiceRef&) const = default;
};

enum class Gender { Male, Female, Unknown };
Gender parse_gender(std::string_view s);
std::string_view gender_name(Gender g);

// What the resolver knows about a character: typed in the voice tester, or filled by the
// characters file and the game mod.
struct CharacterVoiceFacts {
  std::string name;
  std::string race;
  Gender gender = Gender::Unknown;
  std::string voice_model;  // voice named by the character data / override
  std::string voice_hint;   // voice named by the game mod (after a clip named like the character)
  std::optional<int> age;
  bool is_player = false;
  bool is_narrator = false;
};

enum class VoiceChoiceStep { Player, Narrator, Named, Hint, Designed, CharacterName, RaceGender, Default, RetryDefault, None };
std::string_view voice_step_name(VoiceChoiceStep s);

struct VoiceChoice {
  std::optional<VoiceRef> voice;
  VoiceChoiceStep step = VoiceChoiceStep::None;
  std::optional<std::string> pending_design;  // voice name being designed; the line waits for it
  // What the voice is designed from. A voice named by the profile's race / gender table or a default is
  // shared by many characters: it is designed from the table row (race, gender), never from whoever spoke first.
  // Empty: the character's own facts.
  std::optional<CharacterVoiceFacts> design_facts;
};

}  // namespace ulana
