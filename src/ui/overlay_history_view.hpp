// Overlay history panel: the current conversation's
// lines, newest at the bottom; events in italics, narrations dimmed, vanilla lines and switches
// marked. Key-capture mode draws the rows the App chose (model.first); window-focus mode is a
// scrollable child the mouse wheel moves, Esc closes it.
#pragma once

#include <cstddef>
#include <functional>

#include <imgui.h>

#include "core/platform/overlay.hpp"
#include "ui/fonts.hpp"

namespace ulana::ui {

class OverlayHistoryView {
 public:
  std::function<void()> on_closed;  // window-focus mode: Esc

  void draw(const HistoryPanelState& h, const ElementStyle& e, float w, float h_px, float scale, float font_px,
            const Fonts& fonts, const ImVec4& bg, const ImVec4& text, const ImVec4& accent);

 private:
  bool was_open_ = false;
  std::size_t last_count_ = 0;
};

}  // namespace ulana::ui
