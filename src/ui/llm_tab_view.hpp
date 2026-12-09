// LLM tab extras, one set per section: "Conversation LLM" and
// "Summary LLM" (two connections, possibly two providers). Each has its server
// presets, API key (stored in the secret store, never shown), connection test with its own result,
// and the model list from its server.
#pragma once

#include <string>

#include "core/app/app.hpp"

namespace ulana::ui {

class LlmTabView {
 public:
  explicit LlmTabView(App& app) : app_(app) {}
  void draw();                     // a note when the connection is not available in this build
  void draw_section(bool summary);  // under the section's heading, before its settings

 private:
  void draw_key(bool summary);
  bool last_test_summary_ = false;  // which section the shown test result belongs to
  App& app_;
  std::string key_input_;
  std::string summary_key_input_;
};

}  // namespace ulana::ui
