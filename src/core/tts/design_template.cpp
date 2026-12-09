#include "core/tts/design_template.hpp"

#include "core/text.hpp"
#include "core/games/profile_paths.hpp"

namespace ulana {

namespace {
const char* kBuiltIn =
    "A {gender} voice for a {race} character in a fantasy role-playing game, described by the name \"{voice_name_words}\". "
    "{voice_hint} {age}\nNatural, clear speech, recorded close to the microphone, no background noise, no music.";

void replace_all(std::string& s, std::string_view from, std::string_view to) {
  for (std::size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size()) s.replace(pos, from.size(), to);
}
}  // namespace

std::string voice_name_words(std::string_view name) {
  std::string out;
  char prev = 0;
  for (char c : trim(name)) {
    if (c == '_' || c == '-' || c == ' ') {
      if (!out.empty() && out.back() != ' ') out += ' ';
    } else {
      const bool upper = c >= 'A' && c <= 'Z';
      const bool split = upper && prev && ((prev >= 'a' && prev <= 'z') || (prev >= '0' && prev <= '9'));
      if (split && !out.empty() && out.back() != ' ') out += ' ';
      out += upper ? static_cast<char>(c - 'A' + 'a') : c;
    }
    prev = c;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

std::string load_design_template(IFileSystem& fs, const Root& root, std::string_view game_id) {
  for (const auto& p : {root.user_game_dir(game_id) / "prompts" / "voice_design.txt",
                        profile_dir(fs, root, game_id) / "prompts" / "voice_design.txt",
                        root.profiles_dir() / "generic" / "prompts" / "voice_design.txt"}) {
    if (auto t = fs.read_text(p); t && !trim(*t).empty()) return *t;
  }
  return kBuiltIn;
}

std::string fill_design_template(std::string_view tpl, std::string_view voice_name, const CharacterVoiceFacts& f) {
  std::string s(tpl);
  const std::string gender = f.gender == Gender::Unknown ? std::string() : std::string(gender_name(f.gender));
  replace_all(s, "{voice_name_words}", voice_name_words(voice_name));
  replace_all(s, "{gender}", gender);
  replace_all(s, "{race}", f.race);
  replace_all(s, "{age}", f.age ? "About " + std::to_string(*f.age) + " years old." : std::string());
  // The game mod's hint, unless it is the voice being designed (already in {voice_name_words}).
  const bool hint_is_name = fold_name(f.voice_hint) == fold_name(voice_name);
  replace_all(s, "{voice_hint}",
              trim(f.voice_hint).empty() || hint_is_name ? std::string() : "Voice type: " + voice_name_words(f.voice_hint) + ".");
  replace_all(s, "{bio}", "");
  // Tidy the spaces left by empty placeholders.
  std::string out;
  for (char c : s) {
    if (c == ' ' && !out.empty() && (out.back() == ' ' || out.back() == '\n')) continue;
    out += c;
  }
  replace_all(out, " .", ".");
  replace_all(out, "a  ", "a ");
  replace_all(out, " \n", "\n");
  return std::string(trim(out));
}

}  // namespace ulana
