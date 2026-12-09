#include "core/memory/memory_store.hpp"

#include "core/memory/trust.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <nlohmann/json.hpp>
#include <set>

#include "core/fs/quarantine.hpp"
#include "core/log/log.hpp"
#include "core/memory/file_name_rule.hpp"
#include "core/prompts/prompt_builder.hpp"
#include "core/prompts/template.hpp"
#include "core/text.hpp"

namespace ulana::memory {

using nlohmann::json;

namespace {
constexpr std::string_view kCaller = "memory";

// Folders differing only by case are one character (case-insensitive file systems).
bool same_folder(const std::filesystem::path& a, const std::filesystem::path& b) {
  return a.parent_path() == b.parent_path() && fold_name(to_utf8(a.filename())) == fold_name(to_utf8(b.filename()));
}

json to_j(const ConversationRecord& r) {
  json parts = json::array(), lines = json::array(), removed = json::array();
  for (const auto& p : r.participants) parts.push_back({{"name", p.name}, {"unique_id", p.unique_id}, {"was_player", p.was_player}});
  for (const auto& l : r.lines)
    lines.push_back({{"speaker", l.speaker}, {"was_player", l.was_player}, {"text", l.text}, {"kind", l.kind}, {"time", l.time}});
  for (const auto& [n, why] : r.removed) removed.push_back({{"name", n}, {"reason", why}});
  return {{"id", r.id},           {"started", r.started},       {"ended", r.ended},     {"participants", parts},
          {"lines", lines},       {"end_reason", r.end_reason}, {"removed", removed}, {"summarized", r.summarized}};
}

std::optional<ConversationRecord> from_j(const json& j) {
  if (!j.is_object()) return std::nullopt;
  ConversationRecord r;
  auto str = [&](const json& o, const char* k) { return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : ""; };
  r.id = str(j, "id");
  r.started = str(j, "started");
  r.ended = str(j, "ended");
  r.end_reason = str(j, "end_reason");
  r.summarized = j.value("summarized", false);
  if (j.contains("participants") && j["participants"].is_array())
    for (const auto& p : j["participants"])
      if (p.is_object()) r.participants.push_back({str(p, "name"), str(p, "unique_id"), p.value("was_player", false)});
  if (j.contains("lines") && j["lines"].is_array())
    for (const auto& l : j["lines"])
      if (l.is_object()) r.lines.push_back({str(l, "speaker"), l.value("was_player", false), str(l, "text"), str(l, "kind"), str(l, "time")});
  if (j.contains("removed") && j["removed"].is_array())
    for (const auto& x : j["removed"])
      if (x.is_object()) r.removed.emplace_back(str(x, "name"), str(x, "reason"));
  return r;
}
}  // namespace

std::string to_json(const ConversationRecord& r) { return to_j(r).dump(2); }
std::optional<ConversationRecord> record_from_json(std::string_view text) {
  auto j = json::parse(text, nullptr, false);
  if (j.is_discarded()) return std::nullopt;
  return from_j(j);
}

MemoryStore::MemoryStore(IFileSystem& fs, const IClock& clock, std::filesystem::path world_dir, Notify notify)
    : fs_(fs), clock_(clock), world_(std::move(world_dir)), notify_(std::move(notify)) {}

std::string MemoryStore::now_text() const {
  const LocalTime t = clock_.to_local(clock_.wall_now());
  return std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}", t.year, t.month, t.day, t.hour, t.minute, t.second);
}

std::filesystem::path MemoryStore::character_dir(std::string_view name) {
  const auto base = world_ / "characters";
  const std::string safe = safe_file_name(name);
  if (auto list = fs_.list(base)) {
    const std::string want = fold_name(safe);
    for (const auto& e : *list)
      if (e.is_directory && fold_name(to_utf8(e.path.filename())) == want) return e.path;
  }
  return base / path_from_utf8(safe);
}

