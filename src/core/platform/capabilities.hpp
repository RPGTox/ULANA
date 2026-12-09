// What the running platform can do. The core derives its modes from it instead of assuming Windows.
#pragma once

#include <string>

#include "core/games/profile.hpp"

namespace ulana {

struct PlatformCapabilities {
  bool global_keys = false;          // hotkeys while another app (the game) has focus
  bool key_capture = false;          // typed keys captured while the game keeps focus
  bool overlay_over_window = false;  // click-through overlay over another app's window
  bool window_tracking = false;      // follow another app's window (geometry, foreground, close)
  bool tray = false;                 // system tray / status notifier icon
  bool path_case_insensitive = false;
  std::string platform_key;          // "windows" / "linux" (game.json platform blocks)
  std::string os_description;        // for the startup log
};

struct EffectiveModes {
  TextInputMode text_input = TextInputMode::WindowFocus;
  bool overlay_over_window = false;  // false: overlay is a normal window
  bool global_hotkeys = false;       // false: hotkeys only while a ULANA window has focus
  bool tray = false;                 // false: settings window opened at start
};

// `preferred` comes from the game profile / [Game] text_input_mode.
EffectiveModes derive_modes(const PlatformCapabilities& caps, TextInputMode preferred);

}  // namespace ulana
