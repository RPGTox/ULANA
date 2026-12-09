// Prompt builder - variables, messages, memory sections in the prompt, budget cut order, roles from the current participants on every build.
#include <catch2/catch_test_macros.hpp>

#include "core/prompts/prompt_builder.hpp"
#include "prompt_test_support.hpp"

using namespace ulana;
using namespace ulana::prompts;

namespace {
PromptCharacter person(std::string name, std::string race, std::string gender, std::string bio, bool player = false) {
  PromptCharacter p;
  p.character.name = name;
  p.character.base_name = name;
  p.character.key = "name:" + fold_name(name);
  p.character.race = std::move(race);
  p.character.gender = std::move(gender);
  p.character.bio = std::move(bio);
  p.character.generic_bio = p.character.bio.empty();
  p.is_player = player;
  return p;
}
HistoryLine said(const PromptCharacter& who, std::string text, bool narration = false) {
  return {who.character.key, who.character.name, std::move(text), narration, false};
}

struct Rig {
  test::ShippedParts sp;
  TokenCounter tokens;
  PromptInput in;
  PromptCharacter player = person("Dragonborn", "Nord", "male", "", true);
  PromptCharacter guard = person("Guard", "Imperial", "male", "Guard watches the gate.");
  PromptCharacter lydia = person("Lydia", "Nord", "female", "Lydia is a housecarl.");
  Rig() {
    sp.set("main_one_on_one",
           "You are {name}. {bio}\nPlayer: {player_name} ({player_description}), {trust}.\nWho: {character_identities}\n"
           "Where: {location}, {time} {time_group}.\n{world_context}\n{contexts}\nLore: {lore}\nMemory:\n{conversation_summary}\n"
           "{actions}End.");
    sp.set("main_group", "Group {names} with {names_w_player}.\n{bios}\nMemory:\n{conversation_summaries}");
    in.participants = {player, guard};
    in.common = {{"game", "skyrim_se"}, {"game_name", "Skyrim"}, {"world_name", "Skyrim, the northern province of Tamriel"}, {"language", "English"}};
  }
  BuiltPrompt build() { return build_prompt(in, *sp.parts, tokens); }
};
}  // namespace

TEST_CASE("one-on-one: prompt variables") {
  Rig r;
  r.player.character.generic_bio = true;
  r.in.participants = {r.player, r.guard};
  r.in.world_blocks = {{"time", "15:20", 50, engine::ContextBlock::Ttl::Conversation}};
  r.in.lore = "Dragons are back.";
  r.in.memory_variants = {"Guard remembers:\nFirst.", ""};
  r.in.actions = {{"follow", "Follow"}};
  r.sp.set("action_follow", "If asked to follow, start with '{key}:'.");
  auto p = r.build();
  REQUIRE(p.messages.size() == 1);
  const std::string& s = p.messages[0].content;
  INFO(s);
  REQUIRE(s.find("You are Guard. Guard watches the gate.") == 0);
  REQUIRE(s.find("Player: Dragonborn (Dragonborn is a male Nord.), a stranger to Guard.") != std::string::npos);
  // Dragonborn's identity is already the player description: said once.
  REQUIRE(s.find("Who: Guard is a male Imperial.") != std::string::npos);
  REQUIRE(s.find("Where: the world of Skyrim, 3 in the early evening.") != std::string::npos);
  REQUIRE(s.find("Lore: Dragons are back.") != std::string::npos);
  REQUIRE(s.find("Memory:\nGuard remembers:\nFirst.") != std::string::npos);
  // The header asks for the keyword format, then one line per action.
  REQUIRE(s.find("Actions: only when a character really does one of these things") != std::string::npos);
  REQUIRE(s.find("\nIf asked to follow, start with 'Follow:'.") != std::string::npos);
  // Empty block variables leave no blank line.
  REQUIRE(s.find("\n\n") == std::string::npos);
  REQUIRE(p.warnings.empty());
}

TEST_CASE("world blocks location, time and weather fill their variables") {
  Rig r;
  const auto block = [](std::string key, std::string text) {
    return engine::ContextBlock{std::move(key), std::move(text), 50, engine::ContextBlock::Ttl::Conversation};
  };
  r.in.world_blocks = {block("location", "Whiterun"), block("time", "21"), block("weather", "It snows."),
                       block("news", "The war goes on.")};
  // The main prompt shows {location}, {time} and {time_group}: those blocks are not listed again.
  {
    const std::string s = r.build().messages[0].content;
    INFO(s);
    REQUIRE(s.find("Where: Whiterun, 9 in the late evening.") != std::string::npos);
    REQUIRE(s.find("The current situation:\n- It snows.\n- The war goes on.\n") != std::string::npos);
  }
  // A main prompt without them: location and time are listed through their event parts, weather as it is.
  r.sp.set("main_one_on_one", "{world_context}");
  REQUIRE(r.build().messages[0].content ==
          "The current situation:\n- The location is now Whiterun.\n- The time is 9 in the late evening.\n"
          "- It snows.\n- The war goes on.");
  // {weather} shown: the weather block is not listed again.
  r.sp.set("main_one_on_one", "{world_context}\nWeather: {weather}");
  REQUIRE(r.build().messages[0].content ==
          "The current situation:\n- The location is now Whiterun.\n- The time is 9 in the late evening.\n"
          "- The war goes on.\nWeather: It snows.");
  // A time that is not an hour: the variables keep their default, the block reads as it is.
  r.in.world_blocks = {block("time", "dusk")};
  r.sp.set("main_one_on_one", "{time} {time_group}\n{world_context}");
  REQUIRE(r.build().messages[0].content == "12 in the afternoon\nThe current situation:\n- dusk");
}

