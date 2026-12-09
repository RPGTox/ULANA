// Target state machine (Target.source).
#include <catch2/catch_test_macros.hpp>

#include "core/target/target_tracker.hpp"
#include "fake_window_system.hpp"

using namespace ulana;

namespace {
std::vector<GameProfile> bg3_profiles() {
  GameProfile p;
  p.id = "bg3";
  p.display_name = "Baldur's Gate 3";
  WindowRule r;
  r.exe = {"bg3.exe"};
  p.window = r;
  return {p};
}
}  // namespace

TEST_CASE("waiting -> attached when the game window appears; follows foreground and minimize") {
  FakeWindowSystem ws;
  auto profiles = bg3_profiles();
  TargetTracker t(ws, true, true);
  t.set_profiles(&profiles);
  auto e = t.poll("generic", "");
  REQUIRE(t.state() == TargetState::waiting);
  REQUIRE_FALSE(e.changed);

  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {100, 100, 1600, 900});
  ws.fg = 1;
  e = t.poll("generic", "");
  REQUIRE(t.state() == TargetState::attached);
  REQUIRE(e.changed);
  REQUIRE(e.attached_game == std::optional<std::string>("bg3"));
  REQUIRE(t.source() == TargetSource::profile);
  REQUIRE(ws.tracked == 1);

  ws.fg = 77;  // Alt+Tab to another app
  t.on_window_event({WindowEvent::Kind::Foreground, 77});
  REQUIRE(t.state() == TargetState::hidden);
  ws.fg = 1;
  t.on_window_event({WindowEvent::Kind::Foreground, 1});
  REQUIRE(t.state() == TargetState::attached);

  ws.get(1)->minimized = true;
  t.on_window_event({WindowEvent::Kind::Minimized, 1});
  REQUIRE(t.state() == TargetState::hidden);
  ws.get(1)->minimized = false;
  t.on_window_event({WindowEvent::Kind::Restored, 1});
  REQUIRE(t.state() == TargetState::attached);
}

TEST_CASE("our own windows in front do not hide the overlay (text box, settings)") {
  FakeWindowSystem ws;
  auto profiles = bg3_profiles();
  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1600, 900});
  ws.add(50, 999, "ULANA.exe", "ULANA overlay", {0, 0, 1600, 900});
  ws.fg = 1;
  TargetTracker t(ws, true, true);
  t.set_profiles(&profiles);
  t.poll("generic", "");
  ws.fg = 50;
  t.on_window_event({WindowEvent::Kind::Foreground, 50});
  REQUIRE(t.state() == TargetState::attached);
}

TEST_CASE("window destroyed -> waiting, then re-attached when the game comes back") {
  FakeWindowSystem ws;
  auto profiles = bg3_profiles();
  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1600, 900});
  ws.fg = 1;
  TargetTracker t(ws, true, true);
  t.set_profiles(&profiles);
  t.poll("generic", "");
  ws.remove(1);
  auto e = t.on_window_event({WindowEvent::Kind::Destroyed, 1});
  REQUIRE(t.state() == TargetState::waiting);
  REQUIRE(e.changed);
  REQUIRE_FALSE(e.notices.empty());  // "game window closed"
  REQUIRE(ws.tracked == 0);
  ws.add(2, 11, "bg3.exe", "Baldur's Gate 3", {0, 0, 1600, 900});
  ws.fg = 2;
  t.poll("bg3", "");
  REQUIRE(t.state() == TargetState::attached);
  REQUIRE(t.window()->id == 2);
}

TEST_CASE("game exits without a destroy event: detected by the periodic flag check") {
  FakeWindowSystem ws;
  auto profiles = bg3_profiles();
  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1600, 900});
  ws.fg = 1;
  TargetTracker t(ws, true, true);
  t.set_profiles(&profiles);
  t.poll("generic", "");
  ws.remove(1);
  auto e = t.refresh_flags();
  REQUIRE(t.state() == TargetState::waiting);
  REQUIRE(e.changed);
}

