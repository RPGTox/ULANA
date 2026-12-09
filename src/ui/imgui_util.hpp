// ImGui helpers shared by the views (std::string input, tooltips).
#pragma once

#include <string>

#include <imgui.h>

namespace ulana::ui {

// InputText bound to a std::string (grows as needed).
bool input_text(const char* label, std::string& value, ImGuiInputTextFlags flags = 0);
bool input_text_with_hint(const char* label, const char* hint, std::string& value, ImGuiInputTextFlags flags = 0);
bool input_text_multiline(const char* label, std::string& value, const ImVec2& size, ImGuiInputTextFlags flags = 0);

// Tooltip on the last item, wrapped at a readable width.
void item_tooltip(const std::string& text);

}  // namespace ulana::ui
