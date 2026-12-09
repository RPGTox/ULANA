#include "ui/blend_editor_view.hpp"

#include <format>

#include <imgui.h>

#include "core/tts/language.hpp"
#include "ui/imgui_util.hpp"

namespace ulana::ui {

BlendSpec BlendEditorView::current() const {
  BlendSpec b;
  b.language = language_;
  double sum = 0;
  for (int i = 0; i < 3; ++i)
    if (!preset_[i].empty() && weight_[i] > 0) sum += weight_[i];
  for (int i = 0; i < 3; ++i) {
    if (preset_[i].empty() || weight_[i] <= 0 || sum <= 0) continue;
    b.presets.push_back({preset_[i], weight_[i] / sum});
  }
  return b;
}

void BlendEditorView::draw(VoiceSystem& v) {
  ImGui::PushID("blend");
  const auto& presets = v.kokoro_presets();
  if (presets.empty()) {
    ImGui::TextDisabled("Kokoro presets not loaded yet.");
    ImGui::SameLine();
    if (ImGui::SmallButton("Load")) v.designer().warm("kokoro");
    ImGui::PopID();
    return;
  }
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
  if (ImGui::BeginCombo("Language", language_name(language_).c_str())) {
    for (const char* l : {"en", "fr", "es", "it", "pt", "ja", "zh"}) {
      if (ImGui::Selectable(language_name(l).c_str(), language_ == l)) language_ = l;
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::RadioButton("Any", &gender_, 0);
  ImGui::SameLine();
  ImGui::RadioButton("Female", &gender_, 1);
  ImGui::SameLine();
  ImGui::RadioButton("Male", &gender_, 2);

  const LanguageInfo* li = language_info(language_);
  const std::string prefix = language_ == "en" ? std::string("ab") : li ? std::string(li->kokoro_prefix) : std::string();
  for (int i = 0; i < 3; ++i) {
    ImGui::PushID(i);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    if (ImGui::BeginCombo("##preset", preset_[i].empty() ? "(none)" : preset_[i].c_str())) {
      if (ImGui::Selectable("(none)", preset_[i].empty())) preset_[i].clear();
      for (const auto& p : presets) {
        if (!prefix.empty() && prefix.find(p.prefix) == std::string::npos) continue;
        if ((gender_ == 1 && p.gender != Gender::Female) || (gender_ == 2 && p.gender != Gender::Male)) continue;
        if (ImGui::Selectable(p.id.c_str(), p.id == preset_[i])) preset_[i] = p.id;
      }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    ImGui::SliderFloat("##w", &weight_[i], 0.0f, 1.0f, "%.2f");
    ImGui::PopID();
  }
  const BlendSpec b = current();
  std::string summary;
  for (const auto& p : b.presets) summary += std::format("{}{} {:.0f}%", summary.empty() ? "" : ", ", p.preset, p.weight * 100);
  ImGui::TextDisabled("%s", summary.empty() ? "Pick at least one preset." : summary.c_str());

  ImGui::BeginDisabled(b.presets.empty());
  if (ImGui::Button("Listen")) v.preview_blend(b, "");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
  input_text_with_hint("##name", "Voice name", name_);
  ImGui::SameLine();
  ImGui::BeginDisabled(name_.empty());
  if (ImGui::Button("Save as voice")) v.save_blend(name_, b);
  ImGui::EndDisabled();
  ImGui::EndDisabled();
  item_tooltip("Saves the blend as a designed voice of this game (voices/designed), usable by any character.");
  ImGui::PopID();
}

}  // namespace ulana::ui
