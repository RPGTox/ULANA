// Hotkeys and text box wiring through the App.
#include <catch2/catch_test_macros.hpp>

#include "core/app/app.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/platform/fakes.hpp"
#include "fake_overlay.hpp"
#include "fake_window_system.hpp"
#include "test_support.hpp"

using namespace ulana;
using namespace std::chrono_literals;

namespace {
PlatformCapabilities caps(bool key_capture = true) {
  PlatformCapabilities c;
  c.global_keys = true;
  c.key_capture = key_capture;
  c.overlay_over_window = c.window_tracking = c.tray = true;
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
  FakeOverlay overlay;
  FakeKeyboard keyboard;
  FakeWindowSystem ws;
  Env() {
    fs.seed(P("D:/ulana/games/bg3/game.json"),
            R"({"format":1,"id":"bg3","display_name":"Baldur's Gate 3","window":{"windows":{"exe":["bg3.exe"]}},)"
            R"("hotkeys":{"speak":"KeyT","talk":"KeyG","npc_speak_again":"KeyB","describe_event":"Shift+KeyT"}})");
    ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1600, 900});
    ws.fg = 1;
  }
  App make(bool key_capture = true) {
    return App({.fs = fs, .clock = clock, .caps = caps(key_capture), .shell = shell, .timer = timer, .tray = &tray,
                .overlay = &overlay, .windows = &ws, .keyboard = &keyboard});
  }
};
}  // namespace

TEST_CASE("profile hotkeys are the defaults; the snapshot says the game is in front") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.active_game() == "bg3");  // attached by profile
  REQUIRE(app.game_settings().get_string("speak_hotkey") == "KeyT");
  REQUIRE(e.keyboard.last.target_foreground);
  REQUIRE(e.keyboard.last.bindings.size() == 6);  // + talk, history, participants
  REQUIRE(e.keyboard.last.bindings[0].code == "KeyT");
  REQUIRE(e.overlay.shown);
  app.shutdown();
}

TEST_CASE("game window found later while already in front: hotkeys work without Alt+Tab (Skyrim SE bug)") {
  Env e;
  e.ws.remove(1);  // the game is not running yet when ULANA starts
  e.ws.fg = 0;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE_FALSE(e.keyboard.last.target_foreground);
  // The launcher hands over to the game: the game window is in front before ULANA attaches, so
  // no foreground event follows the attach.
  e.ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1600, 900});
  e.ws.fg = 1;
  app.handle(WindowEvent{WindowEvent::Kind::Foreground, 1});  // arrives while still waiting
  REQUIRE_FALSE(e.keyboard.last.target_foreground);
  e.clock.advance(std::chrono::milliseconds(2100));
  app.tick();  // the 2 s poll attaches
  REQUIRE(app.tracker()->window().has_value());
  REQUIRE(e.keyboard.last.target_foreground);
  app.shutdown();
}

TEST_CASE("Speak opens the box (guard), text is typed, Enter sends: notification 'You: ...'") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  app.handle(HotkeyEvent{"speak", true});
  REQUIRE(app.textbox().is_open());
  REQUIRE(e.keyboard.last.box_open);
  REQUIRE(e.keyboard.last.guard);
  REQUIRE(e.overlay.model.textbox.open);
  app.handle(KeyEvent{"Enter"});  // in flight: ignored
  REQUIRE(app.textbox().is_open());
  e.clock.advance(300ms);
  app.tick();
  REQUIRE_FALSE(e.keyboard.last.guard);
  app.handle(CharEvent{"\xC3\x87" "a alors"});
  REQUIRE(e.overlay.model.textbox.text == "\xC3\x87" "a alors");
  app.handle(KeyEvent{"Enter"});
  REQUIRE_FALSE(app.textbox().is_open());
  bool found = false;
  for (const auto& n : app.notifications().history()) found = found || n.text == "You: \xC3\x87" "a alors";
  REQUIRE(found);
  app.shutdown();
}

