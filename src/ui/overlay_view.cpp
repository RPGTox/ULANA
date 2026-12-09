#include "ui/overlay_view.hpp"

#include <algorithm>

#include <imgui.h>

#include "ui/imgui_util.hpp"
#include "ui/text_caret.hpp"

namespace ulana::ui {

namespace {
struct Colors {
  ImVec4 bg, text, accent, warning, error;
};

Colors colors_for(OverlayTheme t) {
  switch (t) {
    case OverlayTheme::light: return {{1, 1, 1, 0.88f}, {0.08f, 0.08f, 0.1f, 1}, {0.1f, 0.35f, 0.8f, 1}, {0.7f, 0.45f, 0, 1}, {0.75f, 0.1f, 0.1f, 1}};
    case OverlayTheme::classic: return {{0.06f, 0.1f, 0.22f, 0.85f}, {0.95f, 0.92f, 0.82f, 1}, {0.95f, 0.8f, 0.4f, 1}, {1, 0.75f, 0.3f, 1}, {1, 0.45f, 0.4f, 1}};
    case OverlayTheme::dark: break;
  }
  // ULANA's dark grey / dark purple; still see-through over the game.
  return {{0.07f, 0.06f, 0.09f, 0.66f}, {1, 1, 1, 1}, {0.75f, 0.61f, 1, 1}, {1, 0.8f, 0.3f, 1}, {1, 0.45f, 0.4f, 1}};
}

ImVec2 pivot_of(Anchor a) {
  switch (a) {
    case Anchor::top_left: return {0, 0};
    case Anchor::top_center: return {0.5f, 0};
    case Anchor::top_right: return {1, 0};
    case Anchor::center: return {0.5f, 0.5f};
    case Anchor::bottom_left: return {0, 1};
    case Anchor::bottom_center: return {0.5f, 1};
    case Anchor::bottom_right: return {1, 1};
  }
  return {0.5f, 1};
}

constexpr ImGuiWindowFlags kPassive = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;

thread_local Colors g_colors;
thread_local float g_font_px = 18;
}  // namespace

void OverlayView::draw_box(const char* id, const ElementStyle& e, float w, float h, float scale,
                           const std::function<void()>& body) {
  if (!e.enabled) return;
  const ImVec2 pv = pivot_of(e.anchor);
  ImGui::SetNextWindowPos(ImVec2(w * pv.x + e.offset_x / 100.0f * w, h * pv.y + e.offset_y / 100.0f * h), ImGuiCond_Always, pv);
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(w * 0.8f, h * 0.6f));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, g_colors.bg);
  ImGui::PushStyleColor(ImGuiCol_Text, g_colors.text);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6 * scale);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * scale, 8 * scale));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  if (ImGui::Begin(id, nullptr, kPassive)) body();
  ImGui::End();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
}

void OverlayView::draw(const OverlayModel& m, float w, float h, float dpi_scale, const Fonts& fonts) {
  const OverlayStyle& st = m.style;
  const float scale = dpi_scale * st.overlay_scale;
  g_colors = colors_for(st.theme);
  g_font_px = st.font_size * scale;

  if (m.normal_window) {
    // No target window: the overlay is a normal window; give it a readable background.
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), ImGui::GetColorU32(ImVec4(0.106f, 0.102f, 0.122f, 1)));
    ImGui::GetBackgroundDrawList()->AddText(fonts.regular, g_font_px * 0.8f, ImVec2(12 * scale, h - g_font_px * 1.4f),
                                            ImGui::GetColorU32(ImVec4(0.6f, 0.6f, 0.65f, 1)),
                                            "ULANA overlay (no game window attached)");
  }

  if (m.status) {
    ImGui::PushFont(fonts.regular, g_font_px * st.status.scale);
    draw_box("##status", st.status, w, h, scale, [&] { ImGui::TextUnformatted(m.status->c_str()); });
    ImGui::PopFont();
  }
  if (m.subtitle_text) {
    ImGui::PushFont(fonts.regular, g_font_px * st.subtitles.scale);
    draw_box("##subtitles", st.subtitles, w, h, scale, [&] {
      ImGui::PushTextWrapPos(w * 0.7f);
      if (m.subtitle_speaker) {
        ImGui::PushFont(fonts.bold, 0.0f);
        ImGui::TextColored(g_colors.accent, "%s", m.subtitle_speaker->c_str());
        ImGui::PopFont();
        ImGui::SameLine();
      }
      ImGui::TextUnformatted(m.subtitle_text->c_str());
      ImGui::PopTextWrapPos();
    });
    ImGui::PopFont();
  }
  if (!m.mic_indicator.empty()) {
    // Microphone state: a dot (red while recording) and the word.
    ImGui::PushFont(fonts.regular, g_font_px * 0.85f * st.mic_indicator.scale);
    const bool recording = m.mic_indicator == "Recording";
    const bool muted = m.mic_indicator == "Muted";
    draw_box("##mic", st.mic_indicator, w, h, scale, [&] {
      const ImVec4 dot = recording ? ImVec4(0.95f, 0.25f, 0.2f, 1) : muted ? ImVec4(0.55f, 0.55f, 0.55f, 1) : g_colors.accent;
      const float r = ImGui::GetFontSize() * 0.3f;
      const ImVec2 p = ImGui::GetCursorScreenPos();
      ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + r, p.y + ImGui::GetFontSize() * 0.55f), r, ImGui::GetColorU32(dot));
      ImGui::Dummy(ImVec2(r * 2.4f, ImGui::GetFontSize()));
      ImGui::SameLine();
      ImGui::TextUnformatted(m.mic_indicator.c_str());
    });
    ImGui::PopFont();
  }
  history_.draw(m.history, st.history, w, h, scale, g_font_px, fonts, g_colors.bg, g_colors.text, g_colors.accent);
  participants_.draw(m.participants, st.participants, w, h, scale, g_font_px, fonts, g_colors.bg, g_colors.text,
                     g_colors.accent, g_colors.warning);
  draw_notifications(m, w, h, scale, fonts);
  draw_textbox(m, w, h, scale, fonts);
}