bool MemoryStore::write(const std::filesystem::path& p, const std::string& text) {
  if (auto r = fs_.create_directories(p.parent_path(), kCaller); !r) return false;
  auto r = fs_.write_atomic(p, text, kCaller);
  if (!r) log::error("memory", "could not write {}", to_utf8(p));
  return bool(r);
}

std::optional<std::string> MemoryStore::read_json_file(const std::filesystem::path& p) {
  auto t = fs_.read_text(p);
  if (!t) return std::nullopt;
  if (!json::accept(*t)) {
    auto moved = quarantine(fs_, clock_, p, kCaller);
    const std::string msg = "A damaged memory file (" + to_utf8(p.filename()) + ") was moved aside" +
                            (moved ? " as " + to_utf8(moved->filename()) : std::string()) + "; a new one is started.";
    log::warn("memory", "{}", msg);
    if (notify_) notify_(msg);
    return std::nullopt;
  }
  return *t;
}

std::map<std::string, long long> MemoryStore::read_order() {
  std::map<std::string, long long> m;
  if (auto t = read_json_file(order_file())) {
    auto j = json::parse(*t, nullptr, false);
    if (j.is_object())
      for (const auto& [k, v] : j.items())
        if (v.is_number_integer()) m[k] = v.get<long long>();
  }
  return m;
}

std::vector<std::string> MemoryStore::entries_at(const std::filesystem::path& dir) {
  std::vector<std::string> out;
  auto t = fs_.read_text(dir / "memory.txt");
  if (!t) return out;
  for (auto line : split_lines(*t)) {
    const std::string s(trim(line));
    if (!s.empty()) out.push_back(s);
  }
  return out;
}

std::vector<std::string> MemoryStore::entries(std::string_view name) {
  std::lock_guard lock(mu_);
  return entries_at(character_dir(name));
}

bool MemoryStore::add_entries(const std::vector<std::pair<std::string, std::vector<std::string>>>& by_name) {
  std::lock_guard lock(mu_);
  // One target per folder (same-name characters share one memory).
  std::vector<std::pair<std::filesystem::path, std::vector<std::string>>> targets;
  for (const auto& [name, add] : by_name) {
    const auto dir = character_dir(name);
    auto it = std::find_if(targets.begin(), targets.end(), [&](auto& t) { return same_folder(t.first, dir); });
    if (it == targets.end()) {
      targets.emplace_back(dir, add);
    } else {
      for (const auto& e : add)
        if (std::find(it->second.begin(), it->second.end(), e) == it->second.end()) it->second.push_back(e);
    }
  }
  auto order = read_order();
  long long seq = 0;
  for (const auto& [k, v] : order) seq = std::max(seq, v);
  ++seq;
  bool ok = true;
  for (const auto& [dir, add] : targets) {
    if (add.empty()) continue;
    auto lines = entries_at(dir);
    for (const auto& e : add) {
      const std::string one = collapse_whitespace(e);  // every entry is one paragraph of one line
      if (!one.empty()) lines.push_back(one);
    }
    std::string text;
    for (std::size_t i = 0; i < lines.size(); ++i) text += (i ? "\n\n" : "") + lines[i];
    ok = write(dir / "memory.txt", text + "\n") && ok;
    order[to_utf8(dir.filename())] = seq;
  }
  json j = json::object();
  for (const auto& [k, v] : order) j[k] = v;
  return write(order_file(), j.dump(2)) && ok;
}

bool MemoryStore::replace_entries(std::string_view name, const std::vector<std::string>& entries) {
  std::lock_guard lock(mu_);
  std::string text;
  for (std::size_t i = 0; i < entries.size(); ++i) text += (i ? "\n\n" : "") + collapse_whitespace(entries[i]);
  return write(character_dir(name) / "memory.txt", text + "\n");
}

