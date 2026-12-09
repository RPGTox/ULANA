// App: OS-free wiring of ULANA. Owns the stores, profiles,
// notifications and the per-story controllers; reacts to UiMessages and timer ticks on the UI
// thread. Platform objects are injected, so the whole app runs in unit tests with fakes.
#pragma once

#include <filesystem>
#include <memory>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "core/app/app_engine.hpp"
#include "core/app/game_phonemes.hpp"
#include "core/app/llm_service.hpp"
#include "core/app/messages.hpp"
#include "core/app/voice_system.hpp"
#include "core/llm/llm_client.hpp"
#include "core/manual/manual_panel.hpp"
#include "core/models/model_jobs.hpp"
#include "core/models/model_status.hpp"
#include "core/clock.hpp"
#include "core/config/catalog.hpp"
#include "core/config/secret_store.hpp"
#include "core/config/settings_store.hpp"
#include "core/fs/fs.hpp"
#include "core/games/profile_archive.hpp"
#include "core/games/profile_import.hpp"
#include "core/games/profile_registry.hpp"
#include "core/input/keyboard.hpp"
#include "core/input/notify_text_sink.hpp"
#include "core/input/text_box_controller.hpp"
#include "core/notify/notification_center.hpp"
#include "core/overlay/history_panel.hpp"
#include "core/paths.hpp"
#include "core/platform/capabilities.hpp"
#include "core/platform/overlay.hpp"
#include "core/platform/services.hpp"
#include "core/target/target_tracker.hpp"
#include "core/target/window.hpp"
#include "core/config/ini_codec.hpp"
#include "core/games/new_game.hpp"
#include "core/platform/network.hpp"
#include "core/protocol/game_link.hpp"

namespace ulana {

struct AppPlatform {
  IFileSystem& fs;
  const IClock& clock;
  PlatformCapabilities caps;
  IShell& shell;
  IWakeTimer& timer;
  ITray* tray = nullptr;
  ISettingsWindow* settings_window = nullptr;
  IOverlay* overlay = nullptr;
  IWindowSystem* windows = nullptr;
  IKeyboardSource* keyboard = nullptr;
  EnvLookup env;
  // Engines and audio devices (null = no voices, e.g. in tests); worker results come back
  // through `post` (the UI queue).
  VoicePlatform* voice = nullptr;
  // The LLM client (null = no LLM, e.g. in tests) and the UI queue for any worker result.
  llm::ILlmClient* llm = nullptr;
  PostToUi post;
  // Model downloads (null = none, e.g. tests without network) and the converters by kind.
  models::IDownloader* downloader = nullptr;
  std::map<models::Kind, models::IConverter*> converters;
  // Tests: model jobs run at once on the caller's thread.
  bool jobs_inline = false;
  // Loopback sockets and folder watching for the game protocol (null = no game mod connection, e.g. tests).
  INetwork* network = nullptr;
  // Tests: the conversation engine runs on the caller's thread (conversation()->run_engine_until_idle()).
  engine::Engine::Threading engine_threading = engine::Engine::Threading::OwnThread;
};

class App {
 public:
  explicit App(AppPlatform platform, const Catalog& catalog = ulana_catalog());
  ~App();

  struct StartResult {
    bool ok = false;
    int exit_code = 0;
  };
  StartResult start(const std::filesystem::path& exe_dir);

  void handle(const UiMessage& message);
  void tick();
  // Flushes settings and releases everything. Idempotent.
  void shutdown();

  // --- state for the views ---
  const Root& root() const { return *root_; }
  const Catalog& catalog() const { return catalog_; }
  SettingsStore& app_settings() { return *app_settings_; }
  SettingsStore& game_settings() { return *game_settings_; }
  const ProfileRegistry& profiles() const { return profiles_; }
  NotificationCenter& notifications() { return notifications_; }
  const std::string& active_game() const { return active_game_; }
  const GameProfile& active_profile() const;
  const EffectiveModes& modes() const { return modes_; }
  const PlatformCapabilities& caps() const { return platform_.caps; }

