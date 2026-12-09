#include "core/games/profile_registry.hpp"

#include <algorithm>

#include <nlohmann/json.hpp>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

namespace {

using json = nlohmann::json;

std::optional<std::string> expand_vars(std::string_view text, const EnvLookup& env, std::string* missing) {
  std::string out;
  for (std::size_t i = 0; i < text.size();) {
    if (text[i] == '$' && i + 1 < text.size() && text[i + 1] == '{') {
      const std::size_t end = text.find('}', i + 2);
      if (end == std::string_view::npos) {
        if (missing) *missing = "unterminated ${...}";
        return std::nullopt;
      }
      const std::string_view name = text.substr(i + 2, end - i - 2);
      auto value = env ? env(name) : std::nullopt;
      if (!value) {
        if (missing) *missing = std::string(name);
        return std::nullopt;
      }
      out += *value;
      i = end + 1;
    } else {
      out += text[i++];
    }
  }
  return out;
}

// Absolute for the profile's target platform, not the host (tests load "windows" profiles on Linux).
bool is_absolute_for(std::string_view platform_key, std::string_view p) {
  if (platform_key == "windows") {
    const bool drive = p.size() >= 3 && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':' &&
                       (p[2] == '/' || p[2] == '\\');
    const bool unc = p.size() >= 2 && (p[0] == '/' || p[0] == '\\') && (p[1] == '/' || p[1] == '\\');
    return drive || unc;
  }
  return !p.empty() && p[0] == '/';
}

std::string value_text(const json& v) {
  if (v.is_string()) return v.get<std::string>();
  if (v.is_boolean()) return v.get<bool>() ? "true" : "false";
  if (v.is_number_integer()) return std::to_string(v.get<long long>());
  if (v.is_number_float()) {
    std::string s = v.dump();
    if (s.find_first_of(".eE") == std::string::npos) s += ".0";
    return s;
  }
  return v.dump();
}

}  // namespace

