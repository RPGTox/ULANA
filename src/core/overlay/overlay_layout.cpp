#include "core/overlay/overlay_layout.hpp"

#include <algorithm>
#include <string>

namespace ulana {

Anchor anchor_from(std::string_view t) {
  if (t == "top_left") return Anchor::top_left;
  if (t == "top_center") return Anchor::top_center;
  if (t == "top_right") return Anchor::top_right;
  if (t == "center") return Anchor::center;
  if (t == "bottom_left") return Anchor::bottom_left;
  if (t == "bottom_right") return Anchor::bottom_right;
  return Anchor::bottom_center;
}

std::optional<PlacedRect> place_element(const ElementStyle& style, float cw, float ch, float ew, float eh) {
  if (!style.enabled) return std::nullopt;
  float x = 0, y = 0;
  switch (style.anchor) {
    case Anchor::top_left: x = 0; y = 0; break;
    case Anchor::top_center: x = (cw - ew) / 2; y = 0; break;
    case Anchor::top_right: x = cw - ew; y = 0; break;
    case Anchor::center: x = (cw - ew) / 2; y = (ch - eh) / 2; break;
    case Anchor::bottom_left: x = 0; y = ch - eh; break;
    case Anchor::bottom_center: x = (cw - ew) / 2; y = ch - eh; break;
    case Anchor::bottom_right: x = cw - ew; y = ch - eh; break;
  }
  x += style.offset_x / 100.0f * cw;
  y += style.offset_y / 100.0f * ch;
  x = std::clamp(x, 0.0f, std::max(0.0f, cw - ew));
  y = std::clamp(y, 0.0f, std::max(0.0f, ch - eh));
  return PlacedRect{x, y, ew, eh};
}

namespace {
ElementStyle element_from(const SettingsStore& s, const std::string& prefix, bool has_enabled) {
  ElementStyle e;
  e.enabled = has_enabled ? s.get_bool(prefix + "_enabled") : true;
  e.anchor = anchor_from(s.get_string(prefix + "_anchor"));
  e.offset_x = static_cast<float>(s.get_float(prefix + "_offset_x"));
  e.offset_y = static_cast<float>(s.get_float(prefix + "_offset_y"));
  e.scale = static_cast<float>(s.get_float(prefix + "_scale"));
  return e;
}
}  // namespace

OverlayStyle overlay_style_from(const SettingsStore& s) {
  OverlayStyle st;
  st.overlay_scale = static_cast<float>(s.get_float("overlay_scale"));
  const std::string& theme = s.get_string("overlay_theme");
  st.theme = theme == "light" ? OverlayTheme::light : theme == "classic" ? OverlayTheme::classic : OverlayTheme::dark;
  st.font_size = static_cast<float>(s.get_int("font_size"));
  st.subtitles = element_from(s, "subtitles", true);
  st.status = element_from(s, "status", true);
  st.textbox = element_from(s, "textbox", false);
  st.notifications = element_from(s, "notifications", true);
  if (s.catalog().find("mic_indicator_anchor")) st.mic_indicator = element_from(s, "mic_indicator", true);
  if (s.catalog().find("history_anchor")) {
    st.history = element_from(s, "history", true);
    st.history_lines = static_cast<int>(s.get_int("history_lines"));
  }
  if (s.catalog().find("participants_anchor")) st.participants = element_from(s, "participants", false);
  return st;
}

}  // namespace ulana
