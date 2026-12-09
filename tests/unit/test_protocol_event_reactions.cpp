// Each event kind a mod declares has a description and a "participants react" switch in
// the Game Mod tab. A kind that reacts makes the participants answer at once; the others go with the next message.
// A switch of the player character never makes them react.
#include <catch2/catch_test_macros.hpp>

#include "app_protocol_rig.hpp"
#include "core/engine/actions.hpp"
#include "core/games/mod_settings.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using namespace protocol_test;
using nlohmann::json;

namespace {
bool has(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }
}  // namespace

TEST_CASE("event kinds: names or {kind, description, react}; duplicates and empty kinds skipped", "[protocol]") {
  const auto e = parse_mod_events(json::parse(R"([
    "item",
    {"kind": "combat", "description": "A fight starts or ends near the player.", "react": true},
    {"kind": "location", "description": "The player enters a new place."},
    {"description": "no kind"}, "", "item", 5
  ])"));
  REQUIRE(e.size() == 3);
  REQUIRE(e[0].kind == "item");
  REQUIRE(e[0].description.empty());
  REQUIRE_FALSE(e[0].react);
  REQUIRE(e[1].kind == "combat");
  REQUIRE(e[1].description == "A fight starts or ends near the player.");
  REQUIRE(e[1].react);
  REQUIRE_FALSE(e[2].react);
}

TEST_CASE("event_reacts: default = the mod's kinds; all / none / a list; no kind never reacts", "[protocol]") {
  const std::vector<std::string> defaults{"combat"};
  REQUIRE(event_reacts("default", "combat", defaults));
  REQUIRE(event_reacts("default", "Combat", defaults));
  REQUIRE_FALSE(event_reacts("default", "item", defaults));
  REQUIRE(event_reacts("all", "item", defaults));
  REQUIRE_FALSE(event_reacts("none", "combat", defaults));
  REQUIRE(event_reacts("item,location", "location", defaults));
  REQUIRE_FALSE(event_reacts("item,location", "combat", defaults));
  REQUIRE_FALSE(event_reacts("all", "", defaults));
}

TEST_CASE("a reacting event kind makes the participants answer at once; the others wait for the next message",
          "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.game_react_defaults = {"combat"};
  r.start();
  r.post(GameEvent{"Dragonborn picked up a sword.", "item"});
  REQUIRE(r.llm.request_count("reply") == 0);  // told with the next message
  r.llm.say("To arms!");
  r.post(GameEvent{"Bandits attack.", "combat"});
  REQUIRE(r.llm.request_count("reply") == 1);  // the participants react
  const std::string last = r.last_prompt().back().content;
  REQUIRE(has(last, "(Dragonborn picked up a sword.)"));
  REQUIRE(has(last, "(Bandits attack.)"));
  REQUIRE(r.voice.texts().back() == "To arms!");
  REQUIRE(r.phase() == Conversation::Phase::PlayerTurn);

  // Turned off in the Game Mod tab: told with the next message only.
  r.st.reacting_events = "none";
  r.post(GameEvent{"More bandits come.", "combat"});
  REQUIRE(r.llm.request_count("reply") == 1);
  // A kind turned on by the player, and an event of no kind (never a reaction).
  r.st.reacting_events = "item";
  r.post(GameEvent{"Something happens.", ""});
  REQUIRE(r.llm.request_count("reply") == 1);
  r.llm.say("A shield, good.");
  r.post(GameEvent{"Dragonborn picked up a shield.", "item"});
  REQUIRE(r.llm.request_count("reply") == 2);
  REQUIRE(has(r.last_prompt().back().content, "(More bandits come.)"));
}

TEST_CASE("a reacting event during a reply is answered after it", "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.reacting_events = "all";
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Let me think.");
  r.say("What now?");
  REQUIRE(r.llm.request_count("reply") == 1);
  r.post(GameEvent{"A dragon roars.", "combat"});
  REQUIRE(r.llm.request_count("reply") == 1);  // the line still plays
  r.llm.say("A dragon!");
  r.voice.autoplay = true;
  r.voice.play(r.voice.spoken.back().line_id);
  r.engine.run_until_idle();
  REQUIRE(r.llm.request_count("reply") == 2);
  REQUIRE(has(r.last_prompt().back().content, "(A dragon roars.)"));
}

