// Context blocks.
// The prompt builder's own cut order is tested in test_prompt_builder.cpp; here the store and the
// conversation: what reaches the shipped prompts, and when blocks go.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>

#include "core/engine/context_store.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;

namespace {
ContextBlock block(std::string key, std::string text, int priority = 50, ContextBlock::Ttl ttl = ContextBlock::Ttl::Conversation) {
  return ContextBlock{std::move(key), std::move(text), priority, ttl};
}
std::string system_prompt(test::ConversationRig& r) { return r.last_prompt()[0].content; }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
}  // namespace

TEST_CASE("store: same key replaces in place, empty text removes, found by unique id or name") {
  ContextStore s;
  s.update("Lydia", {block("health", "Lydia is wounded."), block("activity", "Lydia guards the door.")});
  s.update("lydia", {block("health", "Lydia is healed.")});  // any case
  auto b = s.for_character("", "LYDIA");
  REQUIRE(b.size() == 2);
  REQUIRE(b[0].text == "Lydia is healed.");  // kept its place
  s.update("Lydia", {block("activity", "")});
  REQUIRE(s.for_character("", "Lydia").size() == 1);
  s.update("a2c94", {block("mood", "Calm.")});
  REQUIRE(s.for_character("a2c94", "Lydia")[0].text == "Calm.");  // the unique id first
  s.update("", {block("weather", "It rains.")});
  REQUIRE(s.world().size() == 1);
  s.clear();
  REQUIRE(s.empty());
}

TEST_CASE("blocks are listed under their character's name, world blocks on their own, no audience wording") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.post(ContextUpdate{"Lydia", {block("health", "Lydia is badly wounded.")}});  // before the start
  r.start({test::ConversationRig::npc("Lydia"), test::ConversationRig::npc("Farengar Secret-Fire", "Breton", "male")});
  r.post(ContextUpdate{"Farengar Secret-Fire", {block("activity", "Farengar is reading a dragon stone.")}});
  r.post(ContextUpdate{"", {block("news", "A storm is coming.")}});
  r.post(ContextUpdate{"Dragonborn", {block("gear", "The Dragonborn carries a horn.")}});
  r.llm.say("Lydia: We should hurry.");
  r.say("What now?");
  const std::string s = system_prompt(r);
  INFO(s);
  REQUIRE(has(s, "Lydia:\n- Lydia is badly wounded."));
  REQUIRE(has(s, "Farengar Secret-Fire:\n- Farengar is reading a dragon stone."));
  REQUIRE(has(s, "Dragonborn:\n- The Dragonborn carries a horn."));  // the player's too
  REQUIRE(has(s, "The current situation:\n- A storm is coming."));
  for (const char* word : {"private", "Private", "public", "Public", "only Lydia knows", "knows this"})
    REQUIRE_FALSE(has(s, word));
}

TEST_CASE("lifetimes: a line block is for the next reply only, conversation blocks last until the end") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(ContextUpdate{"Lydia", {block("hit", "Lydia was just hit by an arrow.", 50, ContextBlock::Ttl::Line),
                                 block("health", "Lydia is wounded.")}});
  r.llm.say("Ouch.");
  r.say("Are you alright?");
  REQUIRE(has(system_prompt(r), "Lydia was just hit by an arrow."));
  r.llm.say("I will live.");
  r.say("Good.");
  REQUIRE_FALSE(has(system_prompt(r), "Lydia was just hit by an arrow."));
  REQUIRE(has(system_prompt(r), "Lydia is wounded."));
  r.llm.say("A summary.", "summary");
  r.end("");
  r.llm.say("Hello again.");
  r.start();
  r.say("Hello.");
  REQUIRE_FALSE(has(system_prompt(r), "Lydia is wounded."));  // the game sends them again
}

TEST_CASE("a full context cuts the lowest-priority blocks first; bios and the conversation stay") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.context_size = 4096;  // system share: 45 % of it
  r.start();
  std::string big;
  for (int i = 0; i < 400; ++i) big += "Many details about the hall. ";  // about 3300 tokens: over the budget alone
  r.post(ContextUpdate{"Lydia", {block("low", "LOW " + big, 10), block("high", "Lydia guards the Thane.", 90)}});
  r.llm.say("Yes, my Thane.");
  r.say("Stay close.");
  const std::string s = system_prompt(r);
  INFO(s);
  REQUIRE_FALSE(has(s, "LOW Many details"));
  REQUIRE(has(s, "Lydia guards the Thane."));
  REQUIRE(has(s, "Lydia is the housecarl"));  // the bio
  REQUIRE(has(r.last_prompt().back().content, "Stay close."));
}

