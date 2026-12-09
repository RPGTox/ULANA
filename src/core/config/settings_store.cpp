#include "core/config/settings_store.hpp"

#include <optional>
#include <stdexcept>

#include "core/fs/quarantine.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

SettingsStore::SettingsStore(IFileSystem& fs, const IClock& clock, const Catalog& catalog, Scope scope,
                             std::filesystem::path file, std::string header_comment)
    : fs_(fs), clock_(clock), catalog_(catalog), scope_(scope), file_(std::move(file)), header_(std::move(header_comment)) {
  for (const auto* d : catalog_.in_scope(scope_)) {
    defaults_[d->id] = d->default_value;
    values_[d->id] = d->default_value;
  }
}

const SettingDefinition& SettingsStore::def(std::string_view id) const {
  const SettingDefinition* d = catalog_.find(id);
  if (!d || d->scope != scope_) throw std::out_of_range("unknown setting id: " + std::string(id));
  return *d;
}

void SettingsStore::apply_document(const IniDocument& doc, bool only_unchanged, LoadReport* report) {
  unknown_entries_.clear();
  unknown_sections_.clear();
  const auto sections = catalog_.sections(scope_);
  bool greeting_off = false;  // "automatic_greeting = false" became "player_speaks_first = true"
  for (const auto& sec : doc.sections) {
    bool known_section = false;
    for (const auto& s : sections) known_section = known_section || s == sec.name;
    if (!known_section) {
      unknown_sections_.push_back(sec);
      if (report) {
        for (const auto& e : sec.entries) report->unknown_keys.push_back(sec.name + "." + e.key);
      }
      continue;
    }
    for (const auto& e : sec.entries) {
      if (e.key == "automatic_greeting" && catalog_.find("player_speaks_first")) {
        const auto v = parse_setting_value(*catalog_.find("player_speaks_first"), e.value, nullptr);
        greeting_off = greeting_off || (v && *v == SettingValue(false));
        if (report) report->migrated = true;
        continue;
      }
      // "save_memories" (one-on-one and group) became one switch per conversation type.
      if (e.key == "save_memories" && catalog_.find("save_memories_one_on_one") && catalog_.find("save_memories_group")) {
        if (only_unchanged && (changed_.contains("save_memories_one_on_one") || changed_.contains("save_memories_group"))) continue;
        const SettingDefinition* nd = catalog_.find("save_memories_one_on_one");
        if (auto v = parse_setting_value(*nd, e.value, nullptr)) {
          values_["save_memories_one_on_one"] = *v;
          values_["save_memories_group"] = *v;
        }
        if (report) report->migrated = true;
        continue;
      }
      const SettingDefinition* d = catalog_.find(e.key);
      if (!d || d->scope != scope_ || d->section != sec.name) {
        unknown_entries_.push_back({sec.name, e.key, e.raw});
        if (report) report->unknown_keys.push_back(sec.name + "." + e.key);
        continue;
      }
      if (only_unchanged && changed_.contains(d->id)) continue;
      // The "type_only" input method became the "stt_enabled" switch.
      // "Follow the game's saves" lost its "auto" choice (off by default).
      if (d->id == "save_aware_trimming" && trim(e.value) == "auto") {
        values_[d->id] = d->default_value;
        if (report) report->migrated = true;
        continue;
      }
      if (d->id == "stt_input_mode" && trim(e.value) == "type_only" && catalog_.find("stt_enabled")) {
        values_["stt_enabled"] = false;
        values_[d->id] = d->default_value;
        if (report) report->migrated = true;
        continue;
      }
      std::string why;
      if (auto v = parse_setting_value(*d, e.value, &why)) {
        values_[d->id] = *v;
      } else if (report) {
        report->invalid_values.push_back(why);
      }
    }
  }
  // Applied last, whatever the order of the keys: no greeting meant the player spoke first.
  if (greeting_off && !(only_unchanged && changed_.contains("player_speaks_first"))) values_["player_speaks_first"] = true;
}

