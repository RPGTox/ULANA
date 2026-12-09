// CharacterFacts.name / CharacterFacts.gender, RequestResult.code:
// every schema loads, valid samples pass, invalid ones name the field; result codes are a closed list.
#include <catch2/catch_test_macros.hpp>

#include "core/engine/commands.hpp"
#include "protocol_test_support.hpp"

using namespace ulana;
using namespace ulana::protocol;
using namespace protocol_test;
using nlohmann::json;

namespace {
Envelope env(const std::string& type, json data) {
  Envelope e;
  e.type = type;
  e.id = "s1_000001";
  e.session = "s1";
  e.time = 1;
  e.data = std::move(data);
  return e;
}
}  // namespace

TEST_CASE("every schema loads; every message type of the contract has one", "[protocol]") {
  auto s = load_schemas();
  for (const char* t : {"hello_ULANA", "heartbeat", "goodbye_ULANA", "game_session", "game_saved", "characters_update", "player_changed",
                        "positions", "add_character", "remove_character", "end_conversation", "game_event", "npc_reaction",
                        "remember_event", "vanilla_line", "input_state", "game_paused", "interrupt_speech", "context_update", "target", "action_result",
                        "line_started", "line_finished", "lip_ready", "display_mode", "set_spatial_reference", "welcome",
                        "refused", "settings_changed", "result", "conversation_started", "conversation_ended",
                        "character_added", "character_removed", "npc_line", "line_audio", "line_start", "stop_speech",
                        "player_line", "pause", "block_keys", "request_context", "get_target", "look_at", "action",
                        "notification"}) {
    INFO(t);
    REQUIRE(s.has(t));
  }
}

TEST_CASE("valid samples pass, invalid ones name the field", "[protocol]") {
  auto s = load_schemas();
  // One valid and one invalid sample per kind of rule.
  REQUIRE(s.validate(env("add_character", {{"characters", {character("Lydia")}}, {"reason", "hi"}})).empty());
  REQUIRE(s.validate(env("add_character", {{"characters", json::array()}})).find("add_character") == 0);
  REQUIRE(s.validate(env("hello_ULANA", {{"protocol", 1}, {"game_id", "bg3"}, {"mod_version", "1"}, {"game_session", "s1"},
                                   {"capabilities", {{"subtitles", {{"max_chars", 80}}}, {"lipsync", {{"formats", {"audio"}}}}}}}))
              .empty());
  REQUIRE_FALSE(s.validate(env("hello_ULANA", {{"protocol", 1}, {"game_id", "bg3"}})).empty());
  REQUIRE_FALSE(s.validate(env("hello_ULANA", {{"protocol", 1}, {"game_id", "bg3"}, {"mod_version", "1"}, {"game_session", "s1"},
                                         {"capabilities", {{"lipsync", {{"formats", {"skyrim_lip"}}}}}}}))
                    .empty());
  // "phonemes" is a lip data format; line_phonemes and npc_line.phonemes carry a file or a reason.
  REQUIRE(s.validate(env("hello_ULANA", {{"protocol", 1}, {"game_id", "bg3"}, {"mod_version", "1"}, {"game_session", "s1"},
                                   {"capabilities", {{"lipsync", {{"formats", {"envelope", "phonemes"}}}}}}}))
              .empty());
  REQUIRE(s.validate(env("line_phonemes", {{"line_id", 3}, {"file", "C:/ULANA/user/temp/game_audio/line_3.ulana.ls"}})).empty());
  REQUIRE(s.validate(env("line_phonemes", {{"line_id", 3}, {"reason", "late"}})).empty());
  REQUIRE_FALSE(s.validate(env("line_phonemes", {{"line_id", 3}})).empty());
  REQUIRE_FALSE(s.validate(env("line_phonemes", {{"line_id", 3}, {"file", "x"}, {"reason", "late"}})).empty());
  REQUIRE_FALSE(s.validate(env("line_phonemes", {{"line_id", 3}, {"reason", "tired"}})).empty());
  REQUIRE(s.validate(env("npc_line", {{"line_id", 1}, {"speaker", "Lydia"}, {"text", "Hi"}, {"phonemes", {{"reason", "no_model"}}}}))
              .empty());
  REQUIRE_FALSE(s.validate(env("npc_line", {{"line_id", 1}, {"speaker", "Lydia"}, {"text", "Hi"}, {"phonemes", json::object()}}))
                    .empty());
  REQUIRE(s.validate(env("remove_character", {{"who", {"Lydia", "0x00A2C94"}}})).empty());
  REQUIRE_FALSE(s.validate(env("remove_character", {{"who", "Lydia"}})).empty());
  REQUIRE(s.validate(env("result", {{"code", "refused:name_present"}, {"items", {{{"who", "Lydia"}, {"code", "done"}}}}})).empty());
  REQUIRE_FALSE(s.validate(env("result", {{"code", "refused:because"}})).empty());
  REQUIRE(s.validate(env("welcome", {{"server", "ULANA"}, {"protocol", 1}, {"heartbeat_s", 2}, {"timeout_s", 6},
                                     {"game_subtitles", "overlay_only"}}))
              .empty());
  REQUIRE_FALSE(s.validate(env("welcome", {{"server", "Other"}, {"protocol", 1}, {"heartbeat_s", 2}, {"timeout_s", 6}})).empty());
  REQUIRE(s.validate(env("npc_line", {{"line_id", 3}, {"speaker", "Lydia"}, {"text", "Hi."},
                                      {"envelope", {{"rate_hz", 30}, {"values", {0.0, 0.5, 1.0}}}}}))
              .empty());
  REQUIRE_FALSE(s.validate(env("npc_line", {{"line_id", 3}, {"speaker", "Lydia"}, {"text", "Hi."},
                                            {"envelope", {{"rate_hz", 30}, {"values", {1.5}}}}}))
                    .empty());
  // Unknown fields are allowed (same major version).
  REQUIRE(s.validate(env("goodbye_ULANA", {{"reason", "menu"}, {"new_in_v1_2", true}})).empty());
}

