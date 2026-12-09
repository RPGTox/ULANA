#include "core/input/key_names.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace ulana {

const std::vector<std::string_view>& all_key_codes() {
  static const std::vector<std::string_view> codes = [] {
    std::vector<std::string_view> v{
        "KeyA", "KeyB", "KeyC", "KeyD", "KeyE", "KeyF", "KeyG", "KeyH", "KeyI", "KeyJ", "KeyK", "KeyL", "KeyM",
        "KeyN", "KeyO", "KeyP", "KeyQ", "KeyR", "KeyS", "KeyT", "KeyU", "KeyV", "KeyW", "KeyX", "KeyY", "KeyZ",
        "Digit0", "Digit1", "Digit2", "Digit3", "Digit4", "Digit5", "Digit6", "Digit7", "Digit8", "Digit9",
        "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
        "F13", "F14", "F15", "F16", "F17", "F18", "F19", "F20", "F21", "F22", "F23", "F24",
        "Escape", "Minus", "Equal", "Backspace", "Tab", "BracketLeft", "BracketRight", "Enter", "Semicolon", "Quote",
        "Backquote", "Backslash", "Comma", "Period", "Slash", "Space", "CapsLock", "IntlBackslash", "IntlRo",
        "IntlYen", "KanaMode", "Convert", "NonConvert",
        "ControlLeft", "ControlRight", "ShiftLeft", "ShiftRight", "AltLeft", "AltRight", "MetaLeft", "MetaRight",
        "ContextMenu",
        "Numpad0", "Numpad1", "Numpad2", "Numpad3", "Numpad4", "Numpad5", "Numpad6", "Numpad7", "Numpad8",
        "Numpad9", "NumpadAdd", "NumpadSubtract", "NumpadMultiply", "NumpadDivide", "NumpadDecimal", "NumpadEnter",
        "NumLock", "ScrollLock", "Pause", "PrintScreen",
        "Insert", "Delete", "Home", "End", "PageUp", "PageDown", "ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight"};
    return v;
  }();
  return codes;
}

bool is_key_code(std::string_view code) {
  const auto& c = all_key_codes();
  return std::find(c.begin(), c.end(), code) != c.end();
}

bool is_modifier_code(std::string_view code) {
  return code == "ControlLeft" || code == "ControlRight" || code == "ShiftLeft" || code == "ShiftRight" ||
         code == "AltLeft" || code == "AltRight" || code == "MetaLeft" || code == "MetaRight";
}

std::optional<ParsedBinding> parse_binding(std::string_view text) {
  ParsedBinding b;
  text = trim(text);
  if (text.empty()) return b;
  std::vector<std::string_view> parts;
  std::size_t start = 0;
  while (true) {
    const std::size_t plus = text.find('+', start);
    parts.push_back(trim(text.substr(start, plus == std::string_view::npos ? std::string_view::npos : plus - start)));
    if (plus == std::string_view::npos) break;
    start = plus + 1;
  }
  for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
    const std::string m = ascii_lower(parts[i]);
    bool* flag = m == "ctrl"    ? &b.ctrl
                 : m == "shift" ? &b.shift
                 : m == "alt"   ? &b.alt
                 : m == "altgr" ? &b.altgr
                                : nullptr;
    if (!flag || *flag) return std::nullopt;  // unknown or repeated modifier
    *flag = true;
  }
  const std::string_view code = parts.back();
  if (!is_key_code(code)) return std::nullopt;
  if (is_modifier_code(code) && (b.ctrl || b.shift || b.alt || b.altgr)) return std::nullopt;
  b.code = std::string(code);
  return b;
}

std::string format_binding(const ParsedBinding& b) {
  if (b.code.empty()) return {};
  std::string out;
  if (b.ctrl) out += "Ctrl+";
  if (b.alt) out += "Alt+";
  if (b.altgr) out += "AltGr+";
  if (b.shift) out += "Shift+";
  return out + b.code;
}

std::string binding_label(const ParsedBinding& b, const std::function<std::string(std::string_view)>& label) {
  if (b.code.empty()) return kUnboundKeyLabel;
  std::string out;
  if (b.ctrl) out += "Ctrl + ";
  if (b.alt) out += "Alt + ";
  if (b.altgr) out += "Alt Gr + ";
  if (b.shift) out += "Shift + ";
  std::string key = label ? label(b.code) : std::string();
  return out + (key.empty() ? b.code : key);
}

void install_hotkey_validator() {
  set_hotkey_validator([](std::string_view text) { return parse_binding(text).has_value(); });
}

}  // namespace ulana
