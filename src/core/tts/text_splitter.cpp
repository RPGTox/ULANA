#include "core/tts/text_splitter.hpp"

#include "core/text.hpp"

namespace ulana {

namespace {

bool is_letter_or_digit(char32_t c) {
  if (c < 0x80) return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
  if (c == 0xD7 || c == 0xF7) return false;                    // multiplication / division signs
  if (c >= 0x80 && c < 0xC0) return false;                     // Latin-1 punctuation and symbols
  if (c >= 0x2000 && c <= 0x2BFF) return false;                // general punctuation, symbols, arrows
  if (c >= 0x3000 && c <= 0x303F) return false;                // CJK punctuation
  if (c >= 0xFE00 && c <= 0xFE0F) return false;                // variation selectors
  if (c >= 0xFF00 && c <= 0xFF0F) return false;                // full-width punctuation
  if (c >= 0x1F000 && c <= 0x1FAFF) return false;              // emoji, pictographs
  if (c == 0xFFFD) return false;
  return true;  // letters of other scripts (accented Latin, Cyrillic, Greek, CJK ideographs...)
}

bool is_sentence_end(char32_t c) { return c == '.' || c == '!' || c == '?' || c == 0x2026; }
bool is_cjk_sentence_end(char32_t c) { return c == 0x3002 || c == 0xFF01 || c == 0xFF1F; }
bool is_clause_end(char32_t c) { return c == ',' || c == ';' || c == ':' || c == 0x3001 || c == 0xFF0C; }

struct Cp {
  char32_t c;
  std::size_t begin, end;  // byte range in the text
};

std::vector<Cp> code_points(std::string_view s) {
  std::vector<Cp> out;
  for (std::size_t i = 0; i < s.size();) {
    const std::size_t b = i;
    const char32_t c = decode_utf8(s, i);
    out.push_back({c, b, i});
  }
  return out;
}

// Splits `s` after every boundary chosen by `is_cut(cps, index)` (the cut falls after index).
template <class IsCut>
std::vector<std::string> split_at(std::string_view s, IsCut is_cut) {
  std::vector<std::string> parts;
  const auto cps = code_points(s);
  std::size_t start = 0;
  for (std::size_t i = 0; i < cps.size(); ++i) {
    if (is_cut(cps, i)) {
      parts.emplace_back(trim(s.substr(start, cps[i].end - start)));
      start = cps[i].end;
    }
  }
  if (start < s.size()) parts.emplace_back(trim(s.substr(start)));
  std::vector<std::string> out;
  for (auto& p : parts) {
    if (!p.empty()) out.push_back(std::move(p));
  }
  return out;
}

// Pieces no longer than `max` bytes: clause ends, then spaces, then a hard cut on a code point boundary.
void break_long(std::string_view piece, std::size_t max, std::vector<std::string>& out);

void pack(const std::vector<std::string>& pieces, std::size_t max, std::vector<std::string>& out,
          void (*on_too_long)(std::string_view, std::size_t, std::vector<std::string>&)) {
  std::string cur;
  for (const auto& p : pieces) {
    if (p.size() > max) {
      if (!cur.empty()) out.push_back(std::move(cur));
      cur.clear();
      on_too_long(p, max, out);
      continue;
    }
    if (!cur.empty() && cur.size() + 1 + p.size() > max) {
      out.push_back(std::move(cur));
      cur.clear();
    }
    if (!cur.empty()) cur += ' ';
    cur += p;
  }
  if (!cur.empty()) out.push_back(std::move(cur));
}

void hard_cut(std::string_view piece, std::size_t max, std::vector<std::string>& out) {
  const auto cps = code_points(piece);
  std::size_t start = 0;
  for (const auto& cp : cps) {
    if (cp.end - start > max) {
      out.emplace_back(trim(piece.substr(start, cp.begin - start)));
      start = cp.begin;
    }
  }
  if (start < piece.size()) out.emplace_back(trim(piece.substr(start)));
}

void break_at_spaces(std::string_view piece, std::size_t max, std::vector<std::string>& out) {
  const auto words = split_at(piece, [](const std::vector<Cp>& cps, std::size_t i) { return cps[i].c == ' '; });
  pack(words, max, out, &hard_cut);
}

void break_long(std::string_view piece, std::size_t max, std::vector<std::string>& out) {
  const auto clauses = split_at(piece, [](const std::vector<Cp>& cps, std::size_t i) {
    return is_clause_end(cps[i].c) && (i + 1 == cps.size() || cps[i + 1].c == ' ' || cps[i].c >= 0x3000);
  });
  pack(clauses, max, out, &break_at_spaces);
}

}  // namespace

bool is_speakable(std::string_view text) {
  for (std::size_t i = 0; i < text.size();) {
    if (is_letter_or_digit(decode_utf8(text, i))) return true;
  }
  return false;
}

std::vector<std::string> split_for_speech(std::string_view text, std::size_t max_chars) {
  std::vector<std::string> out;
  const std::string_view t = trim(text);
  if (!is_speakable(t)) return out;
  if (t.size() <= max_chars) {
    out.emplace_back(t);
    return out;
  }
  // Sentence ends: . ! ? ... followed by a space (or the end), runs like "?!" kept together; CJK ends anywhere.
  const auto sentences = split_at(t, [](const std::vector<Cp>& cps, std::size_t i) {
    const char32_t c = cps[i].c;
    if (is_cjk_sentence_end(c)) return i + 1 == cps.size() || !is_cjk_sentence_end(cps[i + 1].c);
    if (!is_sentence_end(c)) return false;
    return i + 1 == cps.size() || cps[i + 1].c == ' ';
  });
  pack(sentences, max_chars, out, &break_long);
  std::vector<std::string> speakable;
  for (auto& s : out) {
    if (is_speakable(s)) speakable.push_back(std::move(s));
  }
  return speakable;
}

}  // namespace ulana
