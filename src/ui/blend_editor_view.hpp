// Blend editor (TTS tab): pick up to 3 Kokoro presets, set weights,
// listen, save as a designed voice.
#pragma once

#include <array>
#include <string>

#include "core/app/app.hpp"

namespace ulana::ui {

class BlendEditorView {
 public:
  explicit BlendEditorView(App& /*app*/) {}
  void draw(VoiceSystem& v);

 private:
  BlendSpec current() const;

  std::string language_ = "en";
  int gender_ = 0;  // 0 any, 1 female, 2 male
  std::array<std::string, 3> preset_{};
  std::array<float, 3> weight_{0.5f, 0.5f, 0.0f};
  std::string name_;
};

}  // namespace ulana::ui