SettingsStore::LoadReport SettingsStore::load(const std::map<std::string, std::string>& profile_defaults) {
  LoadReport report;
  for (const auto& [id, text] : profile_defaults) {
    const SettingDefinition* d = catalog_.find(id);
    if (!d || d->scope != scope_) continue;
    std::string why;
    if (auto v = parse_setting_value(*d, text, &why)) {
      defaults_[id] = *v;
    } else {
      log::warn("config", "game profile default ignored: {}", why);
    }
  }
  values_ = defaults_;
  changed_.clear();
  unknown_entries_.clear();
  unknown_sections_.clear();

  auto text = fs_.read_text(file_);
  bool must_save = false;
  if (!text) {
    if (text.error().code == FsError::Code::NotFound) {
      report.created = true;
    } else {
      report.corrupt_reason = text.error().detail;
      log::error("config", "cannot read {}: {}", to_utf8(file_), text.error().detail);
    }
    must_save = report.created;
  } else {
    auto doc = parse_ini(*text);
    if (!doc) {
      report.corrupt_reason = doc.error().line > 0
                                  ? "line " + std::to_string(doc.error().line) + ": " + doc.error().reason
                                  : doc.error().reason;
      auto moved = quarantine(fs_, clock_, file_, "config");
      if (moved) {
        report.quarantined = true;
        report.quarantined_to = *moved;
        log::error("config", "{} is damaged ({}); moved to {}, defaults used", to_utf8(file_), report.corrupt_reason,
                   to_utf8(*moved));
        must_save = true;
      } else {
        log::error("config", "{} is damaged ({}) and could not be moved aside: {}; defaults used, file left untouched",
                   to_utf8(file_), report.corrupt_reason, moved.error().detail);
      }
    } else {
      apply_document(*doc, false, &report);
      if (auto st = fs_.stat(file_)) {
        loaded_write_time_ = st->write_time;
        have_write_time_ = true;
      }
      for (const auto& u : report.unknown_keys) log::info("config", "{}: kept unknown key {}", to_utf8(file_.filename()), u);
      for (const auto& w : report.invalid_values) log::warn("config", "{}: invalid value, default used: {}", to_utf8(file_.filename()), w);
      if (report.migrated) {
        log::info("config", "{}: old settings converted (type_only -> speech input off)", to_utf8(file_.filename()));
        must_save = true;
      }
    }
  }
  dirty_ = false;
  if (must_save) {
    dirty_ = true;
    if (!save()) report.save_failed = true;
  }
  return report;
}

const SettingValue& SettingsStore::get(std::string_view id) const {
  def(id);
  return values_.find(id)->second;
}
bool SettingsStore::get_bool(std::string_view id) const { return std::get<bool>(get(id)); }
std::int64_t SettingsStore::get_int(std::string_view id) const { return std::get<std::int64_t>(get(id)); }
double SettingsStore::get_float(std::string_view id) const { return std::get<double>(get(id)); }
const std::string& SettingsStore::get_string(std::string_view id) const { return std::get<std::string>(get(id)); }
const SettingValue& SettingsStore::default_of(std::string_view id) const {
  def(id);
  return defaults_.find(id)->second;
}

bool SettingsStore::set(std::string_view id, SettingValue value, std::string* error) {
  const SettingDefinition* d = catalog_.find(id);
  if (!d || d->scope != scope_) {
    if (error) *error = "unknown setting " + std::string(id);
    return false;
  }
  if (auto problem = check_setting_value(*d, value); !problem.empty()) {
    if (error) *error = problem;
    return false;
  }
  if (auto problem = check_cross_field(d->id, value); !problem.empty()) {
    if (error) *error = problem;
    return false;
  }
  auto& slot = values_[d->id];
  if (slot == value) return true;
  slot = std::move(value);
  changed_.insert(d->id);
  dirty_ = true;
  notify(d->id);
  return true;
}

void SettingsStore::reset(std::string_view id) { set(id, default_of(id)); }

// Rules between two settings. Empty = valid.
std::string SettingsStore::check_cross_field(std::string_view id, const SettingValue& value) const {
  const auto other = [&](std::string_view other_id) -> std::optional<double> {
    auto it = values_.find(std::string(other_id));
    if (it == values_.end() || !std::holds_alternative<double>(it->second)) return std::nullopt;
    return std::get<double>(it->second);
  };
  if (id == "spatial_min_distance_m" && std::holds_alternative<double>(value)) {
    if (auto max = other("spatial_max_distance_m"); max && std::get<double>(value) >= *max)
      return "\"Full volume within\" must be less than the fade distance.";
  }
  if (id == "spatial_max_distance_m" && std::holds_alternative<double>(value)) {
    if (auto min = other("spatial_min_distance_m"); min && std::get<double>(value) <= *min)
      return "The fade distance must be more than \"Full volume within\".";
  }
  return {};
}

