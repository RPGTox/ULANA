// Export / Import through the App - the checked archive is installed and becomes the
// active game, replacing the active game is refused during a conversation, a dropped .zip is kept for the import
// window, removing an import that replaced a shipped game brings it back with the user's data.
#include <catch2/catch_test_macros.hpp>

#include <mutex>
#include <thread>

#include "archive_test_support.hpp"
#include "core/app/app.hpp"
#include "core/llm/fake_llm.hpp"
#include "core/platform/fakes.hpp"

using namespace ulana;
using namespace archive_test;

namespace {
PlatformCapabilities caps() {
  PlatformCapabilities c;
  c.global_keys = c.key_capture = c.overlay_over_window = c.window_tracking = c.tray = true;
  c.path_case_insensitive = true;
  c.platform_key = "windows";
  return c;
}

void seed_profile(FakeFileSystem& fs, const char* game) {
  const auto src = std::filesystem::path(ULANA_SOURCE_DIR) / "games" / game;
  for (const auto& e : std::filesystem::recursive_directory_iterator(src)) {
    if (!e.is_regular_file() || e.path().extension() == ".wav") continue;
    fs.seed(P("D:/ulana/games") / game / e.path().lexically_relative(src), repo_file((std::filesystem::path("games") / game /
                                                                                       e.path().lexically_relative(src)).generic_string()));
  }
}

struct Env {
  FakeFileSystem fs{true};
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
    shell.denied = {P("C:/Windows")};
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
  void key(std::string code) {
    KeyEvent k;
    k.code = std::move(code);
    app->handle(k);
    pump();
  }
  void type(std::string_view text) {
    for (char c : text) app->handle(CharEvent{std::string(1, c)});
  }
  void start_conversation_with(std::string_view name) {
    app->game_settings().set("player_speaks_first", true);
    app->game_settings().set("llm_retries", std::int64_t{0});
    app->game_settings().set("player_name", std::string("Tav"));
    app->conversation()->refresh_settings();
    app->handle(HotkeyEvent{"participants", true});
    app->handle(HotkeyEvent{"participants", false});
    type(name);
    key("Enter");
    for (int i = 0; i < 5; ++i) key("Enter");
    pump();
  }
};
}  // namespace

TEST_CASE("App: a checked archive is installed, selectable and active", "[archive]") {
  Env e;
  e.fs.seed(P("E:/Downloads/witcher.zip"), make_zip({{"game.json", game_json_with("the_witcher_3", "The Witcher 3")},
                                                    {"lore.txt", "The Continent."}}));
  const auto& in = e.app->inspect_import(P("E:/Downloads/witcher.zip"));
  REQUIRE(in.ok());
  REQUIRE(e.app->pending_import());
  REQUIRE(e.app->import_game(ImportChoice::Confirm).empty());
  REQUIRE(e.app->active_game() == "the_witcher_3");
  REQUIRE_FALSE(e.app->pending_import());
  const auto games = e.app->selectable_games();
  REQUIRE(std::any_of(games.begin(), games.end(), [](const auto& g) { return g.first == "the_witcher_3"; }));
  REQUIRE(e.app->active_profile().user_made);
}

TEST_CASE("App: a refused archive and a missing file give their reason", "[archive]") {
  Env e;
  REQUIRE(e.app->inspect_import(P("E:/nothing.zip")).refusal == "No such file: " + ts("E:/nothing.zip") + ".");
  e.fs.seed(P("E:/bad.zip"), "not a zip");
  REQUIRE(e.app->inspect_import(P("E:/bad.zip")).refusal == "This file is not a game profile archive (not a readable .zip).");
  REQUIRE_FALSE(e.app->import_game(ImportChoice::Confirm).empty());
}

TEST_CASE("App: export then import round trip; replacing the active game waits for the conversation", "[archive]") {
  Env e;
  REQUIRE(e.app->switch_game("bg3"));
  e.fs.seed(P("D:/ulana/user/games/bg3/prompts/main_group.txt"), "my edited group prompt");
  auto file = e.app->export_game("bg3");
  REQUIRE(file);
  REQUIRE(e.app->recent_exports().at(0) == *file);

  // A conversation in BG3: the import that would replace it is refused until it ends.
  e.start_conversation_with("Gale");
  REQUIRE(e.app->conversation()->snapshot()->running);
  REQUIRE(e.app->inspect_import(*file).ok());
  REQUIRE(e.app->pending_import()->conflict == ProfileConflict::ReplacesShipped);
  REQUIRE(e.app->import_blocked());
  REQUIRE(e.app->import_game(ImportChoice::Confirm) == "End the conversation first.");
  e.key("Escape");
  e.app->conversation()->post(engine::EndConversation{""}, true);
  e.pump();
  for (int i = 0; i < 300 && e.app->conversation()->snapshot()->summarizing; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    e.pump();
  }
  REQUIRE_FALSE(e.app->import_blocked());
  REQUIRE(e.app->import_game(ImportChoice::Confirm).empty());
  REQUIRE(e.app->active_game() == "bg3");
  REQUIRE(e.app->active_profile().replaces_shipped);
  REQUIRE(*e.fs.read_text(P("D:/ulana/user/profiles/bg3/prompts/main_group.txt")) == "my edited group prompt");

  // Remove the import: the shipped BG3 comes back, still active, the user's data kept.
  REQUIRE(e.app->remove_game("bg3").empty());
  REQUIRE(e.app->active_game() == "bg3");
  REQUIRE_FALSE(e.app->active_profile().user_made);
  REQUIRE_FALSE(e.fs.exists(P("D:/ulana/user/profiles/bg3")));
  REQUIRE(e.fs.exists(P("D:/ulana/user/games/bg3/prompts/main_group.txt")));
}

TEST_CASE("App: a dropped .zip is kept for the import window; other files are ignored", "[archive]") {
  Env e;
  e.app->file_dropped(P("E:/notes.txt"));
  REQUIRE_FALSE(e.app->take_dropped_file());
  e.app->file_dropped(P("E:/Shared/BG3.ZIP"));
  auto f = e.app->take_dropped_file();
  REQUIRE(f);
  REQUIRE(*f == P("E:/Shared/BG3.ZIP"));
  REQUIRE_FALSE(e.app->take_dropped_file());
}

TEST_CASE("App: interrupted imports are cleaned at start", "[archive]") {
  Env e;  // a leftover appears, then ULANA starts again on the same folder
  e.fs.seed(P("D:/ulana/user/temp/import_3/bg3/game.json"), "{}");
  e.app->shutdown();
  e.app.reset();
  e.app = std::make_unique<App>(AppPlatform{.fs = e.fs, .clock = e.clock, .caps = caps(), .shell = e.shell, .timer = e.timer,
                                            .tray = &e.tray, .llm = &e.llm, .post = [&](UiTask t) {
                                              std::lock_guard lock(e.mu);
                                              e.tasks.push_back(std::move(t));
                                            },
                                            .engine_threading = engine::Engine::Threading::Manual});
  REQUIRE(e.app->start(P("D:/ulana")).ok);
  REQUIRE_FALSE(e.fs.exists(P("D:/ulana/user/temp/import_3")));
}

TEST_CASE("App: the open-file dialog asks for a .zip; cancelling gives nothing", "[archive]") {
  Env e;
  REQUIRE_FALSE(e.app->pick_import_file());
  e.shell.next_pick = P("E:/Downloads/bg3.zip");
  REQUIRE(e.app->pick_import_file() == P("E:/Downloads/bg3.zip"));
  REQUIRE(e.shell.picked_patterns == std::vector<std::string>{"*.zip", "*.zip"});
}
