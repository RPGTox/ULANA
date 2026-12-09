// STT tab extras: mic tester with live level, draggable threshold,
// session state, "Hold to talk" button and the last recognised sentences.
#pragma once

#include "ui/models_view.hpp"
#include "core/app/app.hpp"

namespace ulana::ui {

class SttTabView {
 public:
  explicit SttTabView(App& app) : app_(app), models_(app) {}
  void draw();

 private:
  App& app_;
  bool holding_ = false;
  ModelsView models_;  // Speech recognition models
};

}  // namespace ulana::ui
