// Manual mode in the app. The participants
// hotkey opens the panel, the first pick starts a conversation on the active profile with the played character,
// player_name is written back, starts are refused with a reason, a game mod connecting ends the conversation.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include "core/app/app.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/llm/fake_llm.hpp"
#include "core/platform/fakes.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
PlatformCapabilities caps() {
  PlatformCapabilities c;
  c.global_keys = c.key_capture = c.overlay_over_window = c.window_tracking = c.tray = true;
  c.path_case_insensitive = true;
  c.platform_key = "windows";
  return c;
}

// Copies a shipped game profile (game.json, characters, lore, prompts, actions; no audio) into the fake folder.
void seed_profile(FakeFileSystem& fs, const char* game) {
  const auto src = std::filesystem::path(ULANA_SOURCE_DIR) / "games" / game;
  for (const auto& e : std::filesystem::recursive_directory_iterator(src)) {
    if (!e.is_regular_file() || e.path().extension() == ".wav") continue;
    std::ifstream in(e.path(), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    fs.seed(P("D:/ulana/games") / game / e.path().lexically_relative(src), ss.str());
  }
}

struct Env {
  FakeFileSystem fs;
  FakeClock clock;
  FakeShell shell;
  FakeWakeTimer timer;
  FakeTray tray;
  llm::FakeLlm llm;
  std::mutex mu;
  std::vector<UiTask> tasks;
  std::unique_ptr<App> app;

  Env() {
    seed_profile(fs, "generic");
    seed_profile(fs, "bg3");
    app = std::make_unique<App>(AppPlatform{.fs = fs,
                                            .clock = clock,
                                            .caps = caps(),
                                            .shell = shell,
                                            .timer = timer,
                                            .tray = &tray,
                                            .llm = &llm,
                                            .post = [this](UiTask t) {
                                              std::lock_guard lock(mu);
                                              tasks.push_back(std::move(t));
                                            },
                                            .engine_threading = engine::Engine::Threading::Manual});
    REQUIRE(app->start(P("D:/ulana")).ok);
    REQUIRE(app->switch_game("bg3"));
    app->game_settings().set("player_speaks_first", true);
    app->game_settings().set("llm_retries", std::int64_t{0});
    app->game_settings().set("player_name", std::string("Tav"));
    app->conversation()->refresh_settings();
  }
  ~Env() { app->shutdown(); }
  void pump() {
    for (int i = 0; i < 50; ++i) {
      app->conversation()->run_engine_until_idle();
      std::vector<UiTask> t;
      {
        std::lock_guard lock(mu);
        t = std::move(tasks);
        tasks.clear();
      }
      if (t.empty()) return;
      for (auto& x : t) x.run();
    }
  }
  void hotkey() {
    app->handle(HotkeyEvent{"participants", true});
    app->handle(HotkeyEvent{"participants", false});
  }
  void key(std::string code) {
    KeyEvent k;
    k.code = std::move(code);
    app->handle(k);
    pump();
  }
  void type(std::string_view text) {
    for (char c : text) app->handle(CharEvent{std::string(1, c)});
  }
  std::shared_ptr<const engine::EngineSnapshot> snap() { return app->conversation()->snapshot(); }
};
}  // namespace

TEST_CASE("participants hotkey opens the panel; the first pick starts with the played character") {
  Env e;
  e.hotkey();
  REQUIRE(e.app->participants_panel().is_open());
  REQUIRE(e.app->build_overlay_model().participants.open);
  REQUIRE(e.app->build_overlay_model().participants.subtitle == "playing as Tav");
  e.type("Shadowh");
  REQUIRE(e.app->build_overlay_model().participants.suggestions.at(0).name == "Shadowheart");
  e.key("ArrowDown");
  e.key("Enter");
  e.pump();
  REQUIRE(e.snap()->running);
  REQUIRE(e.snap()->participants == std::vector<std::string>{"Shadowheart"});
  REQUIRE(e.snap()->player == "Tav");
  REQUIRE(e.app->participants_panel().mode() == manual::ManualPanel::Mode::Running);
  // One conversation at a time: the panel now shows the running one, there is no second start.
  const auto rows = e.app->build_overlay_model().participants.rows;
  REQUIRE(rows.at(0).label == "Shadowheart");
  // While it is open its own key does nothing (it types in key-capture mode); Esc closes.
  e.hotkey();
  REQUIRE(e.app->participants_panel().is_open());
  e.key("Escape");
  REQUIRE_FALSE(e.app->participants_panel().is_open());
}

