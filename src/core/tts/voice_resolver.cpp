#include "core/tts/voice_resolver.hpp"

#include "core/text.hpp"

namespace ulana {

namespace {
VoiceChoice found(const VoiceRef& v, VoiceChoiceStep step) { return VoiceChoice{v, step, std::nullopt}; }
}  // namespace

std::optional<VoiceRef> default_voice_for(Gender gender, const VoiceLibrary& library, const ResolverSettings& s) {
  if (gender == Gender::Unknown) gender = s.unknown_gender_uses;
  if (const VoiceRef* v = library.find(gender == Gender::Female ? s.default_female : s.default_male)) return *v;
  return std::nullopt;
}

namespace {
// A shared voice (setting, table row, default) with no clip, designed from `facts` when design is on.
std::optional<VoiceChoice> design_shared(const std::string& name, VoiceChoiceStep step, CharacterVoiceFacts facts, const ResolverSettings& s) {
  if (trim(name).empty() || !s.design_enabled) return std::nullopt;
  facts.name.clear();
  facts.voice_model = facts.voice_hint = {};
  VoiceChoice c{std::nullopt, step, std::string(trim(name))};
  c.design_facts = std::move(facts);
  return c;
}
}  // namespace

VoiceChoice choose_voice(const CharacterVoiceFacts& f, const VoiceLibrary& lib, const ProfileVoices& profile,
                         const ResolverSettings& s) {
  // 1. Narrator and player have their own voice settings (then the usual steps when unset).
  if (f.is_narrator) {
    if (const VoiceRef* v = lib.find(s.narrator_voice)) return found(*v, VoiceChoiceStep::Narrator);
    CharacterVoiceFacts n;
    n.is_narrator = true;
    if (auto d = design_shared(s.narrator_voice, VoiceChoiceStep::Narrator, n, s)) return *d;
  }
  if (f.is_player) {
    if (const VoiceRef* v = lib.find(s.player_voice)) return found(*v, VoiceChoiceStep::Player);
    if (!trim(s.player_voice).empty() && s.design_enabled) {
      // The player's voice is the player's own: designed from the player character.
      return VoiceChoice{std::nullopt, VoiceChoiceStep::Player, std::string(trim(s.player_voice))};
    }
  }
  // 2. Voice named by the character data; without a clip it is designed under that name (the line waits).
  // The character data's voice is the most specific one: designed before anything else is tried.
  const std::string model(trim(f.voice_model)), hint(trim(f.voice_hint));
  if (const VoiceRef* v = lib.find(model)) return found(*v, VoiceChoiceStep::Named);
  if (!model.empty() && s.design_enabled) return VoiceChoice{std::nullopt, VoiceChoiceStep::Designed, model};
  // 3. Clip named exactly like the character.
  if (const VoiceRef* v = lib.find(f.name)) return found(*v, VoiceChoiceStep::CharacterName);
  // 4. The game mod's hint (missing: designed under that name).
  if (const VoiceRef* v = lib.find(hint)) return found(*v, VoiceChoiceStep::Hint);
  if (!hint.empty() && s.design_enabled) return VoiceChoice{std::nullopt, VoiceChoiceStep::Designed, hint};
  // 5. Race + gender table of the profile, then gender-only rows (first match wins). The first matching
  // row names the voice; without a clip it is designed from the row (design on), else the next rows are tried.
  const std::string race = fold_name(f.race);
  const std::string gender = f.gender == Gender::Unknown ? std::string() : std::string(gender_name(f.gender));
  for (int pass = 0; pass < 2; ++pass) {
    for (const auto& row : profile.fallbacks) {
      const bool race_ok = pass == 0 ? (!row.race.empty() && row.race == race) : row.race.empty();
      const bool gender_ok = row.gender.empty() || row.gender == gender;
      if (!race_ok || !gender_ok) continue;
      if (const VoiceRef* v = lib.find(row.voice)) return found(*v, VoiceChoiceStep::RaceGender);
      CharacterVoiceFacts rf;
      rf.race = pass == 0 ? f.race : std::string();
      rf.gender = row.gender.empty() ? f.gender : parse_gender(row.gender);
      rf.age = f.age;
      if (auto d = design_shared(row.voice, VoiceChoiceStep::RaceGender, rf, s)) return *d;
    }
  }
  // 6. Gendered default (designed from the gender when it has no clip).
  if (auto v = default_voice_for(f.gender, lib, s)) return found(*v, VoiceChoiceStep::Default);
  const Gender g = f.gender == Gender::Unknown ? s.unknown_gender_uses : f.gender;
  CharacterVoiceFacts df;
  df.gender = g;
  if (auto d = design_shared(g == Gender::Female ? s.default_female : s.default_male, VoiceChoiceStep::Default, df, s)) return *d;
  return VoiceChoice{};
}

}  // namespace ulana
