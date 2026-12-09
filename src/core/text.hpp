// UTF-8 and path helpers. The core uses UTF-8 std::string and std::filesystem::path only;
// conversions happen here, never with OS calls.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ulana {

// UTF-8 text of a path, with '/' separators (generic format).
std::string to_utf8(const std::filesystem::path& p);
// Path from UTF-8 text ('/' or '\' accepted on Windows).
std::filesystem::path path_from_utf8(std::string_view utf8);

bool is_valid_utf8(std::string_view s);

std::string ascii_lower(std::string_view s);
bool iequals_ascii(std::string_view a, std::string_view b);
// Case folding of names (voice names, races, voice hints): trimmed, ASCII and the
// common Latin-1 / Latin Extended-A / Greek / Cyrillic capitals lowered. "Élodie" == "élodie".
std::string fold_name(std::string_view s);

// UTF-8 decoding / encoding of one code point (invalid bytes decode as U+FFFD, one byte consumed).
char32_t decode_utf8(std::string_view s, std::size_t& i);
void append_utf8(std::string& out, char32_t cp);

// `p` relative to `base`, '/'-separated; "." when equal. Lexical only.
std::string relative_generic(const std::filesystem::path& p, const std::filesystem::path& base);

std::string_view trim(std::string_view s);
// Splits on LF, removing a trailing CR on each line; a final empty line is dropped.
std::vector<std::string_view> split_lines(std::string_view s);

bool starts_with(std::string_view s, std::string_view prefix);
bool ends_with(std::string_view s, std::string_view suffix);

// Every occurrence of `from` replaced by `to` (from empty: unchanged).
std::string replace_all(std::string_view s, std::string_view from, std::string_view to);
// Runs of spaces, tabs and line breaks become one space; trimmed.
std::string collapse_whitespace(std::string_view s);

}  // namespace ulana
