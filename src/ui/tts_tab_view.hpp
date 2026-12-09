// TTS tab extras: engine state line, voice tester, voice cache
// buttons, about block. ImGui only; state lives in the App's VoiceSystem.
#pragma once

#include <string>

#include "core/app/app.hpp"
#include "ui/blend_editor_view.hpp"
#include "ui/models_view.hpp"

namespace ulana::ui {

class TtsTabView {
 public:
  explicit TtsTabView(App& app) : app_(app), blend_(app), models_(app) {}
  void draw();

 private:
  void draw_tester(VoiceSystem& v);
  void draw_cache(VoiceSystem& v);
  void draw_character(VoiceSystem& v);
  void draw_design(VoiceSystem& v);
  void draw_about();

  App& app_;
  std::string voice_;
  int character_mode_ = 0;  // 0 = a voice clip, 1 = a character
  CharacterVoiceFacts facts_{.name = "Lae'zel", .race = "Githyanki", .gender = Gender::Female, .voice_model = "FemaleGithHarsh", .voice_hint = {}, .age = {}, .is_player = false, .is_narrator = false};
  std::optional<VoiceChoice> last_choice_;
  std::string designed_;  // designed voice selected in the design section
  BlendEditorView blend_;
  ModelsView models_;  // Voice models (download / convert)
  std::string line_ = "Well met, traveller. The road ahead is long, and the night is cold.";
};

// Model attributions and terms shown in the TTS tab and the About block.
const char* voices_about_text();

}  // namespace ulana::ui