  // Switches the settings (and profile) to another game; creates its config.ini on first use,
  // from defaults or as a copy of `copy_from`'s file.
  bool switch_game(std::string_view game_id, std::optional<std::string> copy_from = std::nullopt);
  // Games that can be selected: every profile plus folders that already have a config.ini.
  std::vector<std::pair<std::string, std::string>> selectable_games() const;  // id, game_label
  // A game's name as the user sees it (selector, tray, dialogs): its "Game name" setting, the one the model is
  // told; Generic stays "Generic" while it names no game.
  std::string game_label(std::string_view id) const;
  // "New game...": makes the profile in user/profiles, loads it without a restart and switches to
  // it, its settings copied from `settings_from`. Empty string = done, else why not.
  std::string create_game(const NewGame& game, const std::string& settings_from);
  // "Remove game...": a game made in ULANA, with its settings, memories, characters and voices;
  // Generic becomes the active game. Refused during a conversation. Empty string = done, else why not.
  std::string remove_game(const std::string& id);
  // "Export game...": writes user/exports/<id>_<date>_<time>.zip with the profile as the user sees it.
  // The file written, or why not.
  Expected<std::filesystem::path, std::string> export_game(const std::string& id);
  // Opens user/exports in the file manager (created when missing). False when it could not be opened.
  bool open_exports_folder();
  // "Import game...": reads and checks an archive without writing anything; the result is
  // kept for import_game(). Refused archives carry their reason in `refusal`.
  const ArchiveInspection& inspect_import(const std::filesystem::path& file);
  // The system's "open file" dialog for a .zip; nullopt when cancelled.
  std::optional<std::filesystem::path> pick_import_file();
  const std::optional<ArchiveInspection>& pending_import() const { return import_checked_; }
  void cancel_import();
  // Installs the checked archive (choice: Replace / KeepBoth for the user's own game with that id), reloads the games
  // and makes it the active game. Empty string = done, else why not.
  std::string import_game(ImportChoice choice);
  // True when the import would replace the active game while a conversation runs ("End the conversation first.").
  bool import_blocked() const;
  // The .zip files in user/exports, newest first (the import window's "Recent exports").
  std::vector<std::filesystem::path> recent_exports() const;
  // A file was dropped on the settings window (platform layer, UTF-8 path); a .zip is kept for the import window.
  void file_dropped(const std::filesystem::path& file);
  std::optional<std::filesystem::path> take_dropped_file();
  // The game mod connection.
  std::string game_mod_status() const;  // "Baldur's Gate 3 mod 1.2 connected" / "" when none
  protocol::GameLink* game_link() { return link_.get(); }
  // Tests: replaces the transport (in-memory) before start().
  void set_game_transport_for_tests(std::unique_ptr<protocol::ITransport> t) { test_transport_ = std::move(t); }
  // The user closed the settings window (it is hidden already): quits unless "Stay in the tray" is on.
  void settings_window_closed();

  void notify(Severity severity, std::string source, std::string text);
  // Notifications routed to the settings window (no tray capability).
  const std::vector<Notification>& window_notifications() const { return window_notifications_; }
  bool overlay_visible() const { return overlay_visible_; }
  // A restart-required setting was changed in this session (the window says "restart needed").
  bool restart_pending(std::string_view id) const;
  // Settings saved and nothing waiting (settings window status line).
  bool save_pending() const { return save_due_.has_value(); }
  bool path_exists(const std::filesystem::path& p) { return platform_.fs.exists(p); }
  // Voices and audio (null when the platform gives no engines).
  VoiceSystem* voice() { return voice_.get(); }
  // The LLM connection (null before start()).
  LlmService* llm() { return llm_.get(); }
  // The conversation engine (null before start() or without an LLM client).
  AppEngine* conversation() { return engine_.get(); }
  SecretStore* secrets() { return secrets_.get(); }
  // Live views (mic meter): redraw the settings window again in ~50 ms.
  void request_redraw_soon();
  const VoiceSystem* voice() const { return voice_.get(); }
  // Choices of the Voice and Device setting types (settings window combos).
  std::vector<std::string> voice_choices() const;
  std::vector<std::string> device_choices(std::string_view setting_id) const;
  IFileSystem& fs() { return platform_.fs; }