namespace {
CharacterFacts with_context(CharacterFacts f, std::vector<ContextBlock> blocks) {
  f.context = std::move(blocks);
  return f;
}
CharacterFacts player(std::string name = "Dragonborn") {
  auto f = test::ConversationRig::npc(std::move(name), "Nord", "male");
  f.is_player = true;
  return f;
}
}  // namespace

TEST_CASE("context sent with a character's facts reaches the prompt like a context_update block") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({with_context(test::ConversationRig::npc("Lydia"), {block("mood", "Lydia is tired after the fight.")})});
  r.post(CharactersUpdate{{with_context(player(), {block("quest", "The Dragonborn seeks the Horn of Jurgen Windcaller.")}),
                           with_context(test::ConversationRig::npc("Lydia"), {block("health", "Lydia is wounded.")})}});
  r.llm.say("Lydia: Lead on.");
  r.say("Ready?");
  const std::string s = system_prompt(r);
  INFO(s);
  REQUIRE(has(s, "Lydia:\n- Lydia is tired after the fight.\n- Lydia is wounded."));
  REQUIRE(has(s, "Dragonborn:\n- The Dragonborn seeks the Horn of Jurgen Windcaller."));
}

TEST_CASE("context with the facts: a joining character and a new player character bring their blocks") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  // The player of the next conversation (a switch during one waits for its debounce).
  r.post(PlayerChanged{with_context(player("Serana"), {block("thirst", "Serana is thirsty.")}), "Dragonborn", true});
  r.start();
  r.post(AddCharacter(with_context(test::ConversationRig::npc("Farengar Secret-Fire", "Breton", "male"),
                                   {block("activity", "Farengar studies a dragon stone.")}),
                      ""));
  r.llm.say("Lydia: Hm.");
  r.say("Well?");
  const std::string s = system_prompt(r);
  INFO(s);
  REQUIRE(has(s, "Farengar studies a dragon stone."));
  REQUIRE(has(s, "Serana is thirsty."));
}

TEST_CASE("context with the facts and context_update share one block per character and key; the last one wins") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(CharactersUpdate{{player(), with_context(test::ConversationRig::npc("Lydia"), {block("mood", "Lydia is calm.")})}});
  r.post(ContextUpdate{"Lydia", {block("mood", "Lydia is angry.")}});
  r.llm.say("Lydia: Grr.");
  r.say("Hello.");
  REQUIRE(has(system_prompt(r), "Lydia is angry."));
  REQUIRE_FALSE(has(system_prompt(r), "Lydia is calm."));
  r.post(CharactersUpdate{{player(), with_context(test::ConversationRig::npc("Lydia"), {block("mood", "Lydia is calm again.")})}});
  r.llm.say("Lydia: Better.");
  r.say("Better?");
  REQUIRE(has(system_prompt(r), "Lydia is calm again."));
  REQUIRE_FALSE(has(system_prompt(r), "Lydia is angry."));
}

TEST_CASE("context with the facts: a line block lasts one reply, empty text removes a block") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(CharactersUpdate{{player(), with_context(test::ConversationRig::npc("Lydia"),
                                                  {block("hit", "Lydia was just hit.", 50, ContextBlock::Ttl::Line),
                                                   block("health", "Lydia is wounded.")})}});
  r.llm.say("Ouch.");
  r.say("Hurt?");
  REQUIRE(has(system_prompt(r), "Lydia was just hit."));
  r.llm.say("I will live.");
  r.say("Good.");
  REQUIRE_FALSE(has(system_prompt(r), "Lydia was just hit."));
  REQUIRE(has(system_prompt(r), "Lydia is wounded."));
  r.post(CharactersUpdate{{player(), with_context(test::ConversationRig::npc("Lydia"), {block("health", "")})}});
  r.llm.say("Healed.");
  r.say("Now?");
  REQUIRE_FALSE(has(system_prompt(r), "Lydia is wounded."));
}

