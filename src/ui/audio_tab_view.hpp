// Audio tab extras: the spatial tester, a top view of the
// listener with the speaker placed by dragging, presets and a "walk left -> right" animation.
#pragma once

#include "core/app/app.hpp"

namespace ulana::ui {

class AudioTabView {
 public:
  explicit AudioTabView(App& app) : app_(app) {}
  void draw();

 private:
  void play(VoiceSystem& v);

  App& app_;
  SpeakerPosition pos_{3, 0, 1};
  double walk_start_ = -1;   // ImGui time; < 0 = not walking
  double last_update_ = 0;
};

}  // namespace ulana::ui
