// Text box state machine (TextBoxController, GameProfile.text_input_mode,
// lessons from the overlay prototype).
#include <catch2/catch_test_macros.hpp>

#include "core/clock.hpp"
#include "core/input/text_box_controller.hpp"

using namespace ulana;
using namespace std::chrono_literals;

namespace {
KeyEvent k(const char* code) { return KeyEvent{code, true, false}; }
}  // namespace

TEST_CASE("open -> 250 ms guard -> open; Enter/Escape ignored during the guard") {
  FakeClock clock;
  TextBoxController tb(clock);
  auto o = tb.open(false, TextInputMode::KeyCapture);
  REQUIRE(o.changed);
  REQUIRE(tb.state() == TextBoxController::State::guard);
  REQUIRE(tb.deadline());
  tb.on_char("a");
  tb.on_key(k("Enter"));
  REQUIRE(tb.state() == TextBoxController::State::guard);
  tb.on_key(k("Escape"));
  REQUIRE(tb.state() == TextBoxController::State::guard);
  clock.advance(260ms);
  tb.tick();
  REQUIRE(tb.state() == TextBoxController::State::open);
  REQUIRE(tb.text() == "a");  // characters typed during the guard are kept
}

TEST_CASE("empty Enter keeps the box open; text + Enter sends the line") {
  FakeClock clock;
  TextBoxController tb(clock);
  tb.open(false, TextInputMode::KeyCapture);
  clock.advance(300ms);
  tb.tick();
  auto o = tb.on_key(k("Enter"));
  REQUIRE(tb.state() == TextBoxController::State::open);
  REQUIRE_FALSE(o.sent);
  tb.on_char("\xC3\x87");  // Ç
  tb.on_char("a alors");
  o = tb.on_key(k("Enter"));
  REQUIRE(o.sent);
  REQUIRE(*o.sent == "\xC3\x87" "a alors");
  REQUIRE_FALSE(o.sent_as_event);
  REQUIRE(tb.state() == TextBoxController::State::closed);
}

TEST_CASE("Backspace removes one character (UTF-8 aware), Escape cancels") {
  FakeClock clock;
  TextBoxController tb(clock);
  tb.open(true, TextInputMode::KeyCapture);
  clock.advance(300ms);
  tb.tick();
  tb.on_char("b\xC3\xA9");  // bé
  tb.on_key(k("Backspace"));
  REQUIRE(tb.text() == "b");
  auto o = tb.on_key(k("Escape"));
  REQUIRE(o.cancelled);
  REQUIRE(tb.state() == TextBoxController::State::closed);
}

TEST_CASE("event mode sends an event text") {
  FakeClock clock;
  TextBoxController tb(clock);
  tb.open(true, TextInputMode::KeyCapture);
  clock.advance(300ms);
  tb.tick();
  tb.on_char("A dragon lands nearby");
  auto o = tb.on_key(k("Enter"));
  REQUIRE(o.sent_as_event);
}

TEST_CASE("1000 characters at most") {
  FakeClock clock;
  TextBoxController tb(clock);
  tb.open(false, TextInputMode::KeyCapture);
  tb.on_char(std::string(1200, 'x'));
  REQUIRE(tb.text().size() == 1000);
}

TEST_CASE("input not allowed: refused without a notification") {
  FakeClock clock;
  TextBoxController tb(clock);
  tb.set_input_allowed(false, "a menu is open");
  auto o = tb.open(false, TextInputMode::KeyCapture);
  REQUIRE(tb.state() == TextBoxController::State::closed);
  REQUIRE_FALSE(o.notice);
}

TEST_CASE("window focus: closing waits for the game to have the focus back (500 ms, retry once)") {
  FakeClock clock;
  TextBoxController tb(clock);
  auto o = tb.open(false, TextInputMode::WindowFocus);
  REQUIRE(o.request_focus);
  clock.advance(300ms);
  tb.tick();
  o = tb.on_focus_text("hello");
  REQUIRE(o.sent);
  REQUIRE(o.release_focus);
  REQUIRE(tb.state() == TextBoxController::State::returning_focus);
  tb.on_focus_report(false);
  clock.advance(260ms);
  o = tb.tick();
  REQUIRE(o.release_focus);  // retry once at 250 ms
  REQUIRE(tb.state() == TextBoxController::State::returning_focus);
  o = tb.on_focus_report(true);
  REQUIRE(tb.state() == TextBoxController::State::closed);
}

TEST_CASE("window focus: focus not back after 500 ms closes anyway with a warning") {
  FakeClock clock;
  TextBoxController tb(clock);
  tb.open(false, TextInputMode::WindowFocus);
  clock.advance(300ms);
  tb.tick();
  tb.on_focus_cancel();
  clock.advance(260ms);
  tb.tick();
  clock.advance(260ms);
  auto o = tb.tick();
  REQUIRE(tb.state() == TextBoxController::State::closed);
  REQUIRE(o.focus_not_returned);
}

TEST_CASE("target lost or quitting closes the box at once") {
  FakeClock clock;
  TextBoxController tb(clock);
  tb.open(false, TextInputMode::KeyCapture);
  auto o = tb.force_close();
  REQUIRE(o.changed);
  REQUIRE(tb.state() == TextBoxController::State::closed);
}
