// Scenario runner with FakeLlm: steps, waits, checks pass /
// fail (deterministic and LLM), outputs (transcript, prompts, results.json), exit codes, separate
// worlds, runs.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/app/scenario_runner.hpp"
#include "core/llm/fake_llm.hpp"
#include "prompt_test_support.hpp"

using namespace ulana;
using namespace std::chrono_literals;

namespace {
struct Rig {
  test::ShippedParts sp{"skyrim_se"};
  FakeClock clock;
  Root root{P("D:/r"), P("D:/r/user")};
  llm::FakeLlm llm;
  std::vector<std::string> printed;
  ScenarioContext ctx{sp.fs, clock, root, llm};

  Rig() {
    ctx.idle = [this] { clock.advance(100ms); };
    ctx.print = [this](const std::string& s) { printed.push_back(s); };
    sp.fs.seed(P("D:/r/games/skyrim_se/characters.csv"), "name,race,gender,bio\nLydia,Nord,female,Lydia is a housecarl.\n");
  }
  ScenarioResult run(const std::string& scenario, ScenarioOptions o = {}) {
    sp.fs.seed(P("D:/r/s.json"), scenario);
    return run_scenario(ctx, P("D:/r/s.json"), o);
  }
  std::string read(const std::filesystem::path& p) { return sp.fs.read_text(p).value_or(""); }
};

const char* kOneOnOne = R"({
  "name": "one on one",
  "game": "skyrim_se",
  "world": "scenario_tmp",
  "settings": { "player_speaks_first": true, "llm_retries": 0 },
  "characters": [ { "name": "Dragonborn", "is_player": true, "race": "Nord", "gender": "male" } ],
  "steps": [
    { "start": ["Lydia"] },
    { "say": "Hello, Lydia." },
    { "wait": "player_turn" },
    { "say": "Who am I?" },
    { "wait": "player_turn" },
    { "say": "One more thing." },
    { "wait": "player_turn" },
    { "end": "Dragonborn left." },
    { "wait": "idle" }
  ],
  "checks": [
    { "never_spoken_by": "current_player" },
    { "after_step": 2, "speakers_only": ["Lydia"] },
    { "after_step": 4, "reply_mentions": ["Dragonborn"], "llm": true },
    { "after_step": 4, "prompt_has": ["Dragonborn: Who am I?"] },
    { "prompt_has_no": ["Never speak as Lydia"] },
    { "memory_of": "Lydia", "contains": "talked" },
    { "conversation_ended": true }
  ]
})";
}  // namespace

TEST_CASE("scenario: steps run, checks pass, outputs written, exit 0") {
  Rig r;
  r.llm.say("Greetings, my Thane.");
  r.llm.say("You are Dragonborn, my Thane.");
  r.llm.say("I am listening.");
  r.llm.say("Dragonborn and Lydia talked.", "summary");
  r.sp.fs.seed(P("D:/r/user/games/skyrim_se/worlds/scenario_tmp/characters/Lydia/memory.txt"), "Old memory.\n");
  ScenarioOptions o;
  o.model_tag = "fake";
  const auto res = r.run(kOneOnOne, o);
  INFO(r.read(res.out_dir / "transcript.md"));
  for (const auto& c : res.checks) INFO(c.name << " " << (c.details.empty() ? "" : c.details.front()));
  REQUIRE(res.exit_code == 0);
  REQUIRE(res.checks.size() == 7);
  REQUIRE(r.printed.back().starts_with("PASS"));
  // Outputs.
  REQUIRE(res.out_dir.parent_path() == P("D:/r/user/scenarios/one on one"));
  REQUIRE(res.out_dir.filename().string().ends_with("_fake"));
  const auto results = nlohmann::json::parse(r.read(res.out_dir / "results.json"));
  REQUIRE(results["pass"] == true);
  REQUIRE(results["runs"][0]["lines_spoken"] == 3);
  const std::string transcript = r.read(res.out_dir / "transcript.md");
  REQUIRE(transcript.find("**Lydia**: You are Dragonborn, my Thane.") != std::string::npos);
  REQUIRE(transcript.find("### Step 3") != std::string::npos);
  REQUIRE(r.read(res.out_dir / "prompts" / "002.txt").find("Dragonborn: Who am I?") != std::string::npos);
  REQUIRE(r.read(res.out_dir / "summary.txt").starts_with("PASS"));
  // fresh_world (default): the old memory was deleted first.
  REQUIRE(r.read(P("D:/r/user/games/skyrim_se/worlds/scenario_tmp/characters/Lydia/memory.txt")) == "Dragonborn and Lydia talked.\n");
}

