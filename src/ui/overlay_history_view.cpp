#include "ui/overlay_history_view.hpp"

#include <algorithm>
#include <string>

#include <imgui.h>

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
  return {0, 0};
}

void draw_line(const HistoryLineView& l, const Fonts& fonts, const ImVec4& text, const ImVec4& accent) {
  const ImVec4 dim(text.x, text.y, text.z, 0.65f);
  switch (l.kind) {
    case HistoryLineView::Kind::event:
    case HistoryLineView::Kind::switch_:
      // No italic face in the shipped fonts: events are dimmed and set in brackets.
      ImGui::TextColored(dim, "[%s]", l.text.c_str());
      return;
    case HistoryLineView::Kind::system:
      ImGui::TextColored(dim, "%s: %s", l.speaker.c_str(), l.text.c_str());
      return;
    default: break;
  }
  ImGui::PushFont(fonts.bold, 0.0f);
  ImGui::TextColored(accent, "%s:", l.speaker.c_str());
  ImGui::PopFont();
  ImGui::SameLine();
  if (l.kind == HistoryLineView::Kind::narration) {
    ImGui::TextColored(dim, "(%s)", l.text.c_str());
  } else if (l.kind == HistoryLineView::Kind::vanilla) {
    // Display-only marker, appended to the wrapped text so it never gets a column of its own; the history
    // the LLM sees is built elsewhere from the raw line and never carries it.
    const std::string shown = l.text + " [game]";
    ImGui::TextUnformatted(shown.c_str());
  } else {
    ImGui::TextUnformatted(l.text.c_str());
  }
}
}  // namespace

void OverlayHistoryView::draw(const HistoryPanelState& h, const ElementStyle& e, float w, float h_px, float scale,
                              float font_px, const Fonts& fonts, const ImVec4& bg, const ImVec4& text, const ImVec4& accent) {
  if (!h.open || !e.enabled) {
    was_open_ = false;
    return;
  }
  const ImVec2 pv = pivot(e.anchor);
  const float panel_w = std::min(w * 0.45f, font_px * e.scale * 34);
  ImGui::SetNextWindowPos(ImVec2(w * pv.x + e.offset_x / 100.0f * w, h_px * pv.y + e.offset_y / 100.0f * h_px), ImGuiCond_Always, pv);
  ImGui::SetNextWindowSize(ImVec2(panel_w, 0));
  ImGui::PushFont(fonts.regular, font_px * e.scale);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, bg);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Text, text);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6 * scale);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * scale, 8 * scale));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;
  if (!h.focus_mode) flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing;
  ImGui::Begin("##history", nullptr, flags);
  ImGui::PushTextWrapPos(panel_w - 24 * scale);
  if (h.lines.empty()) ImGui::TextDisabled("No lines yet.");
  if (h.focus_mode) {
    // Window-focus mode: a scrollable child; the wheel moves it, new lines keep it at the bottom.
    const float rows_h = ImGui::GetTextLineHeightWithSpacing() * static_cast<float>(std::max(1, h.visible));
    ImGui::BeginChild("##history_rows", ImVec2(0, rows_h), ImGuiChildFlags_None);
    const bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 2;
    for (const auto& l : h.lines) draw_line(l, fonts, text, accent);
    if (!was_open_ || (h.lines.size() != last_count_ && at_bottom)) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) && on_closed) on_closed();
  } else {
    const int first = std::clamp(h.first, 0, static_cast<int>(h.lines.size()));
    const int last = std::min(static_cast<int>(h.lines.size()), first + std::max(1, h.visible));
    for (int i = first; i < last; ++i) draw_line(h.lines[static_cast<std::size_t>(i)], fonts, text, accent);
  }
  ImGui::PopTextWrapPos();
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(text.x, text.y, text.z, 0.55f));
  ImGui::PushFont(nullptr, ImGui::GetFontSize() * 0.75f);
  ImGui::TextUnformatted(h.focus_mode ? "Wheel: scroll    Escape: close" : "Up / Down / PageUp / PageDown: scroll    Escape: close");
  ImGui::PopFont();
  ImGui::PopStyleColor();
  ImGui::End();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(3);
  ImGui::PopFont();
  was_open_ = true;
  last_count_ = h.lines.size();
}

}  // namespace ulana::ui
