// Which context blocks reach the prompt: the keys the game mod declared, and the player's choices, separately for
// the player character and for NPCs; the world keys that fill prompt variables likewise.
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include "core/engine/context_filter.hpp"
#include "core/games/mod_settings.hpp"

using namespace ulana;
using namespace ulana::engine;
using nlohmann::json;

namespace {
ContextBlock block(std::string key) { return ContextBlock{std::move(key), "text", 50, ContextBlock::Ttl::Conversation}; }
json caps(json characters) { return json{{"context", json{{"characters", std::move(characters)}}}}; }
}  // namespace

TEST_CASE("context filter: without a mod that declared context, every block is kept") {
  const ContextFilter none;
  REQUIRE(none.keep(block("anything"), true));
  REQUIRE(none.keep(block("anything"), false));
  const auto plain = ContextFilter::from(json::object(), "", "", "");
  REQUIRE_FALSE(plain.active);
  REQUIRE(plain.keep(block("mood"), false));
}

TEST_CASE("context filter: a key the mod did not declare is dropped") {
  const auto f = ContextFilter::from(caps({"mood"}), "", "", "");
  REQUIRE(f.active);
  REQUIRE(f.keep(block("mood"), true));
  REQUIRE(f.keep(block("mood"), false));
  REQUIRE_FALSE(f.keep(block("inventory"), true));
  REQUIRE_FALSE(f.keep(block("inventory"), false));
}

TEST_CASE("context filter: off for the player drops only the player's blocks, off for NPCs only the NPCs'") {
  const auto f = ContextFilter::from(caps({"mood", "inventory"}), "inventory", "mood", "");
  REQUIRE_FALSE(f.keep(block("inventory"), true));
  REQUIRE(f.keep(block("inventory"), false));
  REQUIRE(f.keep(block("mood"), true));
  REQUIRE_FALSE(f.keep(block("mood"), false));
}

TEST_CASE("context filter: a key off in both lists is dropped for everyone; spaces around keys are ignored") {
  const auto f = ContextFilter::from(caps({"mood", "inventory"}), " mood , inventory", "mood", "");
  REQUIRE_FALSE(f.keep(block("mood"), true));
  REQUIRE_FALSE(f.keep(block("mood"), false));
  REQUIRE_FALSE(f.keep(block("inventory"), true));
  REQUIRE(f.keep(block("inventory"), false));
}

TEST_CASE("context filter: context true declares no character key, so every character block is dropped") {
  const auto f = ContextFilter::from(json{{"context", true}}, "", "", "");
  REQUIRE(f.active);
  REQUIRE_FALSE(f.keep(block("mood"), true));
  REQUIRE_FALSE(f.keep(block("mood"), false));
  REQUIRE_FALSE(ContextFilter::from(json{{"context", false}}, "", "", "").active);
}

TEST_CASE("declared context keys: strings or key and description, the first of a duplicate counts") {
  const auto keys = parse_mod_context_keys(
      caps({"mood", json{{"key", "inventory"}, {"description", "Carried items."}}, json{{"key", "mood"}, {"description", "x"}},
            json{{"description", "no key"}}, 3, ""}));
  REQUIRE(keys.size() == 2);
  REQUIRE(keys[0].key == "mood");
  REQUIRE(keys[0].description.empty());
  REQUIRE(keys[1].key == "inventory");
  REQUIRE(keys[1].description == "Carried items.");
  REQUIRE(parse_mod_context_keys(json{{"context", true}}).empty());
  REQUIRE(parse_mod_context_keys(json::object()).empty());
}

TEST_CASE("declared world context keys: only location, time and weather; ULANA's description when the mod gives none") {
  const auto keys = parse_mod_world_context_keys(
      json{{"context", {{"world", {"time", "news", json{{"key", "location"}, {"description", "The current hold."}}, "time"}}}}});
  REQUIRE(keys.size() == 2);
  REQUIRE(keys[0].key == "time");
  REQUIRE_FALSE(keys[0].description.empty());
  REQUIRE(keys[1].key == "location");
  REQUIRE(keys[1].description == "The current hold.");
  REQUIRE(parse_mod_world_context_keys(json{{"context", true}}).empty());
}

TEST_CASE("context filter: world location, time and weather follow the declaration and the switches") {
  const json c{{"context", {{"world", {"location", "time"}}}}};
  const auto f = ContextFilter::from(c, "", "", "time");
  REQUIRE(f.keep_world(block("location")));
  REQUIRE_FALSE(f.keep_world(block("time")));     // switched off
  REQUIRE_FALSE(f.keep_world(block("weather")));  // not declared
  REQUIRE(f.keep_world(block("news")));           // other world blocks are always kept
  REQUIRE(ContextFilter{}.keep_world(block("weather")));  // no connected mod
}