int SettingsStore::subscribe(Listener listener) {
  const int token = next_token_++;
  listeners_[token] = std::move(listener);
  return token;
}

void SettingsStore::unsubscribe(int token) { listeners_.erase(token); }

std::optional<std::string> SettingsStore::extra(std::string_view section, std::string_view key) const {
  for (const auto& sec : unknown_sections_)
    if (sec.name == section)
      if (const IniEntry* e = sec.find(key)) return e->value;
  return std::nullopt;
}

void SettingsStore::set_extra(std::string_view section, std::string_view key, const std::string& value) {
  IniSection* sec = nullptr;
  for (auto& s : unknown_sections_)
    if (s.name == section) sec = &s;
  if (!sec) {
    unknown_sections_.push_back(IniSection{std::string(section), {}});
    sec = &unknown_sections_.back();
  }
  IniEntry* entry = nullptr;
  for (auto& e : sec->entries)
    if (e.key == key) entry = &e;
  if (!entry) {
    sec->entries.push_back(IniEntry{std::string(key), {}, {}});
    entry = &sec->entries.back();
  }
  if (entry->value == value && !entry->raw.empty()) return;
  entry->value = value;
  entry->raw = format_ini_value(value);
  dirty_ = true;
  notify(key);
}

void SettingsStore::reset_extra(std::string_view section, std::string_view key) {
  for (auto& s : unknown_sections_) {
    if (s.name != section) continue;
    const auto before = s.entries.size();
    std::erase_if(s.entries, [&](const IniEntry& e) { return e.key == key; });
    if (s.entries.size() != before) {
      dirty_ = true;
      notify(key);
    }
  }
}

void SettingsStore::notify(std::string_view id) {
  auto copy = listeners_;
  for (auto& [token, l] : copy) l(id);
}

std::string SettingsStore::render() const {
  std::string out;
  out += "; " + header_ + "\n";
  out += "; Edit while ULANA is closed, or in the settings window.\n";
  const auto all = catalog_.in_scope(scope_);
  for (const auto& section : catalog_.sections(scope_)) {
    out += "\n[" + section + "]\n";
    if (auto desc = catalog_.section_description(section); !desc.empty()) {
      for (auto line : split_lines(desc)) out += "; " + std::string(line) + "\n";
    }
    for (const auto* d : all) {
      if (d->section != section) continue;
      out += "\n; " + d->name + "\n";
      for (auto line : split_lines(d->description)) out += ";   " + std::string(line) + "\n";
      out += ";   " + describe_allowed(*d) + "\n";
      const std::string text = format_ini_value(format_setting_value(*d, values_.find(d->id)->second));
      out += text.empty() ? d->id + " =\n" : d->id + " = " + text + "\n";
    }
    bool header_written = false;
    for (const auto& u : unknown_entries_) {
      if (u.section != section) continue;
      if (!header_written) {
        out += "\n; Kept: not known to this ULANA version\n";
        header_written = true;
      }
      out += u.raw.empty() ? u.key + " =\n" : u.key + " = " + u.raw + "\n";
    }
  }
  for (const auto& sec : unknown_sections_) {
    out += "\n[" + sec.name + "]\n";
    for (const auto& e : sec.entries) out += e.raw.empty() ? e.key + " =\n" : e.key + " = " + e.raw + "\n";
  }
  return out;
}

FsResult<void> SettingsStore::save() {
  // External edit since we loaded? Merge it (keys changed in this session win).
  if (have_write_time_) {
    if (auto st = fs_.stat(file_); st && st->write_time != loaded_write_time_) {
      if (auto text = fs_.read_text(file_)) {
        if (auto doc = parse_ini(*text)) {
          apply_document(*doc, true, nullptr);
          log::info("config", "{} was edited outside ULANA; changes merged before saving", to_utf8(file_.filename()));
        } else {
          log::warn("config", "{} was edited outside ULANA and is now invalid ({}); it will be replaced",
                    to_utf8(file_.filename()), doc.error().reason);
        }
      }
    }
  }
  if (auto r = fs_.create_directories(file_.parent_path(), "config"); !r) return r;
  auto r = fs_.write_atomic(file_, render(), "config");
  if (!r) {
    log::error("config", "cannot save {}: {}", to_utf8(file_), r.error().detail);
    return r;
  }
  if (auto st = fs_.stat(file_)) {
    loaded_write_time_ = st->write_time;
    have_write_time_ = true;
  }
  changed_.clear();
  dirty_ = false;
  return {};
}

}  // namespace ulana