void OverlayView::draw_notifications(const OverlayModel& m, float w, float h, float scale, const Fonts& fonts) {
  if (m.notifications.empty() || !m.style.notifications.enabled) return;
  ImGui::PushFont(fonts.regular, g_font_px * 0.85f * m.style.notifications.scale);
  draw_box("##notifications", m.style.notifications, w, h, scale, [&] {
    ImGui::PushTextWrapPos(std::min(w * 0.4f, ImGui::GetFontSize() * 28));
    const size_t first = m.notifications.size() > 4 ? m.notifications.size() - 4 : 0;
    for (size_t i = first; i < m.notifications.size(); ++i) {
      const auto& n = m.notifications[i];
      const ImVec4 c = n.severity == Severity::error ? g_colors.error : n.severity == Severity::warning ? g_colors.warning : g_colors.text;
      ImGui::TextColored(c, "%s", n.display_text().c_str());
    }
    ImGui::PopTextWrapPos();
  });
  ImGui::PopFont();
}

void OverlayView::draw_textbox(const OverlayModel& m, float w, float h, float scale, const Fonts& fonts) {
  const TextBoxState& tb = m.textbox;
  if (!tb.open) {
    was_open_ = false;
    return;
  }
  if (!was_open_) {
    focus_buffer_.clear();
    focus_requested_ = true;
    was_open_ = true;
  }
  const ElementStyle& e = m.style.textbox;
  const ImVec2 pv = pivot_of(e.anchor);
  const float box_w = std::min(w * 0.8f, 900 * scale);
  ImGui::SetNextWindowPos(ImVec2(w * pv.x + e.offset_x / 100.0f * w, h * pv.y + e.offset_y / 100.0f * h), ImGuiCond_Always, pv);
  ImGui::SetNextWindowSize(ImVec2(box_w, 0));
  ImGui::PushFont(fonts.regular, g_font_px * e.scale);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, g_colors.bg);
  ImGui::PushStyleColor(ImGuiCol_Text, g_colors.text);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6 * scale);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * scale, 10 * scale));
  ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;
  if (!tb.focus_mode) flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing;
  ImGui::Begin("##textbox", nullptr, flags);
  // No placeholder for a normal line; event mode keeps its hint to tell the modes apart.
  const char* hint = tb.event_mode ? "Describe an event\xE2\x80\xA6" : "";
  if (tb.focus_mode) {
    // Window-focus mode: ImGui reads the keys itself (the overlay has the keyboard focus).
    if (focus_requested_) {
      ImGui::SetKeyboardFocusHere();
      focus_requested_ = false;
    }
    ImGui::SetNextItemWidth(-1);
    const bool enter = input_text_with_hint("##say", hint, focus_buffer_, ImGuiInputTextFlags_EnterReturnsTrue);
    if (enter) {
      if (focus_buffer_.empty() || tb.guard) {
        focus_requested_ = true;  // empty Enter / keys in flight keep the box open
      } else if (on_focus_text_submitted) {
        on_focus_text_submitted(focus_buffer_);
      }
    } else if (ImGui::IsKeyPressed(ImGuiKey_Escape) && !tb.guard && on_focus_text_cancelled) {
      on_focus_text_cancelled();
    }
  } else {
    // Key-capture mode: the keys come from the keyboard hook; the text with a blinking caret at the cursor
    // (Left / Right / Home / End move it).
    const bool caret = blink_.visible(tb.text, tb.cursor);
    const ImU32 caret_color = ImGui::GetColorU32(g_colors.text);
    if (tb.text.empty()) {
      const ImVec2 at = ImGui::GetCursorScreenPos();
      ImGui::TextDisabled("%s", *hint ? hint : " ");
      if (caret) {
        const float h = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x + 1, at.y), ImVec2(at.x + 1, at.y + h), caret_color,
                                            std::max(1.0f, ImGui::GetFontSize() / 14.0f));
      }
    } else {
      text_with_caret(tb.text, tb.cursor, caret, ImGui::GetContentRegionAvail().x, caret_color);
    }
  }
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(g_colors.text.x, g_colors.text.y, g_colors.text.z, 0.55f));
  ImGui::PushFont(nullptr, ImGui::GetFontSize() * 0.75f);
  ImGui::TextUnformatted("Enter: send    Escape: cancel");
  ImGui::PopFont();
  ImGui::PopStyleColor();
  ImGui::End();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(2);
  ImGui::PopFont();
}

}  // namespace ulana::ui
