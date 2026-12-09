// A mod
// accepted during a manual conversation ends it; while a mod is connected the participants panel acts on the game's
// conversation through the game link (same checks and results), and never starts one.
#include <catch2/catch_test_macros.hpp>

#include "app_protocol_rig.hpp"

using namespace ulana;
using namespace protocol_test;
using nlohmann::json;

namespace {
void hotkey(AppRig& r) {
  r.app->handle(HotkeyEvent{"participants", true});
  r.app->handle(HotkeyEvent{"participants", false});
  r.pump();
}
void key(AppRig& r, std::string code) {
  KeyEvent k;
  k.code = std::move(code);
  r.app->handle(k);
  r.pump();
}
void type(AppRig& r, std::string_view text) {
  for (char c : text) r.app->handle(CharEvent{std::string(1, c)});
  r.pump();
}
bool notified(AppRig& r, std::string_view text) {
  for (const auto& n : r.app->notifications().history())
    if (n.text.find(text) != std::string::npos) return true;
  return false;
}
void game_conversation(AppRig& r) {
  r.connect();
  r.app->game_settings().set("player_speaks_first", true);
  r.app->conversation()->refresh_settings();
  r.send("characters_update", {{"characters", {character("Tav", "female", true, "tav"), character("Gale", "male", false, "gale")}}});
  r.send("add_character", {{"characters", {character("Gale", "male", false, "gale")}}});
  REQUIRE(r.app->conversation()->snapshot()->running);
  r.take();
}
}  // namespace

TEST_CASE("a mod accepted during a manual conversation ends it", "[protocol]") {
  AppRig r;
  r.app->conversation()->post(engine::StartConversation{{engine::CharacterFacts{.name = "Lydia"}}, ""});
  r.pump();
  REQUIRE(r.app->conversation()->snapshot()->running);
  r.connect();
  r.settle();
  REQUIRE_FALSE(r.app->conversation()->snapshot()->running);
  REQUIRE(AppRig::find(r.take(), "welcome"));
}

TEST_CASE("no game conversation: the panel does not open and says why", "[protocol]") {
  AppRig r;
  r.connect();
  hotkey(r);
  REQUIRE_FALSE(r.app->participants_panel().is_open());
  REQUIRE(notified(r, "start the conversation in the game"));
}

TEST_CASE("the panel adds to the game's conversation through the link; refusals shown; nothing answered to the game", "[protocol]") {
  AppRig r;
  game_conversation(r);
  hotkey(r);
  REQUIRE(r.app->participants_panel().is_open());
  REQUIRE(r.app->participants_panel().mode() == manual::ManualPanel::Mode::Running);
  key(r, "Enter");  // menu: Add a character
  type(r, "Astarion");
  key(r, "Enter");
  r.settle();
  REQUIRE(r.app->conversation()->snapshot()->participants == std::vector<std::string>{"Gale", "Astarion"});
  auto out = r.take();
  REQUIRE(AppRig::find(out, "character_added"));
  REQUIRE_FALSE(AppRig::find(out, "result"));  // the panel's result stays in ULANA
  // The same one-name rule as a mod.
  key(r, "Enter");
  type(r, "Gale");
  key(r, "Enter");
  r.settle();
  REQUIRE(r.app->conversation()->snapshot()->participants.size() == 2);
}

TEST_CASE("the game's conversation ends: the panel closes", "[protocol]") {
  AppRig r;
  game_conversation(r);
  hotkey(r);
  REQUIRE(r.app->participants_panel().is_open());
  r.send("end_conversation", {{"reason", "fight"}});
  r.settle();
  r.app->tick();
  r.pump();
  REQUIRE_FALSE(r.app->participants_panel().is_open());
}

