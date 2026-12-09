// Participants panel in the overlay: draws ParticipantsPanelState. The logic lives in
// core/manual/manual_panel; in window-focus mode this view reads the keys and typed characters from ImGui (the
// overlay has the keyboard) and reports them, in key-capture mode they come from the keyboard hook.
#pragma once

#include <functional>
#include <string>

#include <imgui.h>

#include "core/app/messages.hpp"
#include "core/platform/overlay.hpp"
#include "ui/fonts.hpp"
#include "ui/text_caret.hpp"

namespace ulana::ui {

class ParticipantsPanelView {
 public:
  std::function<void(const KeyEvent&)> on_key;       // window-focus mode
  std::function<void(const std::string&)> on_char;   // window-focus mode

  void draw(const ParticipantsPanelState& p, const ElementStyle& e, float w, float h, float scale, float font_px,
            const Fonts& fonts, ImVec4 bg, ImVec4 text, ImVec4 accent, ImVec4 warning);

 private:
  void read_input();
  CaretBlink blink_;
};

}  // namespace ulana::ui
