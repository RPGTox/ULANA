// The switching rules fed by the game through the protocol: a swap in
// a group, a near / far outsider (distances, then hint, then default), the same name handled as far, and the player
// taken from the characters' is_player flag when the mod does not declare player_changed.
#include <catch2/catch_test_macros.hpp>

#include "app_protocol_rig.hpp"

using namespace ulana;
using namespace protocol_test;
using nlohmann::json;

namespace {
json tav() { return character("Tav", "female", true, "tav"); }
json npc(const std::string& name, const std::string& gender, const std::string& id, std::optional<double> distance = std::nullopt) {
  json c = character(name, gender, false, id);
  if (distance) c["distance_m"] = *distance;
  return c;
}
void group(AppRig& r, json capabilities = {{"player_changed", true}}) {
  r.app->game_settings().set("player_speaks_first", true);
  r.app->game_settings().set("llm_retries", std::int64_t{0});
  r.app->conversation()->refresh_settings();
  r.connect(std::move(capabilities));
  r.send("characters_update", {{"characters", {tav(), npc("Gale", "male", "gale"), npc("Shadowheart", "female", "sh")}}});
  r.send("add_character", {{"characters", {npc("Gale", "male", "gale"), npc("Shadowheart", "female", "sh")}}});
  REQUIRE(r.app->conversation()->snapshot()->participants.size() >= 2);
  r.take();
}
// The switch is debounced (1 s by default).
void after_debounce(AppRig& r) {
  r.clock.advance(std::chrono::milliseconds(1500));
  r.app->tick();
  r.settle();
}
std::string player(AppRig& r) { return r.app->conversation()->snapshot()->player; }
}  // namespace

TEST_CASE("swap inside a group: the new player is the one, after the debounce", "[protocol]") {
  AppRig r;
  group(r);
  r.send("player_changed", {{"old", "Tav"}, {"new", character("Shadowheart", "female", true, "sh")}});
  after_debounce(r);
  REQUIRE(player(r) == "Shadowheart");
  REQUIRE(r.app->conversation()->snapshot()->running);
}

TEST_CASE("an outsider near (distance within earshot) steps in; far ends and is summarized", "[protocol]") {
  {
    AppRig r;
    group(r);
    json astarion = character("Astarion", "male", true, "ast");
    astarion["distance_m"] = 3.0;
    r.send("player_changed", {{"old", "Tav"}, {"new", astarion}});
    after_debounce(r);
    REQUIRE(r.app->conversation()->snapshot()->running);
    REQUIRE(player(r) == "Astarion");
  }
  {
    AppRig r;
    group(r);
    json astarion = character("Astarion", "male", true, "ast");
    astarion["distance_m"] = 120.0;
    r.send("player_changed", {{"old", "Tav"}, {"new", astarion}});
    after_debounce(r);
    REQUIRE_FALSE(r.app->conversation()->snapshot()->running);
    REQUIRE(AppRig::find(r.take(), "conversation_ended"));
  }
  {
    AppRig r;  // no distance: the near hint decides
    group(r);
    r.send("player_changed", {{"old", "Tav"}, {"new", character("Astarion", "male", true, "ast")}, {"near", false}});
    after_debounce(r);
    REQUIRE_FALSE(r.app->conversation()->snapshot()->running);
  }
}

TEST_CASE("a near outsider with the name of another participant is handled as far, the game told why", "[protocol]") {
  AppRig r;
  group(r);
  json other_gale = character("Gale", "male", true, "gale_of_waterdeep_2");
  other_gale["distance_m"] = 2.0;
  r.send("player_changed", {{"old", "Tav"}, {"new", other_gale}});
  after_debounce(r);
  REQUIRE_FALSE(r.app->conversation()->snapshot()->running);
  const auto ended = AppRig::find(r.take(), "conversation_ended");
  REQUIRE(ended);
  REQUIRE(ended->at("data")["detail"].get<std::string>().find("name of another character") != std::string::npos);
}

TEST_CASE("without player_changed, the player in a characters update is the player", "[protocol]") {
  AppRig r;
  group(r, json::object());  // no player_changed capability
  r.send("characters_update", {{"characters", {character("Tav", "female", false, "tav"), character("Shadowheart", "female", true, "sh"),
                                               npc("Gale", "male", "gale")}}});
  after_debounce(r);
  REQUIRE(player(r) == "Shadowheart");
}

TEST_CASE("with player_changed declared, an update alone does not switch", "[protocol]") {
  AppRig r;
  group(r);  // player_changed declared: only player_changed switches
  r.send("characters_update", {{"characters", {character("Tav", "female", false, "tav"), character("Shadowheart", "female", true, "sh"),
                                               npc("Gale", "male", "gale")}}});
  after_debounce(r);
  REQUIRE(player(r) == "Tav");
}