TEST_CASE("user pick and none") {
  FakeWindowSystem ws;
  ws.add(5, 50, "notepad.exe", "notes", {0, 0, 800, 600});
  ws.fg = 5;
  TargetTracker t(ws, true, true);
  t.attach_user_pick(5);
  REQUIRE(t.state() == TargetState::attached);
  REQUIRE(t.source() == TargetSource::user_pick);
  REQUIRE_FALSE(t.automatic());
  // a user pick is not replaced by polling
  t.poll("generic", "");
  REQUIRE(t.window()->id == 5);
  t.attach_none();
  REQUIRE(t.state() == TargetState::normal_window);
  REQUIRE(t.source() == TargetSource::none);
  t.set_automatic();
  REQUIRE(t.automatic());
  REQUIRE(t.state() == TargetState::waiting);
}

TEST_CASE("exclusive fullscreen and access mismatch are notified once per change") {
  FakeWindowSystem ws;
  auto profiles = bg3_profiles();
  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1920, 1080});
  ws.fg = 1;
  TargetTracker t(ws, true, true);
  t.set_profiles(&profiles);
  t.poll("generic", "");
  ws.get(1)->exclusive_fullscreen = true;
  auto e = t.refresh_flags();
  REQUIRE(e.notices.size() == 1);
  REQUIRE(e.notices[0].text.find("borderless") != std::string::npos);
  REQUIRE(t.refresh_flags().notices.empty());
  ws.get(1)->exclusive_fullscreen = false;
  REQUIRE(t.refresh_flags().notices.size() == 1);  // "left exclusive fullscreen" (info)

  ws.get(1)->access_mismatch = true;
  e = t.refresh_flags();
  REQUIRE(e.notices.size() == 1);
  REQUIRE(e.notices[0].text.find("same level") != std::string::npos);
}

TEST_CASE("geometry change is reported for the overlay to follow") {
  FakeWindowSystem ws;
  auto profiles = bg3_profiles();
  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1600, 900});
  ws.fg = 1;
  TargetTracker t(ws, true, true);
  t.set_profiles(&profiles);
  t.poll("generic", "");
  ws.get(1)->client_rect = {10, 10, 1280, 720};
  auto e = t.on_window_event({WindowEvent::Kind::Geometry, 1});
  REQUIRE(e.changed);
  REQUIRE(t.window()->client_rect == Rect{10, 10, 1280, 720});
}

TEST_CASE("without window tracking or overlay-over-window capability: normal window only") {
  FakeWindowSystem ws;
  auto profiles = bg3_profiles();
  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1600, 900});
  TargetTracker t(ws, /*window_tracking=*/false, /*overlay_over_window=*/true);
  t.set_profiles(&profiles);
  t.poll("generic", "");
  REQUIRE(t.state() == TargetState::normal_window);
  TargetTracker t2(ws, true, /*overlay_over_window=*/false);
  t2.set_profiles(&profiles);
  t2.attach_user_pick(1);
  REQUIRE(t2.state() == TargetState::normal_window);
}

TEST_CASE("a foreground change Windows did not report is caught by the 1 s check; the game's other windows count") {
  FakeWindowSystem ws;
  auto profiles = bg3_profiles();
  TargetTracker t(ws, true, true);
  t.set_profiles(&profiles);
  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1600, 900});
  ws.add(2, 10, "bg3.exe", "Baldur's Gate 3 (second window)", {0, 0, 1600, 900});
  ws.add(77, 20, "other.exe", "Other", {0, 0, 800, 600});
  ws.fg = 77;
  t.poll("generic", "");
  REQUIRE(t.state() == TargetState::hidden);
  // The game comes back to the front without any foreground event reaching ULANA.
  ws.fg = 1;
  auto e = t.refresh_flags();
  REQUIRE(e.changed);
  REQUIRE(t.state() == TargetState::attached);
  // Another window of the game's own process in front: still the game.
  ws.fg = 2;
  t.on_window_event({WindowEvent::Kind::Foreground, 2});
  REQUIRE(t.state() == TargetState::attached);
  REQUIRE(t.is_game_window(2));
  REQUIRE_FALSE(t.is_game_window(77));
  // Nothing changed: the check reports nothing.
  REQUIRE_FALSE(t.refresh_flags().changed);
}
