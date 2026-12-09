#include "core/platform/capabilities.hpp"

namespace ulana {

EffectiveModes derive_modes(const PlatformCapabilities& caps, TextInputMode preferred) {
  EffectiveModes m;
  m.text_input = (preferred == TextInputMode::KeyCapture && caps.key_capture && caps.global_keys)
                     ? TextInputMode::KeyCapture
                     : TextInputMode::WindowFocus;
  m.overlay_over_window = caps.overlay_over_window && caps.window_tracking;
  m.global_hotkeys = caps.global_keys;
  m.tray = caps.tray;
  return m;
}

}  // namespace ulana