  // --- overlay / target ---
  std::vector<WindowChoice> window_candidates() const;
  // Rebuilds the tray's "Attach to window" list (called when the tray menu is about to open).
  void refresh_tray_windows();
  std::string target_label() const;
  const TargetTracker* tracker() const { return tracker_.get(); }
  void test_overlay();
  OverlayModel build_overlay_model() const;

  // --- input ---
  const TextBoxController& textbox() const { return textbox_; }
  const HistoryPanel& history_panel() const { return history_; }
  void set_text_sink(ITextSink* sink) { text_sink_ = sink ? sink : &default_sink_; }
  // The game says input is (not) allowed: menu, cutscene, loading (the game mod protocol calls it).
  void set_input_allowed(bool allowed, std::string reason = {});
  void start_recording(std::string action);
  void cancel_recording();
  const std::optional<std::string>& recording_action() const { return recording_action_; }
  const std::string& record_error() const { return record_error_; }
  // The action (or "mod:<id>") the last record_error() is about.
  const std::string& record_error_action() const { return record_error_action_; }
  bool set_binding(const std::string& action, const std::string& text);
  std::string key_label(const std::string& binding_text) const;
  std::string action_name(const std::string& action) const;

  // --- manual mode (app_manual.cpp) ---
  const manual::ManualPanel& participants_panel() const { return panel_; }
  void set_participants_open(bool open);
  // A game mod connected / disconnected (the protocol calls it; tests simulate it): a running manual conversation ends
  // with the reason "game mod connected" and the participants panel is not offered.
  void set_game_mod_connected(bool connected);
  bool game_mod_connected() const { return game_mod_connected_; }
  // A model conversion runs (no conversation may start). Set by the model jobs (tests force it).
  void set_conversion_running(bool running) { conversion_running_ = running; }

  // --- models (app_models.cpp) ---
  const models::Catalog* model_catalog() const { return model_catalog_ ? &*model_catalog_ : nullptr; }
  models::ModelJobs* model_jobs() { return jobs_.get(); }
  std::vector<models::RoleStatus> model_status() const;
  bool model_installed(const models::CatalogModel& m) const;
  // Starts (or resumes) a job; "" when started, else the reason (also notified).
  std::string start_model_job(models::JobRequest request);
  std::string resume_model_job(const std::string& job_id, std::optional<Secret> token);
  // The start screen: a role is missing and not declined (and the screen was not closed this session).
  bool start_screen_due() const;
  void remind_models_later() { models_reminded_ = true; }
  // After an install: the voice warnings of the settings window are removed and the engines reloaded (they warn
  // again about what is still missing).
  void reload_models();
  void decline_models(bool voices, bool stt);
  std::filesystem::path models_dir() const { return root_->root() / "models"; }
  bool open_url(const std::string& url) { return platform_.shell.open_url(url); }
  std::filesystem::path recipes_dir() const { return root_->root() / "model_recipes"; }
  // Why a conversation cannot start now ("" = it can): no LLM, LLM server not answering, conversion running.
  std::string conversation_start_block() const;

 private:
  void apply_app_settings();
  WritePolicy write_policy() const;  // the root, its models folder, not the transport folders
  void schedule();
  void update_tray();
  void handle_tray(const TrayCommand& cmd);
  void handle_activate();
  void setup_notification_routes();
  void set_overlay_visible(bool visible);
  std::string tray_tooltip() const;
  // Overlay / target hooks.
  void handle_attach(const TrayCommand& cmd);
  void fill_tray_windows(TrayMenuModel& menu) const;
  std::string attached_description() const;
  void on_overlay_visibility_changed();
  void on_overlay_model_changed();
  void on_setting_changed(std::string_view id);
  void handle_window_event(const WindowEvent& e);
  void apply_target_events(TargetTracker::Events e);
  void update_overlay();
  // Input.
  void handle_input(const UiMessage& message);
  void tick_input(SteadyTime now);
  std::optional<SteadyTime> input_deadline() const;
  void fill_textbox_model(OverlayModel& m) const;
  void fill_history_model(OverlayModel& m) const;
  void fill_panel_model(OverlayModel& m) const;
  manual::PanelContext panel_context() const;
  void apply_panel(const manual::PanelOutput& o);
  void sync_panel();
  void rebuild_name_index();
  void set_history_open(bool open);
  bool textbox_open() const;
  void apply_input_setting(std::string_view id);
  void recompute_modes();
  std::vector<KeyBinding> current_bindings() const;
  void publish_capture();
  void apply_textbox(const TextBoxController::Output& o);
  void record_key(const KeyEvent& k);
  void on_game_switched();
  void apply_live_setting(std::string_view id);
  void log_startup_block(const std::vector<std::string>& profile_problems);
  // Voices and microphone (app_voice.cpp).
  void toggle_mic();
  void start_voice();
  void start_engine();