TEST_CASE("the mod's event descriptions and react defaults reach the Game Mod tab and the conversation", "[protocol]") {
  AppRig r;
  r.fs.seed(P("D:/ulana/user/games/bg3/config.ini"), "[Conversation]\ntracked_events = all\n");  // the shipped profile tracks only some kinds
  r.connect({{"events", json::parse(R"(["item", {"kind": "combat", "description": "A fight starts.", "react": true}])")}});
  const auto welcome = AppRig::find(r.take(), "welcome");
  REQUIRE(welcome->at("data")["tracked_events"] == json{{"item", true}, {"combat", true}});
  const auto events = r.app->mod_events();
  REQUIRE(events.size() == 2);
  REQUIRE(events[1].description == "A fight starts.");
  REQUIRE(events[1].react);
  REQUIRE(r.app->game_settings().get_string("reacting_events") == "default");

  r.app->game_settings().set("player_speaks_first", true);
  r.app->game_settings().set("llm_retries", std::int64_t{0});
  r.app->conversation()->refresh_settings();
  r.send("characters_update", {{"characters", {{{"name", "Tav"}, {"gender", "female"}, {"is_player", true}, {"unique_id", "tav"}},
                                               {{"name", "Gale"}, {"gender", "male"}, {"unique_id", "gale"}}}}});
  r.send("add_character", {{"characters", {{{"name", "Gale"}, {"gender", "male"}, {"unique_id", "gale"}}}}});
  REQUIRE(r.app->conversation()->snapshot()->running);
  const auto before = r.llm.request_count();
  r.send("game_event", {{"text", "Tav found a ring."}, {"kind", "item"}});
  REQUIRE(r.llm.request_count() == before);
  r.llm.say("Gale: Goblins!");
  r.send("game_event", {{"text", "Goblins attack."}, {"kind", "combat"}});
  REQUIRE(r.llm.request_count() == before + 1);
  REQUIRE(has(r.llm.requests().back().messages.back().content, "Goblins attack."));
}

// Events that other mods send through the game mod's API carry `source`. The external mod
// decides `react`; tracked_events / reacting_events do not apply; the game setting external_events turns them off.
TEST_CASE("an external mod's event reacts by its own react flag, not by the Game Mod tab", "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.reacting_events = "all";  // would make any kind react: not for external events
  r.start();
  r.post(GameEvent{"The bridge creaks.", "combat", "QuestMod", false});
  REQUIRE(r.llm.request_count("reply") == 0);  // told with the next message
  r.st.reacting_events = "none";  // would stop every kind: not for external events
  r.llm.say("Run!");
  r.post(GameEvent{"The bridge collapses.", "", "QuestMod", true});
  REQUIRE(r.llm.request_count("reply") == 1);
  const std::string last = r.last_prompt().back().content;
  REQUIRE(has(last, "(The bridge creaks.)"));
  REQUIRE(has(last, "(The bridge collapses.)"));
}

TEST_CASE("external events: welcome / settings_changed carry the switch; off -> ignored:external_off", "[protocol]") {
  AppRig r;
  r.connect({{"external_events", true}});
  auto out = r.take();
  REQUIRE(AppRig::find(out, "welcome")->at("data")["external_events"] == true);
  REQUIRE(r.app->mod_forwards_external_events());
  REQUIRE(r.app->game_mod_tab_shown());

  r.app->game_settings().set("external_events", false);
  r.app->conversation()->refresh_settings();
  out = r.take();
  REQUIRE(AppRig::find(out, "settings_changed")->at("data")["external_events"] == false);
  const auto id = r.send("game_event", {{"text", "A wolf howls."}, {"source", "WolfMod"}, {"react", true}});
  REQUIRE(AppRig::reply_to(r.take(), id)->at("data")["code"] == "ignored:external_off");
}

TEST_CASE("external events: a mod without the capability gets no external_events key", "[protocol]") {
  AppRig r;
  r.connect();
  REQUIRE_FALSE(AppRig::find(r.take(), "welcome")->at("data").contains("external_events"));
  REQUIRE_FALSE(r.app->mod_forwards_external_events());
}
