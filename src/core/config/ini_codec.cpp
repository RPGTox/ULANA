#include "core/config/ini_codec.hpp"

#include "core/text.hpp"

namespace ulana {

const IniEntry* IniSection::find(std::string_view key) const {
  for (const auto& e : entries) {
    if (e.key == key) return &e;
  }
  return nullptr;
}

const IniSection* IniDocument::find(std::string_view section) const {
  for (const auto& s : sections) {
    if (s.name == section) return &s;
  }
  return nullptr;
}

std::optional<std::string> IniDocument::get(std::string_view section, std::string_view key) const {
  const IniSection* s = find(section);
  if (!s) return std::nullopt;
  const IniEntry* e = s->find(key);
  if (!e) return std::nullopt;
  return e->value;
}

bool is_ini_key(std::string_view key) {
  if (key.empty()) return false;
  for (char c : key) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return true;
}

bool is_ini_file_key(std::string_view key) {
  // Setting ids, or dotted names such as the game mod's own settings ("mod.<id>" in [GameMod]).
  std::size_t start = 0;
  while (true) {
    const std::size_t dot = key.find('.', start);
    if (!is_ini_key(key.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start))) return false;
    if (dot == std::string_view::npos) return true;
    start = dot + 1;
  }
}

bool is_ini_section_name(std::string_view name) {
  if (name.empty()) return false;
  for (char c : name) {
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return true;
}

namespace {

using ParseResult = Expected<IniDocument, IniParseError>;

ParseResult fail(int line, std::string reason) { return unexpected(IniParseError{line, std::move(reason)}); }

// Decodes a quoted value starting at text[0] == '"'. Returns false on error.
bool decode_quoted(std::string_view text, std::string& out, std::string& why) {
  out.clear();
  std::size_t i = 1;
  for (; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '"') break;
    if (c == '\\') {
      if (i + 1 >= text.size()) {
        why = "unterminated quoted value";
        return false;
      }
      const char n = text[++i];
      switch (n) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        default:
          why = std::string("unknown escape \\") + n + " in quoted value";
          return false;
      }
    } else {
      out += c;
    }
  }
  if (i >= text.size()) {
    why = "unterminated quoted value";
    return false;
  }
  if (!trim(text.substr(i + 1)).empty()) {
    why = "text after the closing quote";
    return false;
  }
  return true;
}

}  // namespace

Expected<IniDocument, IniParseError> parse_ini(std::string_view text) {
  if (starts_with(text, "\xEF\xBB\xBF")) text.remove_prefix(3);
  if (text.find('\0') != std::string_view::npos) return fail(0, "the file contains NUL bytes");
  if (!is_valid_utf8(text)) return fail(0, "the file is not valid UTF-8");

  IniDocument doc;
  IniSection* current = nullptr;
  int line_no = 0;
  for (std::string_view raw_line : split_lines(text)) {
    ++line_no;
    const std::string_view line = trim(raw_line);
    if (line.empty() || line.front() == ';' || line.front() == '#') continue;

    if (line.front() == '[') {
      if (line.back() != ']') return fail(line_no, "unterminated section header");
      const std::string_view name = trim(line.substr(1, line.size() - 2));
      if (!is_ini_section_name(name)) return fail(line_no, "invalid section name '" + std::string(name) + "'");
      if (doc.find(name)) return fail(line_no, "duplicate section [" + std::string(name) + "]");
      doc.sections.push_back(IniSection{std::string(name), {}});
      current = &doc.sections.back();
      continue;
    }

    const std::size_t eq = line.find('=');
    if (eq == std::string_view::npos) return fail(line_no, "line is neither a section header nor 'key = value'");
    const std::string_view key = trim(line.substr(0, eq));
    if (!is_ini_file_key(key)) return fail(line_no, "invalid key '" + std::string(key) + "' (allowed: a-z, 0-9, _ and dots between)");
    if (!current) return fail(line_no, "key '" + std::string(key) + "' outside a section");
    if (current->find(key)) return fail(line_no, "duplicate key '" + std::string(key) + "' in [" + current->name + "]");

    const std::string_view raw_value = trim(line.substr(eq + 1));
    IniEntry entry{std::string(key), {}, std::string(raw_value)};
    if (!raw_value.empty() && raw_value.front() == '"') {
      std::string why;
      if (!decode_quoted(raw_value, entry.value, why)) return fail(line_no, why);
    } else {
      entry.value = std::string(raw_value);
    }
    current->entries.push_back(std::move(entry));
  }
  return doc;
}

std::string format_ini_value(std::string_view value) {
  bool quote = false;
  if (!value.empty()) {
    const char f = value.front();
    const char b = value.back();
    if (f == '"' || f == ';' || f == '#' || f == ' ' || f == '\t' || b == ' ' || b == '\t') quote = true;
    for (char c : value) {
      if (static_cast<unsigned char>(c) < 0x20) quote = true;  // newline, tab, other controls
    }
  }
  if (!quote) return std::string(value);
  std::string out = "\"";
  for (char c : value) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\t': out += "\\t"; break;
      case '\r': break;  // never stored
      default: out += c;
    }
  }
  out += '"';
  return out;
}

}  // namespace ulana
