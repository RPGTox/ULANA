// Hotkey rules (who holds each key binding; the keys a game profile leaves to its mod).
#include <catch2/catch_test_macros.hpp>

#include "core/input/hotkey_router.hpp"

using namespace ulana;

namespace {
CaptureSnapshot game_in_front() {
  CaptureSnapshot s;
  s.target_foreground = true;
  s.global_hotkeys = true;
  s.mode = TextInputMode::KeyCapture;
  s.bindings = {{"speak", "KeyV"}, {"npc_speak_again", "KeyB"}, {"describe_event", "KeyV", false, true, false}};
  return s;
}
KeyInput key(const char* code, bool down, bool shift = false, bool repeat = false) {
  return KeyInput{code, down, repeat, false, shift, false};
}
}  // namespace

TEST_CASE("a hotkey acts when the game is in front: press and release swallowed") {
  HotkeyRouter r;
  auto s = game_in_front();
  auto d = r.route(s, key("KeyV", true));
  REQUIRE(d.swallow);
  REQUIRE(d.hotkey_action == std::optional<std::string>("speak"));
  REQUIRE(d.hotkey_down);
  auto up = r.route(s, key("KeyV", false));
  REQUIRE(up.swallow);
  REQUIRE(up.hotkey_action == std::optional<std::string>("speak"));
  REQUIRE_FALSE(up.hotkey_down);
}

TEST_CASE("other keys pass to the game") {
  HotkeyRouter r;
  auto d = r.route(game_in_front(), key("KeyW", true));
  REQUIRE_FALSE(d.swallow);
  REQUIRE_FALSE(d.hotkey_action);
}

TEST_CASE("game not in front: no framework effect, the key passes") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.target_foreground = false;
  auto d = r.route(s, key("KeyV", true));
  REQUIRE_FALSE(d.swallow);
  REQUIRE_FALSE(d.hotkey_action);
}

TEST_CASE("auto-repeat does not re-trigger") {
  HotkeyRouter r;
  auto s = game_in_front();
  REQUIRE(r.route(s, key("KeyB", true)).hotkey_action);
  auto rep = r.route(s, key("KeyB", true, false, true));
  REQUIRE(rep.swallow);
  REQUIRE_FALSE(rep.hotkey_action);
}

TEST_CASE("modifier matching is exact") {
  HotkeyRouter r;
  auto s = game_in_front();
  auto shifted = r.route(s, key("KeyV", true, /*shift=*/true));
  REQUIRE(shifted.hotkey_action == std::optional<std::string>("describe_event"));
  r.route(s, key("KeyV", false, true));
  auto plain = r.route(s, key("KeyV", true));
  REQUIRE(plain.hotkey_action == std::optional<std::string>("speak"));
}

TEST_CASE("keys left to the game mod are ignored") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.bindings[1].left_to_mod = true;
  auto d = r.route(s, key("KeyB", true));
  REQUIRE_FALSE(d.swallow);
  REQUIRE_FALSE(d.hotkey_action);
}

TEST_CASE("text box open in key capture: every key goes to the box, the Speak key too (only Esc cancels)") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.box_open = true;
  auto typed = r.route(s, key("KeyW", true));
  REQUIRE(typed.swallow);
  REQUIRE(typed.to_textbox);
  auto typed_up = r.route(s, key("KeyW", false));
  REQUIRE(typed_up.swallow);
  REQUIRE_FALSE(typed_up.to_textbox);
  // Before, V closed the box, so no "v" could be typed. The Speak key types like any other,
  // and its release is swallowed too (the game never sees half a key).
  auto sp = r.route(s, key("KeyV", true));
  REQUIRE(sp.swallow);
  REQUIRE(sp.to_textbox);
  REQUIRE_FALSE(sp.hotkey_action);
  auto sp_up = r.route(s, key("KeyV", false));
  REQUIRE(sp_up.swallow);
  REQUIRE_FALSE(sp_up.hotkey_action);
  // other framework keys are just text while typing
  auto b = r.route(s, key("KeyB", true));
  REQUIRE(b.to_textbox);
  REQUIRE_FALSE(b.hotkey_action);
}

TEST_CASE("Speak during the 250 ms guard is swallowed and ignored") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.box_open = true;
  s.guard = true;
  auto d = r.route(s, key("KeyV", true));
  REQUIRE(d.swallow);
  REQUIRE_FALSE(d.hotkey_action);
  REQUIRE_FALSE(d.to_textbox);  // the press that opened the box (or its auto-repeat) never types
  auto up = r.route(s, key("KeyV", false));
  REQUIRE(up.swallow);
  REQUIRE_FALSE(up.hotkey_action);
}