namespace {
// As for a connected mod that declared "mood" and "inventory", and the world's "location".
ContextFilter mod_filter(std::string off_player, std::string off_npcs, std::string off_world = "") {
  return ContextFilter::from(nlohmann::json{{"context", {{"characters", {"mood", "inventory"}}, {"world", {"location"}}}}},
                             off_player, off_npcs, off_world);
}
void tell(test::ConversationRig& r) {
  r.post(CharactersUpdate{{with_context(player(), {block("mood", "The Dragonborn is cheerful."), block("inventory", "The Dragonborn carries a horn.")}),
                           with_context(test::ConversationRig::npc("Lydia"),
                                        {block("mood", "Lydia is grumpy."), block("inventory", "Lydia carries a shield."),
                                         block("secret", "Lydia hides a letter.")})}});
  r.post(ContextUpdate{"", {block("weather", "It snows."), block("news", "The war goes on."), block("location", "Whiterun")}});
}
}  // namespace

TEST_CASE("character context switched off for the player or for NPCs never reaches the prompt") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.context_filter = mod_filter("inventory", "mood");
  r.start();
  tell(r);
  r.llm.say("Lydia: Hm.");
  r.say("Hello.");
  const std::string s = system_prompt(r);
  INFO(s);
  REQUIRE(has(s, "The Dragonborn is cheerful."));
  REQUIRE_FALSE(has(s, "The Dragonborn carries a horn."));  // inventory: off for the player
  REQUIRE_FALSE(has(s, "Lydia is grumpy."));                // mood: off for NPCs
  REQUIRE(has(s, "Lydia carries a shield."));
  REQUIRE_FALSE(has(s, "Lydia hides a letter."));  // not declared by the mod
  REQUIRE(has(s, "The war goes on."));             // other world context: never filtered
  REQUIRE_FALSE(has(s, "It snows."));              // weather: not declared by the mod
  REQUIRE(has(s, "Whiterun"));                     // location: declared and on
}

TEST_CASE("world context switched off never reaches the prompt") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.context_filter = mod_filter("", "", "location");
  r.start();
  tell(r);
  r.llm.say("Lydia: Hm.");
  r.say("Hello.");
  const std::string s = system_prompt(r);
  INFO(s);
  REQUIRE_FALSE(has(s, "Whiterun"));
  REQUIRE(has(s, "The war goes on."));
}

TEST_CASE("character context choices follow the current roles and apply at the next prompt") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.context_filter = mod_filter("inventory", "");
  r.start();
  tell(r);
  r.llm.say("Lydia: Hm.");
  r.say("Hello.");
  REQUIRE_FALSE(has(system_prompt(r), "The Dragonborn carries a horn."));
  r.st.context_filter = mod_filter("", "");  // switched back on: the stored block comes back
  r.llm.say("Lydia: Ah.");
  r.say("And now?");
  REQUIRE(has(system_prompt(r), "The Dragonborn carries a horn."));
  r.st.context_filter = mod_filter("", "inventory");  // off for NPCs: the player's stays, Lydia's goes
  r.llm.say("Lydia: Oh.");
  r.say("Again?");
  REQUIRE(has(system_prompt(r), "The Dragonborn carries a horn."));
  REQUIRE_FALSE(has(system_prompt(r), "Lydia carries a shield."));
}

TEST_CASE("after a player change the former player's context follows the NPC choices") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.context_filter = mod_filter("", "inventory");
  r.start({test::ConversationRig::npc("Lydia"), test::ConversationRig::npc("Serana", "Nord", "female")});
  r.post(ContextUpdate{"Dragonborn", {block("inventory", "The Dragonborn carries a horn.")}});
  r.post(ContextUpdate{"Serana", {block("inventory", "Serana carries a scroll.")}});
  r.llm.say("Lydia: Hm.");
  r.say("Hello.");
  REQUIRE(has(system_prompt(r), "The Dragonborn carries a horn."));
  REQUIRE_FALSE(has(system_prompt(r), "Serana carries a scroll."));
  auto serana = player("Serana");
  r.post(PlayerChanged{serana, "Dragonborn", true});
  r.clock.advance(std::chrono::milliseconds(1100));  // past the switch debounce
  r.engine.run_until_idle();
  r.llm.say("Dragonborn: So.");
  r.say("I am Serana now.");
  const std::string s = system_prompt(r);
  INFO(s);
  REQUIRE(has(s, "Serana carries a scroll."));
  REQUIRE_FALSE(has(s, "The Dragonborn carries a horn."));
}

TEST_CASE("without a mod that declared context, every character block reaches the prompt as before") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  tell(r);
  r.llm.say("Lydia: Hm.");
  r.say("Hello.");
  REQUIRE(has(system_prompt(r), "Lydia hides a letter."));
  REQUIRE(has(system_prompt(r), "The Dragonborn carries a horn."));
}
