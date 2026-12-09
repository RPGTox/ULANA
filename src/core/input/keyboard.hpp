// IKeyboardSource and ITextSink. The platform keyboard source reads keys
// (Windows: one low-level hook on its own thread) and posts KeyEvent / CharEvent / HotkeyEvent to
// the UI queue; it decides what to swallow from the CaptureSnapshot published by the UI thread.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/games/profile.hpp"

namespace ulana {

struct KeyBinding {
  std::string action;  // speak, npc_speak_again, describe_event
  std::string code;    // W3C KeyboardEvent.code name; empty = unbound
  bool ctrl = false, shift = false, alt = false;
  bool altgr = false;  // right Alt (Alt Gr); its fake left Ctrl is not counted as ctrl
  bool left_to_mod = false;  // the key belongs to the game mod
};

struct CaptureSnapshot {
  bool target_foreground = false;  // the game window is in the foreground
  bool overlay_focused = false;    // the overlay window (focus mode or normal window) has the keyboard focus
  bool global_hotkeys = true;      // platform capability (else only overlay_focused)
  bool box_open = false;           // text box open
  bool guard = false;              // 250 ms after opening: Enter/Escape/Speak ignored
  TextInputMode mode = TextInputMode::KeyCapture;
  bool input_allowed = true;
  bool recording = false;          // Hotkeys tab "Set": next key is the binding
  bool history_open = false;       // overlay history: keys scroll it (key capture mode)
  bool panel_open = false;         // participants panel: keys type into it (key capture mode)
  std::vector<KeyBinding> bindings;
};

class IKeyboardSource {
 public:
  virtual ~IKeyboardSource() = default;
  virtual void publish(const CaptureSnapshot& snapshot) = 0;
  // Label of a key with the current keyboard layout ("A" for KeyQ on AZERTY).
  virtual std::string key_label(std::string_view code) = 0;
};

class ITextSink {
 public:
  virtual ~ITextSink() = default;
  virtual void on_player_line(const std::string& text) = 0;
  virtual void on_event_text(const std::string& text) = 0;
};

}  // namespace ulana
