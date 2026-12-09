// The Talk key (two keys: Speak = text box, Talk = microphone) and the hotkey rules it follows.
#include <catch2/catch_test_macros.hpp>

#include "core/input/hotkey_router.hpp"

using namespace ulana;

namespace {
CaptureSnapshot game_in_front() {
  CaptureSnapshot s;
  s.target_foreground = true;
  s.global_hotkeys = true;
  s.mode = TextInputMode::KeyCapture;
  s.bindings = {{"speak", "KeyV"}, {"talk", "KeyT"}, {"npc_speak_again", "KeyB"}, {"describe_event", "KeyV", false, true, false}};
  return s;
}
KeyInput key(const char* code, bool down, bool shift = false, bool repeat = false) {
  return KeyInput{code, down, repeat, false, shift, false};
}
}  // namespace

TEST_CASE("Talk press and release are both delivered and swallowed (push-to-talk)") {
  HotkeyRouter r;
  auto s = game_in_front();
  auto down = r.route(s, key("KeyT", true));
  REQUIRE(down.swallow);
  REQUIRE(down.hotkey_action == std::optional<std::string>("talk"));
  REQUIRE(down.hotkey_down);
  auto up = r.route(s, key("KeyT", false));
  REQUIRE(up.swallow);
  REQUIRE(up.hotkey_action == std::optional<std::string>("talk"));
  REQUIRE_FALSE(up.hotkey_down);
}

TEST_CASE("auto-repeat of a held Talk key never restarts the recording") {
  HotkeyRouter r;
  auto s = game_in_front();
  REQUIRE(r.route(s, key("KeyT", true)).hotkey_action);
  for (int i = 0; i < 5; ++i) {
    auto rep = r.route(s, key("KeyT", true, false, true));
    REQUIRE(rep.swallow);
    REQUIRE_FALSE(rep.hotkey_action);
  }
  REQUIRE(r.route(s, key("KeyT", false)).hotkey_action == std::optional<std::string>("talk"));
}

TEST_CASE("Talk's release reaches the matcher even after the text box opened (rule 7)") {
  HotkeyRouter r;
  auto s = game_in_front();
  REQUIRE(r.route(s, key("KeyT", true)).hotkey_action);
  // Speak opens the box while Talk is still held (recording cancelled by the controller).
  s.box_open = true;
  auto up = r.route(s, key("KeyT", false));
  REQUIRE(up.swallow);
  REQUIRE_FALSE(up.to_textbox);
  REQUIRE(up.hotkey_action == std::optional<std::string>("talk"));
  REQUIRE_FALSE(up.hotkey_down);
}

TEST_CASE("Talk's release is reported as Talk even when a modifier changed during the hold") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.bindings.push_back({"npc_speak_again", "KeyT", false, true, false});  // Shift+KeyT used elsewhere
  REQUIRE(r.route(s, key("KeyT", true)).hotkey_action == std::optional<std::string>("talk"));
  auto up = r.route(s, key("KeyT", false, /*shift=*/true));
  REQUIRE(up.hotkey_action == std::optional<std::string>("talk"));
}

TEST_CASE("Talk pressed while the text box is open is typed text") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.box_open = true;
  auto d = r.route(s, key("KeyT", true));
  REQUIRE(d.to_textbox);
  REQUIRE_FALSE(d.hotkey_action);
}

TEST_CASE("Talk acts only with the target in front and not when left to the game mod") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.target_foreground = false;
  auto d = r.route(s, key("KeyT", true));
  REQUIRE_FALSE(d.swallow);
  REQUIRE_FALSE(d.hotkey_action);
  r.route(s, key("KeyT", false));

  s = game_in_front();
  for (auto& b : s.bindings) {
    if (b.action == "talk") b.left_to_mod = true;
  }
  auto m = r.route(s, key("KeyT", true));
  REQUIRE_FALSE(m.swallow);
  REQUIRE_FALSE(m.hotkey_action);
}

TEST_CASE("Talk and Speak can never share a binding (rule 4)") {
  std::vector<KeyBinding> b{{"speak", "KeyV"}, {"talk", "KeyV"}};
  auto dup = find_duplicate_binding(b);
  REQUIRE(dup);
  REQUIRE(dup->first == "speak");
  REQUIRE(dup->second == "talk");
  REQUIRE_FALSE(find_duplicate_binding({{"speak", "KeyV"}, {"talk", "KeyT"}}));
}

TEST_CASE("Speak still toggles the text box with Talk bound: guard release reports nothing") {
  HotkeyRouter r;
  auto s = game_in_front();
  s.box_open = true;
  s.guard = true;
  REQUIRE_FALSE(r.route(s, key("KeyV", true)).hotkey_action);
  auto up = r.route(s, key("KeyV", false));
  REQUIRE(up.swallow);
  REQUIRE_FALSE(up.hotkey_action);
}