TEST_CASE("parse_hour: hours and hours with minutes, 0-23") {
  REQUIRE(parse_hour("0") == 0);
  REQUIRE(parse_hour(" 14:30 ") == 14);
  REQUIRE(parse_hour("23") == 23);
  REQUIRE_FALSE(parse_hour("24"));
  REQUIRE_FALSE(parse_hour("12:60"));
  REQUIRE_FALSE(parse_hour("noon"));
  REQUIRE_FALSE(parse_hour(""));
}

TEST_CASE("group: names, bios with names, the last NPC is {name}") {
  Rig r;
  r.in.group = true;
  r.in.participants = {r.guard, r.player, r.lydia};
  auto p = r.build();
  INFO(p.messages[0].content);
  REQUIRE(p.messages[0].content.find("Group Guard and Lydia with Guard, Dragonborn and Lydia.\nGuard: Guard watches the gate.\n"
                                     "Lydia: Lydia is a housecarl.") == 0);
}

TEST_CASE("messages: Name prefix everywhere, events before the speaker, reactions, narration closed") {
  Rig r;
  r.in.history = {
      {{}, {said(r.player, "Hello Guard.")}},
      {{}, {said(r.guard, "Who goes there?"), said(r.guard, "He squints.", true)}},
      {{"Dragonborn drew an Iron Sword."}, {said(r.player, "Who am I?")}},
      {{"A bandit attacks."}, {}},
  };
  auto p = r.build();
  REQUIRE(p.messages.size() == 5);
  REQUIRE(p.messages[1].role == "user");
  REQUIRE(p.messages[1].content == "Dragonborn: Hello Guard.");
  REQUIRE(p.messages[2].role == "assistant");
  REQUIRE(p.messages[2].content == "Guard: Who goes there? (He squints.)");
  REQUIRE(p.messages[3].content == "(Dragonborn drew an Iron Sword.) Dragonborn: Who am I?");
  REQUIRE(p.messages[4].content == "(A bandit attacks.)");
}

TEST_CASE("group reply with several speakers is one assistant message") {
  Rig r;
  r.in.group = true;
  r.in.participants = {r.player, r.guard, r.lydia};
  r.in.history = {{{}, {said(r.guard, "Halt."), said(r.lydia, "Easy."), said(r.lydia, "He is with me.")}}};
  auto p = r.build();
  REQUIRE(p.messages.back().content == "Guard: Halt. Lydia: Easy. He is with me.");
}

TEST_CASE("roles come from the current participants on every build (switch, someone left)") {
  Rig r;
  r.in.group = true;
  r.in.history = {{{}, {said(r.player, "I am the Dragonborn.")}}, {{}, {said(r.lydia, "My Thane.")}}};
  // Lydia became the player character; the Dragonborn is now an NPC; the guard left.
  PromptCharacter lydia_player = r.lydia;
  lydia_player.is_player = true;
  PromptCharacter dragonborn_npc = r.player;
  dragonborn_npc.is_player = false;
  r.in.participants = {dragonborn_npc, lydia_player};
  r.in.history.push_back({{}, {said(r.guard, "Move along.")}});
  r.in.last_user_reminder = "(Lydia is now the one talking to you.)";
  auto p = r.build();
  REQUIRE(p.messages[1].role == "assistant");
  REQUIRE(p.messages[1].content == "Dragonborn: I am the Dragonborn.");
  REQUIRE(p.messages[2].role == "user");
  REQUIRE(p.messages[2].content == "Lydia: My Thane.");
  REQUIRE(p.messages[3].role == "user");
  REQUIRE(p.messages[3].content == "(Guard said: Move along.) (Lydia is now the one talking to you.)");
}

TEST_CASE("generic bios; unknown race or race in the name; unknown gender is safe") {
  Rig r;
  r.sp.set("main_one_on_one", "{bio}|{character_identities}");
  auto goblin = person("Goblin", "Goblin", "", "");
  r.in.participants = {r.player, goblin};
  auto s = r.build().messages[0].content;
  REQUIRE(s == "Goblin is a person.|Goblin is a person Goblin.");  // Dragonborn's line is its description
  r.in.participants = {r.player, person("Volo", "Human", "male", "")};
  REQUIRE(r.build().messages[0].content.starts_with("Volo is a male Human.|"));
}

