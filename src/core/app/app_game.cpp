// App: the game mod connection. The transport (WebSocket on
// 127.0.0.1:47613..47617) carries whole messages; GameLink parses, validates and keeps the session; this file decides
// what a connection means for ULANA: the game's profile, the overlay on the game's window, the welcome, a lost game.
#include <algorithm>
#include <format>

#include "core/app/app.hpp"
#include "core/audio/lip_envelope.hpp"
#include "core/audio/wav.hpp"
#include "core/engine/actions.hpp"
#include "core/engine/context_filter.hpp"
#include "core/input/key_names.hpp"
#include "core/log/log.hpp"
#include "core/protocol/file_bridge.hpp"
#include "core/protocol/websocket.hpp"
#include "core/text.hpp"

namespace ulana {

void App::start_protocol() {
  IFileSystem& fs = platform_.fs;
  const auto dir = root_->root() / "protocol" / "schemas";
  if (auto s = protocol::SchemaSet::load(fs, dir)) {
    schemas_ = std::make_unique<protocol::SchemaSet>(std::move(*s));
  } else {
    log::warn("protocol", "{} Game mods cannot connect.", s.error());
    if (!test_transport_ && !platform_.network) return;
  }
  protocol_log_ = std::make_unique<protocol::ProtocolLog>(fs, platform_.clock, root_->logs_dir());
  if (test_transport_) {
    transport_ = std::move(test_transport_);
  } else if (platform_.network) {
    PostToUi post = platform_.post ? platform_.post : (platform_.voice ? platform_.voice->post : PostToUi{});
    const auto to_ui = [post](std::function<void()> f) { post(UiTask{std::move(f)}); };
    const int port = static_cast<int>(app_settings_->get_int("protocol_port"));
    std::vector<std::unique_ptr<protocol::ITransport>> all;
    all.push_back(std::make_unique<protocol::WebSocketTransport>(*platform_.network, to_ui, port));
    // A file bridge per game profile that declares a transport folder (sandboxed games).
    for (const auto& p : profiles_.all())
      for (const auto& t : p.transport_folders)
        all.push_back(std::make_unique<protocol::FileBridgeTransport>(fs, platform_.clock, platform_.network, to_ui, t / "ulana"));
    if (all.size() == 1) transport_ = std::move(all.front());
    else transport_ = std::make_unique<protocol::MultiTransport>(std::move(all));
  } else {
    return;
  }
  link_ = std::make_unique<protocol::GameLink>(protocol::GameLink::Deps{
      .clock = platform_.clock,
      .schemas = schemas_.get(),
      .transport = *transport_,
      .log = protocol_log_.get(),
      .accept = [this](const protocol::Hello& h, std::string* reason, std::string* detail) { return on_game_hello(h, reason, detail); },
      .to_engine =
          [this](engine::Request r) {
            if (engine_) engine_->post_with_id(std::move(r.id), std::move(r.body));
          },
      .to_app = [this](const std::string& type, const nlohmann::json& data) { on_game_message(type, data); },
      .lost = [this](const std::string& reason, bool goodbye) { on_game_lost(reason, goodbye); },
      .notify = [this](Severity s, std::string text) { notify(s, "game", std::move(text)); },
  });
  std::string error;
  if (!transport_->start(&error)) {
    notify(Severity::error, "game", "Game mods cannot connect: " + error + ".");
    log::error("protocol", "transport not started: {}", error);
    return;
  }
  log::info("protocol", "game mods connect through {}", transport_->describe());
}

std::optional<nlohmann::json> App::on_game_hello(const protocol::Hello& h, std::string* reason, std::string* detail) {
  // The game id selects the installed profile; without one, Generic, and the user is told.
  std::string id = h.game_id;
  if (!profiles_.find(id)) {
    notify(Severity::warning, "game",
           "No game profile for \"" + h.game_id + "\": Generic is used. Make one with \"New game\" or import one shared with the mod.");
    id = "generic";
  }
  // A manual conversation ends (saved) when a game mod connects.
  set_game_mod_connected(true);
  if (id != active_game_ && !switch_game(id)) {
    *reason = "invalid";
    *detail = "ULANA could not load the game profile " + id + ".";
    return std::nullopt;
  }
  if (tracker_ && h.process_id > 0) apply_target_events(tracker_->attach_process(static_cast<std::uint32_t>(h.process_id)));
  save_mod_capabilities(h);
  start_game_output(h);
  speaker_positions_.clear();
  if (h.capabilities.contains("positions") && h.capabilities["positions"].is_object())
    speaker_positions_.set_reference(h.capabilities["positions"].value("reference", std::string("player")) == "camera"
                                         ? SpeakerPositions::Reference::Camera
                                         : SpeakerPositions::Reference::Player);
  if (engine_) {
    AppEngine::GameFeatures f;
    f.context = h.has("context");
    if (h.capabilities.contains("context")) f.context_capability = h.capabilities["context"];
    if (h.capabilities.contains("actions") && h.capabilities["actions"].is_array())
      for (const auto& a : h.capabilities["actions"])
        if (a.is_string()) f.actions.push_back(a.get<std::string>());
    if (h.capabilities.contains("events"))
      for (const auto& e : parse_mod_events(h.capabilities["events"]))
        if (e.react) f.react_defaults.push_back(e.kind);
    engine_->set_game_features(f);
  }
  notify(Severity::info, "game", game_label(active_game_) + " mod " + h.mod_version + " connected.");
  update_tray();
  if (platform_.settings_window) platform_.settings_window->request_redraw();
  return game_welcome(h);
}

nlohmann::json App::game_welcome(const protocol::Hello& h) {
  nlohmann::json w;
  w["ulana_version"] = ULANA_VERSION;
  // Actions: enabled in the Actions tab and supported by the mod.
  nlohmann::json enabled = nlohmann::json::array();
  if (h.capabilities.contains("actions") && h.capabilities["actions"].is_array()) {
    const std::string active = game_settings_->get_string("active_actions");
    for (const auto& a : h.capabilities["actions"])
      if (a.is_string() && engine::action_active(active, a.get<std::string>())) enabled.push_back(a);
  }
  w["enabled_actions"] = enabled;
  w["tracked_events"] = tracked_events_json(h.capabilities);
  w["pause_policy"] = "while_typing";
  w["game_subtitles"] = game_settings_->get_string("game_subtitles");
  w["mod_settings"] = mod_settings_json();
  // Only to a mod that forwards external mods' events.
  if (h.has("external_events")) w["external_events"] = game_settings_->get_bool("external_events");
  // Only to a mod that declared character context keys.
  if (auto cc = character_context_json(h.capabilities); !cc.is_null()) w["character_context"] = std::move(cc);
  // Only to a mod that declared world context keys.
  if (auto wc = world_context_json(h.capabilities); !wc.is_null()) w["world_context"] = std::move(wc);
  // A player-character switch applies once it has stayed the same this long (the mod's participant list follows it).
  w["switch_debounce_s"] = game_settings_->get_float("switch_debounce_s");
  w["block_keys"] = true;
  w["poll_ms"] = {{"active", 50}, {"idle", 500}};
  w["batch_ms"] = 100;
  if (link_) w["line_limits"] = {{"max_chars", link_->limits.max_chars}};
  return w;
}

void App::on_game_lost(const std::string& reason, bool goodbye) {
  set_game_mod_connected(false);
  reset_game_input_policy();
  stop_game_output();
  if (voice_) voice_->queue().set_game_paused(false);  // a pause reported by the lost game is over
  speaker_positions_.clear();
  if (engine_) engine_->set_game_features(std::nullopt);
  if (engine_) {
    if (goodbye) engine_->post(engine::EndConversation{reason, true});
    else engine_->post(engine::GameLost{reason});
  }
  notify(goodbye ? Severity::info : Severity::warning, "game",
         goodbye ? "The game mod disconnected" + (reason.empty() ? std::string(".") : ": " + reason + ".")
                 : "The game mod was lost: " + reason);
  update_tray();
  if (platform_.settings_window) platform_.settings_window->request_redraw();
}

void App::on_game_message(const std::string& type, const nlohmann::json& data) {
  if (type == "input_state") {
    // While input is not allowed the box closes keeping its text and the mic stops; it comes back.
    const bool allowed = data.value("allowed", true);
    const std::string reason = data.value("reason", std::string());
    textbox_.set_input_allowed(allowed, reason);
    if (!allowed) {
      if (textbox_.is_open()) {
        input_suspended_by_game_ = true;
        apply_textbox(textbox_.suspend());
      }
      if (voice_) voice_->cancel_listening();
      // No notice here: the player is told only when they press an input key meanwhile (text box, Talk).
    } else if (input_suspended_by_game_) {
      input_suspended_by_game_ = false;
      apply_textbox(textbox_.open(textbox_.kept_event_mode(), modes_.text_input));
    }
    update_game_input_policy();
    publish_capture();  // the keyboard hook lets every key reach the game while input is not allowed
    return;
  }
  if (type == "game_paused") {
    // The game's time stops (a menu, the console...), maybe for long: the voice lines wait for it, the one
    // ULANA plays is held where it is, and the timers of a line the game plays stop (the game's voice pauses too).
    if (voice_) voice_->queue().set_game_paused(data.value("paused", false));
    return;
  }
  if (type == "display_mode") {
    // One notice per game session.
    if (data.value("exclusive_fullscreen", false) && link_ && fullscreen_noticed_session_ != link_->session()) {
      fullscreen_noticed_session_ = link_->session();
      notify(Severity::warning, "game",
             "The game runs in exclusive fullscreen: ULANA's overlay cannot show over it. Use windowed or borderless mode.");
    }
    return;
  }
  if (type == "positions") {
    on_game_positions(data);
    return;
  }
  if (type == "line_started" || type == "line_finished" || type == "lip_ready") {
    // The game's answers about a line it plays or makes lip data for.
    if (!voice_ || !engine_ || !voice_->queue().external()) return;
    const auto a = type == "lip_ready" ? PlaybackQueue::GameAnswer::LipReady
                   : type == "line_started" ? PlaybackQueue::GameAnswer::Started
                                             : PlaybackQueue::GameAnswer::Finished;
    for (const auto q : engine_->queue_ids_of(data.value("line_id", std::uint64_t{0}))) voice_->queue().game_answer(q, a);
    return;
  }
  if (type == "set_spatial_reference") {
    speaker_positions_.set_reference(data.value("reference", std::string("player")) == "camera" ? SpeakerPositions::Reference::Camera
                                                                                              : SpeakerPositions::Reference::Player);
    if (engine_) engine_->refresh_positions();
    return;
  }
  if (type == "nearby_npcs") {
    // For radiant conversations. ULANA does not ask for these reports yet: accepted, ignored.
    log::debug("protocol", "nearby_npcs report ignored ({} characters): radiant conversations come later",
               data.contains("characters") && data["characters"].is_array() ? data["characters"].size() : 0);
    return;
  }
  log::debug("protocol", "game message {} handled by the app", type);
}

namespace {
std::optional<SpeakerPosition> position_from(const nlohmann::json& d, const char* key) {
  if (!d.contains(key) || !d[key].is_object()) return std::nullopt;
  const auto& p = d[key];
  return SpeakerPosition{p.value("x", 0.0f), p.value("y", 0.0f), p.value("z", 0.0f)};
}
}  // namespace

void App::on_game_positions(const nlohmann::json& data) {
  // Voices move; distances (player space only, never the camera) feed near / far.
  if (data.contains("reference") && data["reference"].is_string())
    speaker_positions_.set_reference(data["reference"] == "camera" ? SpeakerPositions::Reference::Camera
                                                                   : SpeakerPositions::Reference::Player);
  engine::CharactersUpdate distances;
  if (data.contains("entries") && data["entries"].is_array()) {
    for (const auto& e : data["entries"]) {
      const std::string who = e.value("who", std::string());
      if (who.empty()) continue;
      speaker_positions_.update(who, position_from(e, "player"), position_from(e, "camera"));
      std::optional<double> d;
      if (e.contains("distance_m") && e["distance_m"].is_number()) d = e["distance_m"].get<double>();
      else d = speaker_positions_.distance(who);
      if (!d) continue;
      engine::CharacterFacts f;
      f.name = who;
      f.unique_id = who;
      f.distance_m = d;
      distances.characters.push_back(std::move(f));
    }
  }
  if (engine_) {
    engine_->refresh_positions();
    if (!distances.characters.empty()) engine_->post(std::move(distances));
  }
}

nlohmann::json App::tracked_events_json(const nlohmann::json& caps) const {
  // One switch per event kind the mod declared; "all" or the kinds that are on.
  nlohmann::json out = nlohmann::json::object();
  if (!game_settings_) return out;
  if (!caps.contains("events")) return out;
  const std::string on = game_settings_->get_string("tracked_events");
  for (const auto& e : parse_mod_events(caps["events"])) out[e.kind] = engine::action_active(on, e.kind);
  return out;
}

nlohmann::json App::character_context_json(const nlohmann::json& caps) const {
  const auto keys = parse_mod_context_keys(caps);
  if (keys.empty() || !game_settings_) return nullptr;
  const auto off_player = engine::key_list(game_settings_->get_string("context_off_player"));
  const auto off_npcs = engine::key_list(game_settings_->get_string("context_off_npcs"));
  nlohmann::json player = nlohmann::json::object(), npcs = nlohmann::json::object();
  for (const auto& k : keys) {
    player[k.key] = !off_player.contains(k.key);
    npcs[k.key] = !off_npcs.contains(k.key);
  }
  return {{"player", std::move(player)}, {"npcs", std::move(npcs)}};
}

nlohmann::json App::world_context_json(const nlohmann::json& caps) const {
  const auto keys = parse_mod_world_context_keys(caps);
  if (keys.empty() || !game_settings_) return nullptr;
  const auto off = engine::key_list(game_settings_->get_string("context_off_world"));
  nlohmann::json out = nlohmann::json::object();
  for (const auto& k : keys) out[k.key] = !off.contains(k.key);
  return out;
}

void App::send_game_settings_changed(std::string_view id) {
  if (!link_ || !link_->connected() || !game_settings_) return;
  nlohmann::json d = nlohmann::json::object();
  if (id == "tracked_events") d["tracked_events"] = tracked_events_json(link_->hello().capabilities);
  else if (id == "active_actions") d["enabled_actions"] = game_welcome(link_->hello())["enabled_actions"];
  else if (id == "game_subtitles" && catalog_.find("game_subtitles")) d["game_subtitles"] = game_settings_->get_string("game_subtitles");
  else if (id.starts_with("mod.")) d["mod_settings"] = mod_settings_json();
  else if (id == "switch_debounce_s") d["switch_debounce_s"] = game_settings_->get_float("switch_debounce_s");
  else if (id == "external_events" && link_->hello().has("external_events"))
    d["external_events"] = game_settings_->get_bool("external_events");
  else if (id == "context_off_player" || id == "context_off_npcs") {
    auto cc = character_context_json(link_->hello().capabilities);
    if (cc.is_null()) return;
    d["character_context"] = std::move(cc);
  }
  else if (id == "context_off_world") {
    auto wc = world_context_json(link_->hello().capabilities);
    if (wc.is_null()) return;
    d["world_context"] = std::move(wc);
  }
  else return;
  link_->send("settings_changed", std::move(d));
}

nlohmann::json App::mod_value(const ModSetting& s) const {
  if (game_settings_)
    if (auto text = game_settings_->extra("GameMod", "mod." + s.id))
      if (auto v = mod_value_from_text(s, *text)) return *v;
  return s.default_value;
}

bool App::set_mod_value(const ModSetting& s, const nlohmann::json& v) {
  if (!game_settings_) return false;
  const std::string text = mod_value_text(v);
  if (!mod_value_from_text(s, text)) return false;
  game_settings_->set_extra("GameMod", "mod." + s.id, text);
  return true;
}

bool App::set_mod_key(const ModSetting& s, const std::string& text) {
  const std::string action = "mod:" + s.id;
  const auto refuse = [&](std::string why) {
    record_error_ = std::move(why);
    record_error_action_ = action;
    notify(Severity::warning, "input", record_error_);
    return false;
  };
  const auto mine = parse_binding(text);
  if (s.type != ModSetting::Type::Key || !mine) return refuse("Not a valid key: " + text);
  if (!mine->code.empty()) {
    const std::string want = format_binding(*mine);
    // ULANA's own hotkeys (a key the profile leaves to the mod is not ULANA's).
    for (const auto& b : current_bindings()) {
      if (b.left_to_mod || b.code.empty()) continue;
      ParsedBinding p;
      p.code = b.code;
      p.ctrl = b.ctrl;
      p.shift = b.shift;
      p.alt = b.alt;
      p.altgr = b.altgr;
      if (format_binding(p) == want) return refuse("That key is already used by \"" + action_name(b.action) + "\".");
    }
    // The mod's other keys.
    for (const auto& o : mod_settings()) {
      if (o.id == s.id || o.type != ModSetting::Type::Key) continue;
      const nlohmann::json v = mod_value(o);
      const auto theirs = v.is_string() ? parse_binding(v.get<std::string>()) : std::nullopt;
      if (theirs && format_binding(*theirs) == want) return refuse("That key is already used by \"" + o.label + "\".");
    }
  }
  record_error_.clear();
  record_error_action_.clear();
  return set_mod_value(s, format_binding(*mine));
}

bool App::browse_mod_path(const ModSetting& s) {
  std::optional<std::filesystem::path> p;
  if (s.type == ModSetting::Type::Folder) p = platform_.shell.pick_folder(s.label);
  else if (s.type == ModSetting::Type::File)
    p = platform_.shell.pick_file(s.label, s.pattern.empty() ? std::string("Files") : s.label,
                                  s.pattern.empty() ? std::string("*.*") : s.pattern);
  if (!p) return false;
  return set_mod_value(s, to_utf8(*p));
}

void App::reset_mod_value(const ModSetting& s) {
  if (game_settings_) game_settings_->reset_extra("GameMod", "mod." + s.id);
}

nlohmann::json App::mod_settings_json() const {
  nlohmann::json out = nlohmann::json::object();
  for (const auto& s : mod_settings()) out[s.id] = mod_value(s);
  return out;
}

const nlohmann::json& App::mod_capabilities() const {
  if (mod_capabilities_cache_ && mod_capabilities_cache_->first == active_game_) return mod_capabilities_cache_->second;
  nlohmann::json caps = nlohmann::json::object();
  if (auto text = platform_.fs.read_text(root_->user_game_dir(active_game_) / "mod_capabilities.json")) {
    auto j = nlohmann::json::parse(*text, nullptr, false);
    if (j.is_object() && j.contains("capabilities") && j["capabilities"].is_object()) caps = j["capabilities"];
  }
  mod_capabilities_cache_ = std::make_pair(active_game_, std::move(caps));
  return mod_capabilities_cache_->second;
}

std::vector<ModEvent> App::mod_events() const {
  const auto& caps = mod_capabilities();
  if (!caps.contains("events")) return {};
  return parse_mod_events(caps["events"]);
}

std::vector<ModContextKey> App::mod_context_keys() const { return parse_mod_context_keys(mod_capabilities()); }

std::vector<ModContextKey> App::mod_world_context_keys() const { return parse_mod_world_context_keys(mod_capabilities()); }

bool App::mod_forwards_external_events() const {
  const auto& caps = mod_capabilities();
  return caps.contains("external_events") && caps["external_events"].is_boolean() && caps["external_events"].get<bool>();
}

void App::save_mod_capabilities(const protocol::Hello& h) {
  // Remembered so the Game Mod tab shows the mod's events and settings while the game is not running.
  nlohmann::json j{{"mod_version", h.mod_version}, {"capabilities", h.capabilities}};
  mod_capabilities_cache_.reset();
  const auto path = root_->user_game_dir(active_game_) / "mod_capabilities.json";
  (void)platform_.fs.create_directories(path.parent_path(), "protocol");
  if (auto r = platform_.fs.write_atomic(path, j.dump(2) + '\n', "protocol"); !r)
    log::warn("protocol", "{} not written: {}", path.generic_string(), r.error().detail);
}

void App::update_game_input_policy() {
  if (!link_ || !link_->connected()) return;
  const auto& h = link_->hello();
  const bool typing = textbox_.is_open();
  // The overlay's own windows take the player's attention like the text box: the game waits while one is open.
  std::string reason;
  if (typing) reason = "typing";
  else if (panel_.is_open()) reason = "participants";
  else if (history_.is_open()) reason = "history";
  const bool pause = !reason.empty() && h.has("pause");
  if (pause != game_paused_) {
    game_paused_ = pause;
    game_pause_reason_ = pause ? reason : game_pause_reason_;
    link_->send("pause", {{"on", pause}, {"reason", pause ? reason : game_pause_reason_}}, {}, true);
  }
  const bool block = typing && h.has("block_keys");
  if (block != game_keys_blocked_) {
    game_keys_blocked_ = block;
    link_->send("block_keys", {{"on", block}, {"reason", "typing"}, {"except", nlohmann::json::array()}}, {}, true);
  }
}

void App::reset_game_input_policy() {
  // Never leave the game paused or blocked by ULANA.
  if (link_ && link_->connected()) {
    if (game_paused_) link_->send("pause", {{"on", false}, {"reason", game_pause_reason_}}, {}, true);
    if (game_keys_blocked_) link_->send("block_keys", {{"on", false}, {"reason", "typing"}}, {}, true);
  }
  game_paused_ = false;
  game_keys_blocked_ = false;
  input_suspended_by_game_ = false;
  textbox_.set_input_allowed(true);
}

void App::on_engine_game_command(const engine::GameCommand& c) {
  if (!link_) return;
  // The conversation ended (or failed): pause and key blocking are undone before the game hears it.
  if (c.type == "conversation_ended") reset_game_input_policy();
  if (c.type == "npc_line") {
    auto j = nlohmann::json::parse(c.json, nullptr, false);
    if (j.is_object()) {
      on_engine_npc_line(j);
      link_->from_engine(engine::GameCommand{c.type, j.dump()});
      return;
    }
  }
  if (c.type == "player_line" && engine_ && voice_ && voice_->queue().external()) {
    // The game takes the audio: the player's line is voiced now and goes to the game with its clip when
    // the clip starts (in the queue's order); not voiced, it goes at once, as text.
    auto j = nlohmann::json::parse(c.json, nullptr, false);
    if (j.is_object() && j.contains("line_id") && j.contains("text")) {
      const auto ids = engine_->voice_player_line_for_game(j["line_id"].get<std::uint64_t>(), j["text"].get<std::string>(),
                                                           j.value("speaker", std::string("Player")));
      if (!ids.empty()) {
        pending_player_lines_[ids.front()] = std::move(j);
        return;
      }
    }
  }
  link_->from_engine(c);
  // A text box, participants panel or history view still open after the end pauses the game again, as a new pause.
  if (c.type == "conversation_ended") update_game_input_policy();
}

bool App::notify_game(const Notification& n) {
  if (!link_ || !link_->connected() || !game_settings_ || !link_->hello().has("notifications")) return false;
  const std::string& mode = game_settings_->get_string("game_notifications");
  if (mode == "overlay_only") return false;
  const char* sev = n.severity == Severity::error ? "error" : n.severity == Severity::warning ? "warning" : "info";
  link_->send("notification", {{"severity", sev}, {"text", n.display_text()}});
  return mode == "game_only";
}

bool App::game_shows_subtitles_only() const {
  if (!link_ || !link_->connected() || !game_settings_) return false;
  return link_->hello().has("subtitles") && game_settings_->get_string("game_subtitles") == "game_only";
}

namespace {
std::vector<std::string> lip_formats(const protocol::Hello& h) {
  std::vector<std::string> out;
  const auto& caps = h.capabilities;
  if (caps.contains("lipsync") && caps["lipsync"].is_object() && caps["lipsync"].contains("formats") && caps["lipsync"]["formats"].is_array())
    for (const auto& f : caps["lipsync"]["formats"])
      if (f.is_string()) out.push_back(f.get<std::string>());
  return out;
}
bool has_format(const std::vector<std::string>& v, std::string_view f) { return std::find(v.begin(), v.end(), f) != v.end(); }
}  // namespace

void App::start_game_output(const protocol::Hello& h) {
  stop_game_output();
  if (!voice_) return;
  const auto formats = lip_formats(h);
  const bool plays = h.has("plays_audio");
  if (!plays && formats.empty()) return;
  const bool want_audio = plays || has_format(formats, "audio");
  const bool want_envelope = has_format(formats, "envelope");
  const bool want_phonemes = has_format(formats, "phonemes");
  // A mod that declared prepare_ms answers lip_ready itself (after making its lip data from the audio or the
  // .ulana.ls). Without it, a "phonemes" line waits for its own file, at most kPhonemesWait:
  // ULANA marks it lip ready as soon as the file (or why there is none) is known, ~5 ms per second of speech.
  const bool mod_prepares = (has_format(formats, "audio") || want_phonemes) && h.capabilities["lipsync"].contains("prepare_ms");
  constexpr std::chrono::milliseconds kPhonemesWait{250};
  if (want_phonemes) {
    phonemes_ = std::make_unique<GamePhonemes>(GamePhonemes::Deps{
        .fs = platform_.fs,
        .service = [this] { return voice_ ? voice_->lipsync() : nullptr; },
        .line_id = [this](std::uint64_t q) { return engine_ ? engine_->engine_line_of(q) : std::nullopt; },
        .send = [this](const nlohmann::json& d) {
          if (link_) link_->send("line_phonemes", d);
        },
        .no_model = [this](const LanguageCode& lang) {
          notify(Severity::info, "lipsync",
                 std::format("No phoneme timings for {} lines: the game's lip sync uses its other data.", language_name(lang)));
        },
        .ready = [this, mod_prepares](std::uint64_t q) {
          if (mod_prepares || !voice_) return;
          // Deferred: it may come from inside the queue's clip_ready.
          auto answer = [this, q] {
            if (voice_ && phonemes_) voice_->queue().game_answer(q, PlaybackQueue::GameAnswer::LipReady);
          };
          if (platform_.post) platform_.post(UiTask{answer});
          else answer();
        }});
    if (auto* ls = voice_->lipsync()) ls->warm_up(voice_->tts().state().language);  // the first line does not wait for the model
  }
  // The clips go to a staging folder: ULANA's own (the mod copies them where the game needs them).
  const auto folder = root_->temp_dir() / "game_audio";
  (void)platform_.fs.create_directories(folder, "protocol");
  ExternalPlayback e;
  e.plays_audio = plays;
  // A mod converting .ulana.ls files to its game's lip files needs the same preparation time.
  if (mod_prepares) e.prepare = std::chrono::milliseconds(h.capabilities["lipsync"].value("prepare_ms", 0));
  else if (want_phonemes) e.prepare = kPhonemesWait;
  e.clip_ready = [this, folder, want_audio, want_envelope, want_phonemes, formats](const VoiceLine& l,
                                                                                const std::shared_ptr<const AudioBuffer>& a) {
    if (!a) return;
    GameClip clip;
    if (want_audio) {
      const auto path = folder / ("line_" + std::to_string(l.id) + ".wav");
      if (auto r = platform_.fs.write_atomic(path, encode_wav_pcm16(*a), "protocol"); r) clip.path = path.generic_string();
      else log::warn("protocol", "clip {} not written: {}", path.generic_string(), r.error().detail);
    }
    if (want_envelope) clip.envelope = lip_envelope(*a);
    clip.duration_s = a->duration_s();
    const bool wav_written = !clip.path.empty();
    game_clips_[l.id] = clip;
    if (want_phonemes && phonemes_)
      phonemes_->clip_ready(l, a, folder, wav_written ? "line_" + std::to_string(l.id) + ".wav" : std::string());
    // Lip sync from audio gets the file as soon as it is complete, before the line's turn.
    if (has_format(formats, "audio") && !clip.path.empty() && link_ && engine_)
      if (auto line = engine_->engine_line_of(l.id)) link_->send("line_audio", {{"line_id", *line}, {"audio", clip.path}});
  };
  e.starting = [this, plays, formats](const VoiceLine& l, SteadyTime) {
    if (phonemes_) phonemes_->turn(l.id);  // No file yet at the line's turn -> "late"
    if (const auto p = pending_player_lines_.find(l.id); p != pending_player_lines_.end()) {
      // The player's voiced line goes to the game as it starts, with its clip and lip data.
      nlohmann::json j = std::move(p->second);
      pending_player_lines_.erase(p);
      add_game_clip(l.id, j);
      if (link_) link_->from_engine(engine::GameCommand{"player_line", j.dump()});
    }
    // When ULANA plays, the game gets the start time for its lip sync.
    if (plays || formats.empty() || !link_ || !engine_) return;
    if (auto line = engine_->engine_line_of(l.id))
      link_->send("line_start", {{"line_id", *line},
                                 {"start_time", std::chrono::duration_cast<std::chrono::milliseconds>(
                                                    platform_.clock.wall_now().time_since_epoch()).count()}},
                  {}, true);
  };
  e.done = [this](std::uint64_t id) {
    if (const auto p = pending_player_lines_.find(id); p != pending_player_lines_.end()) {
      // The player's line was never voiced (stopped, or the voice failed): the game still gets its text.
      if (link_) link_->from_engine(engine::GameCommand{"player_line", p->second.dump()});
      pending_player_lines_.erase(p);
    }
    const auto it = game_clips_.find(id);
    if (it == game_clips_.end()) return;
    if (!it->second.path.empty()) (void)platform_.fs.remove(std::filesystem::path(it->second.path), "protocol");
    // The line is over or dropped: its job is cancelled, its .ulana.ls goes with the wav.
    if (phonemes_) phonemes_->done(id);
    game_clips_.erase(it);
  };
  voice_->queue().set_external(std::move(e));
  voice_->set_whole_lines(true);
}

void App::stop_game_output() {
  if (!voice_) return;
  voice_->queue().set_external(std::nullopt);
  voice_->set_whole_lines(false);
  phonemes_.reset();  // Jobs cancelled, .ulana.ls files removed
  for (const auto& [id, clip] : game_clips_)
    if (!clip.path.empty()) (void)platform_.fs.remove(std::filesystem::path(clip.path), "protocol");
  game_clips_.clear();
  pending_player_lines_.clear();
}

void App::add_game_clip(std::uint64_t queue_id, nlohmann::json& j) const {
  const auto it = game_clips_.find(queue_id);
  if (it == game_clips_.end()) return;
  if (!it->second.path.empty()) j["audio"] = it->second.path;
  if (!it->second.envelope.empty()) j["envelope"] = {{"rate_hz", kLipEnvelopeRateHz}, {"values", it->second.envelope}};
  // The file, or why there is none (never another line's file).
  if (phonemes_)
    if (auto f = phonemes_->field(queue_id)) j["phonemes"] = std::move(*f);
  if (it->second.duration_s > 0 && !j.contains("duration_s")) j["duration_s"] = it->second.duration_s;
}

void App::on_engine_npc_line(nlohmann::json& j) {
  // The clip and the lip data of the line, when the game takes them.
  if (!engine_ || !j.contains("line_id")) return;
  for (const auto q : engine_->queue_ids_of(j["line_id"].get<std::uint64_t>())) {
    if (!game_clips_.count(q)) continue;
    add_game_clip(q, j);
    break;
  }
}

void App::on_engine_ack(const engine::Ack& a) {
  if (a.id.rfind("local_", 0) == 0) {
    // The panel's request was refused or ignored: the same reasons a mod gets, shown to the user.
    if (a.done && a.items.empty()) return;
    std::string text = a.done ? std::string() : a.why;
    for (const auto& it : a.items)
      if (it.code != std::string(engine::codes::kDone) && !it.detail.empty() && text.find(it.detail) == std::string::npos)
        text += (text.empty() ? "" : " ") + it.detail;
    if (!text.empty()) notify(Severity::info, "manual", text);
    return;
  }
  if (link_) link_->ack(a);
}

std::string App::game_mod_status() const {
  if (!link_ || !link_->connected()) return {};
  return link_->hello().game_id + " mod " + link_->hello().mod_version + " connected";
}

}  // namespace ulana
