// Target picking (lessons from the overlay prototype, GameProfile.window,
// WindowInfo is_console / is_tool / restored_rect).
#include <catch2/catch_test_macros.hpp>

#include "core/target/target_selector.hpp"
#include "fake_window_system.hpp"

using namespace ulana;

namespace {
GameProfile profile(std::string id, std::vector<std::string> exe, std::optional<std::string> title = std::nullopt) {
  GameProfile p;
  p.id = std::move(id);
  p.display_name = p.id;
  WindowRule r;
  r.exe = std::move(exe);
  r.title_regex = std::move(title);
  p.window = r;
  return p;
}
}  // namespace

TEST_CASE("profile match by exe name, case-insensitive on Windows") {
  FakeWindowSystem ws;
  ws.add(1, 10, "BG3_DX11.EXE", "Baldur's Gate 3", {0, 0, 1920, 1080});
  ws.add(2, 20, "notepad.exe", "notes", {0, 0, 800, 600});
  std::vector<GameProfile> profiles{profile("bg3", {"bg3.exe", "bg3_dx11.exe"})};
  auto r = TargetSelector::find(ws.list_top_level(), profiles, "generic", "", 999, true);
  REQUIRE(r.match);
  REQUIRE(r.match->window.id == 1);
  REQUIRE(r.match->game_id == "bg3");
  REQUIRE(r.ambiguous_games.empty());
}

TEST_CASE("largest window of the process at restored size, never a console window") {
  FakeWindowSystem ws;
  // BG3 minimized: its client rect is tiny, the Script Extender console is bigger right now.
  auto& game = ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1920, 1080});
  game.minimized = true;
  game.client_rect = {0, 0, 160, 28};
  ws.add(2, 10, "bg3.exe", "Script Extender Console", {0, 0, 1200, 800}, /*console=*/true);
  ws.add(3, 10, "bg3.exe", "launcher splash", {0, 0, 600, 400});
  auto& tool = ws.add(4, 10, "bg3.exe", "tooltip", {0, 0, 3000, 3000});
  tool.is_tool = true;
  std::vector<GameProfile> profiles{profile("bg3", {"bg3.exe"})};
  auto r = TargetSelector::find(ws.list_top_level(), profiles, "generic", "", 999, true);
  REQUIRE(r.match);
  REQUIRE(r.match->window.id == 1);
}

TEST_CASE("title regex narrows the match") {
  FakeWindowSystem ws;
  ws.add(1, 10, "game.exe", "Launcher", {0, 0, 1000, 1000});
  ws.add(2, 11, "game.exe", "My Game - Chapter 1", {0, 0, 800, 600});
  std::vector<GameProfile> profiles{profile("mine", {"game.exe"}, "My Game")};
  auto r = TargetSelector::find(ws.list_top_level(), profiles, "generic", "", 999, true);
  REQUIRE(r.match);
  REQUIRE(r.match->window.id == 2);
}

TEST_CASE("two profiles matching: no automatic pick, the user is asked") {
  FakeWindowSystem ws;
  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1920, 1080});
  ws.add(2, 20, "SkyrimSE.exe", "Skyrim Special Edition", {0, 0, 1920, 1080});
  std::vector<GameProfile> profiles{profile("bg3", {"bg3.exe"}), profile("skyrim_se", {"SkyrimSE.exe"})};
  auto r = TargetSelector::find(ws.list_top_level(), profiles, "generic", "", 999, true);
  REQUIRE_FALSE(r.match);
  REQUIRE(r.ambiguous_games.size() == 2);
  // ... unless one of them is the active game
  auto r2 = TargetSelector::find(ws.list_top_level(), profiles, "skyrim_se", "", 999, true);
  REQUIRE(r2.match);
  REQUIRE(r2.match->game_id == "skyrim_se");
}

TEST_CASE("remembered target_exe matches for the active game") {
  FakeWindowSystem ws;
  ws.add(1, 10, "MyIndieGame.exe", "Indie", {0, 0, 1280, 720});
  auto r = TargetSelector::find(ws.list_top_level(), {}, "generic", "myindiegame.exe", 999, true);
  REQUIRE(r.match);
  REQUIRE(r.match->game_id == "generic");
}

TEST_CASE("manual pick candidates: visible, titled, not console, not tool, not ULANA itself") {
  FakeWindowSystem ws;
  ws.add(1, 10, "bg3.exe", "Baldur's Gate 3", {0, 0, 1920, 1080});
  ws.add(2, 10, "bg3.exe", "console", {0, 0, 800, 600}, true);
  ws.add(3, 999, "ULANA.exe", "ULANA Settings", {0, 0, 800, 600});
  ws.add(4, 30, "x.exe", "", {0, 0, 800, 600});
  auto& hidden = ws.add(5, 40, "y.exe", "hidden", {0, 0, 800, 600});
  hidden.visible = false;
  auto c = TargetSelector::candidates(ws.list_top_level(), 999);
  REQUIRE(c.size() == 1);
  REQUIRE(c[0].id == 1);
}
