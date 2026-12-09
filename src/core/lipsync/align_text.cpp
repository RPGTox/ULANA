#include "core/lipsync/align_text.hpp"

namespace ulana::lipsync {

namespace {
bool ascii_alnum(unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Non-ASCII punctuation that separates words (UTF-8 sequences).
constexpr std::string_view kPunct[] = {
    "\xE2\x80\x9C", "\xE2\x80\x9D", "\xE2\x80\x9E",  // “ ” „
    "\xE2\x80\x98",                                  // ‘
    "\xE2\x80\xA6",                                  // …
    "\xE2\x80\x93", "\xE2\x80\x94",                  // – —
    "\xC2\xAB", "\xC2\xBB", "\xC2\xA1", "\xC2\xBF",  // « » ¡ ¿
    "\xC2\xA0",                                      // no-break space
};
constexpr std::string_view kRightQuote = "\xE2\x80\x99";  // ’ (apostrophe inside words)
}  // namespace

std::vector<AlignWord> tokenize_for_alignment(std::string_view line) {
  // Pass 1: normalize ’ to ' and turn separators into spaces.
  std::string s;
  for (std::size_t i = 0; i < line.size();) {
    if (line.compare(i, kRightQuote.size(), kRightQuote) == 0) {
      s += '\'';
      i += kRightQuote.size();
      continue;
    }
    bool punct = false;
    for (auto p : kPunct)
      if (line.compare(i, p.size(), p) == 0) {
        s += ' ';
        i += p.size();
        punct = true;
        break;
      }
    if (punct) continue;
    const auto c = static_cast<unsigned char>(line[i]);
    s += (c < 0x80 && !ascii_alnum(c) && c != '\'') ? ' ' : static_cast<char>(c);
    ++i;
  }
  // Pass 2: words; an apostrophe is kept only between two word characters.
  std::vector<AlignWord> out;
  std::size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\'')) ++i;
    std::size_t j = i;
    while (j < s.size() && s[j] != ' ') ++j;
    std::string w(s.substr(i, j - i));
    while (!w.empty() && w.back() == '\'') w.pop_back();
    i = j;
    bool has_word_char = false;
    for (unsigned char c : w)
      if (ascii_alnum(c) || c >= 0x80) has_word_char = true;
    if (!has_word_char) continue;
    std::string lookup;
    for (unsigned char c : w) lookup += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c);
    out.push_back({std::move(w), std::move(lookup)});
  }
  return out;
}

}  // namespace ulana::lipsync