  AppPlatform platform_;
  const Catalog& catalog_;
  std::optional<Root> root_;
  std::unique_ptr<SettingsStore> app_settings_;
  std::unique_ptr<SettingsStore> game_settings_;
  std::unique_ptr<SecretStore> secrets_;
  ProfileRegistry profiles_;
  GameProfile generic_profile_;
  NotificationCenter notifications_;
  std::string active_game_ = "generic";
  EffectiveModes modes_;
  std::optional<SteadyTime> save_due_;
  std::vector<Notification> window_notifications_;
  mutable std::map<std::string, std::string, std::less<>> game_names_;  // "Game name" of the other games (their config.ini)
  std::unique_ptr<TargetTracker> tracker_;
  // Game protocol.
  void start_protocol();
  std::optional<nlohmann::json> on_game_hello(const protocol::Hello& h, std::string* reason, std::string* detail);
  void on_game_lost(const std::string& reason, bool goodbye);
  void on_game_message(const std::string& type, const nlohmann::json& data);
  void on_engine_game_command(const engine::GameCommand& c);
  void on_engine_ack(const engine::Ack& a);
  nlohmann::json game_welcome(const protocol::Hello& h);
  // Pause / block keys follow the text box, the mic and the turn; always undone.
  void update_game_input_policy();
  void reset_game_input_policy();
  bool game_paused_ = false;
  bool game_keys_blocked_ = false;
  std::string game_pause_reason_;
  std::string fullscreen_noticed_session_;
  bool input_suspended_by_game_ = false;
  SpeakerPositions speaker_positions_;  // From the game's positions
 public:
  // The active game's mod settings (Game Mod tab).
  const std::vector<ModSetting>& mod_settings() const { return active_profile().mod_settings; }
  nlohmann::json mod_value(const ModSetting& s) const;
  bool set_mod_value(const ModSetting& s, const nlohmann::json& v);
  void reset_mod_value(const ModSetting& s);
  // A "key" mod setting, set like a hotkey (start_recording("mod:<id>")): the binding text ("" = none). Refused,
  // with record_error(), when it is not a key or another ULANA hotkey or mod key uses it.
  bool set_mod_key(const ModSetting& s, const std::string& text);
  // A "folder" / "file" mod setting: the system's folder or file browser; the chosen path is stored. False when
  // cancelled (nothing changes).
  bool browse_mod_path(const ModSetting& s);
  // "Notifications display": sends a notification to a connected mod that shows ULANA's
  // notifications, unless overlay_only; true when the game alone shows it (game_only).
  bool notify_game(const Notification& n);
  nlohmann::json mod_settings_json() const;
  // The event kinds the game's mod declared (remembered in mod_capabilities.json), for the Game Mod tab.
  std::vector<ModEvent> mod_events() const;
  // The game's mod forwards events from other mods (hello.capabilities.external_events), for the Game Mod tab.
  bool mod_forwards_external_events() const;
  // The character context keys the game's mod declared (remembered in mod_capabilities.json), for the Game Mod tab.
  std::vector<ModContextKey> mod_context_keys() const;
  // The world context keys the game's mod declared (location, time, weather), for the Game Mod tab.
  std::vector<ModContextKey> mod_world_context_keys() const;
  bool game_mod_tab_shown() const {
    return !mod_settings().empty() || !mod_events().empty() || mod_forwards_external_events() ||
           !mod_context_keys().empty() || !mod_world_context_keys().empty();
  }
  // The capabilities the game's mod declared last (mod_capabilities.json), cached per game id.
  const nlohmann::json& mod_capabilities() const;
  mutable std::optional<std::pair<std::string, nlohmann::json>> mod_capabilities_cache_;  // game id -> capabilities