TEST_CASE("Speak again cancels the box; describe_event opens it in event mode") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  app.handle(HotkeyEvent{"describe_event", true});
  REQUIRE(app.textbox().event_mode());
  e.clock.advance(300ms);
  app.tick();
  app.handle(HotkeyEvent{"speak", true});
  REQUIRE_FALSE(app.textbox().is_open());
  app.shutdown();
}

TEST_CASE("npc_speak_again is acknowledged by a notification") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  app.handle(HotkeyEvent{"npc_speak_again", true});
  REQUIRE(app.notifications().history().back().text.find("NPCs speak again") != std::string::npos);
  app.shutdown();
}

TEST_CASE("platform without key capture: window-focus text input") {
  Env e;
  App app = e.make(/*key_capture=*/false);
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.modes().text_input == TextInputMode::WindowFocus);
  app.handle(HotkeyEvent{"speak", true});
  REQUIRE(e.overlay.focus_requests == 1);
  REQUIRE(e.overlay.model.textbox.focus_mode);
  e.clock.advance(300ms);
  app.tick();
  app.handle(FocusTextSubmitted{"hello"});
  REQUIRE(e.overlay.focus_releases >= 1);
  app.tick();  // game is foreground again: closed
  REQUIRE(app.textbox().state() == TextBoxController::State::closed);
  app.shutdown();
}

TEST_CASE("[Game] text_input_mode overrides the profile") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.modes().text_input == TextInputMode::KeyCapture);
  REQUIRE(app.game_settings().set("text_input_mode", std::string("window_focus")));
  REQUIRE(app.modes().text_input == TextInputMode::WindowFocus);
  app.shutdown();
}

TEST_CASE("recording a hotkey; duplicates refused naming the holder; Backspace clears") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  app.start_recording("npc_speak_again");
  REQUIRE(e.keyboard.last.recording);
  app.handle(KeyEvent{"KeyK", true, false, true, false, false});
  REQUIRE(app.game_settings().get_string("npc_speak_again_hotkey") == "Ctrl+KeyK");
  REQUIRE_FALSE(e.keyboard.last.recording);

  app.start_recording("npc_speak_again");
  app.handle(KeyEvent{"KeyT"});  // already Speak
  REQUIRE(app.game_settings().get_string("npc_speak_again_hotkey") == "Ctrl+KeyK");
  REQUIRE(app.record_error().find("Speak") != std::string::npos);

  app.start_recording("npc_speak_again");
  app.handle(KeyEvent{"Backspace"});
  REQUIRE(app.game_settings().get_string("npc_speak_again_hotkey").empty());

  REQUIRE(app.key_label("Shift+KeyQ") == "Shift + A");
  app.shutdown();
}

TEST_CASE("target lost while typing closes the box") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  app.handle(HotkeyEvent{"speak", true});
  e.ws.remove(1);
  app.handle(WindowEvent{WindowEvent::Kind::Destroyed, 1});
  REQUIRE_FALSE(app.textbox().is_open());
  app.shutdown();
}

TEST_CASE("a profile whose Speak key clashes with the Talk default is reported and still editable") {
  Env e;
  e.fs.seed(P("D:/ulana/games/bg3/game.json"),
            R"({"format":1,"id":"bg3","display_name":"Baldur's Gate 3","window":{"windows":{"exe":["bg3.exe"]}},)"
            R"("hotkeys":{"speak":"AltGr+KeyI"}})");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  bool warned = false;
  for (const auto& n : app.notifications().history()) warned = warned || n.text.find("use the same key") != std::string::npos;
  REQUIRE(warned);
  REQUIRE(app.set_binding("npc_speak_again", "Ctrl+KeyK"));  // unrelated change still allowed
  REQUIRE(app.set_binding("talk", "KeyG"));                   // fixing the clash
  REQUIRE(app.game_settings().get_string("talk_hotkey") == "KeyG");
  app.shutdown();
}
