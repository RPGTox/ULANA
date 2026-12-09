// .ulana.ls writer and reader. The SDK readers
// (sdk/cpp, sdk/lua) follow the same rules; this one is used by ULANA's tests and the voice tester.
#pragma once

#include <string>
#include <string_view>

#include "core/expected.hpp"
#include "core/lipsync/lip_timings.hpp"

namespace ulana::lipsync {

// UTF-8, TAB separated, LF line ends. `t` must be valid (validate()).
std::string write_ls(const LipTimings& t, const LsHeader& h);

// Accepts CRLF; skips unknown header keys and entry kinds; checks the rules. The error names the line.
Expected<LsFile, std::string> parse_ls(std::string_view text);

}  // namespace ulana::lipsync
