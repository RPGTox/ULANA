// App start with every platform object faked.
#include <catch2/catch_test_macros.hpp>

#include "core/app/app.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/log/log.hpp"
#include "core/platform/fakes.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
PlatformCapabilities windows_caps() {
  PlatformCapabilities c;
  c.global_keys = c.key_capture = c.overlay_over_window = c.window_tracking = c.tray = true;
  c.path_case_insensitive = true;
  c.platform_key = "windows";
  c.os_description = "test";
  return c;
}
}  // namespace

TEST_CASE("start creates the user folder, logs, app.ini and the generic game settings") {
  FakeFileSystem fs;
  FakeClock clock;
  FakeShell shell;
  FakeWakeTimer timer;
  FakeTray tray;
  App app({.fs = fs, .clock = clock, .caps = windows_caps(), .shell = shell, .timer = timer, .tray = &tray});
  auto r = app.start(P("D:/ulana"));
  REQUIRE(r.ok);
  REQUIRE(shell.fatal.empty());
  REQUIRE(fs.exists(P("D:/ulana/user/app.ini")));
  REQUIRE(fs.exists(P("D:/ulana/user/logs/client.log")));
  REQUIRE(fs.exists(P("D:/ulana/user/games/generic/config.ini")));
  REQUIRE(app.active_game() == "generic");
  const auto log_text = fs.read_text(P("D:/ulana/user/logs/client.log")).value();
  REQUIRE(log_text.find("[app] ULANA ") != std::string::npos);
  REQUIRE(log_text.find("capabilities: global_keys=true") != std::string::npos);
  REQUIRE(tray.state == TrayState::idle);
  app.shutdown();
  for (const auto& f : fs.files()) {
    REQUIRE(starts_with(to_utf8(f), ts("D:/ulana/")));  // nothing written outside the root
  }
}

TEST_CASE("bad portable.ini stops with exit code 2 and a message") {
  FakeFileSystem fs;
  FakeClock clock;
  FakeShell shell;
  FakeWakeTimer timer;
  fs.seed(P("D:/ulana/portable.ini"), "garbage line\n");
  App app({.fs = fs, .clock = clock, .caps = windows_caps(), .shell = shell, .timer = timer});
  auto r = app.start(P("D:/ulana"));
  REQUIRE_FALSE(r.ok);
  REQUIRE(r.exit_code == 2);
  REQUIRE(shell.fatal.size() == 1);
}

TEST_CASE("last_game is restored at the next start") {
  FakeFileSystem fs;
  FakeClock clock;
  FakeShell shell;
  FakeWakeTimer timer;
  fs.seed(P("D:/ulana/games/bg3/game.json"), R"({"format":1,"id":"bg3","display_name":"Baldur's Gate 3"})");
  {
    App app({.fs = fs, .clock = clock, .caps = windows_caps(), .shell = shell, .timer = timer});
    REQUIRE(app.start(P("D:/ulana")).ok);
    REQUIRE(app.switch_game("bg3"));
    app.shutdown();
  }
  App again({.fs = fs, .clock = clock, .caps = windows_caps(), .shell = shell, .timer = timer});
  REQUIRE(again.start(P("D:/ulana")).ok);
  REQUIRE(again.active_game() == "bg3");
  REQUIRE(again.active_profile().display_name == "Baldur's Gate 3");
  again.shutdown();
}
