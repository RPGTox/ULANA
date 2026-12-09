#include "ui/llm_tab_view.hpp"

#include <imgui.h>

#include "ui/imgui_util.hpp"

namespace ulana::ui {

namespace {
struct Preset {
  const char* label;
  const char* url;
};
constexpr Preset kPresets[] = {
    {"KoboldCpp (local)", "http://127.0.0.1:5001/v1"},     {"LM Studio (local)", "http://127.0.0.1:1234/v1"},
    {"Ollama (local)", "http://127.0.0.1:11434/v1"},       {"llama.cpp server (local)", "http://127.0.0.1:8080/v1"},
    {"text-generation-webui (local)", "http://127.0.0.1:5000/v1"}, {"OpenRouter (cloud)", "https://openrouter.ai/api/v1"},
    {"OpenAI (cloud)", "https://api.openai.com/v1"},
};
}  // namespace

void LlmTabView::draw_key(bool summary) {
  LlmService* llm = app_.llm();
  if (!llm) return;
  std::string& input = summary ? summary_key_input_ : key_input_;
  ImGui::PushID(summary ? "summary_key" : "key");
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(summary ? "Summary API key" : "API key");
  ImGui::SameLine();
  if (llm->has_key(app_.game_settings(), summary)) {
    ImGui::TextDisabled("stored (%s)", app_.game_settings().get_string(summary ? "summary_llm_api_key" : "llm_api_key").c_str());
    ImGui::SameLine();
  }
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
  input_text("##key", input, ImGuiInputTextFlags_Password);
  ImGui::SameLine();
  ImGui::BeginDisabled(input.empty());
  if (ImGui::Button("Save key")) {
    llm->set_key(app_.game_settings(), input, summary);
    if (app_.conversation()) app_.conversation()->refresh_settings();
    input.clear();
  }
  ImGui::EndDisabled();
  item_tooltip("Cloud services need a key. It is stored in ULANA's secrets folder, never in the settings or the logs. "
               "Local servers need none.");
  ImGui::PopID();
}

void LlmTabView::draw() {
  LlmService* llm = app_.llm();
  if (!llm || !llm->available()) {
    ImGui::TextDisabled("The language model connection is not available in this build.");
    ImGui::Separator();
  }
}

void LlmTabView::draw_section(bool summary) {
  LlmService* llm = app_.llm();
  if (!llm || !llm->available()) return;
  auto& game = app_.game_settings();
  if (summary && !game.get_bool("summary_llm_enabled")) {
    ImGui::TextDisabled("Summaries use the conversation LLM. Turn on \"Separate model for summaries\" to pick another "
                        "server, model or provider.");
    return;
  }
  const char* url_id = summary ? "summary_llm_url" : "llm_url";
  const char* model_id = summary ? "summary_llm_model" : "llm_model";
  ImGui::PushID(summary ? "summary" : "conversation");

  // Presets.
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Server");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
  const std::string& url = game.get_string(url_id);
  const char* current = url.empty() ? "Choose..." : "Custom";
  for (const auto& p : kPresets)
    if (url == p.url) current = p.label;
  if (ImGui::BeginCombo("##preset", current)) {
    for (const auto& p : kPresets) {
      if (ImGui::Selectable(p.label, url == p.url)) game.set(url_id, std::string(p.url));
    }
    ImGui::EndCombo();
  }
  item_tooltip(summary ? "Pick the server for summaries, or type any OpenAI-compatible address in \"Summary server URL\" below."
                       : "Pick a server, or type any OpenAI-compatible address in \"Server URL\" below.");

  draw_key(summary);

  // Test, with the result of this section's last test.
  const auto& st = llm->test_state();
  ImGui::BeginDisabled(st.running);
  if (ImGui::Button("Test connection")) {
    last_test_summary_ = summary;
    llm->test(game, summary);
  }
  ImGui::EndDisabled();
  const bool mine = last_test_summary_ == summary;
  if (st.running && mine) {
    ImGui::SameLine();
    ImGui::TextDisabled("Testing...");
  } else if (st.ok && mine) {
    ImGui::SameLine();
    ImGui::TextColored(*st.ok ? ImVec4(0.55f, 0.85f, 0.55f, 1) : ImVec4(1.0f, 0.45f, 0.35f, 1), "%s", st.text.c_str());
  }
  // Models from this section's server.
  if (mine && st.ok.value_or(false) && st.models.size() > 1) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Models on the server");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20);
    const std::string& model = game.get_string(model_id);
    if (ImGui::BeginCombo("##models", model.empty() ? "(server's default)" : model.c_str())) {
      for (const auto& m : st.models)
        if (ImGui::Selectable(m.c_str(), m == model)) game.set(model_id, m);
      ImGui::EndCombo();
    }
  }
  ImGui::Spacing();
  ImGui::PopID();
}

}  // namespace ulana::ui