TEST_CASE("Playing as is written to the game's player_name and used by the conversation") {
  Env e;
  e.hotkey();
  e.key("Tab");  // play as another character
  e.type("Karlach");
  e.key("Enter");
  REQUIRE(e.app->game_settings().get_string("player_name") == "Karlach");
  e.type("Gale");
  e.key("Enter");
  e.pump();
  REQUIRE(e.snap()->player == "Karlach");
  REQUIRE(e.snap()->participants == std::vector<std::string>{"Gale"});
}

TEST_CASE("no Conversation LLM: the start is refused with the reason and nothing runs") {
  Env e;
  e.app->game_settings().set("llm_url", std::string(""));
  e.hotkey();
  e.type("Gale");
  e.key("Enter");
  e.pump();
  REQUIRE_FALSE(e.snap()->running);
  REQUIRE(e.app->participants_panel().message() == "Set the Conversation LLM first (LLM tab).");
  REQUIRE(e.app->build_overlay_model().participants.message == "Set the Conversation LLM first (LLM tab).");
}

TEST_CASE("a model conversion running blocks the start") {
  Env e;
  e.app->set_conversion_running(true);
  e.hotkey();
  e.type("Gale");
  e.key("Enter");
  e.pump();
  REQUIRE_FALSE(e.snap()->running);
  REQUIRE(e.app->participants_panel().message().find("model conversion") != std::string::npos);
}

TEST_CASE("remove with a reason, end with a reason; a game mod connecting ends the manual conversation") {
  Env e;
  e.hotkey();
  e.type("Gale");
  e.key("Enter");
  e.pump();
  e.key("Enter");  // menu: Add a character
  e.type("Astarion");
  e.key("Enter");
  e.pump();
  REQUIRE(e.snap()->participants == std::vector<std::string>{"Gale", "Astarion"});
  e.key("ArrowDown");  // Remove a character
  e.key("Enter");
  e.key("Enter");      // Astarion (the last one)
  e.type("went back to camp");
  e.key("Enter");
  e.pump();
  REQUIRE(e.snap()->participants == std::vector<std::string>{"Gale"});
  e.app->set_game_mod_connected(true);
  e.pump();
  REQUIRE_FALSE(e.snap()->running);
  REQUIRE_FALSE(e.app->participants_panel().is_open());
  e.hotkey();  // not offered while a game mod is connected
  REQUIRE_FALSE(e.app->participants_panel().is_open());
}

TEST_CASE("BG3 (game mod): Play as hidden by default; shown when the toggle is on") {
  Env e;
  REQUIRE_FALSE(e.app->game_settings().get_bool("manual_show_switching"));
  e.hotkey();
  e.type("Gale");
  e.key("Enter");
  e.pump();
  auto has_play_as = [&] {
    for (const auto& r : e.app->build_overlay_model().participants.rows)
      if (r.label == "Play as another character") return true;
    return false;
  };
  REQUIRE_FALSE(has_play_as());
  e.app->game_settings().set("manual_show_switching", true);
  e.pump();
  e.key("Escape");
  e.hotkey();  // reopened with the new setting
  REQUIRE(has_play_as());
}

TEST_CASE("V9: a character created and saved is suggested at once, without asking again (panel kept open)") {
  Env e;
  e.app->game_settings().set("manual_create_characters", true);
  e.hotkey();
  e.type("Old Fisherman");
  e.key("Enter");  // unknown: New character
  REQUIRE(e.app->participants_panel().screen() == manual::ManualPanel::Screen::Create);
  e.type("Human");
  e.key("Enter");
  e.type("male");
  e.key("Enter");
  e.key("Enter");  // voice: empty
  e.key("Enter");  // save: yes -> Add Old Fisherman
  e.key("Enter");
  e.pump();
  REQUIRE(e.snap()->participants == std::vector<std::string>{"Old Fisherman"});
  REQUIRE(e.fs.exists(P("D:/ulana/user/games/bg3/character_overrides/manual.csv")));
  e.key("ArrowDown");  // Remove a character
  e.key("ArrowDown");  // End the conversation
  e.key("Enter");
  e.key("Enter");
  e.pump();
  REQUIRE_FALSE(e.snap()->running);
  REQUIRE(e.app->participants_panel().is_open());
  e.type("Old F");
  const auto v = e.app->build_overlay_model().participants;
  REQUIRE_FALSE(v.suggestions.empty());
  REQUIRE(v.suggestions.at(0).name == "Old Fisherman");
  e.key("ArrowDown");
  e.key("Enter");
  e.pump();
  REQUIRE(e.app->participants_panel().screen() != manual::ManualPanel::Screen::Create);
  // The start waits for the summary of the first conversation (written on the worker).
  for (int i = 0; i < 300 && !e.snap()->running; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    e.pump();
  }
  REQUIRE(e.snap()->participants == std::vector<std::string>{"Old Fisherman"});
}