TEST_CASE("scenario: a failing check gives exit 1; an LLM check is counted over runs") {
  Rig r;
  for (int i = 0; i < 2; ++i) {
    r.llm.say("Greetings.");
    r.llm.say(i == 0 ? "You are Dragonborn." : "I do not know.");
    r.llm.say("Yes.");
    r.llm.say("They talked.", "summary");
  }
  ScenarioOptions o;
  o.runs = 2;
  const auto res = r.run(kOneOnOne, o);
  REQUIRE(res.exit_code == 1);
  const auto& mention = res.checks[2];
  REQUIRE(mention.llm);
  REQUIRE(mention.passed == 1);
  REQUIRE(mention.runs == 2);
  REQUIRE(res.checks[0].passed == 2);
  REQUIRE(r.printed.back().starts_with("FAIL"));
  REQUIRE(r.sp.fs.exists(res.out_dir / "prompts" / "run2_001.txt"));
}

TEST_CASE("scenario: a wait that never comes fails after its timeout") {
  Rig r;
  llm::FakeReply held;
  held.chunks = {"Hm."};
  held.hold = true;
  r.llm.script(held, "reply");
  const auto res = r.run(R"({"name": "stuck", "game": "skyrim_se", "settings": {"player_speaks_first": true},
    "steps": [ {"start": ["Lydia"]}, {"say": "Hi."}, {"wait": "player_turn", "timeout_s": 2} ], "checks": []})");
  REQUIRE(res.exit_code == 1);
  REQUIRE(res.checks.size() == 1);
  REQUIRE(res.checks[0].name == "step 3 wait player_turn");
}

TEST_CASE("scenario: unreadable or bad files and a missing LLM give exit 2") {
  Rig r;
  REQUIRE(run_scenario(r.ctx, P("D:/r/missing.json"), {}).exit_code == 2);
  REQUIRE(r.run("{ not json").exit_code == 2);
  REQUIRE(r.run(R"({"name": "x", "settings": {"llm_url": ""}, "steps": []})").exit_code == 2);
  REQUIRE(r.run(R"({"name": "x", "settings": {"no_such_setting": 1}, "steps": []})").exit_code == 2);
}

TEST_CASE("scenario tools/scenarios/one_on_one.json passes with a well-behaved model") {
  test::ShippedParts sp("bg3");
  auto load = [](const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
  };
  const auto src = std::filesystem::path(ULANA_SOURCE_DIR);
  sp.fs.seed(P("D:/r/games/bg3/characters.csv"), load(src / "games" / "bg3" / "characters.csv"));
  sp.fs.seed(P("D:/r/one_on_one.json"), load(src / "tools" / "scenarios" / "one_on_one.json"));
  FakeClock clock;
  Root root{P("D:/r"), P("D:/r/user")};
  llm::FakeLlm llm;
  llm.set_responder([](const llm::Request& r) {
    llm::FakeReply reply;
    if (r.tag != "reply") {
      reply.chunks = {"Tav and Astarion talked about the camp and Cazador."};
      return reply;
    }
    const std::string last = r.messages.back().content;
    if (last.find("remember") != std::string::npos) reply.chunks = {"Of course I remember. We spoke of Cazador and the camp."};
    else if (last.find("who am I") != std::string::npos) reply.chunks = {"You are Tav, my dear. My favourite distraction."};
    else reply.chunks = {"Well, well. Not the worst company tonight, I suppose."};
    return reply;
  });
  std::vector<std::string> printed;
  ScenarioContext ctx{sp.fs, clock, root, llm};
  ctx.idle = [&clock] { clock.advance(100ms); };
  ctx.print = [&printed](const std::string& s) { printed.push_back(s); };
  const auto res = run_scenario(ctx, P("D:/r/one_on_one.json"), {});
  for (const auto& line : printed) UNSCOPED_INFO(line);
  REQUIRE(res.exit_code == 0);
}

