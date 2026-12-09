// Overlay history: scrolling (newest at the
// bottom, following new lines), and key routing while it is open in key-capture mode.
#include <catch2/catch_test_macros.hpp>

#include "core/input/hotkey_router.hpp"
#include "core/overlay/history_panel.hpp"

using namespace ulana;

TEST_CASE("history panel: opens at the newest lines; keys scroll within bounds; Esc closes") {
  HistoryPanel p;
  REQUIRE_FALSE(p.on_key("ArrowUp", 30, 10));
  p.open();
  REQUIRE(p.first_visible(30, 10) == 20);
  REQUIRE(p.on_key("ArrowUp", 30, 10));
  REQUIRE(p.first_visible(30, 10) == 19);
  p.on_key("PageUp", 30, 10);
  REQUIRE(p.first_visible(30, 10) == 10);
  p.on_key("Home", 30, 10);
  REQUIRE(p.first_visible(30, 10) == 0);
  p.on_key("ArrowUp", 30, 10);
  REQUIRE(p.first_visible(30, 10) == 0);  // bounded
  p.on_key("End", 30, 10);
  REQUIRE(p.scroll() == 0);
  // Following: at the bottom, new lines stay in view.
  REQUIRE(p.first_visible(31, 10) == 21);
  p.on_wheel(1, 31, 10);
  REQUIRE(p.first_visible(31, 10) == 18);
  REQUIRE_FALSE(p.on_key("KeyA", 31, 10));
  REQUIRE(p.on_key("Escape", 31, 10));
  REQUIRE_FALSE(p.is_open());
  // Fewer lines than rows: everything from the first line.
  p.open();
  REQUIRE(p.first_visible(3, 10) == 0);
  p.on_key("PageUp", 3, 10);
  REQUIRE(p.first_visible(3, 10) == 0);
}

TEST_CASE("router: the open history takes the keys; only its hotkey still acts") {
  HotkeyRouter r;
  CaptureSnapshot s;
  s.target_foreground = true;
  s.history_open = true;
  s.bindings = {{"speak", "KeyT"}, {"history", "KeyH"}};
  auto up = r.route(s, {"ArrowUp", true});
  REQUIRE(up.swallow);
  REQUIRE(up.to_history);
  REQUIRE(r.route(s, {"ArrowUp", false}).swallow);  // its release too
  auto speak = r.route(s, {"KeyT", true});
  REQUIRE(speak.to_history);
  REQUIRE_FALSE(speak.hotkey_action);
  auto hist = r.route(s, {"KeyH", true});
  REQUIRE(hist.hotkey_action == std::optional<std::string>("history"));
  // Closed: keys go to the game, the hotkey opens it.
  s.history_open = false;
  REQUIRE_FALSE(r.route(s, {"ArrowDown", true}).swallow);
  // Window-focus mode: the overlay window reads the keys itself (nothing routed).
  s.history_open = true;
  s.mode = TextInputMode::WindowFocus;
  REQUIRE_FALSE(r.route(s, {"ArrowUp", true}).to_history);
}
