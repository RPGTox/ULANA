#include "core/app/app.hpp"

#include <algorithm>

#include "core/app/startup.hpp"
#include "core/games/profile_export.hpp"
#include "core/input/hotkey_router.hpp"
#include "core/input/key_names.hpp"
#include "core/overlay/overlay_layout.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"
#include "core/version.hpp"

namespace ulana {

using namespace std::chrono_literals;

namespace {
constexpr auto kSaveDebounce = 300ms;
constexpr auto kTargetPoll = 2s;       // looking for a game window while waiting
constexpr auto kFlagsPoll = 1s;        // exclusive fullscreen / access mismatch while attached
constexpr auto kTestOverlay = 10s;     // "Test overlay" button
}

App::App(AppPlatform platform, const Catalog& catalog)
    : platform_(std::move(platform)),
      catalog_(catalog),
      notifications_(platform_.clock),
      textbox_(platform_.clock),
      default_sink_([this](Notification n) {
        notifications_.notify(std::move(n));
        update_tray();
      }) {
  text_sink_ = &default_sink_;
  generic_profile_.id = "generic";
  generic_profile_.display_name = "Generic";
}

App::~App() { shutdown(); }

WritePolicy App::write_policy() const {
  WritePolicy pol = root_->write_policy(platform_.caps.path_case_insensitive);
  // <root>/models is a root of its own. Inside the ULANA folder it changes nothing; when it is a link (the
  // developer build's junction to the repository's models/), the write guard resolves it and model downloads may
  // write through it - and only through it.
  pol.add_root(root_->root() / "models");
  // The file bridge folders <transport folder>/ulana of every game, so a sandboxed game's mod
  // can connect whatever game is active (ULANA writes nowhere else there).
  for (const auto& p : profiles_.all())
    for (const auto& t : p.transport_folders) pol.add_root(t / "ulana");
  return pol;
}

const GameProfile& App::active_profile() const {
  if (const GameProfile* p = profiles_.find(active_game_)) return *p;
  return generic_profile_;
}

void App::notify(Severity severity, std::string source, std::string text) {
  notifications_.notify({.severity = severity, .text = std::move(text), .source = std::move(source)});
  update_tray();
  schedule();
}

App::StartResult App::start(const std::filesystem::path& exe_dir) {
  IFileSystem& fs = platform_.fs;

  // 1. Portable root.
  auto root = resolve_root(fs, exe_dir);
  if (!root) {
    platform_.shell.fatal_message("ULANA cannot start", root.error());
    return {false, 2};
  }
  root_ = *root;
  modes_ = derive_modes(platform_.caps, TextInputMode::KeyCapture);
  fs.set_write_policy(write_policy());
  fs.set_refusal_handler([this](const std::filesystem::path& p, std::string_view caller) {
    // Logged with path and caller, and shown (the client keeps running).
    log::warn("fs", "refused write {} by {}", to_utf8(p), caller);
    if (in_refusal_) return;  // a refused write while notifying (log sink) must not loop
    in_refusal_ = true;
    notifications_.notify({.severity = Severity::warning,
                           .text = "ULANA refused to write outside its folder: " + to_utf8(p) + " (see the logs).",
                           .source = "fs"});
    update_tray();
    in_refusal_ = false;
  });

  // 2. The user folder must be writable, else stop without writing anywhere (edge case).
  if (!check_user_folder_writable(fs, *root_)) {
    platform_.shell.fatal_message("ULANA cannot start",
                                  "ULANA can only run from a folder where it can write its user data.\n\n"
                                  "This folder is read-only:\n" + to_utf8(root_->user_root()) +
                                      "\n\nCopy the ULANA folder to a writable place (not Program Files, not a "
                                      "write-protected drive) and start it again.");
    return {false, 2};
  }

  // 3. Logs (through IFileSystem), then clean what a previous run left.
  log::init(fs, platform_.clock, root_->logs_dir(), log::Level::info);
  log::info("app", "ULANA {} starting", version());
  if (int n = clear_temp(fs, *root_); n > 0) log::info("app", "temp folder emptied ({} entries)", n);
  if (int n = remove_leftover_tmp_files(fs, *root_); n > 0) log::info("app", "{} leftover temporary file(s) removed", n);
  setup_notification_routes();

  // 4. Client settings (app.ini).
  app_settings_ = std::make_unique<SettingsStore>(fs, platform_.clock, catalog_, Scope::Client, root_->app_ini(),
                                                  "ULANA client settings (shared by every game).");
  auto app_report = app_settings_->load();
  apply_app_settings();
  log::info("config", "app.ini {}", app_report.created ? "created" : app_report.quarantined ? "quarantined and recreated" : "loaded");
  app_settings_->subscribe([this](std::string_view id) { on_setting_changed(id); });
  if (app_report.quarantined) {
    notify(Severity::error, "config",
           "Settings file was damaged and was moved to " + to_utf8(app_report.quarantined_to.filename()) + "; defaults are used.");
  }

  // 5. Secrets, profiles.
  secrets_ = std::make_unique<SecretStore>(fs, root_->secrets_dir());
  secrets_->load_all();
  // LLM connection. Worker results through the UI queue (the voice platform's when the
  // platform gives no general one).
  {
    PostToUi post = platform_.post ? platform_.post : (platform_.voice ? platform_.voice->post : PostToUi{});
    llm_ = std::make_unique<LlmService>(platform_.llm, secrets_.get(), std::move(post),
                                        platform_.voice ? platform_.voice->threads : nullptr);
  }
  clean_import_leftovers(fs, *root_);  // An install interrupted by a crash
  std::vector<std::string> profile_problems;
  profiles_ = ProfileRegistry::load(fs, root_->profiles_dir(), root_->user_profiles_dir(), platform_.caps.platform_key, catalog_, platform_.env,
                                    &profile_problems);

  if (platform_.windows) {
    tracker_ = std::make_unique<TargetTracker>(*platform_.windows, platform_.caps.window_tracking, platform_.caps.overlay_over_window);
    tracker_->set_profiles(&profiles_.all());
    tracker_->set_case_insensitive(platform_.caps.path_case_insensitive);
  }

  // 6. Active game: last used, else generic.
  std::string game = app_settings_->get_string("last_game");
  if (game.empty() || (!profiles_.find(game) && !fs.exists(root_->user_game_dir(game) / "config.ini"))) game = "generic";
  switch_game(game);

  log_startup_block(profile_problems);
  started_ = true;
  start_voice();
  start_engine();
  start_models();
  start_protocol();
  // Start screen: the settings window opens when a model role is missing and not declined.
  if (start_screen_due() && platform_.settings_window) platform_.settings_window->show();
  for (const auto& p : profile_problems) notify(Severity::warning, "profiles", p);

  if (tracker_) {
    apply_target_events(tracker_->poll(active_game_, game_settings_->get_string("target_exe")));
    next_poll_ = platform_.clock.now() + kTargetPoll;
  }
  update_overlay();
  publish_capture();

  // No tray (platform capability) or "start in tray" off: the settings window opens at start.
  if (platform_.settings_window && (!modes_.tray || !platform_.tray || !app_settings_->get_bool("start_in_tray") ||
                                    !app_settings_->get_bool("stay_in_tray"))) {
    platform_.settings_window->show();
  }
  update_tray();
  schedule();
  return {true, 0};
}

void App::setup_notification_routes() {
  notifications_.set_routes({
      .overlay_visible = [this] { return overlay_visible_ && platform_.overlay && platform_.overlay->visible(); },
      .has_tray = [this] { return modes_.tray && platform_.tray != nullptr; },
      .to_tray =
          [this](const Notification& n) {
            // ULANA never sends a system notification: it is listed in the settings window,
            // without opening it.
            window_notifications_.push_back(n);
            if (window_notifications_.size() > 50) window_notifications_.erase(window_notifications_.begin());
            if (platform_.settings_window) platform_.settings_window->request_redraw();
          },
      .to_window =
          [this](const Notification& n) {
            window_notifications_.push_back(n);
            if (window_notifications_.size() > 50) window_notifications_.erase(window_notifications_.begin());
            if (platform_.settings_window) {
              platform_.settings_window->show();
              platform_.settings_window->request_redraw();
            }
          },
      .changed = [this] { on_overlay_model_changed(); },
      .to_game = [this](const Notification& n) { return notify_game(n); },
  });
}

void App::apply_app_settings() {
  if (auto lvl = log::parse_level(app_settings_->get_string("log_level"))) log::set_level(*lvl);
}

void App::log_startup_block(const std::vector<std::string>& profile_problems) {
  const auto& c = platform_.caps;
  log::info("app", "OS: {}", c.os_description.empty() ? std::string("unknown") : c.os_description);
  log::info("app", "root: {}", to_utf8(root_->root()));
  log::info("app", "user folder: {}", to_utf8(root_->user_root()));
  log::info("app", "capabilities: global_keys={} key_capture={} overlay_over_window={} window_tracking={} tray={}",
            c.global_keys, c.key_capture, c.overlay_over_window, c.window_tracking, c.tray);
  log::info("app", "active game: {} ({})", active_game_, active_profile().display_name);
  log::info("app", "{} game profile(s), {} problem(s)", profiles_.all().size(), profile_problems.size());
}

bool App::switch_game(std::string_view game_id, std::optional<std::string> copy_from) {
  if (game_settings_ && game_settings_->dirty()) (void)game_settings_->save();
  if (game_settings_ && catalog_.find("game_name"))
    game_names_[active_game_] = std::string(trim(game_settings_->get_string("game_name")));
  game_names_.erase(std::string(game_id));  // read live while active
  IFileSystem& fs = platform_.fs;
  const std::string id(game_id);
  const auto file = root_->user_game_dir(id) / "config.ini";

  if (copy_from && !fs.exists(file)) {
    auto src = fs.read_text(root_->user_game_dir(*copy_from) / "config.ini");
    if (src) {
      (void)fs.create_directories(file.parent_path(), "config");
      if (!fs.write_atomic(file, *src, "config")) log::error("config", "cannot copy settings of {} to {}", *copy_from, id);
      else log::info("config", "settings of {} started from a copy of {}", id, *copy_from);
    }
  }

  active_game_ = id;
  const GameProfile& profile = active_profile();
  // Transport folders of the active profile join the write policy.
  WritePolicy pol = write_policy();
  for (const auto& t : profile.transport_folders) pol.add_root(t);
  fs.set_write_policy(pol);

  game_settings_ = std::make_unique<SettingsStore>(fs, platform_.clock, catalog_, Scope::Game, file,
                                                   "ULANA settings for " + profile.display_name + " (" + id + ").");
  std::map<std::string, std::string> defaults = profile.default_settings;
  for (const auto& [action, binding] : profile.hotkeys) {
    if (catalog_.find(action + "_hotkey")) defaults.emplace(action + "_hotkey", binding);
  }
  // Profile fields that are setting defaults.
  const auto profile_default = [&](const char* id, const std::string& value) {
    if (!value.empty() && catalog_.find(id)) defaults.emplace(id, value);
  };
  profile_default("language", profile.language);
  profile_default("game_name", profile.game_name);
  profile_default("world_name", profile.world_name);
  profile_default("default_voice_male", profile.voices.default_male);
  profile_default("default_voice_female", profile.voices.default_female);
  profile_default("narrator_voice", profile.voices.narrator);
  // manual-mode extras default to off for a game that has a ULANA game mod; the profile's own
  // default_settings (emplaced first) still win.
  if (profile.game_mod) {
    for (const char* id : {"manual_create_characters", "manual_show_switching"}) {
      if (catalog_.find(id)) defaults.emplace(id, "false");
    }
  }
  auto rep = game_settings_->load(defaults);
  if (rep.created) log::info("config", "created settings for {}", id);
  if (rep.quarantined) {
    notify(Severity::error, "config",
           "Settings file was damaged and was moved to " + to_utf8(rep.quarantined_to.filename()) + "; defaults are used.");
  }
  recompute_modes();
  if (auto dup = find_duplicate_binding(current_bindings())) {
    notify(Severity::warning, "input",
           "\"" + action_name(dup->first) + "\" and \"" + action_name(dup->second) +
               "\" use the same key; change one in the Hotkeys tab.");
  }

  if (app_settings_ && app_settings_->get_string("last_game") != id) {
    app_settings_->set("last_game", id);
    save_due_ = platform_.clock.now() + kSaveDebounce;
  }
  game_settings_->subscribe([this](std::string_view id) { on_setting_changed(id); });
  on_game_switched();
  return true;
}

void App::on_setting_changed(std::string_view id) {
  if (const SettingDefinition* d = catalog_.find(id); d && d->restart_required) restart_pending_.insert(std::string(id));
  save_due_ = platform_.clock.now() + kSaveDebounce;
  if (platform_.settings_window) platform_.settings_window->request_redraw();
  apply_live_setting(id);
  send_game_settings_changed(id);  // The game mod hears what concerns it
  if (id == "game_name") update_tray();
  // "Start in the tray" needs "Stay in the tray".
  if (id == "stay_in_tray" && app_settings_ && !app_settings_->get_bool("stay_in_tray") && app_settings_->get_bool("start_in_tray"))
    app_settings_->set("start_in_tray", false);  // the tray's tooltip names the game
  schedule();
}

bool App::restart_pending(std::string_view id) const { return restart_pending_.contains(std::string(id)); }

void App::on_game_switched() {
  if (!started_) return;
  if (voice_) voice_->on_game_switched();
  if (engine_) engine_->on_game_switched();
  update_overlay();
  publish_capture();  // the new game's hotkeys and keys left to its mod
}

void App::apply_live_setting(std::string_view id) {
  const SettingDefinition* d = catalog_.find(id);
  if (!d) return;
  if (d->section == "Overlay") update_overlay();
  apply_input_setting(id);
  if (voice_) voice_->on_setting_changed(id);
  if (engine_) engine_->on_setting_changed(id);
}

std::string App::create_game(const NewGame& game, const std::string& settings_from) {
  // The names the user sees (a game renamed in its Game tab included).
  for (const auto& [gid, label] : selectable_games())
    if (manual::search_fold(label) == manual::search_fold(trim(game.name))) return "A game is already called " + label + ".";
  auto id = create_user_game(platform_.fs, *root_, profiles_, game);
  if (!id) return id.error();
  std::vector<std::string> problems;
  profiles_ = ProfileRegistry::load(platform_.fs, root_->profiles_dir(), root_->user_profiles_dir(), platform_.caps.platform_key,
                                    catalog_, platform_.env, &problems);
  if (tracker_) tracker_->set_profiles(&profiles_.all());
  if (!profiles_.find(*id)) return "The new game could not be read back (see the logs).";
  if (!switch_game(*id, settings_from.empty() ? std::nullopt : std::optional<std::string>(settings_from)))
    return "ULANA could not switch to the new game (see the logs).";
  // Settings copied from another game carry that game's names, and from a game with a ULANA game mod (BG3) its
  // "extras off": the new game has its own names and no mod.
  for (const char* sid : {"game_name", "world_name", "manual_create_characters", "manual_show_switching"})
    if (catalog_.find(sid)) game_settings_->reset(sid);
  notify(Severity::info, "profiles", "New game: " + game.name + ".");
  return {};
}

void App::settings_window_closed() {
  if (app_settings_ && app_settings_->get_bool("stay_in_tray") && modes_.tray && platform_.tray) return;
  log::info("app", "settings window closed: quit (\"Stay in the tray\" is off)");
  platform_.timer.request_quit(0);  // the main loop ends; ULANA shuts down as from the tray's Quit
}

std::string App::remove_game(const std::string& id) {
  if (engine_ && engine_->snapshot()->running) return "End the conversation first.";
  const GameProfile* p = profiles_.find(id);
  if (!p || !p->user_made) return "Only a game made with \"New game...\" or imported can be removed.";
  const std::string name = game_label(id);
  const bool replacement = p->replaces_shipped;  // The shipped game comes back, its user data kept
  if (!replacement) game_names_.erase(id);
  const bool was_active = active_game_ == id;
  if (was_active) {
    if (game_settings_ && game_settings_->dirty()) (void)game_settings_->save();
    if (!replacement) (void)switch_game("generic");  // its files are closed before they go
  }
  if (const std::string err = remove_user_game(platform_.fs, *root_, profiles_, id); !err.empty()) return err;
  profiles_ = ProfileRegistry::load(platform_.fs, root_->profiles_dir(), root_->user_profiles_dir(), platform_.caps.platform_key,
                                    catalog_, platform_.env, nullptr);
  if (tracker_) tracker_->set_profiles(&profiles_.all());
  if (replacement) {
    if (was_active) (void)switch_game(id);  // the same id, now the shipped profile's files
    notify(Severity::info, "profiles", name + ": back to the version shipped with ULANA.");
    return {};
  }
  notify(Severity::info, "profiles", name + " removed.");
  return {};
}

Expected<std::filesystem::path, std::string> App::export_game(const std::string& id) {
  const GameProfile* p = profiles_.find(id);
  if (!p && id == "generic") p = &generic_profile_;
  if (!p) return unexpected(std::string("No such game."));
  if (id == active_game_ && game_settings_ && game_settings_->dirty()) (void)game_settings_->save();
  auto file = export_profile(platform_.fs, platform_.clock, *root_, *p, ULANA_VERSION);
  if (!file) log::warn("profiles", "export of {} failed: {}", id, file.error());
  return file;
}

const ArchiveInspection& App::inspect_import(const std::filesystem::path& file) {
  import_bytes_.clear();
  import_checked_.reset();
  auto refuse = [&](std::string why) -> const ArchiveInspection& {
    ArchiveInspection in;
    in.refusal = std::move(why);
    log::warn("profiles", "import of {} refused: {}", to_utf8(file), in.refusal);
    import_checked_ = std::move(in);
    return *import_checked_;
  };
  const ArchiveLimits limits;
  auto st = platform_.fs.stat(file);
  if (!st || st->is_directory) return refuse("No such file: " + to_utf8(file) + ".");
  // A zip is never much bigger than its contents: far above the limit, not even read.
  if (st->size > limits.max_total + (16ull << 20))
    return refuse("This archive is too big (" + std::to_string(st->size >> 20) + " MB).");
  auto bytes = platform_.fs.read_bytes(file);
  if (!bytes) return refuse("Could not read " + to_utf8(file) + " (" + bytes.error().detail + ").");
  import_bytes_ = std::move(*bytes);
  import_checked_ = inspect_profile_archive(import_bytes_, platform_.fs, *root_, profiles_, platform_.caps.platform_key, catalog_,
                                            platform_.env, platform_.shell.denied_write_roots(), limits);
  if (!import_checked_->ok()) import_bytes_.clear();
  return *import_checked_;
}

std::optional<std::filesystem::path> App::pick_import_file() {
  auto file = platform_.shell.pick_file("Import a game", "Game profile (*.zip)", "*.zip");
  if (file) log::info("profiles", "import: {} chosen", to_utf8(*file));
  return file;
}

void App::cancel_import() {
  import_bytes_.clear();
  import_checked_.reset();
}

bool App::import_blocked() const {
  if (!import_checked_ || !import_checked_->ok() || import_checked_->conflict == ProfileConflict::None) return false;
  return import_checked_->target_id == active_game_ && engine_ && engine_->snapshot()->running;
}

std::string App::import_game(ImportChoice choice) {
  if (!import_checked_ || !import_checked_->ok()) return "Check an archive first.";
  if (import_blocked()) return "End the conversation first.";
  const bool replaces_active = import_checked_->target_id == active_game_ && choice != ImportChoice::KeepBoth;
  if (replaces_active && game_settings_ && game_settings_->dirty()) (void)game_settings_->save();
  auto res = install_profile_archive(platform_.fs, *root_, profiles_, import_bytes_, *import_checked_, choice);
  if (!res) return res.error();
  cancel_import();
  profiles_ = ProfileRegistry::load(platform_.fs, root_->profiles_dir(), root_->user_profiles_dir(), platform_.caps.platform_key,
                                    catalog_, platform_.env, nullptr);
  if (tracker_) tracker_->set_profiles(&profiles_.all());
  if (!profiles_.find(res->id)) return "The imported game could not be read back (see the logs).";
  if (!switch_game(res->id)) return "ULANA could not switch to the imported game (see the logs).";
  notify(Severity::info, "profiles", res->display_name + " imported.");
  return {};
}

std::vector<std::filesystem::path> App::recent_exports() const {
  std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> found;
  if (auto entries = platform_.fs.list(root_->exports_dir())) {
    for (const auto& e : *entries) {
      if (e.is_directory || ascii_lower(to_utf8(e.path.extension())) != ".zip") continue;
      auto st = platform_.fs.stat(e.path);
      found.emplace_back(st ? st->write_time : std::filesystem::file_time_type{}, e.path);
    }
  }
  std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  std::vector<std::filesystem::path> out;
  for (auto& [t, p] : found) out.push_back(std::move(p));
  return out;
}

void App::file_dropped(const std::filesystem::path& file) {
  if (ascii_lower(to_utf8(file.extension())) != ".zip") {
    log::info("app", "dropped file ignored (not a .zip): {}", to_utf8(file));
    return;
  }
  dropped_file_ = file;
  if (platform_.settings_window) platform_.settings_window->request_redraw();
}

std::optional<std::filesystem::path> App::take_dropped_file() {
  auto f = std::move(dropped_file_);
  dropped_file_.reset();
  return f;
}

bool App::open_exports_folder() {
  (void)platform_.fs.create_directories(root_->exports_dir(), "exports");
  return platform_.shell.open_folder(root_->exports_dir());
}

std::string App::game_label(std::string_view id) const {
  const GameProfile* p = profiles_.find(id);
  if (!p && id == "generic") p = &generic_profile_;
  std::string name;
  const bool has_setting = catalog_.find("game_name") != nullptr;  // tests may use a smaller catalog
  if (!has_setting) {
    // no "Game name": the profile's names
  } else if (id == active_game_ && game_settings_) {
    name = std::string(trim(game_settings_->get_string("game_name")));
  } else {
    auto it = game_names_.find(id);
    if (it == game_names_.end()) {
      std::string v;
      if (auto text = platform_.fs.read_text(root_->user_game_dir(id) / "config.ini"))
        if (auto doc = parse_ini(*text))
          if (auto g = doc->get("Game", "game_name")) v = std::string(trim(*g));
      it = game_names_.emplace(std::string(id), v).first;
    }
    name = it->second;
  }
  if (!p) return name.empty() ? std::string(id) : name;
  if (name.empty()) name = p->game_name.empty() ? p->display_name : p->game_name;  // the setting's default
  if (p->id == "generic" && name == p->game_name) return p->display_name;
  return name;
}

std::vector<std::pair<std::string, std::string>> App::selectable_games() const {
  std::vector<std::pair<std::string, std::string>> out;
  out.emplace_back("generic", game_label("generic"));
  for (const auto& p : profiles_.all()) {
    if (p.id != "generic") out.emplace_back(p.id, game_label(p.id));
  }
  if (auto entries = platform_.fs.list(root_->user_games_dir())) {
    for (const auto& e : *entries) {
      if (!e.is_directory) continue;
      const std::string id = to_utf8(e.path.filename());
      const bool known = std::any_of(out.begin(), out.end(), [&](const auto& g) { return g.first == id; });
      if (!known && platform_.fs.exists(e.path / "config.ini")) out.emplace_back(id, game_label(id));
    }
  }
  return out;
}

void App::handle(const UiMessage& message) {
  if (const auto* t = std::get_if<TrayCommand>(&message)) handle_tray(*t);
  else if (std::holds_alternative<ActivateRequest>(message)) handle_activate();
  else if (const auto* w = std::get_if<WindowEvent>(&message)) handle_window_event(*w);
  else if (const auto* t = std::get_if<UiTask>(&message)) {
    if (t->run) t->run();
  } else handle_input(message);
  schedule();
}

void App::handle_window_event(const WindowEvent& e) {
  if (tracker_) apply_target_events(tracker_->on_window_event(e));
  publish_capture();
  if (voice_ && tracker_) {
    const bool attached = tracker_->window().has_value();
    const WindowId fg = platform_.windows ? platform_.windows->foreground() : 0;
    if (!attached) voice_->cancel_listening();  // the game window is gone
    else voice_->on_target_foreground(tracker_->is_game_window(fg));
  }
}

void App::apply_target_events(TargetTracker::Events e) {
  for (auto& n : e.notices) {
    notifications_.notify(std::move(n));
  }
  if (e.attached_game && *e.attached_game != active_game_) {
    log::info("target", "game window of {} found: settings switch to it", *e.attached_game);
    switch_game(*e.attached_game);
  }
  if (voice_ && tracker_ && tracker_->window().has_value() != voice_game_window_) {
    voice_game_window_ = !voice_game_window_;
    voice_->on_game_presence_changed();  // the automatic voice thread count follows the game
  }
  if (textbox_.is_open() && tracker_ && !tracker_->window() && tracker_->state() != TargetState::normal_window) {
    apply_textbox(textbox_.force_close());
  }
  if (e.changed || !e.notices.empty()) {
    update_overlay();
    update_tray();
    // The keyboard thread must learn about a new / lost target now: a game window that was
    // already in front when we attached sends no foreground event (Skyrim SE needed an Alt+Tab).
    publish_capture();
    if (voice_ && tracker_ && tracker_->window()) {
      const WindowId fg = platform_.windows ? platform_.windows->foreground() : 0;
      voice_->on_target_foreground(tracker_->is_game_window(fg));
    }
  }
}

void App::handle_activate() {
  log::info("app", "second start: bringing the running ULANA forward");
  if (platform_.settings_window) platform_.settings_window->show();
  else notify(Severity::info, "app", "ULANA is already running (see the tray icon).");
}

void App::handle_tray(const TrayCommand& cmd) {
  switch (cmd.kind) {
    case TrayCommand::Kind::Quit:
      log::info("app", "quit requested from the tray");
      shutdown();
      platform_.timer.request_quit(0);
      return;
    case TrayCommand::Kind::OpenSettings:
      if (platform_.settings_window) platform_.settings_window->show();
      break;
    case TrayCommand::Kind::OpenUserFolder:
      if (!platform_.shell.open_folder(root_->user_root())) notify(Severity::warning, "tray", "Could not open the user folder.");
      break;
    case TrayCommand::Kind::OpenLogs:
      (void)platform_.fs.create_directories(root_->logs_dir(), "tray");
      if (!platform_.shell.open_folder(root_->logs_dir())) notify(Severity::warning, "tray", "Could not open the logs folder.");
      break;
    case TrayCommand::Kind::ToggleOverlay:
      set_overlay_visible(!overlay_visible_);
      break;
    case TrayCommand::Kind::ToggleMic:
      toggle_mic();
      break;
    case TrayCommand::Kind::AttachWindow:
    case TrayCommand::Kind::AttachNone:
    case TrayCommand::Kind::AttachAuto:
      handle_attach(cmd);
      break;
  }
  update_tray();
}

void App::set_overlay_visible(bool visible) {
  overlay_visible_ = visible;
  log::info("overlay", "overlay {} from the tray", visible ? "shown" : "hidden");
  on_overlay_visibility_changed();
}

// --- Overlay / target ---
void App::handle_attach(const TrayCommand& cmd) {
  if (!tracker_) {
    notify(Severity::warning, "target", "Window tracking is not available on this system.");
    return;
  }
  switch (cmd.kind) {
    case TrayCommand::Kind::AttachWindow: {
      auto e = tracker_->attach_user_pick(cmd.window);
      if (tracker_->window()) {
        // Remember the pick for this game ([Game] target_exe).
        game_settings_->set("target_exe", tracker_->window()->exe_name);
        notify(Severity::info, "target", "Overlay attached to " + tracker_->window()->title + ".");
      }
      apply_target_events(std::move(e));
      break;
    }
    case TrayCommand::Kind::AttachNone:
      apply_target_events(tracker_->attach_none());
      break;
    case TrayCommand::Kind::AttachAuto:
      game_settings_->set("target_exe", std::string());
      apply_target_events(tracker_->set_automatic());
      apply_target_events(tracker_->poll(active_game_, ""));
      break;
    default: break;
  }
}

std::vector<WindowChoice> App::window_candidates() const {
  std::vector<WindowChoice> out;
  if (!platform_.windows) return out;
  for (const auto& w : TargetSelector::candidates(platform_.windows->list_top_level(), platform_.windows->self_pid())) {
    out.push_back({w.id, w.title + " \xE2\x80\x94 " + w.exe_name});
  }
  return out;
}

void App::fill_tray_windows(TrayMenuModel& menu) const {
  menu.automatic_target = !tracker_ || tracker_->automatic();
  menu.attached_label = attached_description();
  // The window list is built when the tray menu opens (ITray asks), not on every update.
  menu.windows = tray_window_cache_;
}

void App::refresh_tray_windows() {
  tray_window_cache_ = window_candidates();
  update_tray();
}

std::string App::attached_description() const {
  if (!tracker_) return ", overlay as a normal window";
  switch (tracker_->state()) {
    case TargetState::waiting: return ", waiting for the game window";
    case TargetState::normal_window: return ", overlay as a normal window";
    case TargetState::attached:
    case TargetState::hidden: return tracker_->window() ? ", attached to " + tracker_->window()->title : std::string();
  }
  return {};
}

std::string App::target_label() const {
  const std::string d = attached_description();
  return d.size() > 2 ? d.substr(2) : d;
}

void App::test_overlay() {
  test_until_ = platform_.clock.now() + kTestOverlay;
  log::info("overlay", "test overlay for 10 s");
  update_overlay();
  schedule();
}

OverlayModel App::build_overlay_model() const {
  OverlayModel m;
  m.style = overlay_style_from(*game_settings_);
  m.notifications = notifications_.active();
  m.normal_window = tracker_ ? tracker_->state() == TargetState::normal_window : true;
  if (test_until_ && platform_.clock.now() < *test_until_) {
    m.subtitle_speaker = "Mira:";
    m.subtitle_text = "This is how a line of an NPC will look in the subtitles.";
    m.status = "Your turn \xE2\x80\x94 test overlay";
    if (m.notifications.empty()) {
      Notification n{.severity = Severity::info, .text = "Notifications appear here.", .source = "test"};
      m.notifications.push_back(n);
    }
  }
  if (engine_) {
    const auto& ov = engine_->overlay();
    if (!m.subtitle_text && ov.subtitle_text && !game_shows_subtitles_only()) {
      m.subtitle_speaker = ov.subtitle_speaker;
      m.subtitle_text = ov.subtitle_text;
    }
    if (!m.status && !ov.status.empty()) m.status = ov.status;
  }
  if (!m.status && voice_) {
    if (auto st = voice_->status_text(); !st.empty()) m.status = st;
  }
  if (voice_) m.mic_indicator = std::string(mic_indicator_text(voice_->mic_indicator()));
  fill_textbox_model(m);
  fill_history_model(m);
  fill_panel_model(m);
  return m;
}

void App::set_history_open(bool open) {
  const bool was = history_.is_open();
  if (open) history_.open();
  else history_.close();
  // Window-focus mode: the overlay takes the keyboard (wheel, Esc) while the history is open.
  if (platform_.overlay && modes_.text_input == TextInputMode::WindowFocus && was != open) {
    if (open) platform_.overlay->request_focus();
    else platform_.overlay->release_focus();
  }
  update_overlay();
  publish_capture();
  update_game_input_policy();  // the game pauses while the history is open
}

void App::fill_history_model(OverlayModel& m) const {
  m.history.open = history_.is_open() && m.style.history.enabled;
  m.history.visible = std::max(1, m.style.history_lines);
  m.history.focus_mode = modes_.text_input == TextInputMode::WindowFocus;
  if (!m.history.open || !engine_) return;
  for (const auto& e : engine_->overlay().history) {
    HistoryLineView v;
    switch (e.kind) {
      case engine::HistoryEntry::Kind::Line: v.kind = HistoryLineView::Kind::line; break;
      case engine::HistoryEntry::Kind::Event: v.kind = HistoryLineView::Kind::event; break;
      case engine::HistoryEntry::Kind::Narration: v.kind = HistoryLineView::Kind::narration; break;
      case engine::HistoryEntry::Kind::Vanilla: v.kind = HistoryLineView::Kind::vanilla; break;
      case engine::HistoryEntry::Kind::Switch: v.kind = HistoryLineView::Kind::switch_; break;
      case engine::HistoryEntry::Kind::System: v.kind = HistoryLineView::Kind::system; break;
    }
    v.speaker = e.speaker;
    v.text = e.text;
    m.history.lines.push_back(std::move(v));
  }
  m.history.first = history_.first_visible(static_cast<int>(m.history.lines.size()), m.history.visible);
}

void App::update_overlay() {
  if (!platform_.overlay || !game_settings_) return;
  IOverlay& ov = *platform_.overlay;
  const bool enabled = overlay_visible_ && game_settings_->get_bool("overlay_enabled");
  const TargetState state = tracker_ ? tracker_->state() : TargetState::normal_window;
  if (state == TargetState::attached || state == TargetState::hidden) {
    const WindowId id = tracker_->window()->id;
    if (id != overlay_attached_to_) {
      ov.attach(id);
      overlay_attached_to_ = id;
    } else {
      ov.update_geometry();
    }
    ov.set_visible(enabled && (state == TargetState::attached || textbox_open()));
  } else if (state == TargetState::normal_window) {
    overlay_attached_to_ = 0;
    ov.show_normal_window();
    ov.set_visible(enabled);
  } else {
    overlay_attached_to_ = 0;
    ov.detach();
  }
  ov.set_model(build_overlay_model());
}

void App::on_overlay_visibility_changed() { update_overlay(); }

void App::on_overlay_model_changed() {
  if (platform_.overlay && game_settings_) platform_.overlay->set_model(build_overlay_model());
}

void App::tick() {
  const SteadyTime now = platform_.clock.now();
  if (save_due_ && now >= *save_due_) {
    save_due_.reset();
    if (game_settings_ && game_settings_->dirty()) (void)game_settings_->save();
    if (app_settings_ && app_settings_->dirty()) {
      (void)app_settings_->save();
      apply_app_settings();
    }
  }
  if (tracker_ && next_poll_ && now >= *next_poll_) {
    apply_target_events(tracker_->poll(active_game_, game_settings_->get_string("target_exe")));
    next_poll_.reset();
  }
  if (tracker_ && next_flags_ && now >= *next_flags_) {
    apply_target_events(tracker_->refresh_flags());
    next_flags_.reset();
  }
  if (test_until_ && now >= *test_until_) {
    test_until_.reset();
    update_overlay();
  }
  tick_input(now);
  if (voice_) voice_->tick();
  if (link_ && (!next_link_tick_ || now >= *next_link_tick_)) {
    link_->tick();
    next_link_tick_ = now + std::chrono::milliseconds(250);
  }
  if (redraw_due_ && now >= *redraw_due_) {
    redraw_due_.reset();
    if (platform_.settings_window) platform_.settings_window->request_redraw();
  }
  const bool expired = notifications_.expire();
  if (expired || notifications_.has_active_error() != tray_error_shown_) update_tray();
  schedule();
}

void App::schedule() {
  const SteadyTime now = platform_.clock.now();
  if (tracker_) {
    const bool waiting = tracker_->automatic() && tracker_->state() == TargetState::waiting;
    if (waiting && !next_poll_) next_poll_ = now + kTargetPoll;
    const bool attached = tracker_->window().has_value();
    if (attached && !next_flags_) next_flags_ = now + kFlagsPoll;
  }
  std::optional<SteadyTime> next = save_due_;
  auto consider = [&](std::optional<SteadyTime> t) {
    if (t && (!next || *t < *next)) next = t;
  };
  consider(notifications_.next_expiry());
  consider(next_poll_);
  consider(next_flags_);
  consider(test_until_);
  consider(input_deadline());
  if (voice_) consider(voice_->next_deadline());
  consider(redraw_due_);
  // The game link's heartbeat and timeout while a game is (or was just) connected.
  if (link_ && link_->state() != protocol::GameLink::State::Idle) consider(next_link_tick_ ? next_link_tick_ : std::optional<SteadyTime>(now));
  if (next) platform_.timer.wake_at(*next);
}

void App::update_tray() {
  if (!platform_.tray) return;
  tray_error_shown_ = notifications_.has_active_error();
  platform_.tray->set_state(tray_error_shown_ ? TrayState::error : TrayState::idle);
  platform_.tray->set_tooltip(tray_tooltip());
  TrayMenuModel menu;
  menu.overlay_visible = overlay_visible_;
  menu.mic_available = voice_ && voice_->mic_available();
  menu.mic_on = voice_ && voice_->mic_enabled();
  fill_tray_windows(menu);
  platform_.tray->set_menu(menu);
}

std::string App::tray_tooltip() const {
  std::string t = "ULANA \xE2\x80\x94 " + game_label(active_game_);
  if (const std::string g = game_mod_status(); !g.empty()) t += " (" + g + ")";
  t += attached_description();
  if (notifications_.has_active_error()) t += " (error, see the logs)";
  return t;
}

void App::shutdown() {
  if (shut_down_ || !started_) return;
  shut_down_ = true;
  if (textbox_.is_open()) {
    const bool focus = textbox_.mode() == TextInputMode::WindowFocus;
    textbox_.force_close();
    if (focus && platform_.overlay) platform_.overlay->release_focus();
  }
  text_sink_ = &default_sink_;
  // Running model jobs stop (files kept for a resume) before their worker is joined.
  if (jobs_)
    for (const auto& j : jobs_->jobs()) jobs_->cancel(j.id);
  jobs_worker_.reset();
  jobs_.reset();
  if (link_ && link_->connected()) link_->send("notification", {{"severity", "info"}, {"text", "ULANA is closing."}});
  link_.reset();
  if (transport_) transport_->stop();
  transport_.reset();
  engine_.reset();  // the conversation ends; its memories are saved before the voices go
  phonemes_.reset();  // Its files removed, its jobs cancelled, before the lipsync service goes with the voices
  voice_.reset();  // workers joined, audio device closed
  if (game_settings_ && game_settings_->dirty()) (void)game_settings_->save();
  if (app_settings_ && app_settings_->dirty()) (void)app_settings_->save();
  log::info("app", "ULANA stopped");
  log::shutdown();
}

}  // namespace ulana

