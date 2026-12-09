// Models list: one widget used by the start screen, the TTS tab and the STT
// tab. Per model: role, size, licence, "Recommended", state (missing, waiting, downloading %, converting, ready,
// failed) and its action. Every action opens the terms screen first; Pocket TTS adds the voice-cloning
// warning, the Hugging Face steps, the token and the languages.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/app/app.hpp"

namespace ulana::ui {

class ModelsView {
 public:
  explicit ModelsView(App& app) : app_(app) {}
  // `roles`: which roles to list; `only_missing`: hide roles that already have a model (start screen).
  void draw(const std::vector<models::Role>& roles, bool only_missing, const char* id);

 private:
  void draw_role(models::Role role);
  void draw_model(const models::CatalogModel& m);
  void draw_pocket_group(const std::vector<const models::CatalogModel*>& langs);
  void draw_job_state(const models::CatalogModel& m, bool& busy);
  void open_terms(const models::CatalogModel& m);
  void draw_terms();
  std::string terms_text(const std::string& licence);
  std::string size_text(const models::CatalogModel& m) const;

  App& app_;
  // Terms screen.
  bool terms_open_ = false;
  std::string terms_model_;        // model id, or "pocket_tts" for the languages group
  std::string terms_body_;
  std::set<std::string> languages_;
  bool int8_ = false;
  std::string token_;
  bool keep_token_ = false;
  bool use_saved_token_ = true;
  std::string terms_error_;
  std::map<std::string, std::pair<models::JobState, double>> state_since_;  // per model: job state and since when
};

}  // namespace ulana::ui
