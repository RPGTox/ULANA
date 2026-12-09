// Engine switching and the Qwen3-TTS -> PocketTTS.cpp fallback through the App.
#include <catch2/catch_test_macros.hpp>

#include "voice_env.hpp"

using namespace ulana;
using test::VoiceEnv;

namespace {
void seed_qwen(VoiceEnv& e) {
  for (const char* f : {"qwen3-tts-base-0.6b-q8_0.gguf", "qwen3-tts-tokenizer-f16.gguf", "qwen3-tts-voicedesign-1.7b-q8_0.gguf"})
    e.fs.seed(P("D:/ulana/models/qwen3_tts/") / f, "x");
}
int count(VoiceEnv& e, App& app, std::string_view text) {
  int n = 0;
  for (const auto& x : app.notifications().history()) n += x.text.find(text) != std::string::npos ? 1 : 0;
  (void)e;
  return n;
}
}  // namespace

TEST_CASE("switching the engine reloads it without a restart; voice names stay") {
  VoiceEnv e;
  seed_qwen(e);
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->engine_state().engine_id == "pocket");
  REQUIRE(app.game_settings().set("tts_engine", std::string("qwen3")));
  e.run(app, 800);
  REQUIRE(app.voice()->engine_state().status == EngineStatus::Ready);
  REQUIRE(app.voice()->engine_state().engine_id == "qwen3");
  REQUIRE(to_utf8(e.engines.at("qwen3")->last_options.model_dir) == ts("D:/ulana/models/qwen3_tts"));
  app.voice()->play_test(*app.voice()->library().find("Astarion"), "Hello.");
  e.run(app, 50);
  REQUIRE(e.engines.at("qwen3")->synths == 1);
  REQUIRE(app.game_settings().set("tts_engine", std::string("pocket")));
  e.run(app, 800);
  REQUIRE(app.voice()->engine_state().engine_id == "pocket");
  app.shutdown();
}

TEST_CASE("Qwen3-TTS cannot start: PocketTTS.cpp for the session, one notification") {
  for (auto code : {TtsError::Code::NoDevice, TtsError::Code::ModelMissing, TtsError::Code::OutOfMemory}) {
    VoiceEnv e;
    seed_qwen(e);
    e.qwen_load_error = TtsError{code, "scripted"};
    e.fs.seed(P("D:/ulana/user/games/generic/config.ini"), "[TTS]\ntts_engine = qwen3\n");
    App app = e.make();
    REQUIRE(app.start(P("D:/ulana")).ok);
    e.pump(app);
    const auto& st = app.voice()->engine_state();
    REQUIRE(st.status == EngineStatus::Ready);
    REQUIRE(st.engine_id == "pocket");
    REQUIRE(st.fallback);
    REQUIRE(count(e, app, "Qwen3-TTS could not start") == 1);
    REQUIRE(app.voice()->engine_label().find("using PocketTTS.cpp") != std::string::npos);
    app.voice()->play_test(*app.voice()->library().find("Astarion"), "Still a voice.");
    e.run(app, 50);
    REQUIRE(e.engines.at("pocket")->synths == 1);
    app.shutdown();
  }
}

TEST_CASE("Qwen3-TTS failing mid-session: the line is spoken by PocketTTS.cpp and the session switches") {
  VoiceEnv e;
  seed_qwen(e);
  e.fs.seed(P("D:/ulana/user/games/generic/config.ini"), "[TTS]\ntts_engine = qwen3\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->engine_state().engine_id == "qwen3");
  e.engines.at("qwen3")->synth_error = TtsError{TtsError::Code::OutOfMemory, "vram"};
  app.voice()->play_test(*app.voice()->library().find("Astarion"), "Out of memory soon.");
  e.run(app, 50);
  REQUIRE(e.engines.at("pocket")->synths == 1);
  REQUIRE(app.voice()->engine_state().engine_id == "pocket");
  REQUIRE(count(e, app, "Qwen3-TTS stopped working") == 1);
  app.shutdown();
}

TEST_CASE("Japanese: Qwen3-TTS speaks it, PocketTTS.cpp speaks English with a notice") {
  VoiceEnv e;
  seed_qwen(e);
  e.fs.seed(P("D:/ulana/user/games/generic/config.ini"), "[Game]\nlanguage = ja\n[TTS]\ntts_engine = qwen3\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(e.engines.at("qwen3")->last_options.language == "ja");
  REQUIRE(app.game_settings().set("tts_engine", std::string("pocket")));
  e.run(app, 800);
  REQUIRE(e.engines.at("pocket")->last_options.language == "en");
  REQUIRE(count(e, app, "Japanese is not available for voices; speaking English") >= 1);
  app.shutdown();
}

TEST_CASE("Voice output off: the engine is freed, nothing is spoken; on again: it loads") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->engine_state().status == EngineStatus::Ready);
  REQUIRE(app.game_settings().set("tts_enabled", false));
  e.run(app, 800);
  REQUIRE(app.voice()->engine_state().status == EngineStatus::Unloaded);
  CharacterVoiceFacts f;
  f.name = "Astarion";
  REQUIRE(app.voice()->speak_line(f, "Silent.").empty());  // the line is shown as text only
  app.voice()->play_test(*app.voice()->library().find("Astarion"), "Silent too.");
  e.run(app, 50);
  REQUIRE(count(e, app, "Voice output is off") == 1);
  REQUIRE(app.game_settings().set("tts_enabled", true));
  e.run(app, 800);
  REQUIRE(app.voice()->engine_state().status == EngineStatus::Ready);
  app.shutdown();
}
