#include "core/engine/actions.hpp"

#include <algorithm>
#include <map>

#include <nlohmann/json.hpp>

#include "core/engine/conversation.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::engine {

using nlohmann::json;

namespace {
std::string lower_ascii(std::string_view s) {
  std::string out(s);
  for (char& c : out)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return out;
}

std::optional<Action> action_of(const json& j, std::string_view file_name) {
  auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
  auto flag = [&](const char* k, bool def) { return j.contains(k) && j[k].is_boolean() ? j[k].get<bool>() : def; };
  Action a;
  a.identifier = lower_ascii(trim(str("identifier")));
  a.name = str("name");
  a.key = std::string(trim(str("key")));
  if (a.identifier.empty() || a.key.empty()) {
    log::warn("actions", "{}: an action without identifier or key is skipped", std::string(file_name));
    return std::nullopt;
  }
  if (a.name.empty()) a.name = a.key;
  a.description = str("description");
  a.prompt = str("prompt");
  a.info_text = str("info_text");
  a.is_interrupting = flag("is_interrupting", false);
  a.one_on_one = flag("one_on_one", true);
  a.multi_npc = flag("multi_npc", false);
  a.radiant = flag("radiant", false);
  a.builtin = flag("builtin", false);
  return a;
}
}  // namespace

std::vector<Action> parse_actions(std::string_view json_text, std::string_view file_name) {
  std::vector<Action> out;
  auto j = json::parse(json_text, nullptr, false);
  if (j.is_discarded() || !(j.is_object() || j.is_array())) {
    log::warn("actions", "{} is not a JSON object or list: ignored", std::string(file_name));
    return out;
  }
  if (j.is_object()) j = json::array({j});
  for (const auto& e : j)
    if (e.is_object())
      if (auto a = action_of(e, file_name)) out.push_back(std::move(*a));
  return out;
}

std::vector<Action> load_actions(IFileSystem& fs, const std::vector<std::filesystem::path>& folders) {
  std::vector<Action> out;
  std::map<std::string, std::size_t> index;
  for (const auto& dir : folders) {
    if (dir.empty()) continue;
    auto entries = fs.list(dir);
    if (!entries) continue;
    std::vector<std::filesystem::path> files;
    for (const auto& e : *entries)
      if (!e.is_directory && e.path.extension() == ".json") files.push_back(e.path);
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
      auto text = fs.read_text(f);
      if (!text) continue;
      for (auto& a : parse_actions(*text, to_utf8(f.filename()))) {
        if (auto it = index.find(a.identifier); it != index.end()) {
          out[it->second] = std::move(a);
        } else {
          index[a.identifier] = out.size();
          out.push_back(std::move(a));
        }
      }
    }
  }
  log::info("actions", "{} actions loaded", out.size());
  return out;
}

bool action_active(std::string_view active_setting, std::string_view identifier) {
  const std::string s = lower_ascii(trim(active_setting));
  if (s.empty() || s == "all") return true;
  if (s == "none") return false;
  const std::string id = lower_ascii(identifier);
  std::size_t start = 0;
  while (start <= s.size()) {
    const std::size_t comma = s.find(',', start);
    const std::string item(trim(std::string_view(s).substr(start, comma == std::string::npos ? std::string::npos : comma - start)));
    if (item == id) return true;
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return false;
}

std::string active_actions_with(const std::vector<Action>& all, std::string_view active_setting, std::string_view identifier,
                                bool on) {
  const std::string target = lower_ascii(identifier);
  std::vector<std::string> kept;
  for (const auto& a : all) {
    const bool active = a.identifier == target ? on : action_active(active_setting, a.identifier);
    if (active) kept.push_back(a.identifier);
  }
  if (kept.size() == all.size()) return "";
  if (kept.empty()) return "none";
  std::string out;
  for (const auto& k : kept) out += (out.empty() ? "" : ", ") + k;
  return out;
}

std::vector<const Action*> enabled_actions(const std::vector<Action>& all, std::string_view active_setting, bool group) {
  std::vector<const Action*> out;
  for (const auto& a : all)
    if ((group ? a.multi_npc : a.one_on_one) && action_active(active_setting, a.identifier)) out.push_back(&a);
  return out;
}

bool is_keyword_line(std::string_view player_text, std::string_view key) {
  const auto words = keyword_words(player_text);
  const auto key_words = keyword_words(key);
  return !words.empty() && words == key_words;
}

bool event_reacts(std::string_view reacting_setting, std::string_view kind, const std::vector<std::string>& mod_defaults) {
  if (trim(kind).empty()) return false;
  if (lower_ascii(trim(reacting_setting)) == "default") {
    const std::string k = lower_ascii(trim(kind));
    for (const auto& d : mod_defaults)
      if (lower_ascii(trim(d)) == k) return true;
    return false;
  }
  return action_active(reacting_setting, kind);
}

}  // namespace ulana::engine
