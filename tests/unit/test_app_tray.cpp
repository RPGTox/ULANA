// App wiring: second instance, tray menu.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

#include "core/app/app.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/platform/fakes.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
PlatformCapabilities caps(bool tray = true) {
  PlatformCapabilities c;
  c.global_keys = c.key_capture = c.overlay_over_window = c.window_tracking = true;
  c.tray = tray;
  c.path_case_insensitive = true;
  c.platform_key = "windows";
  return c;
}
struct Env {
  FakeFileSystem fs;
  FakeClock clock;
  FakeShell shell;
  FakeWakeTimer timer;
  FakeTray tray;
  FakeSettingsWindow window;
};
}  // namespace

TEST_CASE("second instance: the settings window comes forward") {
  Env e;
  e.fs.seed(P("D:/ulana/user/app.ini"), "[Client]\nstart_in_tray = true\n");
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(), .shell = e.shell, .timer = e.timer, .tray = &e.tray,
           .settings_window = &e.window});
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(e.window.shown == 0);  // started in the tray
  app.handle(ActivateRequest{});
  REQUIRE(e.window.shown == 1);
  app.shutdown();
}

TEST_CASE("second instance without a settings window: a notification says ULANA is running") {
  Env e;
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(), .shell = e.shell, .timer = e.timer, .tray = &e.tray});
  REQUIRE(app.start(P("D:/ulana")).ok);
  app.handle(ActivateRequest{});
  REQUIRE_FALSE(app.notifications().history().empty());
  REQUIRE(app.notifications().history().back().text.find("already running") != std::string::npos);
  app.shutdown();
}

TEST_CASE("with a tray, a notification is listed in the settings window without opening it") {
  Env e;
  e.fs.seed(P("D:/ulana/user/app.ini"), "[Client]\nstart_in_tray = true\n");
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(), .shell = e.shell, .timer = e.timer, .tray = &e.tray,
           .settings_window = &e.window});
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE_FALSE(e.window.open);
  app.notify(Severity::warning, "test", "listed quietly");
  REQUIRE_FALSE(e.window.open);
  REQUIRE(app.window_notifications().back().text == "listed quietly");
  app.shutdown();
}

TEST_CASE("tray menu commands") {
  Env e;
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(), .shell = e.shell, .timer = e.timer, .tray = &e.tray,
           .settings_window = &e.window});
  REQUIRE(app.start(P("D:/ulana")).ok);
  app.handle(TrayCommand{TrayCommand::Kind::OpenUserFolder});
  app.handle(TrayCommand{TrayCommand::Kind::OpenLogs});
  REQUIRE(e.shell.opened.size() == 2);
  REQUIRE(to_utf8(e.shell.opened[0]) == ts("D:/ulana/user"));
  REQUIRE(to_utf8(e.shell.opened[1]) == ts("D:/ulana/user/logs"));
  app.handle(TrayCommand{TrayCommand::Kind::OpenSettings});
  REQUIRE(e.window.open);
  REQUIRE(e.tray.menu.overlay_visible);
  app.handle(TrayCommand{TrayCommand::Kind::ToggleOverlay});
  REQUIRE_FALSE(e.tray.menu.overlay_visible);
  REQUIRE_FALSE(e.tray.menu.mic_available);
  REQUIRE(e.tray.tooltip.rfind("ULANA", 0) == 0);
  app.shutdown();
}

TEST_CASE("tray state shows errors while an error notification is active") {
  Env e;
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(), .shell = e.shell, .timer = e.timer, .tray = &e.tray});
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(e.tray.state == TrayState::idle);
  app.notify(Severity::error, "test", "something broke");
  REQUIRE(e.tray.state == TrayState::error);
  e.clock.advance(std::chrono::seconds(9));
  app.tick();
  REQUIRE(e.tray.state == TrayState::idle);
  app.shutdown();
}

TEST_CASE("no tray capability: settings window opens at start and receives notifications") {
  Env e;
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(/*tray=*/false), .shell = e.shell, .timer = e.timer,
           .settings_window = &e.window});
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(e.window.open);
  app.notify(Severity::warning, "test", "shown in the window");
  REQUIRE(app.window_notifications().size() == 1);
  app.shutdown();
}

TEST_CASE("by default ULANA opens like any app: settings window at start") {
  Env e;
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(), .shell = e.shell, .timer = e.timer, .tray = &e.tray,
           .settings_window = &e.window});
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(e.window.open);
  REQUIRE_FALSE(app.app_settings().get_bool("start_in_tray"));
  app.shutdown();
}

TEST_CASE("start_in_tray = true starts with only the tray icon") {
  Env e;
  e.fs.seed(P("D:/ulana/user/app.ini"), "[Client]\nstart_in_tray = true\n");
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(), .shell = e.shell, .timer = e.timer, .tray = &e.tray,
           .settings_window = &e.window});
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE_FALSE(e.window.open);
  app.shutdown();
}

TEST_CASE("an installed model removes the voice warnings of the settings window, not the others") {
  Env e;
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(/*tray=*/false), .shell = e.shell, .timer = e.timer,
           .settings_window = &e.window});
  REQUIRE(app.start(P("D:/ulana")).ok);
  app.notify(Severity::error, "voices", "The voice models are missing.");
  app.notify(Severity::warning, "models", "Download failed.");
  app.notify(Severity::warning, "conversation", "kept");
  app.reload_models();
  REQUIRE(app.window_notifications().size() == 1);
  REQUIRE(app.window_notifications().front().text == "kept");
  app.shutdown();
}

TEST_CASE("the start screen does not ask for voices when Voice output is off, nor speech when Speech input is off") {
  Env e;
  std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "model_recipes" / "catalog.json", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  e.fs.seed(P("D:/ulana/model_recipes/catalog.json"), ss.str());
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(/*tray=*/false), .shell = e.shell, .timer = e.timer,
           .settings_window = &e.window});
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.start_screen_due());
  REQUIRE(app.game_settings().set("tts_enabled", false));
  REQUIRE(app.start_screen_due());  // speech recognition still missing
  REQUIRE(app.game_settings().set("stt_enabled", false));
  REQUIRE_FALSE(app.start_screen_due());
  for (const auto& s : app.model_status()) REQUIRE(s.declined);
  app.shutdown();
}

TEST_CASE("Stay in the tray: on, closing the window keeps ULANA; off, it quits and Start in the tray goes off") {
  Env e;
  App app({.fs = e.fs, .clock = e.clock, .caps = caps(), .shell = e.shell, .timer = e.timer, .tray = &e.tray,
           .settings_window = &e.window});
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.app_settings().get_bool("stay_in_tray"));
  app.app_settings().set("start_in_tray", true);
  app.settings_window_closed();
  REQUIRE_FALSE(e.timer.quit_code.has_value());
  app.app_settings().set("stay_in_tray", false);
  REQUIRE_FALSE(app.app_settings().get_bool("start_in_tray"));
  app.settings_window_closed();
  REQUIRE(e.timer.quit_code == std::optional<int>(0));
  app.shutdown();
}