 private:
  // A connected mod shows subtitles and the user chose game_only.
  bool game_shows_subtitles_only() const;
  // The game's output for voice lines.
  void start_game_output(const protocol::Hello& h);
  void stop_game_output();
  void on_engine_npc_line(nlohmann::json& data);
  struct GameClip {
    std::string path;
    std::vector<float> envelope;
    double duration_s = 0;
  };
  std::map<std::uint64_t, GameClip> game_clips_;  // queue line id -> clip given to the game
  void add_game_clip(std::uint64_t queue_id, nlohmann::json& j) const;
  // The "phonemes" lip data (.ulana.ls files) of the game output.
  std::unique_ptr<GamePhonemes> phonemes_;
  // The player's voiced lines wait to go to the game until their clip starts (queue id of the first part).
  std::map<std::uint64_t, nlohmann::json> pending_player_lines_;
  void on_game_positions(const nlohmann::json& data);
  void send_game_settings_changed(std::string_view id);
  nlohmann::json tracked_events_json(const nlohmann::json& capabilities) const;
  // {"player": {key: on}, "npcs": {key: on}} for every character context key declared; null when none is.
  nlohmann::json character_context_json(const nlohmann::json& capabilities) const;
  // {key: on} for every world context key declared (location, time, weather); null when none is.
  nlohmann::json world_context_json(const nlohmann::json& capabilities) const;
  void save_mod_capabilities(const protocol::Hello& h);
  std::unique_ptr<protocol::SchemaSet> schemas_;
  std::unique_ptr<protocol::ProtocolLog> protocol_log_;
  std::unique_ptr<protocol::ITransport> transport_;
  std::unique_ptr<protocol::ITransport> test_transport_;
  std::unique_ptr<protocol::GameLink> link_;
  std::optional<SteadyTime> next_link_tick_;
  // The archive being imported (bytes kept for the install) and a file dropped on the window.
  std::string import_bytes_;
  std::optional<ArchiveInspection> import_checked_;
  std::optional<std::filesystem::path> dropped_file_;
  std::optional<SteadyTime> next_poll_;
  std::optional<SteadyTime> next_flags_;
  std::optional<SteadyTime> test_until_;
  WindowId overlay_attached_to_ = 0;
  std::vector<WindowChoice> tray_window_cache_;
  TextBoxController textbox_;
  HistoryPanel history_;
  manual::ManualPanel panel_;
  std::optional<manual::NameIndex> names_;
  bool game_mod_connected_ = false;
  bool voice_game_window_ = false;  // the game window the voice thread count last followed
  void start_models();
  void on_model_job(const models::JobView& v);
  std::optional<models::Catalog> model_catalog_;
  std::unique_ptr<Worker> jobs_worker_;
  std::unique_ptr<models::ModelJobs> jobs_;
  std::unique_ptr<models::IConverter> pocket_converter_;
  std::unique_ptr<models::IConverter> qwen3_converter_;
  bool models_reminded_ = false;
  bool rescan_pending_ = false;  // models installed during a conversation: engines reload after it
  bool conversion_running_ = false;
  NotifyTextSink default_sink_;
  ITextSink* text_sink_ = nullptr;
  std::optional<std::string> recording_action_;
  std::string record_error_;
  std::string record_error_action_;
  mutable std::optional<SteadyTime> caret_due_;
  std::set<std::string, std::less<>> restart_pending_;
  bool overlay_visible_ = true;
  std::unique_ptr<VoiceSystem> voice_;
  std::unique_ptr<LlmService> llm_;
  std::unique_ptr<AppEngine> engine_;
  std::optional<SteadyTime> redraw_due_;
  bool tray_error_shown_ = false;
  bool in_refusal_ = false;
  bool started_ = false;
  bool shut_down_ = false;
};

}  // namespace ulana