std::optional<GameProfile> parse_game_profile(std::string_view json_text, std::string_view folder_name,
                                              std::string_view platform_key, const Catalog& catalog,
                                              const EnvLookup& env, std::vector<std::string>* warnings,
                                              std::string* problem) {
  const auto bad = [&](std::string why) -> std::optional<GameProfile> {
    if (problem) *problem = std::move(why);
    return std::nullopt;
  };
  json j = json::parse(json_text.begin(), json_text.end(), nullptr, /*allow_exceptions=*/false);
  if (j.is_discarded() || !j.is_object()) return bad("not valid JSON");
  if (!j.contains("format") || !j["format"].is_number_integer() || j["format"].get<int>() != 1)
    return bad("unsupported \"format\" (expected 1)");
  if (!j.contains("id") || !j["id"].is_string()) return bad("missing \"id\"");
  if (!j.contains("display_name") || !j["display_name"].is_string()) return bad("missing \"display_name\"");

  GameProfile p;
  p.id = j["id"].get<std::string>();
  p.display_name = j["display_name"].get<std::string>();
  if (p.id != folder_name) return bad("\"id\" '" + p.id + "' does not match its folder '" + std::string(folder_name) + "'");
  for (char c : p.id) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return bad("invalid \"id\" (allowed: a-z, 0-9, _)");
  }

  if (j.contains("window")) {
    const json& w = j["window"];
    if (!w.is_object()) return bad("\"window\" must be an object keyed by platform");
    if (w.contains(platform_key)) {
      const json& r = w[std::string(platform_key)];
      if (!r.is_object() || !r.contains("exe") || !r["exe"].is_array() || r["exe"].empty())
        return bad("\"window." + std::string(platform_key) + ".exe\" must be a non-empty list");
      WindowRule rule;
      for (const auto& e : r["exe"]) {
        if (!e.is_string()) return bad("\"exe\" entries must be strings");
        rule.exe.push_back(e.get<std::string>());
      }
      if (r.contains("class")) {
        if (!r["class"].is_string()) return bad("\"class\" must be a string");
        rule.window_class = r["class"].get<std::string>();
      }
      if (r.contains("title_regex")) {
        if (!r["title_regex"].is_string()) return bad("\"title_regex\" must be a string");
        rule.title_regex = r["title_regex"].get<std::string>();
      }
      p.window = std::move(rule);
    }
  }

  if (j.contains("text_input_mode")) {
    const auto m = j["text_input_mode"].is_string() ? j["text_input_mode"].get<std::string>() : std::string();
    if (m == "key_capture") p.text_input_mode = TextInputMode::KeyCapture;
    else if (m == "window_focus") p.text_input_mode = TextInputMode::WindowFocus;
    else return bad("\"text_input_mode\" must be key_capture or window_focus");
  }

  if (j.contains("hotkeys")) {
    if (!j["hotkeys"].is_object()) return bad("\"hotkeys\" must be an object");
    for (const auto& [action, binding] : j["hotkeys"].items()) {
      if (!hotkey_actions().contains(action)) return bad("unknown hotkey action '" + action + "'");
      if (!binding.is_string()) return bad("hotkey '" + action + "' must be a string");
      p.hotkeys[action] = binding.get<std::string>();
    }
  }

  if (j.contains("keys_left_to_mod")) {
    if (!j["keys_left_to_mod"].is_array()) return bad("\"keys_left_to_mod\" must be a list");
    for (const auto& a : j["keys_left_to_mod"]) {
      if (!a.is_string() || !hotkey_actions().contains(a.get<std::string>()))
        return bad("\"keys_left_to_mod\" contains an unknown action");
      p.keys_left_to_mod.insert(a.get<std::string>());
    }
  }

  if (j.contains("transport_folders")) {
    const json& t = j["transport_folders"];
    if (!t.is_object()) return bad("\"transport_folders\" must be an object keyed by platform");
    if (t.contains(platform_key)) {
      const json& list = t[std::string(platform_key)];
      if (!list.is_array()) return bad("\"transport_folders." + std::string(platform_key) + "\" must be a list");
      for (const auto& f : list) {
        if (!f.is_string()) return bad("transport folders must be strings");
        std::string missing;
        auto expanded = expand_vars(f.get<std::string>(), env, &missing);
        if (!expanded) {
          if (warnings) warnings->push_back(p.id + ": transport folder dropped, unknown variable " + missing);
          continue;
        }
        auto path = path_from_utf8(*expanded);
        if (!is_absolute_for(platform_key, *expanded)) {
          if (warnings) warnings->push_back(p.id + ": transport folder dropped, not an absolute path: " + *expanded);
          continue;
        }
        p.transport_folders.push_back(path.lexically_normal());
      }
    }
  }

  // --- Names, character ids, game mod ---
  p.game_name = p.display_name;
  if (j.contains("game_name")) {
    if (!j["game_name"].is_string()) return bad("\"game_name\" must be a string");
    p.game_name = j["game_name"].get<std::string>();
  }
  // A world name ({world_name}). An older "setting_sentence" ("The story takes place in X.")
  // gives X.
  if (j.contains("world_name")) {
    if (!j["world_name"].is_string()) return bad("\"world_name\" must be a string");
    p.world_name = j["world_name"].get<std::string>();
  } else if (j.contains("setting_sentence")) {
    if (!j["setting_sentence"].is_string()) return bad("\"setting_sentence\" must be a string");
    std::string s(trim(j["setting_sentence"].get<std::string>()));
    constexpr std::string_view kStart = "The story takes place in ";
    if (s.starts_with(kStart)) s.erase(0, kStart.size());
    while (!s.empty() && s.back() == '.') s.pop_back();
    p.world_name = s;
  }
  if (j.contains("id_rule")) {
    const json& r = j["id_rule"];
    if (!r.is_object()) return bad("\"id_rule\" must be an object");
    if (r.contains("keep_after_last")) {
      if (!r["keep_after_last"].is_string()) return bad("\"id_rule.keep_after_last\" must be a string");
      p.id_rule.keep_after_last = r["keep_after_last"].get<std::string>();
    }
    if (r.contains("compare_last")) {
      if (!r["compare_last"].is_number_unsigned()) return bad("\"id_rule.compare_last\" must be a whole number");
      p.id_rule.compare_last = r["compare_last"].get<std::size_t>();
    }
    if (r.contains("partial_lengths")) {
      const json& l = r["partial_lengths"];
      if (!l.is_array()) return bad("\"id_rule.partial_lengths\" must be a list of whole numbers");
      for (const auto& n : l) {
        if (!n.is_number_unsigned() || n.get<std::size_t>() == 0)
          return bad("\"id_rule.partial_lengths\" must be a list of whole numbers");
        p.id_rule.partial_lengths.push_back(n.get<std::size_t>());
      }
    }
  }
  if (j.contains("player_shares_id")) {
    if (!j["player_shares_id"].is_boolean()) return bad("\"player_shares_id\" must be true or false");
    p.player_shares_id = j["player_shares_id"].get<bool>();
  }
  // The game has a ULANA game mod.
  if (j.contains("game_mod")) {
    if (!j["game_mod"].is_boolean()) return bad("\"game_mod\" must be true or false");
    p.game_mod = j["game_mod"].get<bool>();
  }

  // --- Language and voices ---
  if (j.contains("language")) {
    if (!j["language"].is_string()) return bad("\"language\" must be a string");
    p.language = ascii_lower(j["language"].get<std::string>());
    const SettingDefinition* d = catalog.find("language");
    if (d && std::find(d->options.begin(), d->options.end(), p.language) == d->options.end())
      return bad("unknown \"language\" '" + p.language + "'");
  }
  if (j.contains("voices")) {
    const json& v = j["voices"];
    if (!v.is_object()) return bad("\"voices\" must be an object");
    const auto str = [&](const json& o, const char* key) -> std::optional<std::string> {
      if (!o.contains(key)) return std::string();
      if (!o[key].is_string()) return std::nullopt;
      return o[key].get<std::string>();
    };
    if (v.contains("defaults")) {
      const json& d = v["defaults"];
      if (!d.is_object()) return bad("\"voices.defaults\" must be an object");
      auto m = str(d, "male"), f = str(d, "female"), n = str(d, "narrator");
      if (!m || !f || !n) return bad("\"voices.defaults\" values must be strings");
      p.voices.default_male = *m;
      p.voices.default_female = *f;
      p.voices.narrator = *n;
    }
    if (v.contains("fallbacks")) {
      if (!v["fallbacks"].is_array()) return bad("\"voices.fallbacks\" must be a list");
      for (const auto& e : v["fallbacks"]) {
        if (!e.is_object()) return bad("\"voices.fallbacks\" entries must be objects");
        auto race = str(e, "race"), gender = str(e, "gender"), voice = str(e, "voice");
        if (!race || !gender || !voice || voice->empty()) return bad("\"voices.fallbacks\" entry needs a \"voice\" string");
        std::string g = ascii_lower(*gender);
        if (!g.empty() && g != "male" && g != "female") return bad("\"voices.fallbacks\" gender must be male or female");
        p.voices.fallbacks.push_back({fold_name(*race), g, *voice});
      }
    }
    if (v.contains("kokoro_presets")) {
      const json& k = v["kokoro_presets"];
      if (!k.is_object()) return bad("\"voices.kokoro_presets\" must be an object");
      for (const char* group : {"by_race", "by_voice_hint"}) {
        if (!k.contains(group)) continue;
        if (!k[group].is_object()) return bad(std::string("\"voices.kokoro_presets.") + group + "\" must be an object");
        auto& target = std::string(group) == "by_race" ? p.voices.kokoro_by_race : p.voices.kokoro_by_voice_hint;
        for (const auto& [name, list] : k[group].items()) {
          if (!list.is_array()) return bad("kokoro preset lists must be lists of strings");
          std::vector<std::string> ids;
          for (const auto& id : list) {
            if (!id.is_string()) return bad("kokoro preset lists must be lists of strings");
            ids.push_back(id.get<std::string>());
          }
          target[fold_name(name)] = std::move(ids);
        }
      }
    }
  }

  if (j.contains("default_settings")) {
    const json& ds = j["default_settings"];
    if (!ds.is_object()) return bad("\"default_settings\" must be an object");
    for (const auto& [section, keys] : ds.items()) {
      if (!keys.is_object()) return bad("\"default_settings." + section + "\" must be an object");
      for (const auto& [key, value] : keys.items()) {
        const SettingDefinition* d = catalog.find(key);
        if (!d || d->section != section) return bad("default setting " + section + "." + key + " is not a ULANA setting");
        if (d->scope != Scope::Game) return bad("default setting " + section + "." + key + " is a client setting");
        p.default_settings[key] = value_text(value);
      }
    }
  }

  if (j.contains("mod_settings")) {
    // An invalid entry is skipped with a problem naming the profile and the id; the profile still loads.
    std::vector<std::string> problems;
    p.mod_settings = parse_mod_settings(j["mod_settings"], &problems);
    for (const auto& w : problems)
      if (warnings) warnings->push_back(p.id + ": mod setting skipped, " + w);
  }

  for (const auto& [key, value] : j.items()) {
    static const std::set<std::string> known{"format",           "id",       "display_name",      "window",
                                             "mod_settings",
                                             "text_input_mode",  "hotkeys",  "keys_left_to_mod",  "transport_folders",
                                             "default_settings", "language", "voices", "game_mod"};
    if (!known.contains(key)) log::debug("profiles", "{}: ignoring unknown key '{}'", p.id, key);
  }
  return p;
}