namespace ulana {
// --- Input ---

void App::recompute_modes() {
  TextInputMode preferred = active_profile().text_input_mode;
  if (game_settings_ && catalog_.find("text_input_mode") && game_settings_->catalog().find("text_input_mode")) {
    const std::string& m = game_settings_->get_string("text_input_mode");
    if (m == "key_capture") preferred = TextInputMode::KeyCapture;
    else if (m == "window_focus") preferred = TextInputMode::WindowFocus;
  }
  modes_ = derive_modes(platform_.caps, preferred);
}

std::vector<KeyBinding> App::current_bindings() const {
  std::vector<KeyBinding> out;
  if (!game_settings_) return out;
  for (const char* action : {"speak", "talk", "npc_speak_again", "describe_event", "history", "participants"}) {
    const std::string id = std::string(action) + "_hotkey";
    if (!game_settings_->catalog().find(id)) continue;
    KeyBinding b;
    b.action = action;
    if (auto parsed = parse_binding(game_settings_->get_string(id))) {
      b.code = parsed->code;
      b.ctrl = parsed->ctrl;
      b.shift = parsed->shift;
      b.alt = parsed->alt;
      b.altgr = parsed->altgr;
    }
    b.left_to_mod = active_profile().keys_left_to_mod.contains(action);
    out.push_back(std::move(b));
  }
  return out;
}

void App::publish_capture() {
  if (!platform_.keyboard) return;
  CaptureSnapshot s;
  const WindowId fg = platform_.windows ? platform_.windows->foreground() : 0;
  s.target_foreground = tracker_ && tracker_->is_game_window(fg);
  s.overlay_focused = platform_.overlay && fg != 0 && fg == platform_.overlay->window_id();
  s.global_hotkeys = modes_.global_hotkeys;
  s.box_open = textbox_.is_open();
  s.guard = textbox_.guard_active();
  s.mode = textbox_.is_open() ? textbox_.mode() : modes_.text_input;
  s.recording = recording_action_.has_value();
  s.input_allowed = textbox_.input_allowed();
  s.history_open = history_.is_open();
  s.panel_open = panel_.is_open();
  s.bindings = current_bindings();
  platform_.keyboard->publish(s);
}

void App::apply_textbox(const TextBoxController::Output& o) {
  if (o.notice) notifications_.notify(*o.notice);
  if (o.request_focus && platform_.overlay) platform_.overlay->request_focus();
  if (o.release_focus && platform_.overlay) platform_.overlay->release_focus();
  if (o.focus_not_returned) log::warn("input", "the game did not get the keyboard focus back within 500 ms");
  if (o.sent) {
    if (o.sent_as_event) text_sink_->on_event_text(*o.sent);
    else text_sink_->on_player_line(*o.sent);
  }
  if (o.cancelled) log::info("input", "text box cancelled");
  if (o.changed || o.notice || o.sent) {
    update_overlay();
    publish_capture();
  }
  if (voice_) voice_->set_textbox_open(textbox_.is_open());  // open mic pauses while typing
  update_game_input_policy();  // Pause / block keys while typing
}

void App::handle_input(const UiMessage& message) {
  if (const auto* h = std::get_if<HotkeyEvent>(&message)) {
    // The game forbids input: no hotkey acts (the keys go to the game, HotkeyRouter); a key
    // already held when input stopped still ends (its release cancels nothing that runs).
    if (!textbox_.input_allowed() && h->down) return;
    if (voice_) voice_->on_hotkey(h->action, h->down);  // Talk = microphone, Speak cancels push-to-talk
    if (!h->down || h->action == "talk") return;
    log::debug("input", "hotkey {}", h->action);
    if (h->action == "speak") {
      // Speak toggles the box: a second press cancels it (ignored during the 250 ms guard).
      if (textbox_.is_open()) {
        apply_textbox(textbox_.mode() == TextInputMode::WindowFocus ? textbox_.on_focus_cancel()
                                                                    : textbox_.on_key(KeyEvent{"Escape"}));
      } else {
        apply_textbox(textbox_.open(false, modes_.text_input));
      }
    } else if (h->action == "describe_event") {
      if (!textbox_.is_open()) apply_textbox(textbox_.open(true, modes_.text_input));
    } else if (h->action == "history") {
      if (!textbox_.is_open()) set_history_open(!history_.is_open());
    } else if (h->action == "participants") {
      // Opens only: while it is open its key types (Esc closes it).
      if (!textbox_.is_open() && !panel_.is_open()) set_participants_open(true);
    } else if (h->action == "npc_speak_again") {
      // An empty reaction makes the characters speak again.
      if (engine_) engine_->post(engine::NpcReaction{"", false}, true);
      else notify(Severity::info, "input", "NPCs speak again (no conversation engine).");
    }
  } else if (const auto* k = std::get_if<KeyEvent>(&message)) {
    if (recording_action_) {
      record_key(*k);
    } else if (panel_.is_open() && !textbox_.is_open()) {
      apply_panel(panel_.on_key(*k, panel_context()));
    } else if (history_.is_open() && !textbox_.is_open()) {
      const std::size_t lines = engine_ ? engine_->overlay().history.size() : 0;
      const int visible = game_settings_ ? static_cast<int>(game_settings_->get_int("history_lines")) : 12;
      if (history_.on_key(k->code, static_cast<int>(lines), visible)) {
        if (!history_.is_open()) set_history_open(false);
        else update_overlay();
      }
    } else {
      apply_textbox(textbox_.on_key(*k));
    }
  } else if (std::holds_alternative<HistoryClosed>(message)) {
    set_history_open(false);
  } else if (const auto* c = std::get_if<CharEvent>(&message)) {
    if (panel_.is_open() && !textbox_.is_open()) apply_panel(panel_.on_char(c->utf8, panel_context()));
    else apply_textbox(textbox_.on_char(c->utf8));
  } else if (const auto* f = std::get_if<FocusReport>(&message)) {
    apply_textbox(textbox_.on_focus_report(f->game_foreground));
  } else if (const auto* t = std::get_if<FocusTextSubmitted>(&message)) {
    apply_textbox(textbox_.on_focus_text(t->text));
  } else if (std::holds_alternative<FocusTextCancelled>(message)) {
    apply_textbox(textbox_.on_focus_cancel());
  }
}

void App::tick_input(SteadyTime now) {
  apply_textbox(textbox_.tick());
  if (textbox_.state() == TextBoxController::State::returning_focus && platform_.windows && tracker_ && tracker_->window()) {
    apply_textbox(textbox_.on_focus_report(platform_.windows->foreground() == tracker_->window()->id));
  }
  // Caret blink in the text box and the participants panel (the overlay renders only when told).
  if ((textbox_.is_open() || panel_.is_open()) && caret_due_ && now >= *caret_due_) {
    caret_due_.reset();
    on_overlay_model_changed();
  }
}

std::optional<SteadyTime> App::input_deadline() const {
  std::optional<SteadyTime> d = textbox_.deadline();
  if (textbox_.state() == TextBoxController::State::returning_focus) {
    const SteadyTime soon = platform_.clock.now() + std::chrono::milliseconds(50);
    if (!d || soon < *d) d = soon;
  }
  if (textbox_.is_open() || panel_.is_open()) {  // the caret blinks in both modes
    // Every 250 ms: the blink restarts at each key (the caret stays on while typing), drawn on time.
    if (!caret_due_) caret_due_ = platform_.clock.now() + std::chrono::milliseconds(250);
    if (!d || *caret_due_ < *d) d = caret_due_;
  }
  return d;
}

void App::fill_textbox_model(OverlayModel& m) const {
  m.textbox.open = textbox_.is_open();
  m.textbox.event_mode = textbox_.event_mode();
  m.textbox.guard = textbox_.guard_active();
  m.textbox.text = textbox_.text();
  m.textbox.cursor = textbox_.cursor();
  m.textbox.focus_mode = textbox_.mode() == TextInputMode::WindowFocus;
}

bool App::textbox_open() const { return textbox_.is_open(); }

void App::set_input_allowed(bool allowed, std::string reason) {
  log::info("input", "input {} {}", allowed ? "allowed" : "not allowed", reason);
  textbox_.set_input_allowed(allowed, std::move(reason));
  if (!allowed && textbox_.is_open()) apply_textbox(textbox_.force_close());
  if (!allowed && voice_) voice_->cancel_listening();
  publish_capture();
}

void App::apply_input_setting(std::string_view id) {
  const SettingDefinition* d = catalog_.find(id);
  if (!d) return;
  if (d->section == "Hotkeys" || id == "text_input_mode") {
    recompute_modes();
    publish_capture();
  }
}

// --- Hotkeys tab "Set" ---
void App::start_recording(std::string action) {
  recording_action_ = std::move(action);
  record_error_.clear();
  publish_capture();
}

void App::cancel_recording() {
  recording_action_.reset();
  publish_capture();
}

void App::record_key(const KeyEvent& k) {
  const std::string action = *recording_action_;
  recording_action_.reset();
  if (k.code == "Escape" && !k.ctrl && !k.shift && !k.alt && !k.altgr) {
    publish_capture();
    return;
  }
  ParsedBinding b;
  if (!(k.code == "Backspace" && !k.ctrl && !k.shift && !k.alt && !k.altgr)) {
    b.code = k.code;
    b.ctrl = k.ctrl;
    b.shift = k.shift;
    b.alt = k.alt;
    b.altgr = k.altgr;
  }
  if (action.starts_with("mod:")) {
    for (const auto& s : mod_settings())
      if (s.id == action.substr(4)) set_mod_key(s, format_binding(b));
  } else {
    set_binding(action, format_binding(b));
  }
  publish_capture();
}

bool App::set_binding(const std::string& action, const std::string& text) {
  auto bindings = current_bindings();
  for (auto& b : bindings) {
    if (b.action != action) continue;
    auto parsed = parse_binding(text);
    if (!parsed) {
      record_error_ = "Not a valid key: " + text;
      record_error_action_ = action;
      return false;
    }
    b.code = parsed->code;
    b.ctrl = parsed->ctrl;
    b.shift = parsed->shift;
    b.alt = parsed->alt;
    b.altgr = parsed->altgr;
  }
  // Only a clash with the key being set refuses it: an older clash elsewhere (e.g. a profile that
  // binds Speak to the Talk default) must not block every change.
  std::vector<KeyBinding> involved;
  for (const auto& b : bindings) {
    if (b.action == action) involved.insert(involved.begin(), b);
    else involved.push_back(b);
  }
  std::optional<std::pair<std::string, std::string>> dup;
  for (std::size_t i = 1; i < involved.size() && !involved.empty() && !dup; ++i) {
    if (auto d = find_duplicate_binding({involved[0], involved[i]})) dup = d;
  }
  if (dup) {
    const std::string other = dup->first == action ? dup->second : dup->first;
    record_error_ = "That key is already used by \"" + action_name(other) + "\".";
    record_error_action_ = action;
    notify(Severity::warning, "input", record_error_);
    return false;
  }
  // Nor a key the game's mod uses (Game Mod tab).
  if (const auto mine = parse_binding(text); mine && !mine->code.empty())
    for (const auto& s : mod_settings()) {
      if (s.type != ModSetting::Type::Key) continue;
      const nlohmann::json v = mod_value(s);
      const auto theirs = v.is_string() ? parse_binding(v.get<std::string>()) : std::nullopt;
      if (theirs && format_binding(*theirs) == format_binding(*mine)) {
        record_error_ = "That key is already used by the game mod's \"" + s.label + "\".";
        record_error_action_ = action;
        notify(Severity::warning, "input", record_error_);
        return false;
      }
    }
  record_error_.clear();
  record_error_action_.clear();
  return game_settings_->set(action + "_hotkey", text);
}

std::string App::action_name(const std::string& action) const {
  if (const SettingDefinition* d = catalog_.find(action + "_hotkey")) return d->name;
  return action;
}

std::string App::key_label(const std::string& binding_text) const {
  auto b = parse_binding(binding_text);
  if (!b) return binding_text;
  return binding_label(*b, [this](std::string_view code) {
    return platform_.keyboard ? platform_.keyboard->key_label(code) : std::string(code);
  });
}

}  // namespace ulana
