// Voice wiring through the App: the engine loads for
// the game's language, the voice tester speaks, volumes and devices follow the settings.
#include <catch2/catch_test_macros.hpp>

#include "voice_env.hpp"

using namespace ulana;
using test::VoiceEnv;

TEST_CASE("the default engine loads for the game's language at start") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->engine_state().status == EngineStatus::Ready);
  REQUIRE(app.voice()->engine_state().engine_id == "pocket");
  auto* pocket = e.engines.at("pocket");
  REQUIRE(to_utf8(pocket->last_options.model_dir) == ts("D:/ulana/models/pocket_tts/english"));
  REQUIRE(pocket->last_options.threads == 8);  // no game window: half of 16 cores
  REQUIRE(app.voice()->library().size() == 4);
  REQUIRE(e.output.is_open());
  app.shutdown();
}

TEST_CASE("automatic voice threads follow the game window, never cutting a line") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/games/generic/game.json"),
            R"({"format":1,"id":"generic","display_name":"Generic","language":"en","window":{"windows":{"exe":["game.exe"]}},)"
            R"("voices":{"defaults":{"male":"MaleDefault","female":"FemaleDefault","narrator":"Narrator"}}})");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);  // ULANA starts before the game
  e.pump(app);
  REQUIRE(e.engines.at("pocket")->last_options.threads == 8);
  // A test line is playing when the game window appears: the reload waits for it.
  app.voice()->play_test(*app.voice()->library().find("Astarion"), "Hello there, darling.");
  e.run(app, 50);
  REQUIRE(app.voice()->speaking());
  e.ws.add(1, 10, "game.exe", "Game", {0, 0, 1600, 900});
  e.ws.fg = 1;
  e.clock.advance(std::chrono::milliseconds(2100));
  app.tick();  // the 2 s poll attaches; the line has not played on
  e.pump(app);
  app.tick();
  REQUIRE(app.voice()->speaking());
  REQUIRE(e.engines.at("pocket")->last_options.threads == 8);
  app.voice()->stop();
  e.run(app, 50);
  REQUIRE(e.engines.at("pocket")->last_options.threads == 2);  // the game keeps its frame rate
  // The game closes: half the cores again.
  e.ws.remove(1);
  e.ws.fg = 0;
  app.handle(WindowEvent{WindowEvent::Kind::Destroyed, 1});
  e.run(app, 50);
  REQUIRE(e.engines.at("pocket")->last_options.threads == 8);
  app.shutdown();
}

TEST_CASE("the voice tester speaks a line through the mixer") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  const VoiceRef* v = app.voice()->library().find("Astarion");
  REQUIRE(v);
  app.voice()->play_test(*v, "Hello there, darling.");
  e.run(app, 50);
  REQUIRE_FALSE(app.voice()->last_test().pending);
  REQUIRE(app.voice()->last_test().prepared_now);
  REQUIRE(app.voice()->speaking());
  REQUIRE(app.voice()->mixer().playing() == 1);
  app.voice()->stop();
  e.run(app, 50);
  REQUIRE_FALSE(app.voice()->speaking());
  app.shutdown();
}

TEST_CASE("changing the game language reloads the engine after a short debounce") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.game_settings().set("language", std::string("fr")));
  e.run(app, 100);
  REQUIRE(e.engines.at("pocket")->last_options.language == "en");  // not yet
  e.run(app, 700);
  REQUIRE(e.engines.at("pocket")->last_options.language == "fr");
  REQUIRE(to_utf8(e.engines.at("pocket")->last_options.model_dir) == ts("D:/ulana/models/pocket_tts/french"));
  app.shutdown();
}

TEST_CASE("missing models for the language: one notification naming the folder, the client keeps running") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.game_settings().set("language", std::string("de")));
  e.run(app, 800);
  REQUIRE(e.notified(app, "Voices for German are not installed (models/pocket_tts/german)"));
  app.shutdown();
}

TEST_CASE("an unknown output device falls back to the default with a notification") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/user/app.ini"), "[AudioDevices]\naudio_output_device = Old USB Headset\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(e.notified(app, "'Old USB Headset' is not available; using the system default"));
  REQUIRE(app.voice()->output_device_in_use() == "Speakers");
  REQUIRE(app.device_choices("audio_output_device") == std::vector<std::string>{"Speakers", "Headphones"});
  app.shutdown();
}

TEST_CASE("Voice setting choices come from the voice library") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  const auto names = app.voice_choices();
  REQUIRE(std::find(names.begin(), names.end(), "Narrator") != names.end());
  app.shutdown();
}

TEST_CASE("voice precision: fp32 by default, int8 on request (engine reloaded)") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(e.engines.at("pocket")->last_options.precision == "fp32");
  REQUIRE(app.game_settings().set("tts_precision", std::string("int8")));
  e.run(app, 800);
  REQUIRE(e.engines.at("pocket")->last_options.precision == "int8");
  app.shutdown();
}

TEST_CASE("voices of the language missing: one notice, not one per failure or per line") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.game_settings().set("language", std::string("de")));
  e.run(app, 800);
  REQUIRE(e.notified(app, "Voices for German are not installed"));
  REQUIRE_FALSE(e.notified(app, "Voices could not start"));
  const VoiceRef* v = app.voice()->library().find("Astarion");
  REQUIRE(v);
  for (int i = 0; i < 3; ++i) {
    app.voice()->play_test(*v, "Guten Tag.");
    e.run(app, 100);
  }
  int line_notices = 0;
  for (const auto& n : app.notifications().history())
    if (n.text.find("could not be spoken") != std::string::npos) ++line_notices;
  REQUIRE(line_notices <= 1);
  app.shutdown();
}
