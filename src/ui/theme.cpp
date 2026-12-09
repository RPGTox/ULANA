#include "ui/theme.hpp"

#include <imgui.h>

namespace ulana::ui {

namespace {
constexpr ImVec4 rgb(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); }
}  // namespace

void apply_theme(ImGuiStyle& style) {
  ImGui::StyleColorsDark(&style);  // every colour has a sane value, then ULANA's palette on top

  // Surfaces: dark greys with a slight cool tint. Accents: dark purple, lavender for highlights.
  const ImVec4 bg = rgb(0x1B, 0x1A, 0x1F);         // window
  const ImVec4 bg_raised = rgb(0x23, 0x21, 0x29);  // popups, headers
  const ImVec4 frame = rgb(0x2A, 0x27, 0x31);      // inputs, combos, checkboxes
  const ImVec4 border = rgb(0x38, 0x33, 0x42);
  const ImVec4 purple = rgb(0x4A, 0x32, 0x6E);       // buttons, selected tab
  const ImVec4 purple_hover = rgb(0x5C, 0x3F, 0x88);
  const ImVec4 purple_active = rgb(0x6E, 0x4C, 0xA3);
  const ImVec4 lavender = rgb(0xB3, 0x8B, 0xFA);     // check marks, slider grabs, focus
  const ImVec4 text = rgb(0xE9, 0xE6, 0xEF);
  const ImVec4 text_dim = rgb(0x8E, 0x88, 0x99);

  ImVec4* c = style.Colors;
  c[ImGuiCol_Text] = text;
  c[ImGuiCol_TextDisabled] = text_dim;
  c[ImGuiCol_WindowBg] = bg;
  c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_PopupBg] = rgb(0x22, 0x20, 0x28, 0.98f);
  c[ImGuiCol_Border] = border;
  c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_FrameBg] = frame;
  c[ImGuiCol_FrameBgHovered] = rgb(0x35, 0x2E, 0x41);
  c[ImGuiCol_FrameBgActive] = rgb(0x40, 0x34, 0x52);
  c[ImGuiCol_TitleBg] = bg;
  c[ImGuiCol_TitleBgActive] = bg_raised;
  c[ImGuiCol_TitleBgCollapsed] = bg;
  c[ImGuiCol_MenuBarBg] = bg_raised;
  c[ImGuiCol_ScrollbarBg] = rgb(0x17, 0x16, 0x1A);
  c[ImGuiCol_ScrollbarGrab] = rgb(0x3A, 0x34, 0x46);
  c[ImGuiCol_ScrollbarGrabHovered] = rgb(0x4B, 0x41, 0x5D);
  c[ImGuiCol_ScrollbarGrabActive] = purple_active;
  c[ImGuiCol_CheckMark] = lavender;
  c[ImGuiCol_SliderGrab] = rgb(0x8C, 0x66, 0xD0);
  c[ImGuiCol_SliderGrabActive] = lavender;
  c[ImGuiCol_Button] = purple;
  c[ImGuiCol_ButtonHovered] = purple_hover;
  c[ImGuiCol_ButtonActive] = purple_active;
  c[ImGuiCol_Header] = rgb(0x3E, 0x2C, 0x5A);
  c[ImGuiCol_HeaderHovered] = purple_hover;
  c[ImGuiCol_HeaderActive] = purple_active;
  c[ImGuiCol_Separator] = border;
  c[ImGuiCol_SeparatorHovered] = purple_hover;
  c[ImGuiCol_SeparatorActive] = lavender;
  c[ImGuiCol_ResizeGrip] = rgb(0x4A, 0x32, 0x6E, 0.35f);
  c[ImGuiCol_ResizeGripHovered] = rgb(0x5C, 0x3F, 0x88, 0.7f);
  c[ImGuiCol_ResizeGripActive] = purple_active;
  c[ImGuiCol_InputTextCursor] = lavender;
  c[ImGuiCol_Tab] = bg_raised;
  c[ImGuiCol_TabHovered] = purple_hover;
  c[ImGuiCol_TabSelected] = purple;
  c[ImGuiCol_TabSelectedOverline] = lavender;
  c[ImGuiCol_TabDimmed] = bg;
  c[ImGuiCol_TabDimmedSelected] = rgb(0x36, 0x29, 0x4C);
  c[ImGuiCol_TabDimmedSelectedOverline] = rgb(0x8C, 0x66, 0xD0);
  c[ImGuiCol_PlotLines] = lavender;
  c[ImGuiCol_PlotLinesHovered] = text;
  c[ImGuiCol_PlotHistogram] = rgb(0x8C, 0x66, 0xD0);  // level meters
  c[ImGuiCol_PlotHistogramHovered] = lavender;
  c[ImGuiCol_TableHeaderBg] = bg_raised;
  c[ImGuiCol_TableBorderStrong] = border;
  c[ImGuiCol_TableBorderLight] = rgb(0x2C, 0x29, 0x33);
  c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_TableRowBgAlt] = rgb(0xFF, 0xFF, 0xFF, 0.025f);
  c[ImGuiCol_TextLink] = lavender;
  c[ImGuiCol_TextSelectedBg] = rgb(0x8C, 0x66, 0xD0, 0.40f);
  c[ImGuiCol_DragDropTarget] = lavender;
  c[ImGuiCol_NavCursor] = lavender;
  c[ImGuiCol_NavWindowingHighlight] = rgb(0xFF, 0xFF, 0xFF, 0.6f);
  c[ImGuiCol_NavWindowingDimBg] = rgb(0x10, 0x0E, 0x14, 0.5f);
  c[ImGuiCol_ModalWindowDimBg] = rgb(0x10, 0x0E, 0x14, 0.6f);

  style.WindowRounding = 0;
  style.ChildRounding = 4;
  style.FrameRounding = 4;
  style.PopupRounding = 4;
  style.GrabRounding = 4;
  style.ScrollbarRounding = 6;
  style.TabRounding = 4;
  style.WindowBorderSize = 0;  // the settings panel fills its OS window: no frame inside it
  style.FrameBorderSize = 0;
  style.TabBorderSize = 0;
}

}  // namespace ulana::ui
