#include "core/tts/blend_chooser.hpp"

#include <algorithm>
#include <cmath>
#include <random>

#include "core/text.hpp"
#include "core/tts/language.hpp"
#include "core/util/fnv.hpp"

namespace ulana {

namespace {
// [0, 1) from 53 random bits: identical on every platform.
double unit(std::mt19937_64& rng) { return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0); }
std::size_t below(std::mt19937_64& rng, std::size_t n) { return static_cast<std::size_t>(rng() % n); }

std::vector<std::string> prefixes_for(std::string_view lang) {
  if (lang == "en") return {"a", "b"};  // American and British English
  const LanguageInfo* info = language_info(lang);
  if (info && !info->kokoro_prefix.empty()) return {std::string(info->kokoro_prefix)};
  return {};
}
}  // namespace

std::uint64_t design_seed(std::string_view voice_name) { return fnv1a64(fold_name(voice_name)); }

std::uint64_t regenerate_seed(std::string_view voice_name, std::int64_t stamp_ns) {
  return fnv1a64(fold_name(voice_name) + "#" + std::to_string(stamp_ns));
}

KokoroPreset preset_from_id(std::string_view id) {
  KokoroPreset p;
  p.id = std::string(id);
  if (id.size() >= 2) {
    p.prefix = std::string(id.substr(0, 1));
    p.gender = id[1] == 'f' ? Gender::Female : id[1] == 'm' ? Gender::Male : Gender::Unknown;
  }
  return p;
}

BlendSpec choose_blend(const std::string& voice_name, const CharacterVoiceFacts& facts, const LanguageCode& language,
                       const std::vector<KokoroPreset>& presets_in, const ProfileVoices& profile,
                       std::optional<std::uint64_t> seed) {
  BlendSpec spec;
  std::vector<KokoroPreset> presets = presets_in;
  std::sort(presets.begin(), presets.end(), [](const KokoroPreset& a, const KokoroPreset& b) { return a.id < b.id; });

  // Design language: the game's when Kokoro has presets for it, else English.
  std::vector<std::string> prefixes = prefixes_for(language);
  const auto has_prefix = [&](const std::vector<std::string>& pf) {
    return std::any_of(presets.begin(), presets.end(),
                       [&](const KokoroPreset& p) { return std::find(pf.begin(), pf.end(), p.prefix) != pf.end(); });
  };
  spec.language = language;
  if (prefixes.empty() || !has_prefix(prefixes)) {
    prefixes = prefixes_for("en");
    spec.language = "en";
    if (language != "en") spec.fallbacks_used.push_back("english_presets");
  }
  // The voice name says the gender when the character data does not ("FemaleElfHaughty").
  Gender gender = facts.gender;
  if (gender == Gender::Unknown) {
    const std::string n = fold_name(voice_name);
    if (starts_with(n, "female") || starts_with(n, "woman")) gender = Gender::Female;
    else if (starts_with(n, "male") || starts_with(n, "man")) gender = Gender::Male;
  }
  const auto pool_of = [&](const std::vector<std::string>& pf, Gender g) {
    std::vector<std::string> out;
    for (const auto& p : presets) {
      if (std::find(pf.begin(), pf.end(), p.prefix) == pf.end()) continue;
      if (g != Gender::Unknown && p.gender != g) continue;
      out.push_back(p.id);
    }
    return out;
  };
  const auto add_missing = [](std::vector<std::string>& to, const std::vector<std::string>& from) {
    std::size_t added = 0;
    for (const auto& id : from) {
      if (std::find(to.begin(), to.end(), id) == to.end()) {
        to.push_back(id);
        ++added;
      }
    }
    return added;
  };
  // Native presets of the gender; when the language has none of that gender, its other-gender preset
  // carries the accent (Kokoro's only French voice is female); then English presets of the gender
  // until there are at least 2. A native preset stays first so the accent is kept.
  std::vector<std::string> native = pool_of(prefixes, gender);
  std::vector<std::string> pool = native;
  if (pool.empty() && gender != Gender::Unknown && add_missing(pool, pool_of(prefixes, Gender::Unknown)) > 0)
    spec.fallbacks_used.push_back("other_gender");
  if (native.empty()) native = pool;
  if (pool.size() < 2 && spec.language != "en" && add_missing(pool, pool_of(prefixes_for("en"), gender)) > 0)
    spec.fallbacks_used.push_back("english_presets");
  if (pool.empty()) return spec;

  // Preferred presets of the profile (by race, then the game mod's voice hint) that exist.
  std::vector<std::string> preferred;
  for (const auto* table : {&profile.kokoro_by_race, &profile.kokoro_by_voice_hint}) {
    const std::string key = table == &profile.kokoro_by_race ? fold_name(facts.race) : fold_name(facts.voice_hint);
    auto it = table->find(key);
    if (it == table->end()) continue;
    for (const auto& id : it->second) {
      const bool exists = std::any_of(presets.begin(), presets.end(), [&](const KokoroPreset& p) { return p.id == id; });
      if (exists && std::find(preferred.begin(), preferred.end(), id) == preferred.end()) preferred.push_back(id);
    }
  }

  std::mt19937_64 rng(seed ? *seed : design_seed(voice_name));
  std::vector<std::string> chosen;
  const auto& first_from = !preferred.empty() ? preferred : native;
  chosen.push_back(first_from[below(rng, first_from.size())]);
  std::vector<std::string> rest;
  for (const auto& id : pool) {
    if (id != chosen.front()) rest.push_back(id);
  }
  const std::size_t count = std::min<std::size_t>(2 + below(rng, 2), 1 + rest.size());
  while (chosen.size() < count) {
    const std::size_t k = below(rng, rest.size());
    chosen.push_back(rest[k]);
    rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(k));
  }
  double sum = 0;
  std::vector<double> w;
  for (std::size_t i = 0; i < chosen.size(); ++i) {
    w.push_back(0.2 + 0.4 * unit(rng));
    sum += w.back();
  }
  for (std::size_t i = 0; i < chosen.size(); ++i) {
    spec.presets.push_back({chosen[i], std::round(w[i] / sum * 1000.0) / 1000.0});
  }
  return spec;
}

}  // namespace ulana
