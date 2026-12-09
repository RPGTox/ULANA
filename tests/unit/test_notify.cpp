// NotificationCenter.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/notify/notification_center.hpp"

using namespace ulana;
using namespace std::chrono_literals;

namespace {
struct Routes {
  bool overlay_visible = false;
  bool has_tray = true;
  std::vector<std::string> overlay, tray, window, logged;
};

NotificationCenter make(FakeClock& clock, Routes& r) {
  NotificationCenter c(clock);
  c.set_routes({
      .overlay_visible = [&] { return r.overlay_visible; },
      .has_tray = [&] { return r.has_tray; },
      .to_tray = [&](const Notification& n) { r.tray.push_back(n.text); },
      .to_window = [&](const Notification& n) { r.window.push_back(n.text); },
      .to_log = [&](const Notification& n) { r.logged.push_back(n.text); },
  });
  return c;
}
}  // namespace

TEST_CASE("default ttl per severity") {
  FakeClock clock;
  Routes r;
  auto c = make(clock, r);
  c.notify({.severity = Severity::info, .text = "a", .source = "t"});
  c.notify({.severity = Severity::error, .text = "b", .source = "t"});
  REQUIRE(c.history()[0].ttl == 5000ms);
  REQUIRE(c.history()[1].ttl == 8000ms);
}

TEST_CASE("route: overlay when visible, else tray, else settings window; always logged") {
  FakeClock clock;
  Routes r;
  auto c = make(clock, r);
  r.overlay_visible = true;
  c.notify({.severity = Severity::info, .text = "one", .source = "t"});
  REQUIRE(c.active().size() == 1);
  REQUIRE(r.tray.empty());
  r.overlay_visible = false;
  c.notify({.severity = Severity::info, .text = "two", .source = "t"});
  REQUIRE(r.tray == std::vector<std::string>{"two"});
  r.has_tray = false;
  c.notify({.severity = Severity::warning, .text = "three", .source = "t"});
  REQUIRE(r.window == std::vector<std::string>{"three"});
  REQUIRE(r.logged.size() == 3);
}

TEST_CASE("identical notifications within 10 s are merged with a count") {
  FakeClock clock;
  Routes r;
  r.overlay_visible = true;
  auto c = make(clock, r);
  c.notify({.severity = Severity::warning, .text = "same", .source = "t"});
  clock.advance(3s);
  c.notify({.severity = Severity::warning, .text = "same", .source = "t"});
  REQUIRE(c.active().size() == 1);
  REQUIRE(c.active()[0].count == 2);
  REQUIRE(c.active()[0].display_text() == "same (\xC3\x97" "2)");
  clock.advance(11s);
  c.notify({.severity = Severity::warning, .text = "same", .source = "t"});
  REQUIRE(c.history().back().count == 1);
  REQUIRE(r.logged.size() == 3);  // every occurrence is logged
}

TEST_CASE("expired notifications leave the active list") {
  FakeClock clock;
  Routes r;
  r.overlay_visible = true;
  auto c = make(clock, r);
  c.notify({.severity = Severity::info, .text = "short", .source = "t"});
  c.notify({.severity = Severity::error, .text = "long", .source = "t"});
  clock.advance(6s);
  REQUIRE(c.expire());
  REQUIRE(c.active().size() == 1);
  REQUIRE(c.active()[0].text == "long");
  REQUIRE(c.has_active_error());
  clock.advance(3s);
  c.expire();
  REQUIRE(c.active().empty());
  REQUIRE_FALSE(c.has_active_error());
}

TEST_CASE("next_expiry tells the UI loop when to wake") {
  FakeClock clock;
  Routes r;
  r.overlay_visible = true;
  auto c = make(clock, r);
  REQUIRE_FALSE(c.next_expiry());
  c.notify({.severity = Severity::info, .text = "x", .source = "t"});
  REQUIRE(c.next_expiry());
  REQUIRE(*c.next_expiry() - clock.now() == 5000ms);
}
