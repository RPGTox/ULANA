// Connection.last_heard / Connection.last_sent / Connection.session: heartbeat both ways, game lost, goodbye,
// session changes, reconnection.
#include <catch2/catch_test_macros.hpp>

#include "app_protocol_rig.hpp"

using namespace ulana;
using namespace protocol_test;
using nlohmann::json;

namespace {
void start_talk(AppRig& r) {
  r.app->game_settings().set("player_speaks_first", true);
  r.app->game_settings().set("llm_retries", std::int64_t{0});
  r.app->conversation()->refresh_settings();
  r.connect({{"vanilla_lines", true}});
  r.send("characters_update", {{"characters", {character("Tav", "female", true), character("Gale", "male")}}});
  r.send("add_character", {{"characters", {character("Gale", "male")}}});
  REQUIRE(r.app->conversation()->snapshot()->running);
  r.take();
}
void advance(AppRig& r, int ms) {
  for (int t = 0; t < ms; t += 250) {
    r.clock.advance(std::chrono::milliseconds(250));
    r.app->tick();
    r.pump();
  }
}
bool notified(AppRig& r, std::string_view text) {
  for (const auto& n : r.app->notifications().history())
    if (n.text.find(text) != std::string::npos) return true;
  return false;
}
}  // namespace

TEST_CASE("ULANA sends a heartbeat every 2 s while a game is connected", "[protocol]") {
  AppRig r;
  r.connect();
  r.take();
  for (int i = 0; i < 3; ++i) {
    r.send("heartbeat", json::object());  // the game is alive
    advance(r, 2000);
  }
  const auto out = r.take();
  int beats = 0;
  for (const auto& m : out) beats += m["type"] == "heartbeat" ? 1 : 0;
  REQUIRE(beats >= 2);
  REQUIRE(r.app->game_mod_connected());
}

TEST_CASE("no heartbeat for 6 s: the game is lost, the conversation ends and is saved", "[protocol]") {
  AppRig r;
  start_talk(r);
  advance(r, 5000);
  REQUIRE(r.app->conversation()->snapshot()->running);  // within the timeout
  advance(r, 2000);
  r.settle();
  REQUIRE_FALSE(r.app->conversation()->snapshot()->running);
  REQUIRE_FALSE(r.app->game_mod_connected());
  REQUIRE(notified(r, "The game mod was lost"));
}

TEST_CASE("goodbye ends the conversation at once with its reason", "[protocol]") {
  AppRig r;
  start_talk(r);
  r.send("goodbye_ULANA", {{"reason", "main menu"}});
  r.settle();
  REQUIRE_FALSE(r.app->conversation()->snapshot()->running);
  REQUIRE_FALSE(r.app->game_mod_connected());
  REQUIRE(r.game->dropped);
  REQUIRE(notified(r, "The game mod disconnected: main menu."));
}

TEST_CASE("a new game session voids the old one's messages", "[protocol]") {
  AppRig r;
  start_talk(r);
  r.session = "s2";
  r.send("game_session", {{"game_session", "s2"}, {"reports_saves", true}});
  r.settle();
  REQUIRE_FALSE(r.app->conversation()->snapshot()->running);  // left unfinished by the reload
  r.session = "s1";
  const auto old = r.send("add_character", {{"characters", {character("Gale", "male")}}});
  const auto out = r.take();
  REQUIRE(AppRig::reply_to(out, old)->at("data")["code"] == "ignored:old_session");
  REQUIRE(r.app->game_mod_connected());
}

TEST_CASE("the connection drops and comes back with the same session: served again, nothing ends", "[protocol]") {
  AppRig r;
  start_talk(r);
  r.game->disconnect();
  advance(r, 2000);
  REQUIRE(r.app->conversation()->snapshot()->running);  // still within the timeout
  r.connect();  // same session "s1": a fresh connection of the same game session
  const auto out = r.take();
  REQUIRE(AppRig::find(out, "welcome"));
  advance(r, 1000);
  REQUIRE(r.app->conversation()->snapshot()->running);
  REQUIRE(r.app->game_mod_connected());
}

TEST_CASE("the connection drops for good: game lost after the timeout", "[protocol]") {
  AppRig r;
  start_talk(r);
  r.game->disconnect();
  advance(r, 7000);
  r.settle();
  REQUIRE_FALSE(r.app->conversation()->snapshot()->running);
  REQUIRE_FALSE(r.app->game_mod_connected());
}

TEST_CASE("the history panel is emptied when the game quits, is lost or changes session", "[protocol]") {
  auto with_history = [](AppRig& r) {
    start_talk(r);
    r.send("vanilla_line", {{"speaker", "Gale"}, {"text", "Well met."}});
    r.settle();
    REQUIRE_FALSE(r.app->conversation()->overlay().history.empty());
  };
  SECTION("goodbye (quit, main menu)") {
    AppRig r;
    with_history(r);
    r.send("goodbye_ULANA", {{"reason", "main menu"}});
    r.settle();
    REQUIRE(r.app->conversation()->overlay().history.empty());
  }
  SECTION("a load: new game session") {
    AppRig r;
    with_history(r);
    r.session = "s2";
    r.send("game_session", {{"game_session", "s2"}});
    r.settle();
    REQUIRE(r.app->conversation()->overlay().history.empty());
  }
  SECTION("the connection is lost") {
    AppRig r;
    with_history(r);
    r.game->disconnect();
    advance(r, 7000);
    r.settle();
    REQUIRE(r.app->conversation()->overlay().history.empty());
  }
  SECTION("after the conversation ended, the game quits") {
    AppRig r;
    with_history(r);
    r.send("end_conversation", json::object());
    r.settle();
    REQUIRE_FALSE(r.app->conversation()->overlay().history.empty());  // kept to be read after an end
    r.send("goodbye_ULANA", {{"reason", "quit"}});
    r.settle();
    REQUIRE(r.app->conversation()->overlay().history.empty());
  }
}
