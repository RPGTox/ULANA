#include "core/characters/character_list.hpp"

#include <algorithm>
#include <nlohmann/json.hpp>

#include "core/characters/csv_reader.hpp"
#include "core/characters/matcher.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::characters {

namespace {
const char* const kColumns[] = {"name", "unique_id", "template_id", "race", "gender", "voice", "bio"};

std::string* field(CharacterRow& r, std::string_view col) {
  if (col == "name") return &r.name;
  if (col == "unique_id") return &r.unique_id;
  if (col == "template_id") return &r.template_id;
  if (col == "race") return &r.race;
  if (col == "gender") return &r.gender;
  if (col == "voice") return &r.voice;
  if (col == "bio") return &r.bio;
  return nullptr;
}
std::string column_key(std::string_view header) { return ascii_lower(std::string(trim(header))); }

// Override: replaces the non-empty fields of `target` with those of `o`.
void apply_fields(CharacterRow& target, const CharacterRow& o) {
  for (const char* col : kColumns) {
    std::string* dst = field(target, col);
    const std::string* src = field(const_cast<CharacterRow&>(o), col);
    if (!src->empty()) *dst = *src;
  }
  for (const auto& [k, v] : o.extra)
    if (!v.empty()) target.extra[k] = v;
}
}  // namespace

std::vector<CharacterRow> rows_from_csv(std::string_view text, std::string* error) {
  std::vector<CharacterRow> out;
  auto t = parse_csv(text);
  if (!t) {
    if (error) *error = "line " + std::to_string(t.error().line) + ": " + t.error().reason;
    return out;
  }
  for (const auto& row : t->rows) {
    CharacterRow r;
    for (std::size_t i = 0; i < t->header.size(); ++i) {
      const std::string col = column_key(t->header[i]);
      if (col.empty()) continue;
      if (std::string* f = field(r, col))
        *f = std::string(trim(row[i]));
      else
        r.extra[col] = row[i];
    }
    if (!trim(r.name).empty() || !r.unique_id.empty()) out.push_back(std::move(r));
  }
  return out;
}

std::vector<CharacterRow> rows_from_json(std::string_view text, std::string* error) {
  std::vector<CharacterRow> out;
  auto j = nlohmann::json::parse(text, nullptr, false);
  if (j.is_discarded() || !(j.is_object() || j.is_array())) {
    if (error) *error = "not a JSON object or list";
    return out;
  }
  auto one = [&](const nlohmann::json& o) {
    if (!o.is_object()) return;
    CharacterRow r;
    for (const auto& [k, v] : o.items()) {
      std::string value = v.is_string() ? v.get<std::string>() : v.is_null() ? std::string() : v.dump();
      const std::string col = column_key(k);
      if (std::string* f = field(r, col))
        *f = std::string(trim(value));
      else
        r.extra[col] = value;
    }
    out.push_back(std::move(r));
  };
  if (j.is_array())
    for (const auto& o : j) one(o);
  else
    one(j);
  return out;
}

CharacterList::CharacterList(IFileSystem& fs, IdRule id_rule, std::function<void(const std::string&)> warn)
    : fs_(fs), id_rule_(std::move(id_rule)), warn_(std::move(warn)) {}

void CharacterList::set_sources(Sources s, IdRule id_rule) {
  std::lock_guard lock(mu_);
  sources_ = std::move(s);
  id_rule_ = std::move(id_rule);
  loaded_ = false;
}

std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> CharacterList::snapshot() {
  std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> s;
  if (auto st = fs_.stat(sources_.list); st && !st->is_directory) s.emplace_back(sources_.list, st->write_time);
  for (const auto& dir : sources_.override_dirs) {
    auto entries = fs_.list(dir);
    if (!entries) continue;
    std::vector<DirEntry> files = *entries;
    std::sort(files.begin(), files.end(), [](const DirEntry& a, const DirEntry& b) { return a.path < b.path; });
    for (const auto& e : files) {
      if (e.is_directory) continue;
      const std::string ext = ascii_lower(to_utf8(e.path.extension()));
      if (ext != ".csv" && ext != ".json") continue;
      if (auto st = fs_.stat(e.path)) s.emplace_back(e.path, st->write_time);
    }
  }
  return s;
}

