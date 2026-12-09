// The conversation engine inside the app (AppEngine): typed lines become player lines, the
// reply reaches the overlay (status, subtitles, history), a line without a voice counts as heard at
// once, ignored requests become notices, a game switch ends the running conversation.
#include <catch2/catch_test_macros.hpp>

#include "core/app/app_engine.hpp"
#include "core/config/catalog.hpp"
#include "core/llm/fake_llm.hpp"
#include "prompt_test_support.hpp"

using namespace ulana;

namespace {
struct Rig {
  test::ShippedParts sp{"skyrim_se"};
  FakeClock clock;
  Root root{P("D:/r"), P("D:/r/user")};
  SettingsStore game{sp.fs, clock, ulana_catalog(), Scope::Game, P("D:/r/user/games/skyrim_se/config.ini"), "t"};
  GameProfile profile;
  llm::FakeLlm llm;
  std::vector<UiTask> tasks;
  std::vector<std::string> notices;
  std::unique_ptr<AppEngine> e;

  Rig() {
    game.load();
    game.set("player_speaks_first", true);
    game.set("llm_retries", std::int64_t{0});
    game.set("player_name", std::string("Dragonborn"));
    profile.id = "skyrim_se";
    profile.game_name = "Skyrim";
    AppEngine::Context ctx{.fs = sp.fs,
                           .clock = clock,
                           .root = root,
                           .llm = llm,
                           .game = [this]() -> SettingsStore& { return game; },
                           .profile = [this]() -> const GameProfile& { return profile; },
                           .game_id = [] { return std::string("skyrim_se"); },
                           .post = [this](UiTask t) { tasks.push_back(std::move(t)); },
                           .notify = [this](Severity, std::string t) { notices.push_back(std::move(t)); },
                           .threading = engine::Engine::Threading::Manual};
    e = std::make_unique<AppEngine>(std::move(ctx));
    e->start();
  }
  void pump() {
    for (int i = 0; i < 50; ++i) {
      e->run_engine_until_idle();
      auto t = std::move(tasks);
      tasks.clear();
      if (t.empty()) return;
      for (auto& x : t) x.run();
    }
  }
  void start_with_lydia() {
    engine::CharacterFacts f;
    f.name = "Lydia";
    f.race = "Nord";
    f.gender = "female";
    e->post(engine::StartConversation{{f}, ""});
    pump();
  }
};
}  // namespace

TEST_CASE("app engine: a typed line gets a reply; the overlay shows it; no voice = heard at once") {
  Rig r;
  r.start_with_lydia();
  REQUIRE(r.e->snapshot()->running);
  REQUIRE(r.e->snapshot()->participants == std::vector<std::string>{"Lydia"});
  REQUIRE(r.e->snapshot()->player == "Dragonborn");
  REQUIRE(r.e->overlay().status == "Your turn");
  r.llm.say("Yes, my Thane. I am right behind you.");
  r.e->on_player_line("Follow me.");
  r.pump();
  const auto& h = r.e->overlay().history;
  REQUIRE(h.size() == 3);
  REQUIRE(h[0].speaker == "Dragonborn");
  REQUIRE(h[0].text == "Follow me.");
  REQUIRE(h[1].speaker == "Lydia");
  REQUIRE(h[1].text == "Yes, my Thane.");
  REQUIRE(r.e->overlay().status == "Your turn");
  // The prompt used the game's settings and parts.
  REQUIRE(r.llm.requests().back().messages.back().content == "Dragonborn: Follow me.");
}

TEST_CASE("app engine: an ignored line becomes a notice") {
  Rig r;
  r.e->on_player_line("Hello?");
  r.pump();
  REQUIRE(r.notices == std::vector<std::string>{"No conversation is running."});
}

TEST_CASE("app engine: a game switch ends the running conversation and starts fresh") {
  Rig r;
  r.start_with_lydia();
  r.e->on_game_switched();
  r.pump();
  REQUIRE_FALSE(r.e->snapshot()->running);
  REQUIRE(r.e->overlay().history.empty());
  r.e.reset();  // waits for the summary job
  REQUIRE(r.sp.fs.exists(P("D:/r/user/games/skyrim_se/worlds/default/characters/Lydia/conversations.json")));
}

TEST_CASE("conversation settings from the game's settings") {
  Rig r;
  r.game.set("end_conversation_keywords", std::string("farewell, see you later ,"));
  r.game.set("narration_handling", std::string("speaker"));
  const auto s = conversation_settings(r.game, r.profile, nullptr);
  REQUIRE(s.end_keywords == std::vector<std::string>{"farewell", "see you later"});
  REQUIRE(s.narration == llm::NarrationHandling::Speaker);
  REQUIRE(s.player_name == "Dragonborn");
  REQUIRE(s.common.at("game_name") == "Skyrim");
  REQUIRE(s.common.at("language") == "English");
  REQUIRE(s.summary_conn.base_url.empty());
}
