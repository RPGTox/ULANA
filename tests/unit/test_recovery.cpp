// Checkpoint and unfinished conversations. Each exchange is
// two record lines: the player's question and Lydia's answer. A save after two exchanges marks line 4.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "core/engine/checkpoint.hpp"
#include "core/engine/recovery.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;

namespace {
void talk(test::ConversationRig& r, int from, int count) {
  for (int i = from; i < from + count; ++i) {
    r.llm.say("Answer " + std::to_string(i) + ".");
    r.say("Question " + std::to_string(i) + ".");
  }
}
// Two exchanges, a save, three more exchanges (the reference scenario).
void two_save_three(test::ConversationRig& r) {
  r.st.player_speaks_first = true;
  r.start();
  talk(r, 1, 2);
  r.post(GameSaved{"save-1"});
  talk(r, 3, 3);
}
std::size_t lines_of_lydia(test::ConversationRig& r) {
  const auto recs = r.memory.records("Lydia");
  return recs.empty() ? 0 : recs.back().lines.size();
}
bool has_checkpoint(test::ConversationRig& r) { return r.memory.read_checkpoint().has_value(); }
}  // namespace

TEST_CASE("a checkpoint is written after every reply and deleted at a clean end") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  REQUIRE_FALSE(has_checkpoint(r));  // nothing said yet
  talk(r, 1, 1);
  auto c = checkpoint_from_json(*r.memory.read_checkpoint());
  REQUIRE(c);
  REQUIRE(c->record.lines.size() == 2);
  talk(r, 2, 1);
  r.post(GameSaved{"save-1"});
  c = checkpoint_from_json(*r.memory.read_checkpoint());
  REQUIRE(c->record.lines.size() == 4);
  REQUIRE(c->save_marks.size() == 1);
  REQUIRE(c->save_marks[0].save_id == "save-1");
  REQUIRE(c->save_marks[0].after_line == 4);
  REQUIRE_FALSE(c->save_aware_trimming);  // off by default (experimental), even when the game reports saves
  r.end("");
  REQUIRE_FALSE(has_checkpoint(r));
}

TEST_CASE("trimming on: a reload keeps the turns up to the last save (acceptance 1)") {
  test::ConversationRig r;
  r.st.save_aware_trimming = "on";
  two_save_three(r);
  r.post(GameSession{"session-2", true});
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE(lines_of_lydia(r) == 4);
  REQUIRE(r.memory.records("Lydia").back().lines[3].text == "Answer 2.");
  REQUIRE(r.memory.records("Dragonborn").size() == 1);  // every participant, with its role
  REQUIRE(r.memory.records("Dragonborn").back().participants.size() == 2);
  REQUIRE_FALSE(has_checkpoint(r));
}

TEST_CASE("trimming on, crash recovery off: a crash keeps the turns up to the last save (acceptance 2)") {
  test::ConversationRig r;
  r.st.save_aware_trimming = "on";
  two_save_three(r);
  r.restart();
  REQUIRE(lines_of_lydia(r) == 4);
  REQUIRE_FALSE(has_checkpoint(r));
}

TEST_CASE("crash recovery on: a crash keeps everything, trimming on or off (acceptance 3)") {
  for (const char* trimming : {"on", "off"}) {
    test::ConversationRig r;
    r.st.save_aware_trimming = trimming;
    r.st.crash_recovery = true;
    two_save_three(r);
    r.restart();
    INFO(trimming);
    REQUIRE(lines_of_lydia(r) == 10);
  }
}

TEST_CASE("both off: a crash is not recovered and the checkpoint is deleted (acceptance 4)") {
  test::ConversationRig r;
  r.st.save_aware_trimming = "off";
  r.st.crash_recovery = false;
  two_save_three(r);
  const auto summaries = r.llm.request_count("summary");
  r.restart();
  REQUIRE(r.memory.records("Lydia").empty());
  REQUIRE(r.llm.request_count("summary") == summaries);
  REQUIRE_FALSE(has_checkpoint(r));
}