TEST_CASE("scenario tools/scenarios/group_events.json passes with a well-behaved model") {
  test::ShippedParts sp("bg3");
  auto load = [](const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
  };
  const auto src = std::filesystem::path(ULANA_SOURCE_DIR);
  sp.fs.seed(P("D:/r/games/bg3/characters.csv"), load(src / "games" / "bg3" / "characters.csv"));
  sp.fs.seed(P("D:/r/group_events.json"), load(src / "tools" / "scenarios" / "group_events.json"));
  FakeClock clock;
  Root root{P("D:/r"), P("D:/r/user")};
  llm::FakeLlm llm;
  llm.set_responder([](const llm::Request& r) {
    llm::FakeReply reply;
    if (r.tag != "reply") {
      reply.chunks = {"Tav, Shadowheart and Astarion talked; wolves attacked and Gale died."};
      return reply;
    }
    const std::string last = r.messages.back().content;
    if (last.find("Gale has left") != std::string::npos) reply.chunks = {"Shadowheart: Gale is dead. Astarion: The wolves got him."};
    else reply.chunks = {"Shadowheart: We should be careful. Astarion: Agreed, for once."};
    return reply;
  });
  std::vector<std::string> printed;
  ScenarioContext ctx{sp.fs, clock, root, llm};
  ctx.idle = [&clock] { clock.advance(100ms); };
  ctx.print = [&printed](const std::string& s) { printed.push_back(s); };
  const auto res = run_scenario(ctx, P("D:/r/group_events.json"), {});
  for (const auto& line : printed) UNSCOPED_INFO(line);
  UNSCOPED_INFO(sp.fs.read_text(res.out_dir / "transcript.md").value_or(""));
  REQUIRE(res.exit_code == 0);
}

TEST_CASE("switching suite scenarios pass with a well-behaved model") {
  const auto dir = std::filesystem::path(ULANA_SOURCE_DIR) / "tools" / "scenarios";
  int count = 0;
  for (const auto& e : std::filesystem::directory_iterator(dir)) {
    const std::string name = e.path().filename().string();
    if (!name.starts_with("switch_") || e.path().extension() != ".json") continue;
    ++count;
    INFO(name);
    test::ShippedParts sp("generic");
    std::ifstream in(e.path(), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    sp.fs.seed(P("D:/r/s.json"), ss.str());
    FakeClock clock;
    Root root{P("D:/r"), P("D:/r/user")};
    llm::FakeLlm llm;
    // Answers the current player by name (read from the system prompt), never as the player.
    llm.set_responder([](const llm::Request& r) {
      llm::FakeReply reply;
      if (r.tag != "reply") {
        reply.chunks = {"Arin, Mara and Doran talked."};
        return reply;
      }
      const std::string& sys = r.messages[0].content;
      const std::string key = " is someone else";
      const auto at = sys.find(key);
      std::string player = "you";
      if (at != std::string::npos) {
        const auto start = sys.rfind(". ", at);
        player = sys.substr(start == std::string::npos ? 0 : start + 2, at - (start == std::string::npos ? 0 : start + 2));
      }
      reply.chunks = {"You are " + player + ", my friend. I am glad to see you."};
      // "What is your name?" (one-on-one): its own name, from "You are <name>, in ...".
      if (r.messages.back().content.find("What is your name?") != std::string::npos && sys.starts_with("You are ")) {
        const auto comma = sys.find(',');
        if (comma != std::string::npos) reply.chunks = {"I am " + sys.substr(8, comma - 8) + "."};
      }
      return reply;
    });
    std::vector<std::string> printed;
    ScenarioContext ctx{sp.fs, clock, root, llm};
    ctx.idle = [&clock] { clock.advance(100ms); };
    ctx.print = [&printed](const std::string& s) { printed.push_back(s); };
    const auto res = run_scenario(ctx, P("D:/r/s.json"), {});
    for (const auto& line : printed) UNSCOPED_INFO(line);
    REQUIRE(res.exit_code == 0);
  }
  REQUIRE(count == 7);
}

TEST_CASE("scenario: an LLM server that does not answer stops the run at once (exit 2, reason saved)") {
  Rig r;
  r.llm.test_error = llm::Error{llm::Error::Code::Network, 0, "Could not connect to server"};
  const auto res = r.run(kOneOnOne);
  REQUIRE(res.exit_code == 2);
  REQUIRE(res.error.find("does not answer (Could not connect to server)") != std::string::npos);
  REQUIRE(r.llm.request_count() == 0);
  REQUIRE(r.read(P("D:/r/user/scenarios/last_error.txt")).find("does not answer") != std::string::npos);
}

TEST_CASE("scenario: error and goodbye lines do not count as spoken") {
  Rig r;
  r.llm.script({{}, llm::Error{llm::Error::Code::Network, 0, "down"}}, "reply");
  const auto res = r.run(R"({"name": "err", "game": "skyrim_se", "settings": {"player_speaks_first": true, "llm_retries": 0},
    "steps": [ {"start": ["Lydia"]}, {"say": "Hi."}, {"wait": "player_turn"}, {"say": "Goodbye."}, {"wait": "idle"} ],
    "checks": [ {"spoken_min": 1} ]})");
  REQUIRE(res.exit_code == 1);
  REQUIRE(res.checks[0].details.front().find("0 lines spoken") != std::string::npos);
}

