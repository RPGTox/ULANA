// Typed and recognised lines -> notification + log; with voice_player_input on they are spoken
// with the player voice (VoiceLine.kind = player).
#include <catch2/catch_test_macros.hpp>

#include "core/input/notify_text_sink.hpp"
#include "core/llm/fake_llm.hpp"
#include "voice_env.hpp"

using namespace ulana;
using test::VoiceEnv;

TEST_CASE("NotifyTextSink notifies and hands the line to the voice hook") {
  std::vector<Notification> notes;
  std::vector<std::string> spoken;
  NotifyTextSink sink([&](Notification n) { notes.push_back(n); });
  sink.on_player_line("Hello");
  REQUIRE(notes.size() == 1);
  REQUIRE(notes[0].text == "You: Hello");
  sink.set_voice([&](const std::string& t) { spoken.push_back(t); });
  sink.on_player_line("Again");
  REQUIRE(spoken == std::vector<std::string>{"Again"});
  sink.on_event_text("A dragon lands");
  REQUIRE(spoken.size() == 1);  // events are not the player's line
}

TEST_CASE("voice my own lines: on by default, off = not spoken, on = the player voice") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.game_settings().get_bool("voice_player_input"));
  REQUIRE(app.game_settings().set("voice_player_input", false));
  // Off: a typed line is only a notification.
  app.handle(HotkeyEvent{"speak", true});
  e.clock.advance(std::chrono::milliseconds(300));
  app.tick();
  app.handle(CharEvent{"Hi"});
  app.handle(KeyEvent{"Enter"});
  e.run(app, 20);
  REQUIRE(e.notified(app, "You: Hi"));
  REQUIRE(e.engines.at("pocket")->synths == 0);
  // On, with a player voice: spoken with that voice.
  REQUIRE(app.game_settings().set("voice_player_input", true));
  REQUIRE(app.game_settings().set("player_voice", std::string("Astarion")));
  app.handle(HotkeyEvent{"speak", true});
  e.clock.advance(std::chrono::milliseconds(300));
  app.tick();
  app.handle(CharEvent{"Let us go."});
  app.handle(KeyEvent{"Enter"});
  e.run(app, 30);
  REQUIRE(e.engines.at("pocket")->synths == 1);
  REQUIRE(e.engines.at("pocket")->last_text == "Let us go.");
  REQUIRE(app.voice()->speaking());
  app.shutdown();
}

TEST_CASE("voice my own lines: no player voice set, the player's voice is chosen like an NPC's") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/games/generic/characters.csv"), "name,race,gender,voice,bio\nTav,Human,Male,Astarion,An adventurer\n");
  e.fs.seed(P("D:/ulana/user/games/generic/voices/Wyll.wav"), std::string("clip-Wyll"));
  llm::FakeLlm llm;  // the conversation engine takes the typed lines, as in the app
  App app({.fs = e.fs, .clock = e.clock, .caps = test::voice_caps(), .shell = e.shell, .timer = e.timer, .tray = &e.tray,
           .settings_window = &e.window, .windows = &e.ws, .voice = &e.voice, .llm = &llm,
           .engine_threading = engine::Engine::Threading::Manual});
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.game_settings().get_string("player_voice").empty());
  const auto say = [&](const char* text) {
    app.handle(HotkeyEvent{"speak", true});
    e.clock.advance(std::chrono::milliseconds(300));
    app.tick();
    app.handle(CharEvent{text});
    app.handle(KeyEvent{"Enter"});
    e.run(app, 30);
  };
  // The characters list's voice column for the player.
  REQUIRE(app.game_settings().set("player_name", std::string("Tav")));
  say("Let us go.");
  REQUIRE(e.engines.at("pocket")->last_text == "Let us go.");
  REQUIRE(e.engines.at("pocket")->last_voice == "Astarion");
  // Not in the list: a clip named like the character, as for an NPC.
  REQUIRE(app.game_settings().set("player_name", std::string("Wyll")));
  say("Onward.");
  REQUIRE(e.engines.at("pocket")->last_text == "Onward.");
  REQUIRE(e.engines.at("pocket")->last_voice == "Wyll");
  app.shutdown();
}
