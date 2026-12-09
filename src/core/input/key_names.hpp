// Physical key names (W3C UI Events KeyboardEvent.code) and the binding text format
// (the same stored value on every platform).
// Each platform maps its native codes to these names (Windows: platform/win32/scancodes).
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/setting.hpp"

namespace ulana {

bool is_key_code(std::string_view code);
bool is_modifier_code(std::string_view code);
const std::vector<std::string_view>& all_key_codes();

struct ParsedBinding {
  std::string code;  // empty = unbound
  bool ctrl = false, shift = false, alt = false;
  bool altgr = false;  // the right Alt key (Alt Gr), told apart from the left one
};

std::optional<ParsedBinding> parse_binding(std::string_view text);
std::string format_binding(const ParsedBinding& b);

// "Not assigned" for an unbound key.
inline constexpr const char* kUnboundKeyLabel = "Not assigned";

// "Ctrl + Shift + A" / "Alt Gr + U" with the layout labels given by `label` (platform IKeyboardSource::key_label).
std::string binding_label(const ParsedBinding& b, const std::function<std::string(std::string_view)>& label);

// Registers parse_binding as the validator of SettingType::Hotkey values.
void install_hotkey_validator();

}  // namespace ulana
