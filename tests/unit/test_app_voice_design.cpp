// Voice design through the App: a named voice without a clip is designed once, the
// line waits for it, every character naming it shares it, also after a restart; regenerate.
#include <catch2/catch_test_macros.hpp>

#include "voice_env.hpp"

using namespace ulana;
using test::VoiceEnv;

TEST_CASE("a missing named voice is designed, the first line waits for it, then it is reused") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  CharacterVoiceFacts laezel{.name = "Lae'zel", .race = "Githyanki", .gender = Gender::Female, .voice_model = "FemaleGithHarsh"};
  // While the design runs, the status line says so and nothing is synthesised for her.
  auto c = app.voice()->speak_as(laezel, "Tsk'va. Keep up.");
  REQUIRE(c.step == VoiceChoiceStep::Designed);
  REQUIRE(app.voice()->status_text().find("Preparing Lae'zel's voice") != std::string::npos);
  REQUIRE(e.engines.at("pocket")->synths == 0);
  e.run(app, 50);
  REQUIRE(e.fs.exists(P("D:/ulana/user/games/generic/voices/designed/FemaleGithHarsh.wav")));
  REQUIRE(e.fs.exists(P("D:/ulana/user/games/generic/voices/designed/FemaleGithHarsh.json")));
  REQUIRE(e.engines.at("pocket")->synths == 1);
  REQUIRE(app.voice()->library().find("FemaleGithHarsh")->source == VoiceSource::Designed);
  // Another character naming the same voice: no new design.
  auto again = app.voice()->speak_as({.name = "Gith guard", .voice_model = "FemaleGithHarsh"}, "Halt.");
  REQUIRE(again.step == VoiceChoiceStep::Named);
  app.shutdown();
}

TEST_CASE("a designed voice is found after a restart (same files)") {
  VoiceEnv e;
  {
    App app = e.make();
    REQUIRE(app.start(P("D:/ulana")).ok);
    e.pump(app);
    app.voice()->speak_as({.name = "Orc", .voice_hint = "MaleOrcBrute"}, "Grr.");
    e.run(app, 50);
    app.shutdown();
  }
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->choose({.name = "Another orc", .voice_hint = "MaleOrcBrute"}).step == VoiceChoiceStep::Hint);
  app.shutdown();
}

TEST_CASE("design failing or off: the next steps choose the voice, with a notice") {
  VoiceEnv e;
  e.design_error = TtsError{TtsError::Code::Internal, "boom"};
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  app.voice()->speak_as({.name = "Astarion", .voice_model = "MaleVampireSly"}, "Hello, darling.");
  e.run(app, 50);
  REQUIRE(e.notified(app, "Could not design voice 'MaleVampireSly'"));
  REQUIRE(e.engines.at("pocket")->synths == 1);  // spoken with the default voice
  REQUIRE(app.game_settings().set("voice_design_enabled", false));
  REQUIRE(app.voice()->choose({.name = "Astarion", .voice_model = "MaleVampireSly"}).step == VoiceChoiceStep::CharacterName);
  app.shutdown();
}

TEST_CASE("pre-generate designs the profile's missing voices; regenerate + keep") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/games/generic/game.json"),
            R"({"format":1,"id":"generic","display_name":"Generic","language":"en",)"
            R"("voices":{"defaults":{"male":"MaleDefault","female":"FemaleDefault","narrator":"Narrator"},)"
            R"("fallbacks":[{"race":"Nord","gender":"male","voice":"MaleNord"},{"gender":"female","voice":"FemaleDefault"}]}})");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->missing_voice_names() == std::vector<std::string>{"MaleNord"});
  app.voice()->pregenerate_missing();
  e.run(app, 50);
  REQUIRE_FALSE(app.voice()->pregenerate_progress().running);
  REQUIRE(app.voice()->library().find("MaleNord"));
  app.voice()->regenerate("MaleNord");
  e.run(app, 50);
  REQUIRE(app.voice()->has_candidate("MaleNord"));
  app.voice()->keep_candidate("MaleNord");
  REQUIRE(e.fs.exists(P("D:/ulana/user/games/generic/voices/designed/.previous/MaleNord.wav")));
  REQUIRE_FALSE(app.voice()->has_candidate("MaleNord"));
  app.shutdown();
}

// Profiles ship no voices; with the designer installed the voices the profile names
// are designed in the background when the game becomes active; without one, one plain notice per session.
namespace {
const char* kNordProfile =
    R"({"format":1,"id":"generic","display_name":"Generic","language":"en",)"
    R"("voices":{"defaults":{"male":"MaleDefault","female":"FemaleDefault","narrator":"Narrator"},)"
    R"("fallbacks":[{"race":"Nord","gender":"male","voice":"MaleNord"}]}})";
void install_kokoro(VoiceEnv& e) {
  e.fs.seed(P("D:/ulana/models/kokoro/onnx/model_quantized.onnx"), "x");
  e.fs.seed(P("D:/ulana/models/kokoro/config.json"), "{}");
  e.fs.seed(P("D:/ulana/models/kokoro/tokenizer.json"), "{}");
  e.fs.seed(P("D:/ulana/models/kokoro/voices/af_bella.bin"), "x");
}
}  // namespace

TEST_CASE("the profile's missing voices are designed in the background when the designer is installed", "[voices]") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/games/generic/game.json"), kNordProfile);
  install_kokoro(e);
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.run(app, 50);
  REQUIRE(app.voice()->library().find("MaleNord"));
  REQUIRE(app.voice()->library().find("MaleNord")->source == VoiceSource::Designed);
  REQUIRE(e.fs.exists(P("D:/ulana/user/games/generic/voices/designed/MaleNord.wav")));
  REQUIRE(app.voice()->missing_voice_names().empty());
  app.shutdown();
}

TEST_CASE("no designer installed: nothing designed ahead of time", "[voices]") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/games/generic/game.json"), kNordProfile);
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.run(app, 50);
  REQUIRE_FALSE(app.voice()->library().find("MaleNord"));
  REQUIRE(e.designers == 0);
  app.shutdown();
}

TEST_CASE("no voice at all and design off: the line is text only, one notice per session", "[voices]") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/games/generic/game.json"),
            R"({"format":1,"id":"generic","display_name":"Generic","language":"en",)"
            R"("voices":{"defaults":{"male":"NoMale","female":"NoFemale","narrator":"NoNarrator"}}})");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.game_settings().set("voice_design_enabled", false));
  REQUIRE(app.voice()->speak_line({.name = "Ulfric", .gender = Gender::Male}, "Hello.", std::nullopt).empty());
  REQUIRE(app.voice()->speak_line({.name = "Lydia", .gender = Gender::Female}, "Hi.", std::nullopt).empty());
  int notices = 0;
  for (const auto& n : app.notifications().history())
    if (n.text.find("No voice for") != std::string::npos) ++notices;
  REQUIRE(notices == 1);
  REQUIRE(e.notified(app, "No voice for Ulfric: install the voice design model (TTS tab), turn on voice design, or put your "
                          "own clip in user/games/generic/voices."));
  app.shutdown();
}
