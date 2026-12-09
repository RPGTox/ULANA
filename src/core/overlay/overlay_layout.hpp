// Overlay element placement and style.
// OS-free: the platform overlay window and ui/OverlayView use it.
#pragma once

#include <optional>

#include "core/config/settings_store.hpp"
#include "core/platform/overlay.hpp"

namespace ulana {

struct PlacedRect {
  float x = 0, y = 0, w = 0, h = 0;
};

// Top-left position of an element of size (ew, eh) in a client area (cw, ch): anchor point plus an
// offset in % of the client size, clamped inside the client area. nullopt when disabled.
std::optional<PlacedRect> place_element(const ElementStyle& style, float cw, float ch, float ew, float eh);

// OverlayStyle from the [Overlay] settings of a game (overlay_* , subtitles_*, status_*, ...).
OverlayStyle overlay_style_from(const SettingsStore& game);

Anchor anchor_from(std::string_view text);

}  // namespace ulana
