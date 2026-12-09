// ULANA's INI format: UTF-8, LF written, CRLF/BOM accepted, full-line
// comments, `key = value`, optional double-quoted values with escapes. Not Mantella's format.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/expected.hpp"

namespace ulana {

struct IniEntry {
  std::string key;
  std::string value;  // decoded
  std::string raw;    // value text as written in the file (kept for unknown keys)
};

struct IniSection {
  std::string name;
  std::vector<IniEntry> entries;
  const IniEntry* find(std::string_view key) const;
};

struct IniDocument {
  std::vector<IniSection> sections;
  const IniSection* find(std::string_view section) const;
  std::optional<std::string> get(std::string_view section, std::string_view key) const;
};

struct IniParseError {
  int line = 0;  // 1-based, 0 = whole file
  std::string reason;
};

Expected<IniDocument, IniParseError> parse_ini(std::string_view text);

// Value text for writing: unchanged when safe, else double-quoted with escapes.
std::string format_ini_value(std::string_view value);

bool is_ini_key(std::string_view key);  // a setting id: a-z, 0-9, _
// A key in the file: setting ids, or ids joined by dots ("mod.add_key").
bool is_ini_file_key(std::string_view key);
bool is_ini_section_name(std::string_view name);

}  // namespace ulana
