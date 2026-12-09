// Typed text with a blinking caret at the cursor (key-capture text box, participants panel). The caret is a thin
// line drawn over the text, so the text never moves when it blinks. `wrap_width` > 0 wraps the text on words.
#pragma once

#include <cmath>
#include <string>

#include "imgui.h"

namespace ulana::ui {

inline bool caret_visible() { return std::fmod(ImGui::GetTime(), 1.0) < 0.5; }  // 0.5 s on, 0.5 s off

// The caret stays on while the user types or moves it (Left / Right...): the blink starts again at each change,
// so the caret is seen where it is.
class CaretBlink {
 public:
  bool visible(const std::string& text, std::size_t cursor) {
    const double now = ImGui::GetTime();
    if (text != text_ || cursor != cursor_) {
      text_ = text;
      cursor_ = cursor;
      since_ = now;
    }
    return std::fmod(now - since_, 1.0) < 0.5;
  }

 private:
  std::string text_;
  std::size_t cursor_ = 0;
  double since_ = 0;
};

inline void text_with_caret(const std::string& s, std::size_t cursor, bool caret, float wrap_width, ImU32 color) {
  if (cursor > s.size()) cursor = s.size();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float h = ImGui::GetTextLineHeight();
  const float thick = std::max(1.0f, ImGui::GetFontSize() / 14.0f);
  auto draw_caret = [&](ImVec2 at) {
    if (caret) dl->AddLine(ImVec2(at.x + 1, at.y), ImVec2(at.x + 1, at.y + h), color, thick);
  };
  if (s.empty()) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::TextUnformatted(" ");
    draw_caret(at);
    return;
  }
  ImFont* font = ImGui::GetFont();
  const float size = ImGui::GetFontSize();
  const char* begin = s.c_str();
  const char* end = begin + s.size();
  const char* line = begin;
  bool placed = false;
  while (line < end) {
    const char* brk = wrap_width > 0 ? font->CalcWordWrapPosition(size, line, end, wrap_width) : end;
    if (brk <= line) brk = line + 1;  // a word longer than the line: at least one byte per line
    const char* next = brk;
    while (next < end && (*next == ' ' || *next == '\t')) ++next;  // the spaces at a break end the line
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::TextUnformatted(line, brk);
    const std::size_t from = static_cast<std::size_t>(line - begin);
    const std::size_t to = static_cast<std::size_t>(next - begin);
    if (!placed && cursor >= from && (cursor < to || next == end)) {
      const char* c = begin + cursor;
      const float x = ImGui::CalcTextSize(line, c < brk ? c : brk).x;
      draw_caret(ImVec2(at.x + x, at.y));
      placed = true;
    }
    line = next;
  }
}

}  // namespace ulana::ui
