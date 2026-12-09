// A game drives a conversation through the protocol exactly as from the ULANA window; every message is valid;
// the one-name rule and the request results.
#include <catch2/catch_test_macros.hpp>

#include "app_protocol_rig.hpp"
#include "core/protocol/codec.hpp"

using namespace ulana;
using namespace protocol_test;
using nlohmann::json;

namespace {
void prepare(AppRig& r) {
  r.app->game_settings().set("player_speaks_first", true);
  r.app->game_settings().set("llm_retries", std::int64_t{0});
  r.app->conversation()->refresh_settings();
}
void all_valid(AppRig& r, const std::vector<json>& ms) {
  auto schemas = load_schemas();
  for (const auto& m : ms) {
    INFO(m.dump());
    auto e = ulana::protocol::parse_envelope(m.dump());
    REQUIRE(e);
    REQUIRE(schemas.validate(*e).empty());
  }
  (void)r;
}
}  // namespace

TEST_CASE("connect, add one NPC, two player lines, end: as from the ULANA window", "[protocol]") {
  AppRig r;
  prepare(r);
  r.connect({{"subtitles", {{"max_chars", 200}, {"player_lines", true}}}});
  auto out = r.take();
  REQUIRE(AppRig::types(out) == std::vector<std::string>{"welcome"});
  REQUIRE(r.app->active_game() == "bg3");
  REQUIRE(r.app->game_mod_connected());
  r.send("characters_update", {{"characters", {character("Tav", "female", true), character("Gale", "male")}}});
  const auto add = r.send("add_character", {{"characters", {character("Gale", "male")}}, {"reason", "Tav waved."}});
  out = r.take();
  REQUIRE(AppRig::find(out, "conversation_started"));
  REQUIRE(AppRig::find(out, "character_added")->at("data")["who"] == "Gale");
  REQUIRE(AppRig::reply_to(out, add)->at("data")["code"] == "done");
  all_valid(r, out);

  r.llm.say("Well met, Tav. The weave is restless today.");
  r.app->conversation()->on_player_line("Hello Gale.");
  r.pump();
  out = r.take();
  REQUIRE(AppRig::find(out, "player_line")->at("data")["text"] == "Hello Gale.");
  const auto line = AppRig::find(out, "npc_line");
  REQUIRE(line);
  REQUIRE(line->at("data")["speaker"] == "Gale");
  REQUIRE(line->at("data")["text"] == "Well met, Tav.");  // lines are spoken (and sent) sentence by sentence
  all_valid(r, out);

  r.llm.say("Then let us go.");
  r.app->conversation()->on_player_line("Shall we?");
  r.pump();
  out = r.take();
  REQUIRE(AppRig::find(out, "npc_line"));

  const auto end = r.send("end_conversation", {{"reason", "Tav walked away."}});
  r.settle();
  out = r.take();
  REQUIRE(AppRig::reply_to(out, end)->at("data")["code"] == "done");
  const auto ended = AppRig::find(out, "conversation_ended");
  REQUIRE(ended);
  REQUIRE(ended->at("data")["reason"] == "Tav walked away.");
  all_valid(r, out);
  REQUIRE_FALSE(r.app->conversation()->snapshot()->running);
}

TEST_CASE("one-name rule and results through the protocol", "[protocol]") {
  AppRig r;
  prepare(r);
  r.connect();
  r.take();
  r.send("characters_update", {{"characters", {character("Tav", "female", true)}}});
  r.send("add_character", {{"characters", {character("Goblin", "male", false, "A")}}});
  r.take();
  // Another Goblin (id B): refused name_present, nothing changes.
  const auto b = r.send("add_character", {{"characters", {character("goblin", "male", false, "B")}}});
  auto out = r.take();
  REQUIRE(AppRig::reply_to(out, b)->at("data")["code"] == "refused:name_present");
  REQUIRE(r.app->conversation()->snapshot()->participants == std::vector<std::string>{"Goblin"});
  // Id A again: ignored already_in.
  const auto a = r.send("add_character", {{"characters", {character("Goblin", "male", false, "A")}}});
  REQUIRE(AppRig::reply_to(r.take(), a)->at("data")["code"] == "ignored:already_in");
  // Removing a stranger: ignored not_in, nothing ends.
  const auto rm = r.send("remove_character", {{"who", {"Nobody"}}});
  REQUIRE(AppRig::reply_to(r.take(), rm)->at("data")["code"] == "ignored:not_in");
  REQUIRE(r.app->conversation()->snapshot()->running);
  // An unsafe name is refused by the schema (invalid) before reaching the engine.
  const auto bad = r.send("add_character", {{"characters", {character("Guard|2", "male")}}});
  REQUIRE(AppRig::reply_to(r.take(), bad)->at("data")["code"] == "refused:invalid");
  // Two players in a characters update: one_player.
  const auto two = r.send("characters_update", {{"characters", {character("Tav", "female", true), character("Lae'zel", "female", true)}}});
  REQUIRE(AppRig::reply_to(r.take(), two)->at("data")["code"] == "refused:one_player");
  // A character without unique id is removed by its name.
  r.send("add_character", {{"characters", {character("Lydia")}}});
  r.take();
  const auto byname = r.send("remove_character", {{"who", {"Lydia"}}, {"reason", "She left."}});
  out = r.take();
  REQUIRE(AppRig::reply_to(out, byname)->at("data")["code"] == "done");
  REQUIRE(AppRig::find(out, "character_removed")->at("data")["who"] == "Lydia");
}

