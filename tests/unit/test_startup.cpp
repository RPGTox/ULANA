// Startup checks (including a read-only folder).
#include <catch2/catch_test_macros.hpp>

#include "core/app/app.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/platform/fakes.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
PlatformCapabilities caps() {
  PlatformCapabilities c;
  c.global_keys = c.key_capture = c.overlay_over_window = c.window_tracking = c.tray = true;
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
  App make() { return App({.fs = fs, .clock = clock, .caps = caps(), .shell = shell, .timer = timer, .tray = &tray}); }
};
}  // namespace

TEST_CASE("unwritable user folder: message, exit code 2, nothing written") {
  Env e;
  e.fs.make_read_only(P("D:/ulana"));
  App app = e.make();
  auto r = app.start(P("D:/ulana"));
  REQUIRE_FALSE(r.ok);
  REQUIRE(r.exit_code == 2);
  REQUIRE(e.shell.fatal.size() == 1);
  REQUIRE(e.shell.fatal[0].find("read-only") != std::string::npos);
  REQUIRE(e.fs.files().empty());
}

TEST_CASE("temp folder is emptied and leftover .tmp files are removed at start") {
  Env e;
  e.fs.seed(P("D:/ulana/user/temp/old.wav"), "x");
  e.fs.seed(P("D:/ulana/user/temp/sub/deep.txt"), "x");
  e.fs.seed(P("D:/ulana/user/app.ini.tmp-4242"), "half written");
  e.fs.seed(P("D:/ulana/user/games/bg3/config.ini.tmp-77"), "half written");
  e.fs.seed(P("D:/ulana/user/games/bg3/notes.txt"), "keep me");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE_FALSE(e.fs.exists(P("D:/ulana/user/temp/old.wav")));
  REQUIRE_FALSE(e.fs.exists(P("D:/ulana/user/temp/sub/deep.txt")));
  REQUIRE_FALSE(e.fs.exists(P("D:/ulana/user/app.ini.tmp-4242")));
  REQUIRE_FALSE(e.fs.exists(P("D:/ulana/user/games/bg3/config.ini.tmp-77")));
  REQUIRE(e.fs.exists(P("D:/ulana/user/games/bg3/notes.txt")));
  REQUIRE(e.fs.exists(P("D:/ulana/user/temp")));
  app.shutdown();
}

TEST_CASE("quit from the tray saves pending settings and asks the loop to stop") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.app_settings().set("ui_scale", 1.5));
  app.handle(TrayCommand{TrayCommand::Kind::Quit});
  REQUIRE(e.timer.quit_code == 0);
  REQUIRE(e.fs.read_text(P("D:/ulana/user/app.ini")).value().find("ui_scale = 1.5\n") != std::string::npos);
}