TEST_CASE("context blocks: per character with headers, world, cut lowest priority first") {
  Rig r;
  r.guard.blocks = {{"mood", "Guard is tired.", 80, engine::ContextBlock::Ttl::Conversation},
                    {"rumour", "Guard heard of dragons.", 10, engine::ContextBlock::Ttl::Conversation}};
  r.in.participants = {r.player, r.guard};
  r.in.world_blocks = {{"weather", "It is raining.", 40, engine::ContextBlock::Ttl::Conversation}};
  auto full = r.build();
  const auto& s = full.messages[0].content;
  REQUIRE(s.find("The current situation:\n- It is raining.\nGuard:\n- Guard is tired.\n- Guard heard of dragons.") !=
          std::string::npos);
  // Budget just under the full size: the rumour (priority 10) goes first, then the weather (40).
  r.in.context_size = int((full.messages[0].content.size() / 3.5 - 5) / 0.45);
  auto cut = r.build();
  REQUIRE(cut.cuts.front() == "context block rumour");
  REQUIRE(cut.messages[0].content.find("dragons") == std::string::npos);
  REQUIRE(cut.messages[0].content.find("Guard is tired.") != std::string::npos);
}

TEST_CASE("budget order: blocks, then oldest memories, then lore; bios never cut") {
  Rig r;
  r.guard.blocks = {{"b", "A block.", 50, engine::ContextBlock::Ttl::Conversation}};
  r.in.participants = {r.player, r.guard};
  r.in.memory_variants = {"Guard remembers:\nOld.\nNew.", "Guard remembers:\nNew.", ""};
  r.in.lore = "Lore one.\nLore two.";
  r.in.context_size = 10;  // nothing fits
  auto p = r.build();
  REQUIRE(p.cuts == std::vector<std::string>{"context block b", "oldest memory", "oldest memory", "lore line", "lore line"});
  REQUIRE(p.messages[0].content.find("Guard watches the gate.") != std::string::npos);
  REQUIRE_FALSE(p.warnings.empty());  // still too long: sent anyway, with a warning
}

TEST_CASE("every part replaced by a marker: only markers and character data reach the model") {
  Rig r;
  for (const auto& def : part_catalog()) r.sp.set(def.id, "<" + def.id + ">");
  r.sp.set("main_one_on_one", "<main>{bio}{character_identities}");
  r.in.history = {{{"Something happened."}, {said(r.player, "Hi.")}}};
  auto p = r.build();
  REQUIRE(p.messages[0].content == "<main>Guard watches the gate.<identity_line><identity_separator><identity_line>");
  REQUIRE(p.messages[1].content == "<narration_markers><event_line> Dragonborn: Hi.");  // one-line marker part: no closing marker
}

TEST_CASE("unknown variables are reported and not sent") {
  Rig r;
  r.sp.set("main_one_on_one", "Hi {name} {nonsense}.");
  auto p = r.build();
  REQUIRE(p.messages[0].content == "Hi Guard .");
  REQUIRE(p.warnings.size() == 1);
  auto preview = build_prompt(r.in, *r.sp.parts, r.tokens, RenderMode::Preview);
  REQUIRE(preview.messages[0].content == "Hi Guard {nonsense}.");
}

TEST_CASE("time groups and twelve-hour time") {
  Rig r;
  REQUIRE(time_group(4, *r.sp.parts) == "at night");
  REQUIRE(time_group(7, *r.sp.parts) == "in the early morning");
  REQUIRE(time_group(11, *r.sp.parts) == "in the morning");
  REQUIRE(time_group(14, *r.sp.parts) == "in the afternoon");
  REQUIRE(time_group(19, *r.sp.parts) == "in the early evening");
  REQUIRE(time_group(21, *r.sp.parts) == "in the late evening");
  REQUIRE(time_group(23, *r.sp.parts) == "at night");
  REQUIRE(twelve_hour(0) == 0);
  REQUIRE(twelve_hour(12) == 12);
  REQUIRE(twelve_hour(13) == 1);
  REQUIRE(join_list({"A", "B", "C"}, *r.sp.parts) == "A, B and C");
}

TEST_CASE("generic backgrounds are not repeated by the identities; the memories paragraph only with memories") {
  Rig r;
  r.player.character.generic_bio = true;
  auto mara = person("Mara", "elf", "female", "");
  mara.character.generic_bio = true;
  r.in.participants = {r.player, mara};
  r.sp.set("main_one_on_one", "{bio}|{player_description}|{character_identities}|{memories}");
  r.sp.set("memories_one_on_one", "Here is what you remember:\n{conversation_summary}");
  auto s = r.build().messages[0].content;
  REQUIRE(s == "Mara is a female elf.|Dragonborn is a male Nord.||");
  r.in.memory_variants = {"Mara remembers:\nThe bridge.", ""};
  s = r.build().messages[0].content;
  REQUIRE(s == "Mara is a female elf.|Dragonborn is a male Nord.||Here is what you remember:\nMara remembers:\nThe bridge.");
  // A real background keeps the identity line.
  r.in.participants[1].character.generic_bio = false;
  r.in.participants[1].character.bio = "Mara guards the forest.";
  s = r.build().messages[0].content;
  REQUIRE(s.find("|Mara is a female elf.|") != std::string::npos);
}
