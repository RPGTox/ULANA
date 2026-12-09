// File-name rule for character folders: replaces
// < > : " / \ | ? * and control characters with '_', removes trailing dots
// and spaces, and prefixes Windows reserved names (CON, PRN, AUX, NUL, COM1-9, LPT1-9, with or
// without an extension) with '_'. Case-insensitive collisions are handled by the memory store (an
// existing folder that differs only by case is reused).
#pragma once

#include <string>
#include <string_view>

namespace ulana::memory {

std::string safe_file_name(std::string_view name);

// Characters a character name may not contain (with them two names could share one
// memory folder, "a:b" and "a_b"): \ / : * ? " < > | and control characters. Returns the ones found,
// each once, in order, control characters as '^' ("" = the name is accepted).
std::string forbidden_in_name(std::string_view name);
// The user-facing reason for a refused name ("" = accepted).
std::string name_refusal(std::string_view name);

}  // namespace ulana::memory
