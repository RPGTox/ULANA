// W3C key names and binding text (KeyBinding.code, KeyBinding.modifiers).
#include <catch2/catch_test_macros.hpp>

#include "core/input/key_names.hpp"

using namespace ulana;

TEST_CASE("known W3C codes") {
  for (const char* c : {"KeyA", "KeyZ", "Digit0", "F1", "F24", "Space", "Enter", "NumpadEnter", "ArrowUp", "Backquote",
                        "IntlBackslash", "ControlRight", "ShiftLeft", "Numpad7"}) {
    REQUIRE(is_key_code(c));
  }
  REQUIRE_FALSE(is_key_code("keya"));
  REQUIRE_FALSE(is_key_code("V"));
  REQUIRE_FALSE(is_key_code("sc:0x2F"));
  REQUIRE_FALSE(is_key_code(""));
}

TEST_CASE("binding parse and format round trip") {
  auto b = parse_binding("Shift+KeyV");
  REQUIRE(b);
  REQUIRE(b->code == "KeyV");
  REQUIRE(b->shift);
  REQUIRE_FALSE(b->ctrl);
  REQUIRE(format_binding(*b) == "Shift+KeyV");
  auto c = parse_binding("ctrl+alt+F5");  // modifiers case-insensitive on read
  REQUIRE(c);
  REQUIRE(format_binding(*c) == "Ctrl+Alt+F5");
  auto empty = parse_binding("");
  REQUIRE(empty);
  REQUIRE(empty->code.empty());
  REQUIRE(format_binding(*empty).empty());
}

TEST_CASE("invalid bindings are refused") {
  REQUIRE_FALSE(parse_binding("Shift+"));
  REQUIRE_FALSE(parse_binding("Hyper+KeyV"));
  REQUIRE_FALSE(parse_binding("KeyV+KeyB"));
  REQUIRE_FALSE(parse_binding("Shift+Shift+KeyV"));
  REQUIRE_FALSE(parse_binding("v"));
  REQUIRE_FALSE(parse_binding("Shift+ControlLeft"));  // a modifier key is bound alone only
  REQUIRE(parse_binding("ControlRight"));
}

TEST_CASE("the settings catalog validates hotkeys with the key names") {
  install_hotkey_validator();
  SettingDefinition d{.id = "speak_hotkey", .section = "Hotkeys", .tab = Tab::Hotkeys, .scope = Scope::Game,
                      .type = SettingType::Hotkey, .name = "Speak", .description = "d", .default_value = std::string("KeyV")};
  REQUIRE(parse_setting_value(d, "Shift+KeyV"));
  REQUIRE(parse_setting_value(d, ""));
  REQUIRE_FALSE(parse_setting_value(d, "sc:0x2F"));
}

TEST_CASE("label helper builds a readable text from key labels") {
  auto label = binding_label(*parse_binding("Ctrl+Shift+KeyQ"), [](std::string_view code) {
    return std::string(code == "KeyQ" ? "A" : "?");  // AZERTY: KeyQ is labelled A
  });
  REQUIRE(label == "Ctrl + Shift + A");
  REQUIRE(binding_label(*parse_binding(""), [](std::string_view) { return std::string(); }) == "Not assigned");
}

TEST_CASE("Alt Gr: stored as AltGr+, shown as Alt Gr") {
  const auto b = parse_binding("AltGr+KeyU");
  REQUIRE(b);
  REQUIRE(b->altgr);
  REQUIRE_FALSE(b->alt);
  REQUIRE_FALSE(b->ctrl);
  REQUIRE(format_binding(*b) == "AltGr+KeyU");
  REQUIRE(binding_label(*b, [](std::string_view) { return std::string("U"); }) == "Alt Gr + U");
  REQUIRE(format_binding(*parse_binding("Shift+AltGr+KeyU")) == "AltGr+Shift+KeyU");
  REQUIRE_FALSE(parse_binding("AltGr+AltGr+KeyU"));
  REQUIRE_FALSE(parse_binding("AltGr+AltRight"));
}