ProfileRegistry ProfileRegistry::load(IFileSystem& fs, const std::filesystem::path& games_dir, const std::filesystem::path& user_dir,
                                      std::string_view platform_key, const Catalog& catalog, const EnvLookup& env,
                                      std::vector<std::string>* problems) {
  ProfileRegistry reg;
  struct Folder {
    std::filesystem::path path;
    bool user_made;
  };
  std::vector<Folder> dirs;
  auto collect = [&](const std::filesystem::path& base, bool user_made) {
    auto entries = fs.list(base);
    if (!entries) return false;
    std::vector<DirEntry> found;
    for (const auto& e : *entries)
      if (e.is_directory) found.push_back(e);
    std::sort(found.begin(), found.end(), [](const DirEntry& a, const DirEntry& b) { return a.path < b.path; });
    for (const auto& e : found) dirs.push_back({e.path, user_made});
    return true;
  };
  if (!collect(games_dir, false)) log::warn("profiles", "no game profiles folder at {}", to_utf8(games_dir));
  if (!user_dir.empty()) (void)collect(user_dir, true);
  for (const auto& d : dirs) {
    const auto file = d.path / "game.json";
    auto text = fs.read_text(file);
    if (!text) continue;  // folder without a profile
    const std::string folder = to_utf8(d.path.filename());
    std::string problem;
    std::vector<std::string> warnings;
    auto p = parse_game_profile(*text, folder, platform_key, catalog, env, &warnings, &problem);
    for (const auto& w : warnings) {
      log::warn("profiles", "{}", w);
      if (problems) problems->push_back(w);
    }
    if (!p) {
      const std::string msg = "game profile '" + folder + "' skipped: " + problem;
      log::warn("profiles", "{}", msg);
      if (problems) problems->push_back(msg);
      continue;
    }
    p->user_made = d.user_made;
    // A profile in user/profiles with a shipped id replaces the shipped one, in place.
    auto same = std::find_if(reg.profiles_.begin(), reg.profiles_.end(), [&](const GameProfile& q) { return q.id == p->id; });
    if (same != reg.profiles_.end()) {
      if (!d.user_made || same->user_made) {  // cannot happen: one folder per id in each place
        log::warn("profiles", "game profile '{}' in {} skipped: its id is already used", folder, to_utf8(d.path.parent_path()));
        continue;
      }
      log::info("profiles", "game profile '{}' from user/profiles replaces the shipped one", p->id);
      p->replaces_shipped = true;
      *same = std::move(*p);
      continue;
    }
    reg.profiles_.push_back(std::move(*p));
  }
  log::info("profiles", "{} game profile(s) loaded", reg.profiles_.size());
  return reg;
}

const GameProfile* ProfileRegistry::find(std::string_view id) const {
  for (const auto& p : profiles_) {
    if (p.id == id) return &p;
  }
  return nullptr;
}

}  // namespace ulana
