// Overlay content (ImGui only): subtitles, turn status, notifications, text box, placed by anchor
// and % offset. Drawn by the platform overlay window.
#pragma once

#include <functional>
#include <string>

#include "core/platform/overlay.hpp"
#include "ui/fonts.hpp"
#include "ui/overlay_history_view.hpp"
#include "ui/participants_panel_view.hpp"
#include "ui/text_caret.hpp"

namespace ulana::ui {

class OverlayView {
 public:
  // Window-focus mode: the view owns an ImGui input field; these report what the user did.
  std::function<void(const std::string&)> on_focus_text_submitted;
  std::function<void()> on_focus_text_cancelled;
  // The history panel (on_closed: Esc in window-focus mode).
  OverlayHistoryView& history() { return history_; }
  // The participants panel (window-focus mode reports keys and characters).
  ParticipantsPanelView& participants() { return participants_; }

  void draw(const OverlayModel& model, float width, float height, float dpi_scale, const Fonts& fonts);

 private:
  void draw_notifications(const OverlayModel& m, float w, float h, float scale, const Fonts& fonts);
  void draw_box(const char* id, const ElementStyle& e, float w, float h, float scale, const std::function<void()>& body);
  void draw_textbox(const OverlayModel& m, float w, float h, float scale, const Fonts& fonts);

  OverlayHistoryView history_;
  ParticipantsPanelView participants_;
  std::string focus_buffer_;
  CaretBlink blink_;  // key-capture text box
  bool focus_requested_ = false;
  bool was_open_ = false;
};

}  // namespace ulana::ui
