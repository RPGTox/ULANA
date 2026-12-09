#include "core/manual/name_index.hpp"

#include <algorithm>
#include <map>

#include "core/text.hpp"

namespace ulana::manual {

namespace {
// Base letter of common accented Latin letters (Latin-1 supplement and Latin Extended-A), lower case.
std::string_view base_of(char32_t c) {
  switch (c) {
    case U'à': case U'á': case U'â': case U'ã': case U'ä': case U'å': case U'ā': case U'ă': case U'ą': return "a";
    case U'æ': return "ae";
    case U'ç': case U'ć': case U'č': case U'ĉ': case U'ċ': return "c";
    case U'ď': case U'đ': case U'ð': return "d";
    case U'è': case U'é': case U'ê': case U'ë': case U'ē': case U'ĕ': case U'ė': case U'ę': case U'ě': return "e";
    case U'ĝ': case U'ğ': case U'ġ': case U'ģ': return "g";
    case U'ĥ': case U'ħ': return "h";
    case U'ì': case U'í': case U'î': case U'ï': case U'ĩ': case U'ī': case U'ĭ': case U'į': case U'ı': return "i";
    case U'ĵ': return "j";
    case U'ķ': return "k";
    case U'ĺ': case U'ļ': case U'ľ': case U'ŀ': case U'ł': return "l";
    case U'ñ': case U'ń': case U'ņ': case U'ň': return "n";
    case U'ò': case U'ó': case U'ô': case U'õ': case U'ö': case U'ø': case U'ō': case U'ŏ': case U'ő': return "o";
    case U'œ': return "oe";
    case U'ŕ': case U'ŗ': case U'ř': return "r";
    case U'ś': case U'ŝ': case U'ş': case U'š': return "s";
    case U'ß': return "ss";
    case U'ţ': case U'ť': case U'ŧ': return "t";
    case U'þ': return "th";
    case U'ù': case U'ú': case U'û': case U'ü': case U'ũ': case U'ū': case U'ŭ': case U'ů': case U'ű': case U'ų': return "u";
    case U'ŵ': return "w";
    case U'ý': case U'ÿ': case U'ŷ': return "y";
    case U'ź': case U'ż': case U'ž': return "z";
    default: return {};
  }
}

bool is_word_sep(char c) { return c == ' ' || c == '-' || c == '\'' || c == '_' || c == '.' || c == ','; }
}  // namespace

std::string search_fold(std::string_view s) {
  const std::string lower = fold_name(s);
  std::string out;
  out.reserve(lower.size());
  for (std::size_t i = 0; i < lower.size();) {
    const std::size_t start = i;
    const char32_t c = decode_utf8(lower, i);
    if (const auto b = base_of(c); !b.empty()) out += b;
    else out.append(lower, start, i - start);
  }
  return out;
}

NameIndex NameIndex::build(const std::vector<characters::CharacterRow>& rows, const std::vector<std::string>& met) {
  std::map<std::string, Entry> by_name;  // key: fold_name (exact name identity, accents kept)
  for (const auto& r : rows) {
    const std::string name(trim(r.name));
    if (name.empty()) continue;
    auto& e = by_name[fold_name(name)];
    if (e.s.name.empty()) e.s.name = name;
    e.s.source = NameSource::List;
    e.s.rows.push_back({r.unique_id, r.template_id, r.race, r.gender});
  }
  for (const auto& m : met) {
    const std::string name(trim(m));
    if (name.empty()) continue;
    auto [it, inserted] = by_name.try_emplace(fold_name(name));
    if (inserted) {
      it->second.s.name = name;
      it->second.s.source = NameSource::Met;
    }
  }
  NameIndex idx;
  idx.entries_.reserve(by_name.size());
  for (auto& [k, e] : by_name) {
    e.folded = search_fold(e.s.name);
    e.words.push_back(0);
    for (std::size_t i = 1; i < e.folded.size(); ++i)
      if (is_word_sep(e.folded[i - 1]) && !is_word_sep(e.folded[i])) e.words.push_back(i);
    idx.entries_.push_back(std::move(e));
  }
  std::sort(idx.entries_.begin(), idx.entries_.end(), [](const Entry& a, const Entry& b) { return a.folded < b.folded; });
  return idx;
}

std::vector<Suggestion> NameIndex::query(std::string_view typed, std::size_t max) const {
  std::vector<Suggestion> out;
  const std::string q = search_fold(trim(typed));
  if (q.empty() || max == 0) return out;
  struct Hit {
    int rank;
    const Entry* e;
  };
  std::vector<Hit> hits;
  for (const auto& e : entries_) {
    int rank = -1;
    if (e.folded.compare(0, q.size(), q) == 0) rank = 0;
    else if (std::any_of(e.words.begin() + 1, e.words.end(), [&](std::size_t w) { return e.folded.compare(w, q.size(), q) == 0; }))
      rank = 1;
    else if (e.folded.find(q) != std::string::npos) rank = 2;
    if (rank >= 0) hits.push_back({rank, &e});
  }
  std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
    if (a.rank != b.rank) return a.rank < b.rank;
    if (a.e->s.source != b.e->s.source) return a.e->s.source < b.e->s.source;
    return false;  // entries_ is already alphabetical
  });
  for (std::size_t i = 0; i < hits.size() && out.size() < max; ++i) out.push_back(hits[i].e->s);
  return out;
}

const Suggestion* NameIndex::find(std::string_view name) const {
  const std::string f = fold_name(trim(name));
  for (const auto& e : entries_)
    if (fold_name(e.s.name) == f) return &e.s;
  return nullptr;
}

}  // namespace ulana::manual
