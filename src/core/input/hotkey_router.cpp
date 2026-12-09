#include "core/input/hotkey_router.hpp"

#include "core/input/key_names.hpp"

namespace ulana {

namespace {
const KeyBinding* match(const CaptureSnapshot& s, const KeyInput& k) {
  for (const auto& b : s.bindings) {
    if (!b.code.empty() && b.code == k.code && b.ctrl == k.ctrl && b.shift == k.shift && b.alt == k.alt &&
        b.altgr == k.altgr)
      return &b;
  }
  return nullptr;
}
}  // namespace

KeyDecision HotkeyRouter::route(const CaptureSnapshot& s, const KeyInput& k) {
  KeyDecision d;
  const std::string code(k.code);

  // Release of a key whose press we handled: swallow it too (the game never sees half a key).
  // Checked before anything else, so a release is never lost to key capture (the Talk
  // key's release ends push-to-talk).
  if (!k.down) {
    if (auto it = held_.find(code); it != held_.end()) {
      d.swallow = true;
      if (!it->second.empty()) d.hotkey_action = it->second;
      d.hotkey_down = false;
      held_.erase(it);
      return d;
    }
    if (typed_.erase(code) > 0) d.swallow = true;
    return d;
  }

  // Hotkeys tab "Set": the next non-modifier key becomes the binding.
  if (s.recording) {
    if (is_modifier_code(k.code)) return d;
    d.swallow = true;
    d.to_recorder = !k.repeat;
    typed_.insert(code);
    return d;
  }

  // While the game forbids ULANA's input (menu, cutscene, loading), every key reaches the game: no hotkey,
  // no typing. Only the Hotkeys tab recording above still takes a key.
  if (!s.input_allowed) return d;

  const bool focus_ok = s.global_hotkeys ? (s.target_foreground || s.overlay_focused) : s.overlay_focused;
  const bool capturing = s.box_open && s.mode == TextInputMode::KeyCapture && focus_ok;
  // The open history takes the keys like the text box (only its own hotkey keeps acting).
  const bool history = s.history_open && !s.box_open && s.mode == TextInputMode::KeyCapture && focus_ok;
  // The open participants panel takes the keys like the text box. No hotkey acts while it is open, its own
  // included: names and reasons are typed there (before, P closed the panel, so no "p" could be typed).
  // Esc goes back, then closes.
  const bool panel_typing = s.panel_open && !s.box_open && focus_ok;
  const bool panel = panel_typing && s.mode == TextInputMode::KeyCapture;

  if (const KeyBinding* b = match(s, k); b && focus_ok && !b->left_to_mod && !panel_typing) {
    // While typing no hotkey acts: every key types, and only Esc cancels (before, V closed the
    // box, so no "v" could be typed). The Speak key that just opened the box is swallowed during
    // the 250 ms guard (its auto-repeat must not type), release included.
    if (s.box_open && s.guard && b->action == "speak") {
      d.swallow = true;
      if (!held_.contains(code)) held_.emplace(code, std::string());
      return d;
    }
    const bool acts = history ? b->action == "history" : !s.box_open;
    if (acts) {
      d.swallow = true;
      if (k.repeat || held_.contains(code)) return d;  // auto-repeat: no new action
      held_.emplace(code, b->action);
      d.hotkey_action = b->action;
      d.hotkey_down = true;
      return d;
    }
  }

  if (panel) {
    d.swallow = true;
    d.to_textbox = true;  // characters and editing keys, as for the text box
    typed_.insert(code);
    return d;
  }

  if (history) {
    d.swallow = true;
    d.to_history = true;
    typed_.insert(code);
    return d;
  }

  if (capturing) {
    d.swallow = true;
    d.to_textbox = true;
    typed_.insert(code);
    return d;
  }
  return d;
}

std::optional<std::pair<std::string, std::string>> find_duplicate_binding(const std::vector<KeyBinding>& bindings) {
  for (std::size_t i = 0; i < bindings.size(); ++i) {
    for (std::size_t j = i + 1; j < bindings.size(); ++j) {
      const auto& a = bindings[i];
      const auto& b = bindings[j];
      if (!a.code.empty() && a.code == b.code && a.ctrl == b.ctrl && a.shift == b.shift && a.alt == b.alt &&
          a.altgr == b.altgr)
        return std::make_pair(a.action, b.action);
    }
  }
  return std::nullopt;
}

}  // namespace ulana
