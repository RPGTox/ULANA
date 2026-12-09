// Windows scan code (set 1, extended keys as 0xE0xx) <-> W3C KeyboardEvent.code names
//. Linux evdev key codes equal set-1 scan codes for most
// keys, so the Linux platform can reuse the same table shape.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace ulana::win32 {

std::optional<std::string_view> code_from_scancode(std::uint16_t scancode_with_e0);
std::optional<std::uint16_t> scancode_from_code(std::string_view code);

}  // namespace ulana::win32
