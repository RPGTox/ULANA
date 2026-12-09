// Memory store and summarizer (ConversationRecord.participants, Line.was_player).
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include "core/fs/quarantine.hpp"
#include "core/llm/fake_llm.hpp"
#include "core/memory/file_name_rule.hpp"
#include "core/memory/summarizer.hpp"
#include "prompt_test_support.hpp"

using namespace ulana;
using namespace ulana::memory;

namespace {
struct Rig {
  test::ShippedParts sp;
  FakeClock clock;
  std::vector<std::string> notices;
  MemoryStore store{sp.fs, clock, P("D:/r/user/games/x/worlds/default"), [this](const std::string& n) { notices.push_back(n); }};
  llm::FakeLlm llm;
  prompts::TokenCounter tokens;
  Summarizer sum{llm, *sp.parts, tokens, [this](const std::string& n) { notices.push_back(n); }};
  Rig() {
    SummarySettings s;
    s.retry_wait = std::chrono::milliseconds(0);
    sum.set_context({{"game", "skyrim_se"}, {"game_name", "Skyrim"}, {"language", "English"}}, {}, s);
  }
};

ConversationRecord talk(int exchanges, std::vector<Participant> who = {{"Dragonborn", "14", true}, {"Lydia", "a2c94", false}}) {
  ConversationRecord r;
  r.id = "c1";
  r.participants = who;
  for (int i = 0; i < exchanges; ++i) {
    r.lines.push_back({"Dragonborn", true, "Line " + std::to_string(i) + ".", "speech", ""});
    r.lines.push_back({"Lydia", false, "Answer " + std::to_string(i) + ".", "speech", ""});
  }
  return r;
}
}  // namespace

TEST_CASE("file-name rule: forbidden characters, reserved names, trailing dots and spaces") {
  REQUIRE(safe_file_name("Svana Far-Shield") == "Svana Far-Shield");
  REQUIRE(safe_file_name("What? <Who>") == "What_ _Who_");
  REQUIRE(safe_file_name("CON") == "_CON");
  REQUIRE(safe_file_name("com1.txt") == "_com1.txt");
  REQUIRE(safe_file_name("Guard...  ") == "Guard");
  REQUIRE(safe_file_name("...") == "_");
  REQUIRE(safe_file_name("Line\tbreak") == "Line_break");
}

TEST_CASE("memory.txt: one paragraph per entry; same-name characters and case share one memory") {
  Rig r;
  REQUIRE(r.store.add_entries({{"Lydia", {"First.", "Second  \n line."}}, {"lydia", {"Ignored duplicate."}}}));
  const auto text = r.sp.fs.read_text(P("D:/r/user/games/x/worlds/default/characters/Lydia/memory.txt"));
  REQUIRE(text);
  REQUIRE(*text == "First.\n\nSecond line.\n\nIgnored duplicate.\n");
  REQUIRE(r.store.entries("LYDIA") == std::vector<std::string>{"First.", "Second line.", "Ignored duplicate."});
}

TEST_CASE("prompt memories: sections and variants") {
  Rig r;
  r.store.add_entries({{"Lydia", {"Serana met Lydia."}}});
  r.store.add_entries({{"Lydia", {"Farengar told Aela and Lydia about a dragon."}},
                       {"Farengar Secret-Fire", {"Farengar told Aela and Lydia about a dragon."}}});
  auto v = r.store.prompt_variants({"Lydia", "Farengar Secret-Fire"}, *r.sp.parts);
  REQUIRE(v.size() == 3);
  REQUIRE(v[0] == "Lydia remembers:\nSerana met Lydia.\n\nLydia and Farengar Secret-Fire remember:\n"
                  "Farengar told Aela and Lydia about a dragon.");
  REQUIRE(v[2].empty());
  Rig one;
  one.store.add_entries({{"Lydia", {"First.", "Second.", "Third."}}});
  REQUIRE(one.store.prompt_variants({"Lydia"}, *one.sp.parts) ==
          std::vector<std::string>{"Lydia remembers:\nFirst.\nSecond.\nThird.", "Lydia remembers:\nSecond.\nThird.",
                                   "Lydia remembers:\nThird.", ""});
  REQUIRE(one.store.prompt_variants({"Nobody"}, *one.sp.parts) == std::vector<std::string>{""});
}

