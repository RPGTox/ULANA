// Qwen3-TTS VoiceDesign description template: prompts/voice_design.txt,
// looked up user/games/<id>/prompts > games/<id>/prompts > games/generic/prompts > built in, filled
// with the voice name and the character data:
//   {voice_name_words} ("FemaleElfHaughty" -> "female elf haughty"), {gender}, {race}, {age},
//   {voice_hint} (the game mod's voice hint), {bio} (empty in the voice tester).
#pragma once

#include <filesystem>
#include <string>

#include "core/fs/fs.hpp"
#include "core/paths.hpp"
#include "core/tts/voice.hpp"

namespace ulana {

std::string load_design_template(IFileSystem& fs, const Root& root, std::string_view game_id);
std::string fill_design_template(std::string_view tpl, std::string_view voice_name, const CharacterVoiceFacts& facts);
// "FemaleElfHaughty" / "female_elf-haughty" -> "female elf haughty".
std::string voice_name_words(std::string_view voice_name);

}  // namespace ulana