TEST_CASE("New game: made, loaded without a restart, selected; a manual conversation runs in it") {
  Env e;
  REQUIRE(e.app->create_game({"The Witcher 3", "the Continent"}, "bg3").empty());
  REQUIRE(e.app->active_game() == "the_witcher_3");
  REQUIRE(e.app->active_profile().display_name == "The Witcher 3");
  REQUIRE(e.app->active_profile().user_made);
  const auto games = e.app->selectable_games();
  REQUIRE(std::any_of(games.begin(), games.end(), [](const auto& g) { return g.first == "the_witcher_3"; }));
  // No game mod: the manual-mode extras are on; the settings were copied from BG3 (player Tav).
  REQUIRE(e.app->game_settings().get_bool("manual_create_characters"));
  REQUIRE(e.app->game_settings().get_string("player_name") == "Tav");
  e.app->conversation()->refresh_settings();
  e.hotkey();
  e.type("Geralt");
  e.key("Enter");  // unknown: New character (creation on)
  for (int i = 0; i < 5; ++i) e.key("Enter");
  e.pump();
  REQUIRE(e.snap()->running);
  REQUIRE(e.snap()->participants == std::vector<std::string>{"Geralt"});
  // The same name again is refused.
  REQUIRE_FALSE(e.app->create_game({"the witcher 3", ""}, "generic").empty());
  // The model is told the game and the world; both can be changed in the Game tab.
  auto st = conversation_settings(e.app->game_settings(), e.app->active_profile(), nullptr);
  REQUIRE(st.common.at("game_name") == "The Witcher 3");
  REQUIRE(st.common.at("world_name") == "the Continent");
  e.app->game_settings().set("world_name", std::string("the Northern Kingdoms"));
  e.app->game_settings().set("game_name", std::string("Witcher"));
  st = conversation_settings(e.app->game_settings(), e.app->active_profile(), nullptr);
  REQUIRE(st.common.at("game_name") == "Witcher");
  REQUIRE(st.common.at("world_name") == "the Northern Kingdoms");
}

TEST_CASE("Remove game: only a game made in ULANA, not during a conversation; everything it had goes") {
  Env e;
  REQUIRE_FALSE(e.app->remove_game("bg3").empty());  // shipped: never
  REQUIRE(e.app->create_game({"Mine", ""}, "generic").empty());
  REQUIRE(e.fs.exists(P("D:/ulana/user/profiles/mine/game.json")));
  e.app->game_settings().set("llm_retries", std::int64_t{0});
  e.app->game_settings().set("player_name", std::string("Tav"));
  e.app->conversation()->refresh_settings();
  e.hotkey();
  e.type("Gale");
  e.key("Enter");
  for (int i = 0; i < 5; ++i) e.key("Enter");
  e.pump();
  REQUIRE(e.snap()->running);
  REQUIRE(e.app->remove_game("mine") == "End the conversation first.");
  e.key("Escape");
  e.app->conversation()->post(engine::EndConversation{""}, true);
  e.pump();
  for (int i = 0; i < 300 && e.snap()->summarizing; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    e.pump();
  }
  REQUIRE(e.app->remove_game("mine").empty());
  REQUIRE(e.app->active_game() == "generic");
  REQUIRE_FALSE(e.fs.exists(P("D:/ulana/user/profiles/mine")));
  REQUIRE_FALSE(e.fs.exists(P("D:/ulana/user/games/mine")));
  const auto games = e.app->selectable_games();
  REQUIRE(std::none_of(games.begin(), games.end(), [](const auto& g) { return g.first == "mine"; }));
}

TEST_CASE("the game selector shows each game's Game name; Generic stays Generic") {
  Env e;
  auto label = [&](const std::string& id) {
    for (const auto& [gid, name] : e.app->selectable_games())
      if (gid == id) return name;
    return std::string();
  };
  REQUIRE(label("generic") == "Generic");
  REQUIRE(label("bg3") == "Baldur's Gate 3");
  e.app->game_settings().set("game_name", std::string("BG3"));  // bg3 is active
  REQUIRE(label("bg3") == "BG3");
  REQUIRE(e.app->switch_game("generic"));
  REQUIRE(label("bg3") == "BG3");  // kept for a game that is not active
  REQUIRE(label("generic") == "Generic");
  e.app->game_settings().set("game_name", std::string("Elden Ring"));
  REQUIRE(label("generic") == "Elden Ring");
  REQUIRE(e.app->create_game({"BG3", ""}, "generic").find("already called") != std::string::npos);
}