TEST_CASE("prompt memories match the golden scenarios") {
  const auto dir = std::filesystem::path(ULANA_SOURCE_DIR) / "tests" / "data" / "golden_prompts";
  for (const char* name : {"bg3_one_on_one", "bg3_group", "skyrim_group"}) {
    INFO(name);
    std::ifstream in(dir / (std::string(name) + ".json"), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const auto c = nlohmann::json::parse(ss.str());
    Rig r;
    // Memories saved in the scenario's order, one save each.
    std::vector<std::string> order = c.contains("memory_order") ? c["memory_order"].get<std::vector<std::string>>()
                                                               : std::vector<std::string>{};
    for (const auto& [who, lines] : c["memories"].items())
      if (std::find(order.begin(), order.end(), who) == order.end()) order.push_back(who);
    for (const auto& who : order) r.store.add_entries({{who, c["memories"][who].get<std::vector<std::string>>()}});
    std::vector<std::string> npcs;
    for (const auto& p : c["participants"])
      if (!p.value("is_player", false)) npcs.push_back(p["name"]);
    REQUIRE(r.store.prompt_variants(npcs, *r.sp.parts) == c["memory_variants"].get<std::vector<std::string>>());
  }
}

TEST_CASE("summary: written once for every participant incl. the player, transcript input, replacements") {
  Rig r;
  r.llm.say("The user  greeted\n the assistant. the user left.", "summary");
  auto rec = talk(3);
  rec.removed = {{"Guard", "He was called away."}};
  rec.end_reason = "Dragonborn walked off.";
  auto res = r.sum.save_conversation(r.store, rec, "Dragonborn is a male Nord. Lydia is a female Nord.");
  REQUIRE(res.summarized);
  REQUIRE(res.summary == "Dragonborn greeted Lydia. Dragonborn left.");
  REQUIRE(r.store.entries("Lydia") == std::vector<std::string>{res.summary});
  REQUIRE(r.store.entries("Dragonborn") == std::vector<std::string>{res.summary});
  const auto req = r.llm.requests().back();
  REQUIRE(req.messages.size() == 2);
  REQUIRE(req.messages[1].content.starts_with("Dragonborn: Line 0.\nLydia: Answer 0.\n"));
  REQUIRE(req.messages[1].content.find("(Guard: He was called away.)") != std::string::npos);
  REQUIRE(req.messages[1].content.ends_with("(Dragonborn walked off.)"));
  REQUIRE(req.messages[0].content.find("Dragonborn is a male Nord. Lydia is a female Nord.") != std::string::npos);
  auto recs = r.store.records("Lydia");
  REQUIRE(recs.size() == 1);
  REQUIRE(recs[0].summarized);
  REQUIRE(recs[0].participants[0].was_player);
  REQUIRE(recs[0].lines[0].was_player);
  REQUIRE(r.store.records("Dragonborn").size() == 1);
}

TEST_CASE("too short: recorded, not summarized; closing events still written") {
  Rig r;
  auto res = r.sum.save_conversation(r.store, talk(2), "", {{"Lydia", {"Lydia left to guard the door."}}});
  REQUIRE_FALSE(res.summarized);
  REQUIRE(r.llm.request_count() == 0);
  REQUIRE(r.store.entries("Lydia") == std::vector<std::string>{"Lydia left to guard the door."});
  REQUIRE(r.store.records("Lydia").size() == 1);
  REQUIRE_FALSE(r.store.records("Lydia")[0].summarized);
}

TEST_CASE("3 attempts on errors and empty answers, then the user is told") {
  Rig r;
  r.llm.script({{}, llm::Error{llm::Error::Code::Network, 0, "down"}}, "summary");
  r.llm.say("   ", "summary");
  r.llm.say("", "summary");
  auto res = r.sum.save_conversation(r.store, talk(3), "");
  REQUIRE_FALSE(res.summarized);
  REQUIRE(r.llm.request_count() == 3);
  REQUIRE(r.notices.size() == 1);
  Rig ok;
  ok.llm.say("", "summary");
  ok.llm.say("Lydia guarded Dragonborn.", "summary");
  REQUIRE(ok.sum.save_conversation(ok.store, talk(3), "").summarized);
}

TEST_CASE("held events are written after the summary, then released") {
  Rig r;
  r.store.hold_event("Lydia", "LYDIA SAW THE DRAGON DIE.");
  REQUIRE(r.store.held_events("Lydia").size() == 1);
  r.llm.say("They talked.", "summary");
  r.sum.save_conversation(r.store, talk(3), "");
  REQUIRE(r.store.entries("Lydia") == std::vector<std::string>{"They talked.", "LYDIA SAW THE DRAGON DIE."});
  REQUIRE(r.store.held_events("Lydia").empty());
}

TEST_CASE("condensing: last 3 kept, the rest condensed; still too long -> oldest forgotten") {
  Rig r;
  SummarySettings s;
  s.retry_wait = std::chrono::milliseconds(0);
  s.max_memory_tokens = 40;  // ~140 characters
  r.sum.set_context({{"language", "English"}}, {}, s);
  std::vector<std::string> lines;
  for (int i = 0; i < 6; ++i) lines.push_back("Memory number " + std::to_string(i) + " is here.");
  r.llm.say("Condensed old memories.", "condensing");
  auto out = r.sum.condense_if_needed(lines, "Lydia", "Dragonborn", "");
  REQUIRE(out == std::vector<std::string>{"Condensed old memories.", lines[3], lines[4], lines[5]});
  // A failed condensing keeps the old entries, then forgets the oldest until it fits.
  Rig f;
  f.sum.set_context({}, {}, s);
  for (int i = 0; i < 3; ++i) f.llm.script({{}, llm::Error{llm::Error::Code::Network, 0, "x"}}, "condensing");
  auto kept = f.sum.condense_if_needed(lines, "Lydia", "Dragonborn", "");
  REQUIRE(kept.size() < lines.size());
  REQUIRE(kept.back() == lines.back());
}

TEST_CASE("corrupt conversations.json is quarantined with a notice, never overwritten") {
  Rig r;
  r.sp.fs.seed(P("D:/r/user/games/x/worlds/default/characters/Lydia/conversations.json"), "{not json");
  REQUIRE(r.store.records("Lydia").empty());
  REQUIRE(r.notices.size() == 1);
  REQUIRE(r.store.save_record(talk(1)));
  REQUIRE(r.store.records("Lydia").size() == 1);
  const auto file = P("D:/r/user/games/x/worlds/default/characters/Lydia/conversations.json");
  REQUIRE(r.sp.fs.exists(quarantine_name(file, r.clock.local_now())));
}

TEST_CASE("trust: messages of conversations held with this player") {
  Rig r;
  r.store.save_record(talk(3));
  auto other = talk(2, {{"Serana", "", true}, {"Lydia", "", false}});
  other.id = "c2";
  for (auto& l : other.lines)
    if (l.was_player) l.speaker = "Serana";
  r.store.save_record(other);
  REQUIRE(r.store.messages_with("Lydia", "Dragonborn") == 6);
  REQUIRE(r.store.messages_with("Lydia", "Serana") == 4);
  REQUIRE(r.store.messages_with("Lydia", "Nobody") == 0);
}

TEST_CASE("talk count: runs of one speaker, reactions count, system lines do not") {
  ConversationRecord rec;
  rec.lines = {{"A", true, "hi", "speech", ""}, {"B", false, "yo", "speech", ""}, {"B", false, "hm", "narration", ""},
               {"", false, "Boom.", "event", ""}, {"B", false, "Safe travels", "system", ""}};
  REQUIRE(Summarizer::talk_count(rec) == 3);
}