TEST_CASE("an unknown game id is served with Generic and the user is told", "[protocol]") {
  AppRig r;
  r.connect({}, "some_new_game");
  const auto first = r.take();
  INFO(first.at(0).dump());
  REQUIRE(AppRig::types(first) == std::vector<std::string>{"welcome"});
  REQUIRE(r.app->active_game() == "generic");
  bool told = false;
  for (const auto& n : r.app->notifications().history())
    if (n.text.find("No game profile for \"some_new_game\"") != std::string::npos) told = true;
  REQUIRE(told);
}

TEST_CASE("nearby_npcs: ULANA does not ask for it yet; a report is accepted and ignored", "[protocol]") {
  AppRig r;
  r.connect({{"nearby_npcs", true}});
  auto out = r.take();
  REQUIRE_FALSE(AppRig::find(out, "welcome")->at("data").contains("nearby_npcs"));  // not asked (for radiant conversations, later)
  const auto id = r.send("nearby_npcs", {{"characters", {character("Gale", "male", false, "gale"), character("Karlach", "female", false, "karlach")}}});
  out = r.take();
  REQUIRE_FALSE(AppRig::reply_to(out, id));  // a fact: no result
  REQUIRE(r.app->game_mod_connected());
  REQUIRE_FALSE(r.app->conversation()->snapshot()->running);
  // A malformed report (not a list) is refused by the schema.
  const auto bad = r.send("nearby_npcs", {{"characters", "Gale"}});
  REQUIRE(AppRig::reply_to(r.take(), bad)->at("data")["code"] == "refused:invalid");
}

TEST_CASE("add / remove / end done by the player (no reason) are shown in the overlay; with a reason they are not", "[protocol]") {
  AppRig r;
  prepare(r);
  r.connect();
  r.take();
  auto shown = [&](std::string_view text) {
    int n = 0;
    for (const auto& x : r.app->notifications().history()) n += x.text.find(text) != std::string::npos ? 1 : 0;
    return n;
  };
  r.send("characters_update", {{"characters", {character("Tav", "female", true)}}});
  // Gather: a list, no reason.
  r.send("add_character", {{"characters", {character("Gale", "male", false, "G"), character("Karlach", "female", false, "K")}}});
  r.take();
  REQUIRE(shown("Gale joined the conversation. Karlach joined the conversation.") == 1);
  // An add with a reason (a mod's own logic): not shown.
  r.send("add_character", {{"characters", {character("Wyll", "male", false, "W")}}, {"reason", "Wyll walks up."}});
  r.take();
  REQUIRE(shown("Wyll joined") == 0);
  r.send("remove_character", {{"who", {"G"}}});
  r.take();
  REQUIRE(shown("Gale left the conversation.") == 1);
  r.send("end_conversation", json::object());
  r.take();
  REQUIRE(shown("The conversation ended.") == 1);
  r.send("end_conversation", json::object());
  r.take();
  REQUIRE(shown("No conversation is running.") == 1);
}

TEST_CASE("a character's context blocks are read with its facts; malformed entries are skipped", "[protocol]") {
  const auto f = protocol::facts_from_json(json{
      {"name", "Lydia"},
      {"gender", "female"},
      {"context", json::array({json{{"key", "mood"}, {"text", "Lydia is tired."}},
                               json{{"key", "hit"}, {"text", "An arrow hit her."}, {"priority", 80}, {"ttl", "line"}},
                               json{{"text", "no key"}}, "not an object", json{{"key", ""}, {"text", "empty key"}}})}});
  REQUIRE(f.context.size() == 2);
  REQUIRE(f.context[0].key == "mood");
  REQUIRE(f.context[0].text == "Lydia is tired.");
  REQUIRE(f.context[0].priority == 50);
  REQUIRE(f.context[0].ttl == engine::ContextBlock::Ttl::Conversation);
  REQUIRE(f.context[1].priority == 80);
  REQUIRE(f.context[1].ttl == engine::ContextBlock::Ttl::Line);
  REQUIRE(protocol::facts_from_json(json{{"name", "Lydia"}, {"gender", "female"}}).context.empty());
}
