// App: voices, microphone and audio devices. The services live in core/tts, core/stt and
// core/audio, owned by VoiceSystem; this file wires the VoiceSystem to the App (settings, tray,
// overlay, notifications).
#include "core/app/app.hpp"

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana {

void App::start_voice() {
  if (!platform_.voice) return;
  VoiceSystem::Context ctx{
      .fs = platform_.fs,
      .clock = platform_.clock,
      .root = *root_,
      .game = [this]() -> SettingsStore& { return *game_settings_; },
      .client = [this]() -> SettingsStore& { return *app_settings_; },
      .profile = [this]() -> const GameProfile& { return active_profile(); },
      .game_id = [this] { return active_game_; },
      .game_present = [this] { return (tracker_ && tracker_->window().has_value()) || game_mod_connected_; },
      .notify = [this](Severity s, std::string text) { notify(s, "voices", std::move(text)); },
      .changed =
          [this] {
            if (platform_.settings_window) platform_.settings_window->request_redraw();
            on_overlay_model_changed();
            schedule();
          },
  };
  ctx.player_line = [this](const std::string& text) { text_sink_->on_player_line(text); };
  ctx.open_mic_privacy = [this] { platform_.shell.open_mic_privacy_settings(); };
  ctx.mic_privacy_blocked = [this] { return platform_.shell.mic_blocked_by_privacy(); };
  ctx.mic_available_changed = [this](bool) { update_tray(); };
  voice_ = std::make_unique<VoiceSystem>(std::move(ctx), *platform_.voice);
  // "Voice my own lines": typed and recognised lines are spoken with the player's voice.
  default_sink_.set_voice([this](const std::string& text) {
    if (!voice_) return;
    CharacterVoiceFacts player;
    const std::string name(trim(game_settings().get_string("player_name")));
    player.name = name.empty() ? "Player" : name;
    voice_->speak_player_line(player, text);
  });
  voice_->start();
}

std::vector<std::string> App::voice_choices() const {
  return voice_ ? voice_->library().names() : std::vector<std::string>{};
}

std::vector<std::string> App::device_choices(std::string_view setting_id) const {
  if (!voice_) return {};
  if (setting_id == "audio_output_device") return voice_->output_devices();
  if (setting_id == "mic_device") return voice_->mic_devices();
  return {};
}

void App::request_redraw_soon() {
  if (!redraw_due_) {
    redraw_due_ = platform_.clock.now() + std::chrono::milliseconds(50);
    schedule();
  }
}

void App::toggle_mic() {
  if (!voice_) return;
  voice_->set_mic_enabled(!voice_->mic_enabled());
  notify(Severity::info, "voices", voice_->mic_enabled() ? "Microphone on." : "Microphone off.");
  update_tray();
}

// The conversation engine (needs an LLM client). Typed and recognised lines go to it.
void App::start_engine() {
  if (!platform_.llm) return;
  AppEngine::Context ctx{
      .fs = platform_.fs,
      .clock = platform_.clock,
      .root = *root_,
      .llm = *platform_.llm,
      .game = [this]() -> SettingsStore& { return *game_settings_; },
      .profile = [this]() -> const GameProfile& { return active_profile(); },
      .game_id = [this] { return active_game_; },
      .secrets = secrets_.get(),
      .voice = voice_.get(),
      .post = platform_.post ? platform_.post : (platform_.voice ? platform_.voice->post : PostToUi{}),
      .threads = platform_.voice ? platform_.voice->threads : nullptr,
      .notify = [this](Severity s, std::string text) { notify(s, "conversation", std::move(text)); },
      .changed =
          [this] {
            if (platform_.settings_window) platform_.settings_window->request_redraw();
            sync_panel();
            on_overlay_model_changed();
            update_game_input_policy();  // whole-turn / talking pause follows the status
            schedule();
          },
      .to_game = [this](const engine::GameCommand& c) { on_engine_game_command(c); },
      .on_ack = [this](const engine::Ack& a) { on_engine_ack(a); },
      .positions = &speaker_positions_,
  };
  ctx.threading = platform_.engine_threading;
  engine_ = std::make_unique<AppEngine>(std::move(ctx));
  if (voice_) voice_->set_line_listener([this](const LineEvent& e) {
    if (engine_) engine_->on_voice_line_event(e);
  });
  set_text_sink(engine_.get());
  engine_->start();
}

}  // namespace ulana
