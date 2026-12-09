#include "core/characters/csv_reader.hpp"

#include "core/text.hpp"

namespace ulana::characters {

std::optional<std::size_t> CsvTable::column(std::string_view name) const {
  const std::string want = ascii_lower(std::string(trim(name)));
  for (std::size_t i = 0; i < header.size(); ++i)
    if (ascii_lower(std::string(trim(header[i]))) == want) return i;
  return std::nullopt;
}

Expected<CsvTable, CsvError> parse_csv(std::string_view text) {
  if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
  std::vector<std::vector<std::string>> records;
  std::vector<std::string> record;
  std::string field;
  bool in_quotes = false;
  bool field_started = false;  // something (even "") was read for this field
  std::size_t line = 1, quote_line = 0;

  auto end_field = [&] {
    record.push_back(std::move(field));
    field.clear();
    field_started = false;
  };
  auto end_record = [&] {
    end_field();
    // A blank line (one empty field) is not a record.
    if (!(record.size() == 1 && record[0].empty())) records.push_back(std::move(record));
    record.clear();
  };

  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (in_quotes) {
      if (c == '"') {
        if (i + 1 < text.size() && text[i + 1] == '"') {
          field += '"';
          ++i;
        } else {
          in_quotes = false;
        }
      } else {
        if (c == '\n') ++line;
        if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;  // CRLF inside a field -> LF
        field += c;
      }
      continue;
    }
    if (c == '"' && !field_started && field.empty()) {
      in_quotes = true;
      field_started = true;
      quote_line = line;
    } else if (c == ',') {
      end_field();
    } else if (c == '\r') {
      if (i + 1 < text.size() && text[i + 1] == '\n') continue;
      end_record();
      ++line;
    } else if (c == '\n') {
      end_record();
      ++line;
    } else {
      field += c;
      field_started = true;
    }
  }
  if (in_quotes) return unexpected(CsvError{quote_line, "a quoted field is never closed"});
  if (!field.empty() || field_started || !record.empty()) end_record();

  CsvTable t;
  if (records.empty()) return t;
  t.header = std::move(records.front());
  for (std::size_t r = 1; r < records.size(); ++r) {
    auto& row = records[r];
    row.resize(t.header.size());
    t.rows.push_back(std::move(row));
  }
  return t;
}

std::string write_csv(const CsvTable& table) {
  auto write_row = [](const std::vector<std::string>& row) {
    std::string out;
    for (std::size_t i = 0; i < row.size(); ++i) {
      if (i) out += ',';
      const std::string& f = row[i];
      if (f.find_first_of(",\"\n\r") != std::string::npos) {
        out += '"';
        for (char c : f) {
          if (c == '"') out += '"';
          out += c;
        }
        out += '"';
      } else {
        out += f;
      }
    }
    return out + "\n";
  };
  std::string out = write_row(table.header);
  for (const auto& r : table.rows) out += write_row(r);
  return out;
}

}  // namespace ulana::characters
