#include "ui/imgui_util.hpp"

namespace ulana::ui {

namespace {
int resize_callback(ImGuiInputTextCallbackData* data) {
  if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
    auto* str = static_cast<std::string*>(data->UserData);
    str->resize(static_cast<size_t>(data->BufTextLen));
    data->Buf = str->data();
  }
  return 0;
}
}  // namespace

bool input_text(const char* label, std::string& value, ImGuiInputTextFlags flags) {
  return ImGui::InputText(label, value.data(), value.capacity() + 1, flags | ImGuiInputTextFlags_CallbackResize,
                          resize_callback, &value);
}

bool input_text_with_hint(const char* label, const char* hint, std::string& value, ImGuiInputTextFlags flags) {
  return ImGui::InputTextWithHint(label, hint, value.data(), value.capacity() + 1,
                                  flags | ImGuiInputTextFlags_CallbackResize, resize_callback, &value);
}

bool input_text_multiline(const char* label, std::string& value, const ImVec2& size, ImGuiInputTextFlags flags) {
  return ImGui::InputTextMultiline(label, value.data(), value.capacity() + 1, size,
                                   flags | ImGuiInputTextFlags_CallbackResize, resize_callback, &value);
}

void item_tooltip(const std::string& text) {
  if (ImGui::BeginItemTooltip()) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
}

}  // namespace ulana::ui
