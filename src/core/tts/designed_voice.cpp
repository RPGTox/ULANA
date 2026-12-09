#include "core/tts/designed_voice.hpp"

#include <nlohmann/json.hpp>

#include "core/text.hpp"
#include "core/util/fnv.hpp"

namespace ulana {

using json = nlohmann::json;

std::string voice_file_stem(std::string_view name) {
  std::string out;
  for (char c : trim(name)) {
    const bool bad = static_cast<unsigned char>(c) < 0x20 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos;
    out += bad ? '_' : c;
  }
  while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.back() = '_';  // Windows refuses a trailing dot
  return out.empty() ? std::string("_") : out;
}

std::string designed_to_json(const DesignedVoiceDescription& d) {
  json j;
  j["format"] = 1;
  j["voice_name"] = d.voice_name;
  j["designer"] = d.designer;
  j["designer_model"] = {{"id", d.model_id}, {"revision", d.model_revision}};
  j["seed"] = hex64(d.seed);
  j["language"] = d.language;
  if (d.blend) {
    json presets = json::array();
    for (const auto& p : d.blend->presets) presets.push_back({{"name", p.preset}, {"weight", p.weight}});
    j["kokoro"] = {{"presets", presets}};
  }
  if (d.description) j["qwen3"] = {{"description", *d.description}};
  j["fallbacks_used"] = d.fallbacks_used;
  j["kind"] = d.kind;
  j["created"] = d.created;
  j["first_character"] = {{"name", d.first_character.name},
                          {"race", d.first_character.race},
                          {"gender", std::string(gender_name(d.first_character.gender))},
                          {"voice_hint", d.first_character.voice_hint}};
  j["ulana_version"] = d.ulana_version;
  return j.dump(2) + "\n";
}

std::optional<DesignedVoiceDescription> designed_from_json(std::string_view text) {
  const json j = json::parse(text, nullptr, false);
  if (!j.is_object() || j.value("format", 0) != 1 || !j.contains("voice_name") || !j["voice_name"].is_string()) return std::nullopt;
  DesignedVoiceDescription d;
  d.voice_name = j["voice_name"].get<std::string>();
  d.designer = j.value("designer", "");
  if (j.contains("designer_model") && j["designer_model"].is_object()) {
    d.model_id = j["designer_model"].value("id", "");
    d.model_revision = j["designer_model"].value("revision", "");
  }
  d.seed = std::stoull(j.value("seed", std::string("0")), nullptr, 16);
  d.language = j.value("language", "en");
  if (j.contains("kokoro") && j["kokoro"].contains("presets")) {
    BlendSpec b;
    b.language = d.language;
    for (const auto& p : j["kokoro"]["presets"]) b.presets.push_back({p.value("name", ""), p.value("weight", 0.0)});
    d.blend = b;
  }
  if (j.contains("qwen3") && j["qwen3"].contains("description")) d.description = j["qwen3"]["description"].get<std::string>();
  if (j.contains("fallbacks_used") && j["fallbacks_used"].is_array())
    for (const auto& f : j["fallbacks_used"])
      if (f.is_string()) d.fallbacks_used.push_back(f.get<std::string>());
  d.kind = j.value("kind", "missing");
  d.created = j.value("created", "");
  if (j.contains("first_character") && j["first_character"].is_object()) {
    const auto& c = j["first_character"];
    d.first_character.name = c.value("name", "");
    d.first_character.race = c.value("race", "");
    d.first_character.gender = parse_gender(c.value("gender", ""));
    d.first_character.voice_hint = c.value("voice_hint", "");
  }
  d.ulana_version = j.value("ulana_version", "");
  return d;
}

}  // namespace ulana
