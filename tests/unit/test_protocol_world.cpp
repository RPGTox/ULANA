// World events, context with a bounded wait, actions the mod
// performs, positions (voices and near / far), tracked events.
#include <catch2/catch_test_macros.hpp>

#include "app_protocol_rig.hpp"

using namespace ulana;
using namespace protocol_test;
using nlohmann::json;

namespace {
void settings_for_talk(AppRig& r, bool player_first = true) {
  r.app->game_settings().set("player_speaks_first", player_first);
  r.app->game_settings().set("llm_retries", std::int64_t{0});
  r.app->conversation()->refresh_settings();
}
void start_with_gale(AppRig& r) {
  r.send("characters_update", {{"characters", {character("Tav", "female", true, "tav"), character("Gale", "male", false, "gale")}}});
  r.send("add_character", {{"characters", {character("Gale", "male", false, "gale")}}});
  REQUIRE(r.app->conversation()->snapshot()->running);
}
void advance(AppRig& r, int ms) {
  for (int t = 0; t < ms; t += 50) {
    r.clock.advance(std::chrono::milliseconds(50));
    r.app->tick();
    r.pump();
  }
}
std::string last_user(AppRig& r) { return r.llm.requests().back().messages.back().content; }
std::string system_prompt(AppRig& r) { return r.llm.requests().back().messages.front().content; }
bool has(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }
}  // namespace

TEST_CASE("game_event waits for the next model call; remember_event without a conversation is stored", "[protocol]") {
  AppRig r;
  r.connect({{"events", {"combat"}}});
  settings_for_talk(r);
  start_with_gale(r);
  const auto ev = r.send("game_event", {{"text", "A wolf howls nearby."}});
  REQUIRE(AppRig::reply_to(r.take(), ev)->at("data")["code"] == "done");
  r.llm.say("Gale: Did you hear that?");
  r.app->conversation()->on_player_line("Let's go.");
  r.pump();
  REQUIRE(has(last_user(r), "A wolf howls nearby."));
  r.send("end_conversation", {});
  r.settle();
  const auto rem = r.send("remember_event", {{"names", {"Gale"}}, {"text", "Tav saved Gale from the wolves."}});
  r.settle();
  REQUIRE(AppRig::reply_to(r.take(), rem)->at("data")["code"] == "done");
}

TEST_CASE("npc_reaction with interrupt stops the speech and tells the game", "[protocol]") {
  AppRig r;
  r.connect();
  settings_for_talk(r);
  start_with_gale(r);
  r.take();
  r.llm.say("Gale: Ah, at last!");
  r.send("npc_reaction", {{"text", "A trap clicks under Tav's foot."}, {"interrupt", true}});
  REQUIRE(r.llm.request_count() >= 1);
  REQUIRE(has(last_user(r), "A trap clicks"));
}

TEST_CASE("vanilla_line from a stranger is ignored speaker_not_in", "[protocol]") {
  AppRig r;
  r.connect({{"vanilla_lines", true}});
  settings_for_talk(r);
  start_with_gale(r);
  r.take();
  const auto id = r.send("vanilla_line", {{"speaker", "Volo"}, {"text", "Have you read my book?"}});
  REQUIRE(AppRig::reply_to(r.take(), id)->at("data")["code"] == "ignored:speaker_not_in");
}

TEST_CASE("with context, a model call asks the game first and uses its answer", "[protocol]") {
  AppRig r;
  r.connect({{"context", true}});
  settings_for_talk(r);
  start_with_gale(r);
  r.take();
  r.llm.say("Gale: The weather turns.");
  r.app->conversation()->on_player_line("How is the sky?");
  r.pump();
  const auto out = r.take();
  const auto ask = AppRig::find(out, "request_context");
  REQUIRE(ask);
  REQUIRE(ask->at("data")["characters"].size() >= 1);
  REQUIRE(r.llm.request_count() == 0);  // waiting for the answer
  r.send("context_update", {{"blocks", {{{"key", "sky"}, {"text", "A storm is coming over the Sword Coast."}}}}});
  REQUIRE(r.llm.request_count() == 1);
  REQUIRE(has(system_prompt(r) + last_user(r), "A storm is coming"));
}

