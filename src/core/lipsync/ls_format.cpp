#include "core/lipsync/ls_format.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <map>
#include <vector>

namespace ulana::lipsync {

bool is_viseme_class(std::string_view c) {
  return std::find(kVisemeClasses.begin(), kVisemeClasses.end(), c) != kVisemeClasses.end();
}

std::string validate(const LipTimings& t) {
  if (t.duration_ms <= 0) return "duration_ms must be > 0";
  if (t.language.empty()) return "language missing";
  if (t.phoneset.empty()) return "phoneset missing";
  if (t.visemes != kVisemeSet) return std::format("unknown viseme set '{}'", t.visemes);
  int tile_end = 0;          // end of the last silence / word
  int word_start = -1, word_end = -1, phone_end = -1;
  bool any = false;
  auto close_word = [&]() -> std::string {
    if (word_start >= 0 && phone_end != word_end)
      return std::format("the phonemes of the word ending at {} do not cover it", word_end);
    word_start = word_end = phone_end = -1;
    return {};
  };
  for (std::size_t i = 0; i < t.entries.size(); ++i) {
    const auto& e = t.entries[i];
    if (e.start_ms < 0 || e.end_ms > t.duration_ms) return std::format("entry {} outside 0..{}", i + 1, t.duration_ms);
    if (e.start_ms >= e.end_ms) return std::format("entry {} has start >= end", i + 1);
    switch (e.kind) {
      case EntryKind::Silence:
      case EntryKind::Word:
        if (auto err = close_word(); !err.empty()) return err;
        if (e.start_ms != tile_end) return std::format("entry {} starts at {}, expected {}", i + 1, e.start_ms, tile_end);
        tile_end = e.end_ms;
        any = true;
        if (e.kind == EntryKind::Silence && e.viseme != "sil") return std::format("silence {} must have viseme sil", i + 1);
        if (e.kind == EntryKind::Word) {
          if (e.label.empty()) return std::format("word {} has no text", i + 1);
          word_start = e.start_ms;
          word_end = e.end_ms;
          phone_end = e.start_ms;
        }
        break;
      case EntryKind::Phone:
        if (word_start < 0) return std::format("phoneme {} is not inside a word", i + 1);
        if (e.start_ms != phone_end) return std::format("phoneme {} starts at {}, expected {}", i + 1, e.start_ms, phone_end);
        if (e.label.empty()) return std::format("phoneme {} has no symbol", i + 1);
        if (!is_viseme_class(e.viseme)) return std::format("phoneme {} has unknown viseme '{}'", i + 1, e.viseme);
        phone_end = e.end_ms;
        break;
    }
  }
  if (auto err = close_word(); !err.empty()) return err;
  if (!any) return "no entries";
  if (tile_end != t.duration_ms) return std::format("entries end at {}, expected {}", tile_end, t.duration_ms);
  return {};
}

namespace {
std::string clean(std::string_view s) {
  std::string out(s);
  for (char& c : out)
    if (c == '\t' || c == '\n' || c == '\r') c = ' ';
  return out;
}
char kind_char(EntryKind k) {
  switch (k) {
    case EntryKind::Silence: return 's';
    case EntryKind::Word: return 'w';
    case EntryKind::Phone: return 'p';
  }
  return 's';
}
std::vector<std::string_view> split_tabs(std::string_view line) {
  std::vector<std::string_view> out;
  std::size_t pos = 0;
  for (;;) {
    const auto t = line.find('\t', pos);
    out.push_back(line.substr(pos, t == std::string_view::npos ? std::string_view::npos : t - pos));
    if (t == std::string_view::npos) break;
    pos = t + 1;
  }
  return out;
}
bool to_int(std::string_view s, long long& v) {
  if (s.empty()) return false;
  const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}
}  // namespace

std::string write_ls(const LipTimings& t, const LsHeader& h) {
  std::string out = std::format("{}\t{}\n", kFormatName, kFormatVersion);
  out += std::format("duration_ms\t{}\n", t.duration_ms);
  out += std::format("language\t{}\n", clean(t.language));
  out += std::format("phoneset\t{}\n", clean(t.phoneset));
  out += std::format("visemes\t{}\n", clean(t.visemes));
  if (!h.audio.empty()) out += std::format("audio\t{}\n", clean(h.audio));
  if (h.line_id) out += std::format("line_id\t{}\n", *h.line_id);
  if (!h.text.empty()) out += std::format("text\t{}\n", clean(h.text));
  out += '\n';
  for (const auto& e : t.entries)
    out += std::format("{}\t{}\t{}\t{}\t{}\n", kind_char(e.kind), e.start_ms, e.end_ms, clean(e.label), clean(e.viseme));
  return out;
}

Expected<LsFile, std::string> parse_ls(std::string_view text) {
  std::vector<std::string_view> lines;
  std::size_t pos = 0;
  while (pos <= text.size()) {
    auto nl = text.find('\n', pos);
    auto line = text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    lines.push_back(line);
    if (nl == std::string_view::npos) break;
    pos = nl + 1;
  }
  if (lines.empty()) return unexpected(std::string("empty file"));
  if (lines[0].size() >= 3 && lines[0].substr(0, 3) == "\xEF\xBB\xBF") lines[0].remove_prefix(3);
  const auto first = split_tabs(lines[0]);
  if (first.size() < 2 || first[0] != kFormatName) return unexpected(std::string("line 1: not a .ulana.ls file"));
  long long version = 0;
  if (!to_int(first[1], version)) return unexpected(std::string("line 1: bad version"));
  if (version != kFormatVersion) return unexpected(std::format("line 1: unsupported version {}", version));

  LsFile f;
  std::map<std::string, std::string, std::less<>> header;
  std::size_t i = 1;
  for (; i < lines.size() && !lines[i].empty(); ++i) {
    const auto tab = lines[i].find('\t');
    if (tab == std::string_view::npos) return unexpected(std::format("line {}: header line without a tab", i + 1));
    header.emplace(std::string(lines[i].substr(0, tab)), std::string(lines[i].substr(tab + 1)));
  }
  for (const char* k : {"duration_ms", "language", "phoneset", "visemes"})
    if (!header.count(k)) return unexpected(std::format("header key '{}' missing", k));
  long long dur = 0;
  if (!to_int(header["duration_ms"], dur) || dur <= 0) return unexpected(std::string("duration_ms is not a positive integer"));
  f.timings.duration_ms = static_cast<int>(dur);
  f.timings.language = header["language"];
  f.timings.phoneset = header["phoneset"];
  f.timings.visemes = header["visemes"];
  if (auto a = header.find("audio"); a != header.end()) f.header.audio = a->second;
  if (auto t = header.find("text"); t != header.end()) f.header.text = t->second;
  if (auto l = header.find("line_id"); l != header.end()) {
    long long id = 0;
    if (!to_int(l->second, id) || id < 0) return unexpected(std::string("line_id is not a non-negative integer"));
    f.header.line_id = static_cast<std::uint64_t>(id);
  }

  for (++i; i < lines.size(); ++i) {
    if (lines[i].empty()) continue;
    const auto c = split_tabs(lines[i]);
    EntryKind kind;
    if (c[0] == "s") kind = EntryKind::Silence;
    else if (c[0] == "w") kind = EntryKind::Word;
    else if (c[0] == "p") kind = EntryKind::Phone;
    else continue;  // unknown kind: skipped (later versions)
    if (c.size() < 3) return unexpected(std::format("line {}: too few fields", i + 1));
    long long s = 0, e = 0;
    if (!to_int(c[1], s) || !to_int(c[2], e)) return unexpected(std::format("line {}: bad time", i + 1));
    LipEntry entry{kind, static_cast<int>(s), static_cast<int>(e), c.size() > 3 ? std::string(c[3]) : std::string(),
                   c.size() > 4 ? std::string(c[4]) : std::string()};
    f.timings.entries.push_back(std::move(entry));
  }
  if (auto err = validate(f.timings); !err.empty()) return unexpected(std::move(err));
  return f;
}

}  // namespace ulana::lipsync
