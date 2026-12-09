// CSV reader for characters lists and overrides: RFC 4180 - fields separated by ',',
// quoted fields may hold commas, line breaks and doubled quotes (""). A UTF-8 BOM and CRLF are
// accepted. The first row is the header. Small and dependency-free.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/expected.hpp"

namespace ulana::characters {

struct CsvTable {
  std::vector<std::string> header;             // as written (callers fold names when comparing)
  std::vector<std::vector<std::string>> rows;  // each row has header.size() fields (missing = "")

  // Index of a column by name (case-insensitive, trimmed); nullopt when absent.
  std::optional<std::size_t> column(std::string_view name) const;
};

struct CsvError {
  std::size_t line = 0;  // 1-based line where the problem starts
  std::string reason;
};

Expected<CsvTable, CsvError> parse_csv(std::string_view text);

// Writes a table back (fields quoted when needed) - manual overrides and tests.
std::string write_csv(const CsvTable& table);

}  // namespace ulana::characters