std::vector<std::string> MemoryStore::prompt_variants(const std::vector<std::string>& npc_names, prompts::PromptParts& parts) {
  std::lock_guard lock(mu_);
  const auto order = read_order();
  std::vector<std::string> line_order;                      // first appearance
  std::map<std::string, std::vector<std::string>> remember;  // line -> names
  std::map<std::string, std::size_t> ages;
  std::map<std::string, long long> times;
  std::map<std::string, std::string> latest;
  for (const auto& npc : npc_names) {
    const auto dir = character_dir(npc);
    const auto lines = entries_at(dir);
    if (lines.empty()) continue;
    auto it = order.find(to_utf8(dir.filename()));
    times[npc] = it == order.end() ? 0 : it->second;
    latest[npc] = lines.back();
    for (std::size_t i = 0; i < lines.size(); ++i) {
      auto& names = remember[lines[i]];
      if (names.empty()) line_order.push_back(lines[i]);
      if (std::find(names.begin(), names.end(), npc) == names.end()) names.push_back(npc);
      const std::size_t age = lines.size() - i - 1;
      auto a = ages.find(lines[i]);
      ages[lines[i]] = a == ages.end() ? std::min(lines.size(), age) : std::min(a->second, age);
    }
  }
  std::vector<std::string> oldest_first = line_order;
  std::stable_sort(oldest_first.begin(), oldest_first.end(), [&](auto& a, auto& b) { return ages[a] > ages[b]; });

  auto text = [&](std::size_t from) {
    std::vector<std::pair<std::vector<std::string>, std::vector<std::string>>> sections;  // names, lines
    for (std::size_t i = from; i < oldest_first.size(); ++i) {
      const auto& names = remember[oldest_first[i]];
      auto it = std::find_if(sections.begin(), sections.end(), [&](auto& s) { return s.first == names; });
      if (it == sections.end())
        sections.push_back({names, {oldest_first[i]}});
      else
        it->second.push_back(oldest_first[i]);
    }
    auto section_time = [&](const auto& s) {
      for (const auto& n : s.first)
        if (std::find(s.second.begin(), s.second.end(), latest[n]) == s.second.end())
          return std::numeric_limits<long long>::min();
      long long t = std::numeric_limits<long long>::max();
      for (const auto& n : s.first) t = std::min(t, times[n]);
      return t;
    };
    std::stable_sort(sections.begin(), sections.end(), [&](auto& a, auto& b) {
      const auto ta = section_time(a), tb = section_time(b);
      return ta != tb ? ta < tb : a.first.size() < b.first.size();
    });
    std::string out;
    for (const auto& s : sections) {
      const std::string names = prompts::join_list(s.first, parts);
      const char* id = s.first.size() == 1 ? "memory_header_one" : "memory_header_many";
      const auto allowed = prompts::allowed_variables(id);
      std::string block = prompts::render(parts.text(id), {{"names", names}}, prompts::RenderMode::Send, &allowed).text;
      for (const auto& l : s.second) block += "\n" + l;
      out += (out.empty() ? "" : "\n\n") + block;
    }
    return out;
  };
  std::vector<std::string> variants;
  for (std::size_t k = 0; k < oldest_first.size(); ++k) variants.push_back(text(k));
  variants.push_back("");
  return variants;
}

std::vector<ConversationRecord> MemoryStore::records(std::string_view name) {
  std::lock_guard lock(mu_);
  std::vector<ConversationRecord> out;
  auto t = read_json_file(character_dir(name) / "conversations.json");
  if (!t) return out;
  auto j = json::parse(*t, nullptr, false);
  if (j.is_array())
    for (const auto& r : j)
      if (auto rec = from_j(r)) out.push_back(std::move(*rec));
  return out;
}