TEST_CASE("character facts: name and gender required, folder-safe names", "[protocol]") {
  auto s = load_schemas();
  auto add = [&](json c) { return s.validate(env("add_character", {{"characters", {c}}})); };
  REQUIRE(add(character("Lydia")).empty());
  REQUIRE(add(character("Lydia", "other")).empty());
  REQUIRE_FALSE(add(json{{"name", "Lydia"}}).empty());                                    // no gender
  REQUIRE_FALSE(add(json{{"gender", "male"}}).empty());                                   // no name
  REQUIRE_FALSE(add(character("Lydia", "robot")).empty());                                // unknown gender
  REQUIRE_FALSE(add(character("Guard|2")).empty());                                       // not a folder name
  REQUIRE_FALSE(add(character("A/B")).empty());
  REQUIRE_FALSE(add(character(std::string("Tab\there"))).empty());
  REQUIRE(add(character("\xC3\x89lodie la Brave")).empty());                              // accents are fine
}

TEST_CASE("the envelope itself is validated", "[protocol]") {
  auto s = load_schemas();
  REQUIRE(s.validate_envelope(json{{"type", "goodbye_ULANA"}, {"id", "s_000001"}, {"session", "s"}, {"time", 1}, {"data", json::object()}})
              .empty());
  REQUIRE_FALSE(s.validate_envelope(json{{"type", "Goodbye!"}, {"id", "x"}, {"session", "s"}, {"time", 1}, {"data", json::object()}})
                    .empty());
  REQUIRE_FALSE(s.validate_envelope(json{{"type", "goodbye_ULANA"}, {"id", "x"}}).empty());
}

TEST_CASE("result codes are a closed list", "[protocol]") {
  using namespace ulana::engine;
  for (const char* c : {codes::kDone, codes::kAlreadyIn, codes::kNotIn, codes::kNoConversation, codes::kSpeakerNotIn,
                        codes::kUnknownType, codes::kOldSession, codes::kNamePresent, codes::kInvalidName, codes::kOnePlayer,
                        codes::kInvalid, codes::kNotAllowed})
    REQUIRE(codes::known(c));
  REQUIRE_FALSE(codes::known("refused:because"));
  REQUIRE_FALSE(codes::known(""));
  // Every code is accepted by the result schema.
  auto s = load_schemas();
  for (const char* c : {codes::kDone, codes::kOldSession, codes::kNotAllowed})
    REQUIRE(s.validate(env("result", {{"code", c}})).empty());
}

TEST_CASE("the contract holds only what ULANA uses; fields kept for later say they are ignored for now", "[protocol]") {
  auto schema = [](const char* name) {
    return json::parse(read_repo(std::filesystem::path(ULANA_SOURCE_DIR) / "protocol" / "schemas" / (std::string(name) + ".schema.json")));
  };
  const auto hello = schema("hello_ULANA");
  REQUIRE_FALSE(hello["properties"].contains("world_id"));
  REQUIRE_FALSE(hello["properties"]["capabilities"]["properties"].contains("mod_api"));
  REQUIRE_FALSE(schema("character")["properties"].contains("flags"));
  REQUIRE_FALSE(schema("nearby_npcs")["properties"].contains("radius_m"));
  REQUIRE(schema("welcome")["properties"]["nearby_npcs"]["properties"].contains("radius_m"));  // what ULANA asks for
  for (const auto& field : {schema("game_saved")["properties"]["time"], schema("vanilla_line")["properties"]["listener"]})
    REQUIRE(field["description"].get<std::string>().starts_with("Ignored for now"));
  // A mod still sending a removed field keeps working: unknown fields are allowed.
  auto s = load_schemas();
  REQUIRE(s.validate(env("hello_ULANA", {{"protocol", 1}, {"game_id", "bg3"}, {"mod_version", "1"}, {"game_session", "s1"},
                                   {"world_id", "save7"}, {"capabilities", {{"mod_api", true}}}}))
              .empty());
  auto old = character("Lydia");
  old["flags"] = {"follower"};
  REQUIRE(s.validate(env("characters_update", {{"characters", {old}}})).empty());
  REQUIRE(s.validate(env("nearby_npcs", {{"characters", {character("Lydia")}}, {"radius_m", 20}})).empty());
}

TEST_CASE("the context capability: true, or the character context kinds it declares", "[protocol]") {
  auto s = load_schemas();
  auto hello = [](json context) {
    return env("hello_ULANA", {{"protocol", 1}, {"game_id", "bg3"}, {"mod_version", "1"}, {"game_session", "s1"},
                               {"capabilities", {{"context", std::move(context)}}}});
  };
  REQUIRE(s.validate(hello(true)).empty());
  REQUIRE(s.validate(hello({{"characters", {"mood", {{"key", "inventory"}, {"description", "Carried items."}}}}})).empty());
  REQUIRE_FALSE(s.validate(hello({{"characters", {""}}})).empty());
  REQUIRE_FALSE(s.validate(hello({{"characters", {{{"description", "no key"}}}}})).empty());
  REQUIRE(s.validate(env("welcome", {{"server", "ULANA"}, {"protocol", 1}, {"heartbeat_s", 2}, {"timeout_s", 6},
                                    {"character_context", {{"player", {{"mood", true}}}, {"npcs", {{"mood", false}}}}}}))
              .empty());
  REQUIRE_FALSE(s.validate(env("settings_changed", {{"character_context", {{"player", {{"mood", "yes"}}}}}})).empty());
}
