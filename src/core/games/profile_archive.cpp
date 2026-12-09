#include "core/games/profile_archive.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "core/characters/character_list.hpp"
#include "core/games/new_game.hpp"
#include "core/games/profile_export.hpp"
#include "core/games/zip_io.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

namespace {

constexpr std::string_view kAudio[] = {".wav", ".ogg", ".mp3", ".flac", ".opus", ".m4a", ".aac", ".wma", ".aiff"};

std::vector<std::string> split(std::string_view s) {
  std::vector<std::string> out;
  std::size_t start = 0;
  for (std::size_t i = 0; i <= s.size(); ++i) {
    if (i == s.size() || s[i] == '/') {
      out.emplace_back(s.substr(start, i - start));
      start = i + 1;
    }
  }
  return out;
}

std::string lower_ext(std::string_view name) {
  const auto dot = name.rfind('.');
  if (dot == std::string_view::npos || name.find('/', dot) != std::string_view::npos) return {};
  return ascii_lower(std::string(name.substr(dot)));
}

// Windows device names refused as a path segment ("con", "nul.txt"...), so a name means the same on every system.
bool reserved_segment(std::string_view seg) {
  std::string base = ascii_lower(std::string(seg.substr(0, seg.find('.'))));
  static const std::set<std::string> names{"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6",
                                           "com7", "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6",
                                           "lpt7", "lpt8", "lpt9"};
  return names.contains(base);
}

// Absolute paths, drive letters, "..", ".", empty segments, backslashes, ':' and control characters
// are unsafe. A trailing '/' marks a folder entry.
bool unsafe_name(const std::string& name, bool is_directory) {
  if (name.empty()) return true;
  if (name.find('\\') != std::string::npos || name.find(':') != std::string::npos) return true;
  if (name.front() == '/') return true;
  for (char c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) return true;
  std::string_view body = name;
  if (is_directory && body.ends_with('/')) body.remove_suffix(1);
  for (const auto& seg : split(body)) {
    if (seg.empty() || seg == "." || seg == "..") return true;
    if (seg.back() == ' ' || seg.back() == '.') return true;
    if (reserved_segment(seg)) return true;
  }
  return false;
}

bool is_symlink(const zip::Info& i) {
  const unsigned host = i.version_made_by >> 8;
  const std::uint32_t mode = i.external_attr >> 16;
  return host == 3 /* Unix */ && (mode & 0xF000u) == 0xA000u;
}

std::string mb(std::uint64_t bytes) { return std::to_string((bytes + (1u << 20) - 1) >> 20); }

bool valid_folder_id(const std::string& id) {
  if (id.empty() || id.size() > 60) return false;
  return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

bool path_inside(const std::filesystem::path& p, const std::vector<std::filesystem::path>& roots, bool ci) {
  if (roots.empty()) return false;
  return WritePolicy(roots, ci).allows(p);
}

}  // namespace

std::optional<std::string> profile_file_path(std::string_view rel) {
  const std::string low = ascii_lower(std::string(rel));
  for (const char* top : {"game.json", "characters.csv", "characters_csv_attribution.txt", "lore.txt"})
    if (low == top) return low;
  const auto parts = split(rel);
  if (parts.size() != 2 || parts[1].empty()) return std::nullopt;
  const std::string folder = ascii_lower(parts[0]);
  const std::string ext = lower_ext(parts[1]);
  if (folder == "prompts" && ext == ".txt") return "prompts/" + parts[1];
  if (folder == "actions" && ext == ".json") return "actions/" + parts[1];
  if (folder == "character_overrides" && (ext == ".csv" || ext == ".json")) return "character_overrides/" + parts[1];
  return std::nullopt;
}

ArchiveInspection inspect_profile_archive(std::string_view zip_bytes, IFileSystem& fs, const Root& root, const ProfileRegistry& profiles,
                                          std::string_view platform_key, const Catalog& catalog, const EnvLookup& env,
                                          const std::vector<std::filesystem::path>& denied_roots, ArchiveLimits limits) {
  ArchiveInspection out;
  auto refuse = [&](std::string why) {
    ArchiveInspection r;
    r.refusal = std::move(why);
    log::warn("profiles", "import refused: {}", r.refusal);
    return r;
  };

  zip::Reader zr;
  if (!zr.open(zip_bytes)) return refuse("This file is not a game profile archive (not a readable .zip).");
  const std::size_t n = zr.count();
  if (n > limits.max_entries)
    return refuse("This archive has too many files (" + std::to_string(n) + ", at most " + std::to_string(limits.max_entries) + ").");

  // 1. Every entry, from the central directory only.
  struct E {
    zip::Info info;
    std::string name;
  };
  std::vector<E> entries;
  std::uint64_t total = 0;
  for (std::uint32_t i = 0; i < n; ++i) {
    zip::Info info = zr.info(i);
    total += info.uncompressed_size;
    entries.push_back({info, zip::decode_name(info.raw_name, info.utf8_flag)});
  }
  if (total > limits.max_total)
    return refuse("This archive is too big once unpacked (" + mb(total) + " MB, at most " + mb(limits.max_total) + " MB).");
  std::set<std::string> seen;
  for (const auto& e : entries) {
    if (unsafe_name(e.name, e.info.is_directory)) return refuse("This archive contains an unsafe path: " + e.name + ".");
    if (is_symlink(e.info)) return refuse("This archive contains a link: " + e.name + ".");
    if (e.info.encrypted) return refuse("This archive is password-protected.");
    if (e.info.is_directory) continue;
    if (!seen.insert(ascii_lower(e.name)).second) return refuse("This archive contains " + e.name + " twice.");
  }

  // 2. One game: game.json at the root, or in one top-level folder holding the profile (a zipped folder).
  int at_root = 0;
  std::vector<std::string> in_folder;
  for (const auto& e : entries) {
    if (e.info.is_directory) continue;
    const auto parts = split(e.name);
    if (parts.size() == 1 && ascii_lower(parts[0]) == "game.json") ++at_root;
    if (parts.size() == 2 && ascii_lower(parts[1]) == "game.json") in_folder.push_back(parts[0] + "/");
  }
  if (at_root + static_cast<int>(in_folder.size()) == 0) return refuse("No game.json in this archive.");
  if (at_root > 0 ? !in_folder.empty() : in_folder.size() > 1) return refuse("This archive contains more than one game.");
  out.root_prefix = at_root > 0 ? std::string() : in_folder.front();

  // 3. What gets installed, what is skipped.
  std::map<std::string, std::string> data;  // rel -> bytes, decompressed under the declared-size cap
  std::optional<std::uint32_t> manifest_index;
  for (const auto& e : entries) {
    if (e.info.is_directory) continue;
    const std::string rel = out.root_prefix.empty() || e.name.starts_with(out.root_prefix) ? e.name.substr(out.root_prefix.size()) : std::string();
    const bool is_manifest = !rel.empty() && ascii_lower(rel) == kProfileManifestName;
    const auto target = rel.empty() ? std::nullopt : profile_file_path(rel);
    if (!target && !is_manifest) {
      const std::string ext = lower_ext(e.name);
      bool voice = std::find(std::begin(kAudio), std::end(kAudio), ext) != std::end(kAudio);
      for (const auto& seg : split(e.name)) voice = voice || ascii_lower(seg) == "voices";
      out.skipped.push_back({e.name, voice ? "voices are not imported" : "not a profile file"});
      continue;
    }
    if (e.info.uncompressed_size > limits.max_file) return refuse(e.name + " is too big for a profile file.");
    if (!e.info.supported) return refuse("This archive is damaged (" + e.name + ").");
    auto bytes = zr.extract(e.info.index, limits.max_file);
    if (!bytes || bytes->size() != e.info.uncompressed_size) return refuse("This archive is damaged (" + e.name + ").");
    if (is_manifest) {
      manifest_index = e.info.index;
      data[std::string(kProfileManifestName)] = std::move(*bytes);
      continue;
    }
    if (data.contains(*target)) return refuse("This archive contains " + e.name + " twice.");
    out.files.push_back({e.info.index, e.name, *target, e.info.uncompressed_size});
    data[*target] = std::move(*bytes);
  }

  // 4. The manifest (optional): a newer format is refused knowingly.
  if (manifest_index) {
    auto m = nlohmann::json::parse(data[std::string(kProfileManifestName)], nullptr, false);
    if (!m.is_object() || (m.contains("kind") && m["kind"] != std::string(kProfileArchiveKind)))
      return refuse("This file is not a ULANA game profile.");
    if (m.contains("format") && (!m["format"].is_number_integer() || m["format"].get<int>() > kProfileArchiveFormat))
      return refuse("This game was made by a newer ULANA; update ULANA to import it.");
    out.manifest = std::move(m);
  }

  // 5. game.json, checked like a profile on disk, under the id it will have.
  const std::string& game_text = data["game.json"];
  auto gj = nlohmann::ordered_json::parse(game_text, nullptr, false);
  std::string problem;
  std::vector<std::string> warnings;
  if (!gj.is_object()) {
    (void)parse_game_profile(game_text, "game", platform_key, catalog, env, &warnings, &problem);
    return refuse("game.json: " + (problem.empty() ? std::string("not a JSON object") : problem));
  }
  out.original_id = gj.contains("id") && gj["id"].is_string() ? gj["id"].get<std::string>() : std::string();
  const std::string name = gj.contains("display_name") && gj["display_name"].is_string() ? gj["display_name"].get<std::string>() : out.original_id;
  out.target_id = valid_folder_id(out.original_id) ? out.original_id : game_id_from_name(name.empty() ? std::string("game") : name);
  gj["id"] = out.target_id;  // no id, or not a folder id: derived from the name (spec edge case)
  auto profile = parse_game_profile(gj.dump(), out.target_id, platform_key, catalog, env, &warnings, &problem);
  if (!profile) return refuse("game.json: " + problem);
  out.display_name = profile->display_name;
  out.warnings = std::move(warnings);

  // 6. Transport folders: shown to the user; never a root, ULANA's own folders, or an OS folder.
  const bool ci = fs.write_policy().case_insensitive();
  for (const auto& t : profile->transport_folders) {
    const auto norm = t.lexically_normal();
    const bool is_root = norm.relative_path().empty() || norm == norm.root_path();
    const bool in_ulana = path_inside(norm, {root.root(), root.user_root()}, ci);
    const bool holds_ulana = path_inside(root.root(), {norm}, ci) || path_inside(root.user_root(), {norm}, ci);
    if (is_root || in_ulana || holds_ulana || path_inside(norm, denied_roots, ci))
      return refuse("This game asks to write in " + to_utf8(std::filesystem::path(norm).make_preferred()) + ", which ULANA never allows.");
    out.transport_folders.push_back(norm);
  }

  // 7. What the summary shows.
  if (data.contains("characters.csv")) out.characters = static_cast<int>(characters::rows_from_csv(data["characters.csv"]).size());
  for (const auto& f : out.files) {
    if (f.rel.starts_with("prompts/")) ++out.prompts;
    if (f.rel.starts_with("actions/")) ++out.actions;
  }
  if (data.contains("characters_csv_attribution.txt")) {
    std::string a = data["characters_csv_attribution.txt"];
    if (a.starts_with("\xEF\xBB\xBF")) a.erase(0, 3);
    std::erase(a, '\r');
    out.attribution = std::string(trim(a));
  }
  if (const GameProfile* existing = profiles.find(out.target_id)) {
    out.conflict = !existing->user_made || existing->replaces_shipped ? ProfileConflict::ReplacesShipped : ProfileConflict::ReplacesOwn;
    out.conflict_name = existing->display_name;
  } else if (fs.exists(root.user_profiles_dir() / path_from_utf8(out.target_id))) {
    out.conflict = ProfileConflict::ReplacesOwn;  // a folder the registry could not read: replaced or kept
    out.conflict_name = out.target_id;
  }
  out.profile = std::move(*profile);
  log::info("profiles", "import checked: {} ({}), {} files, {} skipped", out.display_name, out.target_id, out.files.size(), out.skipped.size());
  return out;
}

}  // namespace ulana
