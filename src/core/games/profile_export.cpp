#include "core/games/profile_export.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include <set>

#include <nlohmann/json.hpp>

#include "core/characters/character_list.hpp"
#include "core/characters/lore.hpp"
#include "core/config/catalog.hpp"
#include "core/config/ini_codec.hpp"
#include "core/engine/actions.hpp"
#include "core/games/profile_paths.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

namespace {

// Files of `dir` (not folders) whose extension is one of `exts` (lower case), sorted by name.
std::vector<std::filesystem::path> files_in(IFileSystem& fs, const std::filesystem::path& dir, std::initializer_list<std::string_view> exts) {
  std::vector<std::filesystem::path> out;
  auto entries = fs.list(dir);
  if (!entries) return out;
  for (const auto& e : *entries) {
    if (e.is_directory) continue;
    const std::string ext = ascii_lower(to_utf8(e.path.extension()));
    if (std::find(exts.begin(), exts.end(), ext) != exts.end()) out.push_back(e.path);
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return to_utf8(a.filename()) < to_utf8(b.filename()); });
  return out;
}

bool is_file(IFileSystem& fs, const std::filesystem::path& p) {
  auto st = fs.stat(p);
  return st && !st->is_directory;
}

// Every overlay setting of this game (the [Overlay] section of the user's config.ini that ULANA
// knows: switches, positions, offsets, sizes, font, theme, history lines...) goes into game.json's
// default_settings.Overlay, typed, so an imported profile shows the overlay as the exporter had it. An unknown or
// invalid value is left out (the importer's game.json must load). game.json stays byte for byte when there is none.
std::string with_overlay_placement(IFileSystem& fs, const std::filesystem::path& config, const std::string& game_json) {
  auto text = fs.read_text(config);
  if (!text) return game_json;
  auto doc = parse_ini(*text);
  if (!doc) return game_json;
  const IniSection* ov = doc->find("Overlay");
  if (!ov) return game_json;
  nlohmann::ordered_json place = nlohmann::ordered_json::object();
  for (const auto& e : ov->entries) {
    const SettingDefinition* d = ulana_catalog().find(e.key);
    if (!d || d->section != "Overlay" || d->scope != Scope::Game || d->hidden) continue;
    const auto v = parse_setting_value(*d, e.value);
    if (!v) continue;
    if (const bool* b = std::get_if<bool>(&*v)) place[e.key] = *b;
    else if (const auto* i = std::get_if<std::int64_t>(&*v)) place[e.key] = *i;
    else if (const double* f = std::get_if<double>(&*v)) place[e.key] = *f;
    else place[e.key] = std::get<std::string>(*v);
  }
  if (place.empty()) return game_json;
  nlohmann::ordered_json g = nlohmann::ordered_json::parse(game_json, nullptr, false);
  if (!g.is_object()) return game_json;
  auto& ds = g["default_settings"];
  if (!ds.is_object()) ds = nlohmann::ordered_json::object();
  auto& section = ds["Overlay"];
  if (!section.is_object()) section = nlohmann::ordered_json::object();
  for (const auto& [k, v] : place.items()) section[k] = v;
  return g.dump(2) + "\n";
}

std::vector<std::string> action_ids(std::string_view text, const std::string& file) {
  std::vector<std::string> ids;
  for (const auto& a : engine::parse_actions(text, file)) ids.push_back(a.identifier);
  return ids;
}

}  // namespace