TEST_CASE("trimming off: a reload keeps nothing, even with crash recovery on") {
  for (const bool crash_recovery : {false, true}) {
    test::ConversationRig r;
    r.st.save_aware_trimming = "off";
    r.st.crash_recovery = crash_recovery;
    two_save_three(r);
    const auto summaries = r.llm.request_count("summary");
    r.post(GameSession{"session-2", false});
    REQUIRE(r.memory.records("Lydia").empty());
    REQUIRE(r.llm.request_count("summary") == summaries);
    REQUIRE_FALSE(has_checkpoint(r));
  }
}

TEST_CASE("the game quits during a conversation: as a reload") {
  SECTION("trimming off, crash recovery off: nothing kept") {
    test::ConversationRig r;
    r.st.save_aware_trimming = "off";
    r.st.crash_recovery = false;
    two_save_three(r);
    r.post(EndConversation{"quit", true});
    REQUIRE(r.phase() == Phase::Idle);
    REQUIRE(r.memory.records("Lydia").empty());
    REQUIRE_FALSE(has_checkpoint(r));
  }
  SECTION("trimming on: the turns up to the last save") {
    test::ConversationRig r;
    r.st.save_aware_trimming = "on";
    two_save_three(r);
    r.post(EndConversation{"quit", true});
    REQUIRE(lines_of_lydia(r) == 4);
  }
}

TEST_CASE("no save during the conversation: trimming drops it all, with nothing written") {
  test::ConversationRig r;
  r.st.save_aware_trimming = "on";
  r.st.player_speaks_first = true;
  r.start();
  talk(r, 1, 3);
  r.post(GameSession{"session-2", true});
  REQUIRE(r.memory.records("Lydia").empty());
  REQUIRE_FALSE(has_checkpoint(r));
}

TEST_CASE("the game lost without a clean end counts as a crash") {
  test::ConversationRig r;
  r.st.save_aware_trimming = "on";
  two_save_three(r);
  r.post(GameLost{"connection closed"});
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE(lines_of_lydia(r) == 4);
}

TEST_CASE("conversations ended before are never changed (acceptance 5)") {
  test::ConversationRig r;
  r.st.save_aware_trimming = "on";
  r.st.player_speaks_first = true;
  r.start();
  talk(r, 1, 2);
  r.end("");
  REQUIRE(r.memory.records("Lydia").size() == 1);
  r.post(GameSaved{"save-1"});  // no conversation runs: no mark
  r.start();
  talk(r, 3, 2);
  r.post(GameSession{"session-2", true});  // back to save-1, before this conversation
  const auto recs = r.memory.records("Lydia");
  REQUIRE(recs.size() == 1);
  REQUIRE(recs[0].lines.size() == 4);
  REQUIRE(recs[0].lines[0].text == "Question 1.");
}

