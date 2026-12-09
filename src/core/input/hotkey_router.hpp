// Hotkey and typing router: decides for each physical key
// event whether to swallow it, which framework action it triggers, and whether it is text for the
// box. Pure logic: the platform keyboard thread calls it with the latest CaptureSnapshot, so one
// hook serves hotkeys and typing (no hook ordering, no lost key-up).
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/input/keyboard.hpp"

namespace ulana {

struct KeyInput {
  std::string_view code;  // W3C name
  bool down = true;
  bool repeat = false;
  bool ctrl = false, shift = false, alt = false;
  bool altgr = false;  // right Alt (Alt Gr); its fake left Ctrl is not counted as ctrl
};

struct KeyDecision {
  bool swallow = false;
  std::optional<std::string> hotkey_action;
  bool hotkey_down = true;
  bool to_textbox = false;   // translate to characters / editing key for the text box
  bool to_history = false;   // A key for the open overlay history
  bool to_recorder = false;  // Hotkeys tab "Set"
};

class HotkeyRouter {
 public:
  KeyDecision route(const CaptureSnapshot& s, const KeyInput& k);

 private:
  // Codes whose press we swallowed as a hotkey -> the action that press fired ("" during the guard).
  // The release reports that action, whatever modifiers are held then.
  std::map<std::string, std::string, std::less<>> held_;
  std::set<std::string, std::less<>> typed_;  // codes whose press went to the text box
};

// First pair of actions sharing the same binding (rule 4), if any.
std::optional<std::pair<std::string, std::string>> find_duplicate_binding(const std::vector<KeyBinding>& bindings);

}  // namespace ulana
