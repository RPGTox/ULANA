#include "core/lipsync/aligner_language.hpp"

#include <format>

#include <nlohmann/json.hpp>

namespace ulana::lipsync {

Expected<AlignerLanguage, std::string> load_aligner_language(IFileSystem& fs, const std::filesystem::path& aligner_root,
                                                             const LanguageCode& language) {
  if (language.empty() || language.find_first_of("/\\.") != std::string::npos)
    return unexpected(std::format("bad language '{}'", language));
  AlignerLanguage l;
  l.dir = aligner_root / language;
  const auto meta = fs.read_text(l.dir / "aligner.json");
  if (!meta) return unexpected(std::format("no aligner for '{}' ({} missing)", language, (l.dir / "aligner.json").generic_string()));
  const auto j = nlohmann::json::parse(*meta, nullptr, false);
  if (!j.is_object()) return unexpected(std::format("{}: not a JSON object", (l.dir / "aligner.json").generic_string()));
  if (j.value("format", 0) != kAlignerFolderFormat)
    return unexpected(std::format("{}: format {} is not supported", (l.dir / "aligner.json").generic_string(), j.value("format", 0)));
  l.language = j.value("language", language);
  l.phoneset = j.value("phoneset", std::string());
  l.sample_rate = j.value("sample_rate", 16000);
  l.espeak_voice = j.value("espeak_voice", language);
  if (l.phoneset.empty()) return unexpected(std::format("{}: no phoneset", (l.dir / "aligner.json").generic_string()));
  if (l.sample_rate != 8000 && l.sample_rate != 16000)
    return unexpected(std::format("{}: sample_rate must be 8000 or 16000", (l.dir / "aligner.json").generic_string()));
  l.phone_pass = j.value("phone_pass", true);
  if (j.contains("sphinx")) {
    if (!j["sphinx"].is_object()) return unexpected(std::format("{}: \"sphinx\" must be an object", (l.dir / "aligner.json").generic_string()));
    l.sphinx_json = j["sphinx"].dump();
  }
  l.acoustic = l.dir / "acoustic";
  l.dict = l.dir / "dict.dict";
  for (const auto& p : {l.acoustic / "mdef", l.acoustic / "means", l.acoustic / "variances", l.dict})
    if (!fs.stat(p)) return unexpected(std::format("aligner '{}': {} missing", language, p.generic_string()));
  const auto vis = fs.read_text(l.dir / "visemes.tsv");
  if (!vis) return unexpected(std::format("aligner '{}': visemes.tsv missing", language));
  auto vm = VisemeMap::parse(*vis);
  if (!vm) return unexpected(std::format("aligner '{}': {}", language, vm.error()));
  l.visemes = std::move(*vm);
  const auto ipa = fs.read_text(l.dir / "ipa_map.tsv");
  if (!ipa) return unexpected(std::format("aligner '{}': ipa_map.tsv missing", language));
  auto im = IpaMap::parse(*ipa);
  if (!im) return unexpected(std::format("aligner '{}': {}", language, im.error()));
  l.ipa = std::move(*im);
  return l;
}

}  // namespace ulana::lipsync