TEST_CASE("window-focus mode with the box open: the Speak key is a plain character for the overlay") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.box_open = true;
  s.mode = TextInputMode::WindowFocus;
  s.target_foreground = false;
  s.overlay_focused = true;
  auto d = r.route(s, key("KeyV", true));
  REQUIRE_FALSE(d.swallow);  // the overlay window receives it as text
  REQUIRE_FALSE(d.hotkey_action);
}

TEST_CASE("window-focus mode: the hook does not capture typing") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.box_open = true;
  s.mode = TextInputMode::WindowFocus;
  s.target_foreground = false;  // the overlay has the focus
  s.overlay_focused = true;
  auto d = r.route(s, key("KeyW", true));
  REQUIRE_FALSE(d.swallow);
  REQUIRE_FALSE(d.to_textbox);
}

TEST_CASE("no global hotkeys on this platform: only while the overlay window has focus") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.global_hotkeys = false;
  REQUIRE_FALSE(r.route(s, key("KeyV", true)).hotkey_action);
  r.route(s, key("KeyV", false));
  s.overlay_focused = true;
  REQUIRE(r.route(s, key("KeyV", true)).hotkey_action);
}

TEST_CASE("recording a binding: the next non-modifier key goes to the recorder") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.recording = true;
  auto shift = r.route(s, key("ShiftLeft", true));
  REQUIRE_FALSE(shift.to_recorder);
  auto d = r.route(s, key("KeyK", true, true));
  REQUIRE(d.swallow);
  REQUIRE(d.to_recorder);
  REQUIRE_FALSE(d.hotkey_action);
}

TEST_CASE("duplicate bindings are detected (rule 4)") {
  std::vector<KeyBinding> b{{"speak", "KeyV"}, {"npc_speak_again", "KeyV"}};
  auto dup = find_duplicate_binding(b);
  REQUIRE(dup);
  REQUIRE(dup->first == "speak");
  REQUIRE(dup->second == "npc_speak_again");
  b[1].shift = true;
  REQUIRE_FALSE(find_duplicate_binding(b));
}

TEST_CASE("participants panel open: no hotkey acts, its own key included; the keys type in it") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.bindings.push_back({"participants", "KeyP"});
  s.panel_open = true;
  for (const char* code : {"KeyP", "KeyV", "KeyB"}) {
    auto d = r.route(s, key(code, true));
    REQUIRE(d.swallow);
    REQUIRE(d.to_textbox);
    REQUIRE_FALSE(d.hotkey_action);
    REQUIRE(r.route(s, key(code, false)).swallow);
  }
  // Window-focus mode: the overlay window has the keyboard; the keys reach it (not swallowed, no hotkey).
  s.mode = TextInputMode::WindowFocus;
  s.target_foreground = false;
  s.overlay_focused = true;
  auto d = r.route(s, key("KeyP", true));
  REQUIRE_FALSE(d.swallow);
  REQUIRE_FALSE(d.hotkey_action);
  // Closed: P opens it again.
  s.panel_open = false;
  REQUIRE(r.route(s, key("KeyP", true)).hotkey_action == std::optional<std::string>("participants"));
}

TEST_CASE("input not allowed by the game: every key reaches it, hotkeys and typing included") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.input_allowed = false;
  auto d = r.route(s, key("KeyV", true));
  REQUIRE_FALSE(d.swallow);
  REQUIRE_FALSE(d.hotkey_action);
  s.box_open = true;  // even a box left open would not take the keys
  REQUIRE_FALSE(r.route(s, key("KeyA", true)).swallow);
  // A hotkey pressed before input stopped: its release is still swallowed (the game never sees half a key).
  s = game_in_front();
  REQUIRE(r.route(s, key("KeyB", true)).swallow);
  s.input_allowed = false;
  REQUIRE(r.route(s, key("KeyB", false)).swallow);
}

TEST_CASE("Alt Gr is its own modifier: Alt Gr + U is not U, Alt + U or Ctrl + Alt + U") {
  HotkeyRouter r;
  CaptureSnapshot s = game_in_front();
  KeyBinding speak{"speak", "KeyU"};
  speak.altgr = true;
  s.bindings = {speak};
  KeyInput altgr{"KeyU", true};
  altgr.altgr = true;
  REQUIRE(r.route(s, altgr).hotkey_action == std::optional<std::string>("speak"));
  altgr.down = false;
  r.route(s, altgr);
  REQUIRE_FALSE(r.route(s, KeyInput{"KeyU", true}).hotkey_action);
  REQUIRE_FALSE(r.route(s, KeyInput{"KeyU", true, false, false, false, true}).hotkey_action);  // Alt
  REQUIRE_FALSE(r.route(s, KeyInput{"KeyU", true, false, true, false, true}).hotkey_action);   // Ctrl + Alt
}
