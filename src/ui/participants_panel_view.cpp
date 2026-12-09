#include "ui/participants_panel_view.hpp"

#include <algorithm>

#include "ui/text_caret.hpp"

namespace ulana::ui {

namespace {
ImVec2 pivot(Anchor a) {
  switch (a) {
    case Anchor::top_left: return {0, 0};
    case Anchor::top_center: return {0.5f, 0};
    case Anchor::top_right: return {1, 0};
    case Anchor::center: return {0.5f, 0.5f};
    case Anchor::bottom_left: return {0, 1};
    case Anchor::bottom_center: return {0.5f, 1};
    case Anchor::bottom_right: return {1, 1};
  }
  return {0.5f, 0};
}

std::string utf8_of(ImWchar c) {
  std::string s;
  const auto u = static_cast<unsigned>(c);
  if (u < 0x80) {
    s += static_cast<char>(u);
  } else if (u < 0x800) {
    s += static_cast<char>(0xC0 | (u >> 6));
    s += static_cast<char>(0x80 | (u & 0x3F));
  } else {
    s += static_cast<char>(0xE0 | (u >> 12));
    s += static_cast<char>(0x80 | ((u >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (u & 0x3F));
  }
  return s;
}
}  // namespace

void ParticipantsPanelView::read_input() {
  ImGuiIO& io = ImGui::GetIO();
  if (on_char) {
    for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
      const ImWchar c = io.InputQueueCharacters[i];
      if (c >= 0x20) on_char(utf8_of(c));
    }
  }
  if (!on_key) return;
  struct K {
    ImGuiKey key;
    const char* code;
  };
  static const K keys[] = {{ImGuiKey_Enter, "Enter"},     {ImGuiKey_KeypadEnter, "NumpadEnter"},
                           {ImGuiKey_Escape, "Escape"},   {ImGuiKey_Backspace, "Backspace"},
                           {ImGuiKey_Tab, "Tab"},         {ImGuiKey_Delete, "Delete"},
                           {ImGuiKey_UpArrow, "ArrowUp"}, {ImGuiKey_DownArrow, "ArrowDown"},
                           {ImGuiKey_LeftArrow, "ArrowLeft"}, {ImGuiKey_RightArrow, "ArrowRight"},
                           {ImGuiKey_Home, "Home"},       {ImGuiKey_End, "End"}};
  for (const K& k : keys) {
    if (!ImGui::IsKeyPressed(k.key, true)) continue;
    KeyEvent e;
    e.code = k.code;
    e.shift = io.KeyShift;
    e.ctrl = io.KeyCtrl;
    e.alt = io.KeyAlt;
    on_key(e);
  }
}

void ParticipantsPanelView::draw(const ParticipantsPanelState& p, const ElementStyle& e, float w, float h, float scale,
                                 float font_px, const Fonts& fonts, ImVec4 bg, ImVec4 text, ImVec4 accent, ImVec4 warning) {
  if (!p.open || !e.enabled) return;
  if (p.focus_mode) read_input();
  const ImVec2 pv = pivot(e.anchor);
  const float box_w = std::min(w * 0.6f, 560 * scale);
  ImGui::SetNextWindowPos(ImVec2(w * pv.x + e.offset_x / 100.0f * w, h * pv.y + e.offset_y / 100.0f * h), ImGuiCond_Always, pv);
  ImGui::SetNextWindowSize(ImVec2(box_w, 0));
  ImGui::PushFont(fonts.regular, font_px * e.scale);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, bg);
  ImGui::PushStyleColor(ImGuiCol_Text, text);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6 * scale);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * scale, 10 * scale));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                 ImGuiWindowFlags_NoFocusOnAppearing;
  if (ImGui::Begin("##participants", nullptr, flags)) {
    ImGui::PushFont(fonts.bold, 0.0f);
    ImGui::TextColored(accent, "%s", p.title.c_str());
    ImGui::PopFont();
    if (!p.subtitle.empty()) {
      // Right-aligned on the title line.
      const float sw = ImGui::CalcTextSize(p.subtitle.c_str()).x;
      ImGui::SameLine(0, ImGui::GetFontSize() * 2);
      const float avail = ImGui::GetContentRegionAvail().x;
      if (avail > sw) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - sw);
      ImGui::TextColored(ImVec4(text.x, text.y, text.z, 0.6f), "%s", p.subtitle.c_str());
    }
    ImGui::Separator();
    // A field the user types in ends its label with ":"; its text starts right after it.
    // "Save to my characters:" too.
    auto label_of = [](const PanelRowView& r) {
      return r.kind == PanelRowView::Kind::field || r.kind == PanelRowView::Kind::toggle ? r.label + ":" : r.label;
    };
    const float gap = ImGui::GetFontSize() * 0.4f;
    for (const auto& r : p.rows) {
      if (r.separator_before) ImGui::Separator();
      if (r.kind == PanelRowView::Kind::info) {
        ImGui::TextColored(ImVec4(text.x, text.y, text.z, 0.8f), "  %s", r.label.c_str());
        continue;
      }
      const ImVec4 c = r.focused ? accent : text;
      ImGui::TextColored(c, "%s %s", r.focused ? ">" : " ", label_of(r).c_str());
      float text_x = ImGui::GetCursorPosX();
      if (r.kind == PanelRowView::Kind::field || r.kind == PanelRowView::Kind::toggle) {
        ImGui::SameLine(0, gap);
        text_x = ImGui::GetCursorPosX();
        if (r.kind == PanelRowView::Kind::field && r.focused) {
          // Another field or screen also restarts the blink.
          text_with_caret(r.text, r.cursor, blink_.visible(p.title + '|' + r.label + '|' + r.text, r.cursor), 0,
                          ImGui::GetColorU32(text));
        } else {
          ImGui::TextUnformatted(r.text.empty() ? " " : r.text.c_str());
        }
      }
      if (!r.detail.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(warning, "  %s", r.detail.c_str());
      }
      // Suggestions sit under the focused field.
      if (r.focused && r.kind == PanelRowView::Kind::field) {
        for (const auto& s : p.suggestions) {
          ImGui::SetCursorPosX(text_x);
          ImGui::TextColored(s.selected ? accent : text, "%s %s", s.selected ? ">" : " ", s.name.c_str());
          if (!s.detail.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", s.detail.c_str());
          }
        }
      }
    }
    // "Which Guard?": only the rows to choose from.
    if (p.rows.empty()) {
      for (const auto& s : p.suggestions) {
        ImGui::TextColored(s.selected ? accent : text, "%s %s", s.selected ? ">" : " ",
                           s.detail.empty() ? s.name.c_str() : s.detail.c_str());
      }
    }
    if (!p.message.empty()) {
      ImGui::PushTextWrapPos(box_w - 28 * scale);
      ImGui::TextColored(warning, "%s", p.message.c_str());
      ImGui::PopTextWrapPos();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(text.x, text.y, text.z, 0.55f));
    ImGui::PushFont(nullptr, ImGui::GetFontSize() * 0.75f);
    ImGui::PushTextWrapPos(box_w - 28 * scale);
    ImGui::TextUnformatted(p.hint.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    ImGui::PopStyleColor();
  }
  ImGui::End();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
  ImGui::PopFont();
}

}  // namespace ulana::ui
