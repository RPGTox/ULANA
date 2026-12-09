// Manual mode in the app: the participants panel opened by its hotkey while no game mod
// is connected, fed with the engine snapshot, posting the engine requests it produces; the played character is
// written back to the game's player_name setting; personal characters are saved.
#include "core/app/app.hpp"
#include "core/log/log.hpp"
#include "core/manual/personal_characters.hpp"
#include "core/text.hpp"

namespace ulana {

std::string App::conversation_start_block() const {
  if (conversion_running_ || (jobs_ && jobs_->converting())) return "A model conversion is running: wait for it or cancel it (TTS tab), then start the conversation.";
  if (!engine_) return "No conversation engine (no LLM client).";
  if (!game_settings_ || trim(game_settings_->get_string("llm_url")).empty())
    return "Set the Conversation LLM first (LLM tab).";
  if (llm_) {
    const auto& t = llm_->test_state();
    if (t.ok && !*t.ok) return "The LLM server does not answer (" + t.text + "). Check the LLM tab and that the server runs.";
  }
  return {};
}

void App::rebuild_name_index() {
  names_.reset();
  if (!engine_) return;
  names_ = manual::NameIndex::build(engine_->character_rows(), engine_->met_names());
}

manual::PanelContext App::panel_context() const {
  manual::PanelContext c;
  if (engine_) {
    const auto snap = engine_->snapshot();
    c.running = snap->running;
    c.participants = snap->participants;
    c.player = snap->player;
  }
  if (game_settings_) {
    c.player_setting = std::string(trim(game_settings_->get_string("player_name")));
    c.show_switching = game_settings_->get_bool("manual_show_switching");
    c.create_characters = game_settings_->get_bool("manual_create_characters");
  }
  c.start_block = conversation_start_block();
  c.names = names_ ? &*names_ : nullptr;
  c.voices = voice_choices();
  return c;
}

void App::set_participants_open(bool open) {
  if (open == panel_.is_open()) return;
  if (open) {
    // While a game mod is connected the panel acts on the game's conversation; it never starts one.
    if (game_mod_connected_ && !(engine_ && engine_->snapshot()->running)) {
      notify(Severity::info, "manual",
             "A game mod is connected: start the conversation in the game. While it runs, this panel adds or removes characters.");
      return;
    }
    rebuild_name_index();
    // The LLM server is checked once when the panel opens, unless a check already passed.
    if (llm_ && game_settings_ && !trim(game_settings_->get_string("llm_url")).empty()) {
      const auto& t = llm_->test_state();
      if (!t.running && !(t.ok && *t.ok)) llm_->test(*game_settings_);
    }
    panel_.open(panel_context());
  } else {
    panel_.close();
  }
  // Window-focus mode: the overlay takes the keyboard while the panel is open (like the history view).
  if (platform_.overlay && modes_.text_input == TextInputMode::WindowFocus) {
    if (open) platform_.overlay->request_focus();
    else platform_.overlay->release_focus();
  }
  update_overlay();
  publish_capture();
  update_game_input_policy();  // the game pauses while the panel is open
}

void App::apply_panel(const manual::PanelOutput& o) {
  if (o.player_name && game_settings_) {
    game_settings_->set("player_name", *o.player_name);
    if (engine_) engine_->refresh_settings();
    log::info("manual", "played character: {}", *o.player_name);
  }
  if (o.save && root_) {
    const auto file = root_->user_game_dir(active_game_) / "character_overrides" / "manual.csv";
    const auto r = manual::save_personal_character(platform_.fs, platform_.clock, file, *o.save);
    if (!r.message.empty()) notify(r.ok ? Severity::warning : Severity::error, "manual", r.message);
    if (r.ok) {
      log::info("manual", "personal character saved: {}", o.save->name);
      // Suggested at once, with its race, gender and voice (before, it was asked again until the panel reopened).
      rebuild_name_index();
    }
  }
  for (const auto& req : o.requests) {
    if (game_mod_connected_ && link_ && link_->connected()) {
      // Through the game link (same checks and results as the mod); the game's conversation is the only one.
      if (std::holds_alternative<engine::StartConversation>(req)) {
        notify(Severity::info, "manual", "A game mod is connected: the conversation starts in the game.");
        continue;
      }
      link_->local_request(req);
      continue;
    }
    if (engine_) engine_->post(req, true);
  }
  if (o.closed) {
    if (platform_.overlay && modes_.text_input == TextInputMode::WindowFocus) platform_.overlay->release_focus();
    publish_capture();
    update_game_input_policy();
  }
  if (o.changed || o.closed || !o.requests.empty()) update_overlay();
}

void App::sync_panel() {
  if (rescan_pending_ && engine_ && !engine_->snapshot()->running) {
    rescan_pending_ = false;
    reload_models();
  }
  if (!panel_.is_open()) return;
  // The game's conversation ended: no start from the panel while its mod is connected.
  if (game_mod_connected_ && engine_ && !engine_->snapshot()->running) {
    set_participants_open(false);
    return;
  }
  const bool was_running = panel_.mode() == manual::ManualPanel::Mode::Running;
  const auto out = panel_.sync(panel_context());
  // A conversation that ended adds the characters met to the suggestions.
  if (was_running && panel_.mode() == manual::ManualPanel::Mode::Start) rebuild_name_index();
  if (out.changed) update_overlay();
}

void App::set_game_mod_connected(bool connected) {
  if (connected == game_mod_connected_) return;
  game_mod_connected_ = connected;
  if (voice_) voice_->on_game_presence_changed();
  if (!connected) return;
  if (panel_.is_open()) set_participants_open(false);
  if (engine_ && engine_->snapshot()->running) {
    log::info("manual", "a game mod connected: the manual conversation ends");
    engine_->post(engine::EndConversation{"game mod connected"});
  }
}

void App::fill_panel_model(OverlayModel& m) const {
  if (!panel_.is_open()) return;
  m.participants = panel_.view(panel_context());
  m.participants.focus_mode = modes_.text_input == TextInputMode::WindowFocus;
  if (!m.style.participants.enabled) m.participants.open = false;
}

}  // namespace ulana