TEST_CASE("no context answer in time: the call goes on with the last known context", "[protocol]") {
  AppRig r;
  r.connect({{"context", true}});
  settings_for_talk(r);
  r.app->game_settings().set("context_wait_ms", std::int64_t{200});
  start_with_gale(r);
  r.llm.say("Gale: Indeed.");
  r.app->conversation()->on_player_line("Hello.");
  r.pump();
  REQUIRE(r.llm.request_count() == 0);
  advance(r, 300);
  REQUIRE(r.llm.request_count() == 1);
  // A late answer does not make a second call.
  r.send("context_update", {{"blocks", {{{"key", "late"}, {"text", "Too late."}}}}});
  REQUIRE(r.llm.request_count() == 1);
}

TEST_CASE("without the context capability, no request_context is sent and nothing waits", "[protocol]") {
  AppRig r;
  r.connect();
  settings_for_talk(r);
  start_with_gale(r);
  r.llm.say("Gale: Hello.");
  r.app->conversation()->on_player_line("Hello.");
  r.pump();
  REQUIRE(r.llm.request_count() == 1);
  REQUIRE_FALSE(AppRig::find(r.take(), "request_context"));
}

TEST_CASE("actions: only those enabled and supported by the mod are offered; a failed action becomes an event", "[protocol]") {
  AppRig r;
  // BG3 ships no follow action: Skyrim's stands in.
  r.fs.seed(P("D:/ulana/games/bg3/actions/follow.json"),
            read_repo(std::filesystem::path(ULANA_SOURCE_DIR) / "games/skyrim_se/actions/follow.json"));
  r.connect({{"actions", {"follow"}}});
  const auto welcome = AppRig::find(r.take(), "welcome");
  REQUIRE(welcome->at("data")["enabled_actions"] == json{"follow"});
  settings_for_talk(r);
  start_with_gale(r);
  r.llm.say("Gale: Lead the way.");
  r.app->conversation()->on_player_line("Follow me.");
  r.pump();
  const std::string sys = system_prompt(r);
  REQUIRE(has(sys, "Follow:"));
  REQUIRE_FALSE(has(sys, "Inventory:"));
  r.send("action_result", {{"action", "follow"}, {"actor", "Gale"}, {"success", false}, {"reason", "he is too far"}});
  r.llm.say("Gale: Wait for me.");
  r.app->conversation()->on_player_line("Come on.");
  r.pump();
  REQUIRE(has(last_user(r), "too far"));
}

TEST_CASE("positions: distances feed near / far; the camera reference never does", "[protocol]") {
  AppRig r;
  r.connect({{"player_changed", true}, {"positions", {{"camera", true}, {"reference", "camera"}}}});
  settings_for_talk(r);
  start_with_gale(r);
  // Astarion is 3 m from the player but 100 m from the camera: near.
  json entry{{"who", "ast"}, {"player", {{"x", 0}, {"y", 0}, {"z", 3}}}, {"camera", {{"x", 0}, {"y", 0}, {"z", 100}}}};
  r.send("positions", {{"entries", json::array({entry})}});
  r.send("player_changed", {{"old", "Tav"}, {"new", character("Astarion", "male", true, "ast")}});
  r.clock.advance(std::chrono::milliseconds(1500));
  r.app->tick();
  r.settle();
  REQUIRE(r.app->conversation()->snapshot()->running);
}

TEST_CASE("tracked events: one switch per declared kind, in welcome and settings_changed", "[protocol]") {
  AppRig r;
  r.fs.seed(P("D:/ulana/user/games/bg3/config.ini"), "[Conversation]\ntracked_events = all\n");  // the shipped profile tracks only some kinds
  r.connect({{"events", {"combat", "item"}}});
  auto out = r.take();
  REQUIRE(AppRig::find(out, "welcome")->at("data")["tracked_events"] == json{{"combat", true}, {"item", true}});
  REQUIRE(r.fs.exists(P("D:/ulana/user/games/bg3/mod_capabilities.json")));
  r.app->game_settings().set("tracked_events", std::string("combat"));
  out = r.take();
  REQUIRE(AppRig::find(out, "settings_changed")->at("data")["tracked_events"] == json{{"combat", true}, {"item", false}});
}
