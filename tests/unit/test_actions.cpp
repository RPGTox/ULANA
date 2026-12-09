// Keyword actions.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include <nlohmann/json.hpp>

#include "core/engine/actions.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;

namespace {
std::string read_file(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
// The shipped actions: built-ins + the Skyrim profile's.
std::vector<Action> shipped() {
  const auto root = std::filesystem::path(ULANA_SOURCE_DIR) / "games";
  auto all = parse_actions(read_file(root / "generic" / "actions" / "builtin.json"), "builtin.json");
  for (const char* f : {"follow", "inventory", "offended", "forgiven"}) {
    auto a = parse_actions(read_file(root / "skyrim_se" / "actions" / (std::string(f) + ".json")), f);
    all.insert(all.end(), a.begin(), a.end());
  }
  return all;
}
std::vector<std::string> ids(const std::vector<const Action*>& v) {
  std::vector<std::string> out;
  for (const auto* a : v) out.push_back(a->identifier);
  return out;
}
const GameCommand* last_action(test::ConversationRig& r) {
  for (auto it = r.game.commands.rbegin(); it != r.game.commands.rend(); ++it)
    if (it->type == "action") return &*it;
  return nullptr;
}
}  // namespace

TEST_CASE("shipped action files: two built-ins, four game actions (one-on-one only)") {
  const auto all = shipped();
  REQUIRE(all.size() == 6);
  REQUIRE(all[0].identifier == "end_conversation");
  REQUIRE(all[0].builtin);
  REQUIRE(all[1].identifier == "leave");
  REQUIRE(all[1].multi_npc);
  REQUIRE_FALSE(all[1].one_on_one);
  REQUIRE(all[2].identifier == "follow");
  REQUIRE(all[2].prompt == "- {key}: {name} agrees to follow {player_name} (not when refusing). Example: '{key}: Lead the way.'");
  REQUIRE(all[3].is_interrupting);  // inventory
  for (std::size_t i = 2; i < all.size(); ++i) {
    REQUIRE(all[i].one_on_one);
    REQUIRE_FALSE(all[i].multi_npc);
    REQUIRE_FALSE(all[i].builtin);
  }
}

TEST_CASE("loading: generic, profile, user folders; the later one replaces the same identifier") {
  test::ShippedParts sp("generic");
  sp.fs.seed(P("D:/r/a/generic/builtin.json"), R"([{"identifier":"END_conversation","key":"End","builtin":true}])");
  sp.fs.seed(P("D:/r/a/game/follow.json"), R"({"identifier":"follow","key":"Follow","prompt":"game text"})");
  sp.fs.seed(P("D:/r/a/game/broken.json"), "{not json");
  sp.fs.seed(P("D:/r/a/game/nokey.json"), R"({"identifier":"nokey"})");
  sp.fs.seed(P("D:/r/a/user/follow.json"), R"({"identifier":"follow","key":"Follow","prompt":"user text"})");
  const auto all = load_actions(sp.fs, {P("D:/r/a/generic"), P("D:/r/a/game"), P("D:/r/a/user"), P("D:/r/a/missing")});
  REQUIRE(all.size() == 2);
  REQUIRE(all[0].identifier == "end_conversation");  // lowercased
  REQUIRE(all[1].prompt == "user text");
}

TEST_CASE("enabled = setting and conversation type") {
  const auto all = shipped();
  REQUIRE(ids(enabled_actions(all, "", false)) ==
          std::vector<std::string>{"end_conversation", "follow", "inventory", "offended", "forgiven"});
  REQUIRE(ids(enabled_actions(all, "all", true)) == std::vector<std::string>{"leave"});
  REQUIRE(ids(enabled_actions(all, " Follow , leave", false)) == std::vector<std::string>{"follow"});
  REQUIRE(enabled_actions(all, "none", false).empty());
}

TEST_CASE("the prompt holds exactly the enabled actions' instructions, editable as parts") {
  test::ConversationRig r;
  r.use_actions(shipped());
  r.st.player_speaks_first = true;
  r.st.active_actions = "follow, end_conversation, leave";
  r.start();
  r.llm.say("Of course.");
  r.say("Hello.");
  const std::string sys = r.last_prompt()[0].content;
  REQUIRE(sys.find("Actions: only when a character really does one of these things") != std::string::npos);
  REQUIRE(sys.find("- Follow: Lydia agrees to follow Dragonborn (not when refusing). Example: 'Follow: Lead the way.'") !=
          std::string::npos);
  REQUIRE(sys.find("- End: Lydia ends the conversation.") != std::string::npos);
  REQUIRE(sys.find("Leave:") == std::string::npos);      // groups only
  REQUIRE(sys.find("Inventory:") == std::string::npos);  // not in the setting
  // A user file overrides the action's prompt.
  REQUIRE(r.sp.parts->write_user("action_follow", "Say '{key}:' to follow {player_name}."));
  r.llm.say("Yes.");
  r.say("Again.");
  REQUIRE(r.last_prompt()[0].content.find("Say 'Follow:' to follow Dragonborn.") != std::string::npos);
}

TEST_CASE("a keyword in a reply: removed from the line, one action command with actor and target") {
  test::ConversationRig r;
  r.use_actions(shipped());
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Follow: Lead the way, my Thane.");
  r.say("Follow me.");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"Lead the way, my Thane."});
  const auto* c = last_action(r);
  REQUIRE(c);
  const auto j = nlohmann::json::parse(c->json);
  REQUIRE(j["action"] == "follow");
  REQUIRE(j["actor"] == "Lydia");
  REQUIRE(j["target"] == "Dragonborn");
  REQUIRE(j["line"] == "Lead the way, my Thane.");
  REQUIRE(r.game.commands.size() >= 1);
}