void CharacterList::load() {
  rows_.clear();
  auto report = [&](const std::filesystem::path& p, const std::string& why) {
    log::warn("characters", "{}: {}", to_utf8(p), why);
    if (warn_) warn_("Characters file " + to_utf8(p.filename()) + " could not be read (" + why + ").");
  };
  for (const auto& [path, time] : stamps_) {
    auto text = fs_.read_text(path);
    if (!text) continue;
    const std::string ext = ascii_lower(to_utf8(path.extension()));
    std::string error;
    std::vector<CharacterRow> rows = ext == ".json" ? rows_from_json(*text, &error) : rows_from_csv(*text, &error);
    if (!error.empty()) {
      report(path, error);
      continue;
    }
    if (path == sources_.list) {
      rows_ = std::move(rows);
      continue;
    }
    // Override rows: a single match is updated, otherwise the row is added.
    for (auto& o : rows) {
      engine::CharacterFacts f;
      f.unique_id = o.unique_id;
      f.template_id = o.template_id;
      f.name = o.name;
      f.race = o.race;
      if (auto i = match(rows_, f, id_rule_, false)) {
        apply_fields(rows_[*i], o);
      } else {
        rows_.push_back(std::move(o));
      }
    }
  }
  log::info("characters", "{} characters loaded", rows_.size());
}

bool CharacterList::refresh() {
  std::lock_guard lock(mu_);
  auto now = snapshot();
  if (loaded_ && now == stamps_) return false;
  stamps_ = std::move(now);
  load();
  loaded_ = true;
  return true;
}

const std::vector<CharacterRow>& CharacterList::rows() {
  refresh();
  return rows_;
}

std::vector<std::string> CharacterList::names() {
  refresh();
  std::lock_guard lock(mu_);
  std::vector<std::string> out;
  for (const auto& r : rows_)
    if (!r.name.empty() && std::find(out.begin(), out.end(), r.name) == out.end()) out.push_back(r.name);
  std::sort(out.begin(), out.end());
  return out;
}

std::vector<std::string> csv_column_keys(std::string_view csv_text) {
  std::vector<std::string> out;
  auto t = parse_csv(csv_text);
  if (!t) return out;
  for (const auto& h : t->header)
    if (const std::string k = column_key(h); !k.empty()) out.push_back(k);
  return out;
}

std::string rows_to_csv(const std::vector<CharacterRow>& rows, const std::vector<std::string>& column_order) {
  std::vector<std::string> cols;
  auto add = [&](const std::string& c) {
    if (!c.empty() && std::find(cols.begin(), cols.end(), c) == cols.end()) cols.push_back(c);
  };
  for (const auto& c : column_order) add(column_key(c));
  for (const char* c : kColumns) {
    const bool used = std::any_of(rows.begin(), rows.end(), [&](const CharacterRow& r) {
      return !field(const_cast<CharacterRow&>(r), c)->empty();
    });
    if (used || std::string_view(c) == "name") add(c);
  }
  std::vector<std::string> extras;
  for (const auto& r : rows)
    for (const auto& [k, v] : r.extra)
      if (std::find(extras.begin(), extras.end(), k) == extras.end()) extras.push_back(k);
  std::sort(extras.begin(), extras.end());
  for (const auto& e : extras) add(e);

  CsvTable t;
  t.header = cols;
  for (const auto& r : rows) {
    std::vector<std::string> line;
    for (const auto& c : cols) {
      if (const std::string* f = field(const_cast<CharacterRow&>(r), c)) {
        line.push_back(*f);
      } else {
        auto it = r.extra.find(c);
        line.push_back(it == r.extra.end() ? std::string() : it->second);
      }
    }
    t.rows.push_back(std::move(line));
  }
  return write_csv(t);
}

}  // namespace ulana::characters
