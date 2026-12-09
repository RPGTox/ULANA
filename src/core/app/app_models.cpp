// Models in the app: the catalog, the model jobs on their own worker, the exclusion
// of conversions and conversations, engines reloaded after an install, the start screen's answers.
#include "core/app/app.hpp"
#include "core/log/log.hpp"
#include "core/models/pocket_converter.hpp"
#include "core/models/qwen3_gguf_convert.hpp"
#include "core/text.hpp"

namespace ulana {

void App::start_models() {
  auto c = models::Catalog::load(platform_.fs, recipes_dir() / "catalog.json");
  if (!c) {
    log::warn("models", "{}", c.error());
    return;
  }
  model_catalog_ = std::move(*c);
  if (!platform_.downloader) return;
  PostToUi post = platform_.post ? platform_.post : (platform_.voice ? platform_.voice->post : PostToUi{});
  // The converters are OS-free core code; the platform (tests) may give others.
  std::map<models::Kind, models::IConverter*> converters = platform_.converters;
  pocket_converter_ = std::make_unique<models::PocketConverter>(platform_.fs, recipes_dir());
  converters.emplace(models::Kind::PocketConvert, pocket_converter_.get());
  qwen3_converter_ = std::make_unique<models::Qwen3Converter>(platform_.fs);
  converters.emplace(models::Kind::Qwen3Convert, qwen3_converter_.get());
  if (!platform_.jobs_inline) jobs_worker_ = std::make_unique<Worker>(platform_.voice ? platform_.voice->threads : nullptr);
  models::ModelJobs::Deps d{
      .fs = platform_.fs,
      .downloader = *platform_.downloader,
      .catalog = *model_catalog_,
      .models_dir = models_dir(),
      .clock = platform_.clock,
      .run = [this](std::function<void()> f) {
        if (jobs_worker_) jobs_worker_->post(std::move(f));
        else f();
      },
      .post = [post, inline_jobs = platform_.jobs_inline](std::function<void()> f) {
        if (inline_jobs || !post) f();
        else post(UiTask{std::move(f)});
      },
      .on_event = [this](const models::JobView& v) { on_model_job(v); },
      .converters = converters,
  };
  jobs_ = std::make_unique<models::ModelJobs>(std::move(d));
  jobs_->load_pending();
}

void App::on_model_job(const models::JobView& v) {
  const models::CatalogModel* m = model_catalog_ ? model_catalog_->find(v.model) : nullptr;
  if (v.state == models::JobState::Ready) {
    notify(Severity::info, "models", v.message);
    // Engines reload now, or when the running conversation ends (never in the middle of a reply).
    if (engine_ && engine_->snapshot()->running) rescan_pending_ = true;
    else reload_models();
    // A download undoes the matching "I don't want ..." of the start screen.
    if (m && app_settings_) {
      if (m->role == models::Role::SpeechRecognition) app_settings_->set("models_declined_stt", false);
      else app_settings_->set("models_declined_voices", false);
    }
  } else if (v.state == models::JobState::Failed) {
    notify(Severity::error, "models", v.message);
  }
  if (platform_.settings_window) platform_.settings_window->request_redraw();
}

void App::reload_models() {
  // The warnings and errors about voices listed in the settings window were about the models before this install.
  std::erase_if(window_notifications_, [](const Notification& n) {
    return n.severity != Severity::info && (n.source == "voices" || n.source == "models");
  });
  if (voice_) voice_->rescan_models();
  if (platform_.settings_window) platform_.settings_window->request_redraw();
}

bool App::model_installed(const models::CatalogModel& m) const {
  return models::installed(platform_.fs, models_dir(), m);
}

std::vector<models::RoleStatus> App::model_status() const {
  if (!model_catalog_) return {};
  // "Voice output" or "Speech input" off: that kind of model is not wanted either.
  const SettingsStore* g = game_settings_.get();
  const bool no_voices = app_settings_->get_bool("models_declined_voices") || (g && !g->get_bool("tts_enabled"));
  const bool no_stt = app_settings_->get_bool("models_declined_stt") || (g && !g->get_bool("stt_enabled"));
  return models::model_status(platform_.fs, models_dir(), *model_catalog_, no_voices, no_stt);
}

std::string App::start_model_job(models::JobRequest request) {
  if (!jobs_) return "Model downloads are not available in this build.";
  const bool running = engine_ && engine_->snapshot()->running;
  auto r = jobs_->start(std::move(request), running);
  if (!r) {
    notify(Severity::warning, "models", r.error());
    return r.error();
  }
  return {};
}

std::string App::resume_model_job(const std::string& job_id, std::optional<Secret> token) {
  if (!jobs_) return "Model downloads are not available in this build.";
  const bool running = engine_ && engine_->snapshot()->running;
  auto r = jobs_->resume(job_id, std::move(token), running);
  if (!r) {
    notify(Severity::warning, "models", r.error());
    return r.error();
  }
  return {};
}

bool App::start_screen_due() const {
  if (!model_catalog_ || models_reminded_) return false;
  for (const auto& s : model_status())
    if (s.missing && !s.declined) return true;
  return false;
}

void App::decline_models(bool voices, bool stt) {
  if (!app_settings_) return;
  app_settings_->set("models_declined_voices", voices);
  app_settings_->set("models_declined_stt", stt);
  if (voices || stt) log::info("models", "start screen: no voices = {}, no speech input = {}", voices, stt);
}

}  // namespace ulana
