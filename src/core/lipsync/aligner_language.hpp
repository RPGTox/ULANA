// An aligner language folder <root>/aligner/<language>/: read only; found when aligner.json (format 1) and every file it needs are there.
#pragma once

#include <filesystem>
#include <string>

#include "core/expected.hpp"
#include "core/fs/fs.hpp"
#include "core/lipsync/ipa_map.hpp"
#include "core/lipsync/viseme_map.hpp"
#include "core/tts/language.hpp"

namespace ulana::lipsync {

inline constexpr int kAlignerFolderFormat = 1;

struct AlignerLanguage {
  LanguageCode language;
  std::string phoneset;
  int sample_rate = 16000;
  std::string espeak_voice;
  std::filesystem::path dir;
  std::filesystem::path acoustic;  // PocketSphinx acoustic model folder
  std::filesystem::path dict;
  VisemeMap visemes;
  IpaMap ipa;
  bool phone_pass = true;   // aligner.json "phone_pass": false = phones spread inside each aligned word (faster)
  std::string sphinx_json;  // aligner.json "sphinx": PocketSphinx parameters (tuning per language), "" = none
};

// `aligner_root` is <root>/aligner. The error says what is missing.
Expected<AlignerLanguage, std::string> load_aligner_language(IFileSystem& fs, const std::filesystem::path& aligner_root,
                                                             const LanguageCode& language);

}  // namespace ulana::lipsync