bool MemoryStore::save_record(const ConversationRecord& record, const std::vector<std::string>& only) {
  std::lock_guard lock(mu_);
  std::set<std::string> done;
  bool ok = true;
  for (const auto& p : record.participants) {
    if (!only.empty() &&
        std::none_of(only.begin(), only.end(), [&](const std::string& n) { return fold_name(n) == fold_name(p.name); }))
      continue;
    const auto dir = character_dir(p.name);
    if (!done.insert(fold_name(to_utf8(dir.filename()))).second) continue;
    const auto file = dir / "conversations.json";
    json list = json::array();
    if (auto t = read_json_file(file)) {
      auto j = json::parse(*t, nullptr, false);
      if (j.is_array()) {
        list = std::move(j);
      } else {
        auto moved = quarantine(fs_, clock_, file, kCaller);
        if (notify_) notify_("A damaged conversations file of " + p.name + " was moved aside; a new one is started.");
        (void)moved;
      }
    }
    // The same record saved again (reload) replaces the earlier copy.
    bool replaced = false;
    for (auto& r : list)
      if (r.is_object() && r.value("id", "") == record.id && !record.id.empty()) {
        r = to_j(record);
        replaced = true;
      }
    if (!replaced) list.push_back(to_j(record));
    ok = write(file, list.dump(2)) && ok;
  }
  return ok;
}

int MemoryStore::messages_with(std::string_view npc, std::string_view player_name) {
  // Per player character, for the part each led.
  return messages_led_by(records(npc), player_name);
}

bool MemoryStore::hold_event(std::string_view name, std::string_view text, std::string_view conversation,
                             std::size_t after_line) {
  std::lock_guard lock(mu_);
  const auto file = character_dir(name) / "held_events.json";
  json list = json::array();
  if (auto t = read_json_file(file)) {
    auto j = json::parse(*t, nullptr, false);
    if (j.is_array()) list = std::move(j);
  }
  json e = {{"name", std::string(name)}, {"text", collapse_whitespace(text)}, {"time", now_text()}};
  if (!conversation.empty()) {
    e["conversation"] = std::string(conversation);
    e["after_line"] = after_line;
  }
  list.push_back(std::move(e));
  return write(file, list.dump(2));
}

std::size_t MemoryStore::drop_held_events(std::string_view name, std::string_view conversation, std::size_t keep_lines) {
  std::lock_guard lock(mu_);
  const auto file = character_dir(name) / "held_events.json";
  auto t = read_json_file(file);
  if (!t) return 0;
  auto list = json::parse(*t, nullptr, false);
  if (!list.is_array()) return 0;
  json kept = json::array();
  std::size_t dropped = 0;
  for (auto& e : list) {
    const bool mine = e.is_object() && e.value("conversation", std::string()) == conversation;
    const std::size_t at = e.is_object() && e.contains("after_line") && e["after_line"].is_number_unsigned()
                               ? e["after_line"].get<std::size_t>()
                               : 0;
    if (mine && (keep_lines == 0 || at > keep_lines)) {
      log::warn("memory", "Held event of {} dropped (after the last save): {}", std::string(name), e.value("text", std::string()));
      ++dropped;
    } else {
      kept.push_back(std::move(e));
    }
  }
  if (dropped == 0) return 0;
  if (kept.empty()) (void)fs_.remove(file, kCaller);
  else write(file, kept.dump(2));
  return dropped;
}

std::vector<std::string> MemoryStore::held_events(std::string_view name) {
  std::lock_guard lock(mu_);
  std::vector<std::string> out;
  if (auto t = read_json_file(character_dir(name) / "held_events.json")) {
    auto j = json::parse(*t, nullptr, false);
    if (j.is_array())
      for (const auto& e : j)
        if (e.is_object() && e.contains("text") && e["text"].is_string()) out.push_back(e["text"]);
  }
  return out;
}

bool MemoryStore::clear_held_events(std::string_view name) {
  std::lock_guard lock(mu_);
  const auto file = character_dir(name) / "held_events.json";
  if (!fs_.exists(file)) return true;
  return bool(fs_.remove(file, kCaller));
}

bool MemoryStore::write_checkpoint(const std::string& json_text) {
  std::lock_guard lock(mu_);
  return write(checkpoint_file(), json_text);
}

std::optional<std::string> MemoryStore::read_checkpoint() {
  std::lock_guard lock(mu_);
  return read_json_file(checkpoint_file());
}

bool MemoryStore::remove_checkpoint() {
  std::lock_guard lock(mu_);
  if (!fs_.stat(checkpoint_file())) return true;
  return bool(fs_.remove(checkpoint_file(), kCaller));
}

}  // namespace ulana::memory
