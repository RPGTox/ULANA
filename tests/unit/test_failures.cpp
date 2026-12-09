// Every failure the core can see gives exactly one notification and a log line naming the
// cause, and the client keeps running.
#include <catch2/catch_test_macros.hpp>

#include <mutex>
#include <string>
#include <vector>

#include "core/app/app.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/log/log.hpp"
#include "core/platform/fakes.hpp"
#include "fake_overlay.hpp"
#include "fake_window_system.hpp"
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
  FakeKeyboard keyboard;
  FakeWindowSystem ws;
  std::vector<std::string> log_lines;
  std::mutex m;
  Env() {
    log::set_observer([this](log::Level, std::string_view tag, std::string_view msg) {
      std::lock_guard lock(m);
      log_lines.push_back("[" + std::string(tag) + "] " + std::string(msg));
    });
  }
  ~Env() { log::set_observer(nullptr); }
  App make() {
    return App({.fs = fs, .clock = clock, .caps = caps(), .shell = shell, .timer = timer, .tray = &tray, .windows = &ws,
                .keyboard = &keyboard});
  }
  int count_notifications(const App& app, Severity s, std::string_view needle) {
    int n = 0;
    for (const auto& x : const_cast<App&>(app).notifications().history()) n += x.severity == s && x.text.find(needle) != std::string::npos;
    return n;
  }
  bool logged(std::string_view needle) {
    std::lock_guard lock(m);
    for (const auto& l : log_lines) {
      if (l.find(needle) != std::string::npos) return true;
    }
    return false;
  }
};
}  // namespace

TEST_CASE("refused write: warning notification + log line with path and caller") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE_FALSE(e.fs.write_atomic(P("C:/Windows/evil.txt"), "x", "test-module"));
  REQUIRE(e.count_notifications(app, Severity::warning, "outside its folder") == 1);
  REQUIRE(e.logged("[fs] refused write " + ts("C:/Windows/evil.txt") + " by test-module"));
  app.shutdown();
}

TEST_CASE("corrupt settings file: error notification naming the moved file + log") {
  Env e;
  e.fs.seed(P("D:/ulana/user/app.ini"), "garbage\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(e.count_notifications(app, Severity::error, "app.corrupt-") == 1);
  REQUIRE(e.logged("is damaged"));
  app.shutdown();
}

TEST_CASE("invalid game profile: warning notification + log, others still load") {
  Env e;
  e.fs.seed(P("D:/ulana/games/broken/game.json"), "{ nope");
  e.fs.seed(P("D:/ulana/games/fine/game.json"), R"({"format":1,"id":"fine","display_name":"Fine"})");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(e.count_notifications(app, Severity::warning, "'broken' skipped") == 1);
  REQUIRE(e.logged("'broken' skipped"));
  REQUIRE(app.profiles().find("fine"));
  app.shutdown();
}

TEST_CASE("target lost, exclusive fullscreen, access mismatch: one notification each") {
  Env e;
  e.fs.seed(P("D:/ulana/games/bg3/game.json"),
            R"({"format":1,"id":"bg3","display_name":"BG3","window":{"windows":{"exe":["bg3.exe"]}}})");
  e.ws.add(1, 10, "bg3.exe", "BG3", {0, 0, 1600, 900});
  e.ws.fg = 1;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);

  e.ws.get(1)->exclusive_fullscreen = true;
  e.clock.advance(std::chrono::milliseconds(1100));
  app.tick();
  app.tick();
  REQUIRE(e.count_notifications(app, Severity::warning, "exclusive fullscreen") == 1);

  e.ws.get(1)->access_mismatch = true;
  e.clock.advance(std::chrono::milliseconds(1100));
  app.tick();
  REQUIRE(e.count_notifications(app, Severity::warning, "same level") == 1);

  e.ws.remove(1);
  app.handle(WindowEvent{WindowEvent::Kind::Destroyed, 1});
  REQUIRE(e.count_notifications(app, Severity::info, "game window was closed") == 1);
  REQUIRE(e.logged("game window closed"));
  app.shutdown();
}

TEST_CASE("duplicate hotkey: warning naming the holder") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE_FALSE(app.set_binding("npc_speak_again", "AltGr+KeyU"));
  REQUIRE(e.count_notifications(app, Severity::warning, "already used by \"Speak (text box)\"") == 1);
  app.shutdown();
}

TEST_CASE("input not allowed: the box is refused without a notification") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  app.set_input_allowed(false, "a menu is open");
  app.handle(HotkeyEvent{"speak", true});
  REQUIRE_FALSE(app.textbox().is_open());
  REQUIRE(e.count_notifications(app, Severity::info, "Input not allowed") == 0);
  app.shutdown();
}

TEST_CASE("the startup block names everything support needs") {
  Env e;
  e.fs.seed(P("D:/ulana/user/games/generic/config.ini"), "[Overlay]\nfuture_key = 1\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  for (const char* needle : {"ULANA ", "OS: ", "root: ", "user folder: ", "capabilities: ", "active game: ",
                             "game profile(s)", "app.ini created", "kept unknown key Overlay.future_key"}) {
    INFO(needle);
    REQUIRE(e.logged(needle));
  }
  app.shutdown();
}