TEST_CASE("the same session reported again does not leave the conversation") {
  test::ConversationRig r;
  r.post(GameSession{"session-1", true});
  r.st.player_speaks_first = true;
  r.start();
  talk(r, 1, 1);
  r.post(GameSession{"session-1", true});
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("a new conversation waits for the recovered summary") {
  test::ConversationRig r;
  r.st.crash_recovery = true;
  two_save_three(r);
  r.hold_jobs = true;
  r.restart();
  REQUIRE(r.conv->summarizing());
  r.llm.say("Welcome back.");
  r.st.player_speaks_first = false;
  r.start();
  REQUIRE(r.phase() == Phase::Idle);  // deferred
  r.hold_jobs = false;
  r.run_jobs();
  REQUIRE(lines_of_lydia(r) == 10);
  REQUIRE(r.phase() != Phase::Idle);  // started once the memories were written
}

TEST_CASE("Save memories off: no checkpoint, nothing recovered") {
  test::ConversationRig r;
  r.st.save_memories_one_on_one = r.st.save_memories_group = false;
  r.st.crash_recovery = true;
  two_save_three(r);
  REQUIRE_FALSE(has_checkpoint(r));
  r.restart();
  REQUIRE(r.memory.records("Lydia").empty());
}

TEST_CASE("an unreadable checkpoint is moved aside, never used") {
  test::ConversationRig r;
  r.sp.fs.seed(r.memory.world_dir() / "checkpoint.json", "{not json");
  r.restart();
  REQUIRE(r.memory.records("Lydia").empty());
  REQUIRE_FALSE(has_checkpoint(r));
}

TEST_CASE("recovery plan matrix (unfinished conversation handling)") {
  Checkpoint c;
  for (int i = 0; i < 10; ++i) c.record.lines.push_back({"Lydia", false, "line", "speech", ""});
  c.save_marks = {{"a", 2}, {"b", 4}};
  c.closing["Lydia"] = {"Lydia left."};
  auto plan = [&](bool trim, bool crash, LeftBy how) {
    c.save_aware_trimming = trim;
    c.crash_recovery = crash;
    return plan_recovery(c, how);
  };
  using A = RecoveryPlan::Action;
  REQUIRE(plan(true, true, LeftBy::Crash).action == A::KeepAll);
  REQUIRE(plan(false, true, LeftBy::Crash).action == A::KeepAll);
  REQUIRE(plan(true, false, LeftBy::Crash).keep_lines == 4);  // the last mark
  REQUIRE(plan(false, false, LeftBy::Crash).action == A::Delete);
  REQUIRE(plan(true, true, LeftBy::Reload).keep_lines == 4);  // a reload is not a crash
  REQUIRE(plan(false, false, LeftBy::Reload).action == A::Delete);
  REQUIRE(plan(false, true, LeftBy::Reload).action == A::Delete);  // crash recovery is for crashes only
  const auto p = plan(true, false, LeftBy::Crash);
  REQUIRE(p.dropped_lines == 6);
  const auto kept = apply_plan(c, p);
  REQUIRE(kept.record.lines.size() == 4);
  REQUIRE(kept.closing.empty());  // a leave after the save did not happen in the reloaded game
  REQUIRE(apply_plan(c, plan(false, true, LeftBy::Crash)).closing.size() == 1);
}

TEST_CASE("remember events held for a trimmed conversation follow its lines") {
  test::ConversationRig r;
  r.st.save_aware_trimming = "on";
  r.st.player_speaks_first = true;
  r.start();
  talk(r, 1, 2);
  r.post(RememberEvent{{"Lydia"}, "Lydia found the amulet.", false});
  r.post(GameSaved{"save-1"});
  talk(r, 3, 1);
  r.post(RememberEvent{{"Lydia"}, "Lydia lost the amulet.", false});
  talk(r, 4, 1);
  REQUIRE(r.memory.held_events("Lydia").size() == 2);
  r.post(GameSession{"session-2", true});
  const auto entries = r.memory.entries("Lydia");
  REQUIRE(std::find(entries.begin(), entries.end(), "Lydia found the amulet.") != entries.end());
  REQUIRE(std::find(entries.begin(), entries.end(), "Lydia lost the amulet.") == entries.end());
  REQUIRE(r.memory.held_events("Lydia").empty());
}

TEST_CASE("remember events held for a deleted conversation are dropped") {
  test::ConversationRig r;
  r.st.save_aware_trimming = "off";
  r.st.crash_recovery = false;
  r.st.player_speaks_first = true;
  r.start();
  talk(r, 1, 1);
  r.post(RememberEvent{{"Lydia"}, "Lydia found the amulet.", false});
  r.restart();  // crash, both off
  REQUIRE(r.memory.held_events("Lydia").empty());
  REQUIRE(r.memory.entries("Lydia").empty());
}

TEST_CASE("held events of other conversations are left alone") {
  test::ConversationRig r;
  r.memory.hold_event("Lydia", "From an older conversation.", "older-id", 3);
  r.memory.hold_event("Lydia", "Without a conversation.");
  REQUIRE(r.memory.drop_held_events("Lydia", "this-id", 0) == 0);
  REQUIRE(r.memory.held_events("Lydia").size() == 2);
  REQUIRE(r.memory.drop_held_events("Lydia", "older-id", 2) == 1);
  REQUIRE(r.memory.held_events("Lydia") == std::vector<std::string>{"Without a conversation."});
}
