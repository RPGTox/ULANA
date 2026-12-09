// Test helpers shared by the unit tests. Tests are written with Windows-style absolute paths
// ("D:/r/user"); on other platforms (linux-core preset) "D:/x" becomes "/D/x" so the
// same tests run unchanged.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "core/text.hpp"

inline std::filesystem::path P(std::string_view s) {
#ifdef _WIN32
  return ulana::path_from_utf8(s);
#else
  if (s.size() >= 2 && s[1] == ':') {
    std::string mapped = "/";
    mapped += s[0];
    mapped += s.substr(2);
    return ulana::path_from_utf8(mapped);
  }
  return ulana::path_from_utf8(s);
#endif
}

// Expected UTF-8 text of P(s).
inline std::string ts(std::string_view s) { return ulana::to_utf8(P(s)); }