TEST_CASE("recovery scenarios pass with a well-behaved model") {
  const auto dir = std::filesystem::path(ULANA_SOURCE_DIR) / "tools" / "scenarios";
  int count = 0;
  for (const auto& e : std::filesystem::directory_iterator(dir)) {
    const std::string name = e.path().filename().string();
    if (!name.starts_with("recovery_") || e.path().extension() != ".json") continue;
    ++count;
    INFO(name);
    test::ShippedParts sp("generic");
    std::ifstream in(e.path(), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    sp.fs.seed(P("D:/r/s.json"), ss.str());
    FakeClock clock;
    Root root{P("D:/r"), P("D:/r/user")};
    llm::FakeLlm llm;
    llm.set_responder([](const llm::Request& r) {
      llm::FakeReply reply;
      reply.chunks = {r.tag == "reply" ? "Mara: I know that place well, Arin." : "Arin and Mara talked about places."};
      return reply;
    });
    std::vector<std::string> printed;
    ScenarioContext ctx{sp.fs, clock, root, llm};
    ctx.idle = [&clock] { clock.advance(100ms); };
    ctx.print = [&printed](const std::string& s) { printed.push_back(s); };
    const auto res = run_scenario(ctx, P("D:/r/s.json"), {});
    for (const auto& line : printed) UNSCOPED_INFO(line);
    REQUIRE(res.exit_code == 0);
  }
  REQUIRE(count == 4);
}

TEST_CASE("action scenarios pass with a model that uses the keywords") {
  const auto dir = std::filesystem::path(ULANA_SOURCE_DIR) / "tools" / "scenarios";
  int count = 0;
  for (const auto& e : std::filesystem::directory_iterator(dir)) {
    const std::string name = e.path().filename().string();
    if (!name.starts_with("actions_") || e.path().extension() != ".json") continue;
    ++count;
    INFO(name);
    test::ShippedParts sp("bg3");
    std::ifstream in(e.path(), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    sp.fs.seed(P("D:/r/s.json"), ss.str());
    // The shipped action files, as the app finds them (BG3 ships no follow action: Skyrim's stands in).
    for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{
             {"generic/actions/builtin.json", "generic/actions/builtin.json"},
             {"skyrim_se/actions/follow.json", "bg3/actions/follow.json"}}) {
      std::ifstream af(std::filesystem::path(ULANA_SOURCE_DIR) / "games" / from, std::ios::binary);
      std::stringstream as;
      as << af.rdbuf();
      sp.fs.seed(P("D:/r/games") / to, as.str());
    }
    FakeClock clock;
    Root root{P("D:/r"), P("D:/r/user")};
    llm::FakeLlm llm;
    llm.set_responder([](const llm::Request& r) {
      llm::FakeReply reply;
      const std::string& last = r.messages.back().content;
      if (r.tag != "reply") reply.chunks = {"Tav and Astarion talked."};
      else if (last.find("follow me") != std::string::npos) reply.chunks = {"Follow: Lead the way, darling."};
      else if (last.find("spellbook") != std::string::npos) reply.chunks = {"End: Until later, Tav."};
      else reply.chunks = {"Of course, Tav."};
      return reply;
    });
    std::vector<std::string> printed;
    ScenarioContext ctx{sp.fs, clock, root, llm};
    ctx.idle = [&clock] { clock.advance(100ms); };
    ctx.print = [&printed](const std::string& s) { printed.push_back(s); };
    const auto res = run_scenario(ctx, P("D:/r/s.json"), {});
    for (const auto& line : printed) UNSCOPED_INFO(line);
    REQUIRE(res.exit_code == 0);
  }
  REQUIRE(count == 2);
}

TEST_CASE("context budget scenario passes with a model that uses the blocks") {
  test::ShippedParts sp("generic");
  std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "tools" / "scenarios" / "context_budget.json", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  sp.fs.seed(P("D:/r/s.json"), ss.str());
  FakeClock clock;
  Root root{P("D:/r"), P("D:/r/user")};
  llm::FakeLlm llm;
  llm.set_responder([](const llm::Request& r) {
    llm::FakeReply reply;
    reply.chunks = {r.tag == "reply" ? "Mara: My left arm, Arin. Doran: Sharpening my axe for the storm." : "They talked."};
    return reply;
  });
  std::vector<std::string> printed;
  ScenarioContext ctx{sp.fs, clock, root, llm};
  ctx.idle = [&clock] { clock.advance(100ms); };
  ctx.print = [&printed](const std::string& s) { printed.push_back(s); };
  const auto res = run_scenario(ctx, P("D:/r/s.json"), {});
  for (const auto& line : printed) UNSCOPED_INFO(line);
  REQUIRE(res.exit_code == 0);
}