TEST_CASE("keywords are case-sensitive, and only enabled actions are detected") {
  test::ConversationRig r;
  r.use_actions(shipped());
  r.st.player_speaks_first = true;
  r.st.active_actions = "end_conversation";
  r.start();
  r.llm.say("Follow: I will not. follow: no.");
  r.say("Follow me.");
  REQUIRE(last_action(r) == nullptr);
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("an action keyword alone still acts, though the line is too short to speak") {
  test::ConversationRig r;
  r.use_actions(shipped());
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Follow:");
  r.say("Follow me.");
  REQUIRE(last_action(r) != nullptr);
}

TEST_CASE("built-in end: ULANA ends the conversation after the line, with a reason") {
  test::ConversationRig r;
  r.use_actions(shipped());
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("End: Farewell, my Thane.");
  r.say("I must go.");
  REQUIRE(r.voice.texts().back() == "Farewell, my Thane.");
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE(last_action(r) == nullptr);  // never sent to the game
  REQUIRE(r.memory.records("Lydia").back().end_reason == "Lydia ended the conversation.");
}

TEST_CASE("built-in leave in a group: that character leaves with a reason, the others go on") {
  test::ConversationRig r;
  r.use_actions(shipped());
  r.st.player_speaks_first = true;
  r.start({test::ConversationRig::npc("Lydia"), test::ConversationRig::npc("Farengar Secret-Fire", "Breton", "male")});
  r.llm.say("Farengar Secret-Fire: Leave: I have research to do. Lydia: Good riddance.");
  r.llm.say("Lydia: He is gone.");
  r.say("Farengar, are you busy?");
  REQUIRE(r.conv->participant_names() == std::vector<std::string>{"Lydia"});
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.voice.texts().back() == "He is gone.");  // the others reacted
  const auto entries = r.memory.entries("Farengar Secret-Fire");
  REQUIRE(std::find(entries.begin(), entries.end(), "Farengar Secret-Fire left the conversation.") != entries.end());
}

TEST_CASE("a failed action result becomes an event the characters see") {
  test::ConversationRig r;
  r.use_actions(shipped());
  r.st.player_speaks_first = true;
  r.start();
  r.post(ActionResult{"follow", "Lydia", false, "the gate is locked"});
  r.post(ActionResult{"follow", "Lydia", true, ""});  // a success is only logged
  r.llm.say("Then I will find a key.");
  r.say("Why are you not following?");
  const auto msgs = r.last_prompt();
  REQUIRE(msgs.back().content.find("Lydia could not follow: the gate is locked") != std::string::npos);
}

TEST_CASE("with one character, a player line that is a keyword is that action") {
  test::ConversationRig r;
  r.use_actions(shipped());
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("As you wish.");
  r.say("follow!");
  const auto* c = last_action(r);
  REQUIRE(c);
  const auto j = nlohmann::json::parse(c->json);
  REQUIRE(j["action"] == "follow");
  REQUIRE(j["actor"] == "Lydia");
  REQUIRE(r.llm.request_count("reply") == 1);  // the reply still comes
}

// The Actions tab turns actions on and off through active_actions.
TEST_CASE("active_actions_with: all on gives empty, none gives none, else the ones on in order", "[actions]") {
  std::vector<engine::Action> all(3);
  all[0].identifier = "end_conversation";
  all[1].identifier = "follow";
  all[2].identifier = "offended";
  REQUIRE(engine::active_actions_with(all, "", "follow", false) == "end_conversation, offended");
  REQUIRE(engine::active_actions_with(all, "end_conversation, offended", "follow", true) == "");
  REQUIRE(engine::active_actions_with(all, "follow", "follow", false) == "none");
  REQUIRE(engine::active_actions_with(all, "none", "offended", true) == "offended");
  REQUIRE(engine::active_actions_with(all, "all", "FOLLOW", false) == "end_conversation, offended");
  // The result reads back as the same choice.
  const std::string v = engine::active_actions_with(all, "", "offended", false);
  REQUIRE(engine::action_active(v, "follow"));
  REQUIRE_FALSE(engine::action_active(v, "offended"));
}