Expected<std::vector<zip::Entry>, std::string> collect_profile_export(IFileSystem& fs, const IClock& clock, const Root& root,
                                                                     const GameProfile& profile, std::string_view ulana_version) {
  const auto pd = profile_dir(fs, root, profile.id);
  const auto ud = root.user_game_dir(profile.id);
  std::map<std::string, std::string> out;  // profile-relative name -> bytes (sorted)
  auto read = [&](const std::filesystem::path& p) -> Expected<std::string, std::string> {
    auto t = fs.read_bytes(p);
    if (!t) return unexpected("Could not read " + to_utf8(p) + " (" + t.error().detail + ").");
    return *t;
  };

  // game.json and the bios attribution: the profile's, byte for byte.
  {
    auto g = read(pd / "game.json");
    if (!g) return unexpected(g.error());
    out["game.json"] = with_overlay_placement(fs, ud / "config.ini", *g);
  }
  if (is_file(fs, pd / "characters_csv_attribution.txt")) {
    auto a = read(pd / "characters_csv_attribution.txt");
    if (!a) return unexpected(a.error());
    out["characters_csv_attribution.txt"] = std::move(*a);
  }

  // prompts/: the profile's files, the user's edits over them (a user edit of a Generic-only part is added).
  for (const auto& dir : {pd / "prompts", ud / "prompts"}) {
    for (const auto& f : files_in(fs, dir, {".txt"})) {
      auto t = read(f);
      if (!t) return unexpected(t.error());
      out["prompts/" + to_utf8(f.filename())] = std::move(*t);
    }
  }

  // characters.csv: as is without any override file, else the rows CharacterList resolves (profile, then user).
  {
    const auto list = pd / "characters.csv";
    const std::vector<std::filesystem::path> override_dirs{pd / "character_overrides", ud / "character_overrides"};
    bool overrides = false;
    for (const auto& d : override_dirs) overrides = overrides || !files_in(fs, d, {".csv", ".json"}).empty();
    if (!overrides) {
      if (is_file(fs, list)) {
        auto t = read(list);
        if (!t) return unexpected(t.error());
        out["characters.csv"] = std::move(*t);
      }
    } else {
      characters::CharacterList cl(fs, profile.id_rule, [&](const std::string& w) { log::warn("profiles", "export {}: {}", profile.id, w); });
      cl.set_sources({is_file(fs, list) ? list : std::filesystem::path(), override_dirs}, profile.id_rule);
      const auto& rows = cl.rows();
      std::vector<std::string> order;
      if (is_file(fs, list))
        if (auto t = fs.read_text(list)) order = characters::csv_column_keys(*t);
      if (!rows.empty()) out["characters.csv"] = characters::rows_to_csv(rows, order);
    }
  }

  // lore.txt: as is when the user has no lore of their own, else what ULANA reads (user lore.txt replaces the
  // profile's, the user's lore.d/*.txt appended in name order).
  {
    const bool user_lore = is_file(fs, ud / "lore.txt") || !files_in(fs, ud / "lore.d", {".txt"}).empty();
    if (!user_lore) {
      if (is_file(fs, pd / "lore.txt")) {
        auto t = read(pd / "lore.txt");
        if (!t) return unexpected(t.error());
        out["lore.txt"] = std::move(*t);
      }
    } else {
      characters::Lore lore(fs);
      lore.set_sources({pd / "lore.txt", ud / "lore.txt", {ud / "lore.d"}});
      const std::string text = lore.text();
      if (!text.empty()) out["lore.txt"] = text + "\n";
    }
  }

  // actions/: the profile's files, then the user's. Same file name: the user's replaces it. Another name: added, as
  // zz_<name> when it redefines an identifier of a profile file that sorts after it (load_actions applies files in
  // name order, the later one wins), so the user's action still wins.
  {
    std::map<std::string, std::vector<std::string>> ids;  // file name -> identifiers
    for (const auto& f : files_in(fs, pd / "actions", {".json"})) {
      auto t = read(f);
      if (!t) return unexpected(t.error());
      const std::string name = to_utf8(f.filename());
      ids[name] = action_ids(*t, name);
      out["actions/" + name] = std::move(*t);
    }
    for (const auto& f : files_in(fs, ud / "actions", {".json"})) {
      auto t = read(f);
      if (!t) return unexpected(t.error());
      const std::string original = to_utf8(f.filename());
      const auto mine = action_ids(*t, original);
      std::string name = original;
      if (!ids.contains(name)) {
        auto loses = [&](const std::string& n) {
          if (ids.contains(n)) return true;  // the name is taken by another file
          for (const auto& [other, other_ids] : ids) {
            if (other <= n) continue;
            for (const auto& id : mine)
              if (std::find(other_ids.begin(), other_ids.end(), id) != other_ids.end()) return true;
          }
          return false;
        };
        while (loses(name)) name = "zz_" + name;
        if (name != original) log::info("profiles", "export {}: user action file {} exported as {}", profile.id, original, name);
      }
      ids[name] = mine;
      out["actions/" + name] = std::move(*t);
    }
  }

  // The manifest.
  nlohmann::ordered_json m;
  m["kind"] = kProfileArchiveKind;
  m["format"] = kProfileArchiveFormat;
  m["ulana_version"] = ulana_version;
  m["exported"] = std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::seconds>(clock.wall_now()));
  m["id"] = profile.id;
  m["display_name"] = profile.display_name;
  out[std::string(kProfileManifestName)] = m.dump(2) + "\n";

  std::vector<zip::Entry> entries;
  for (auto& [name, data] : out) entries.push_back({name, std::move(data)});
  return entries;
}

Expected<std::string, std::string> build_profile_archive(IFileSystem& fs, const IClock& clock, const Root& root,
                                                         const GameProfile& profile, std::string_view ulana_version) {
  auto entries = collect_profile_export(fs, clock, root, profile, ulana_version);
  if (!entries) return unexpected(entries.error());
  auto bytes = zip::write(*entries);
  if (!bytes) return unexpected("The archive could not be made (" + bytes.error() + ").");
  return std::move(*bytes);
}

Expected<std::filesystem::path, std::string> export_profile(IFileSystem& fs, const IClock& clock, const Root& root,
                                                            const GameProfile& profile, std::string_view ulana_version) {
  auto entries = collect_profile_export(fs, clock, root, profile, ulana_version);
  if (!entries) return unexpected(entries.error());
  auto bytes = zip::write(*entries);
  if (!bytes) return unexpected("The archive could not be made (" + bytes.error() + ").");
  const LocalTime t = clock.local_now();
  const std::string base =
      std::format("{}_{:04}-{:02}-{:02}_{:02}-{:02}-{:02}", profile.id, t.year, t.month, t.day, t.hour, t.minute, t.second);
  std::filesystem::path file = root.exports_dir() / path_from_utf8(base + ".zip");
  for (int n = 2; fs.exists(file); ++n) file = root.exports_dir() / path_from_utf8(base + "_" + std::to_string(n) + ".zip");
  if (auto w = fs.write_atomic(file, *bytes, "export game"); !w)
    return unexpected("Could not write the file (" + w.error().detail + ").");
  log::info("profiles", "profile {} exported to {} ({} files)", profile.id, to_utf8(file), entries->size());
  return file;
}

}  // namespace ulana
