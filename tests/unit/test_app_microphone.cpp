// Microphone wiring through the App: two keys (Talk = microphone, Speak = text box), tray mic toggle,
// recognised lines delivered like typed ones, mic errors (edge cases).
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "voice_env.hpp"

using namespace ulana;
using test::VoiceEnv;
using namespace std::chrono_literals;

namespace {
void seed_whisper(VoiceEnv& e) {
  e.fs.seed(P("D:/ulana/models/whisper/ggml-small-q5_1.bin"), "x");
  e.fs.seed(P("D:/ulana/models/whisper/ggml-base-q5_1.bin"), "x");
}
std::vector<float> voice(double seconds) {
  std::vector<float> v(static_cast<std::size_t>(seconds * 16000));
  for (std::size_t i = 0; i < v.size(); ++i) v[i] = 0.2f * static_cast<float>(std::sin(static_cast<double>(i) * 0.12));
  return v;
}
// Feeds the mic in 20 ms chunks while time passes.
void talk(VoiceEnv& e, App& app, double seconds, bool loud = true) {
  for (int i = 0; i < static_cast<int>(seconds * 50); ++i) {
    e.mic.feed(loud ? voice(0.02) : std::vector<float>(320, 0.0f));
    e.clock.advance(20ms);
    e.output.pull(e.output.sample_rate() / 50);
    app.tick();
    e.pump(app);
  }
}
}  // namespace

TEST_CASE("push-to-talk on the Talk key: the recognised line goes where a typed line goes") {
  VoiceEnv e;
  seed_whisper(e);
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(e.mic.is_open());
  REQUIRE(app.voice()->stt_loaded());
  REQUIRE(e.stt->last_options.language == "en");  // stt_language = game
  // Default: small on the graphics card (the CPU when there is none), never base.
  REQUIRE(e.stt->last_options.model.filename() == P("ggml-small-q5_1.bin"));
  REQUIRE(e.stt->last_options.use_gpu);
  e.stt->script("Where is the inn?");
  app.handle(HotkeyEvent{"talk", true});
  REQUIRE(app.voice()->mic_indicator() == MicIndicator::Recording);
  REQUIRE(app.build_overlay_model().mic_indicator == "Recording");
  talk(e, app, 1.0);
  app.handle(HotkeyEvent{"talk", false});
  talk(e, app, 0.4, false);
  REQUIRE(e.notified(app, "You: Where is the inn?"));
  REQUIRE(app.voice()->heard().size() == 1);
  REQUIRE(app.voice()->mic_indicator() == MicIndicator::Off);
  REQUIRE_FALSE(app.textbox().is_open());  // Talk never opens the text box
  app.shutdown();
}

TEST_CASE("Speak opens the text box in every input mode") {
  for (const char* mode : {"push_to_talk", "open_mic"}) {
    INFO(mode);
    VoiceEnv e;
    seed_whisper(e);
    App app = e.make();
    REQUIRE(app.start(P("D:/ulana")).ok);
    REQUIRE(app.game_settings().set("stt_input_mode", std::string(mode)));
    e.pump(app);
    app.handle(HotkeyEvent{"speak", true});
    REQUIRE(app.textbox().is_open());
    app.shutdown();
  }
}

TEST_CASE("Speak during push-to-talk cancels the recording and opens the text box") {
  VoiceEnv e;
  seed_whisper(e);
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  e.stt->script("must not appear");
  app.handle(HotkeyEvent{"talk", true});
  talk(e, app, 0.6);
  app.handle(HotkeyEvent{"speak", true});
  REQUIRE(app.textbox().is_open());
  REQUIRE(app.voice()->mic_indicator() == MicIndicator::Off);
  app.handle(HotkeyEvent{"talk", false});
  talk(e, app, 0.5, false);
  REQUIRE_FALSE(e.notified(app, "must not appear"));
  app.shutdown();
}

TEST_CASE("Speech input off: Talk says the microphone is off and the mic is never opened") {
  VoiceEnv e;
  seed_whisper(e);
  e.fs.seed(P("D:/ulana/user/games/generic/config.ini"), "[STT]\nstt_enabled = false\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE_FALSE(e.mic.is_open());
  REQUIRE_FALSE(e.stt);  // speech recognition never loaded in type only
  app.handle(HotkeyEvent{"talk", true});
  REQUIRE(e.notified(app, "Microphone is off"));
  app.shutdown();
}

TEST_CASE("tray Mic on/off toggles the microphone (app.ini)") {
  VoiceEnv e;
  seed_whisper(e);
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(e.tray.menu.mic_available);
  REQUIRE(e.tray.menu.mic_on);
  app.handle(TrayCommand{TrayCommand::Kind::ToggleMic});
  REQUIRE_FALSE(e.mic.is_open());
  REQUIRE_FALSE(app.app_settings().get_bool("mic_enabled"));
  REQUIRE_FALSE(e.tray.menu.mic_on);
  app.handle(HotkeyEvent{"talk", true});
  REQUIRE(e.notified(app, "Microphone is off"));
  app.handle(TrayCommand{TrayCommand::Kind::ToggleMic});
  REQUIRE(e.mic.is_open());
  app.shutdown();
}

TEST_CASE("open mic: Talk mutes; the text box pauses listening") {
  VoiceEnv e;
  seed_whisper(e);
  e.fs.seed(P("D:/ulana/user/games/generic/config.ini"), "[STT]\nstt_input_mode = open_mic\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->mic_indicator() == MicIndicator::Listening);
  app.handle(HotkeyEvent{"talk", true});
  app.handle(HotkeyEvent{"talk", false});
  REQUIRE(app.voice()->mic_indicator() == MicIndicator::Muted);
  app.handle(HotkeyEvent{"talk", true});
  REQUIRE(app.voice()->mic_indicator() == MicIndicator::Listening);
  app.handle(HotkeyEvent{"speak", true});
  REQUIRE(app.voice()->mic_session().state() == MicSession::State::Paused);
  app.shutdown();
}

TEST_CASE("microphone access denied: notification, typing still works, tray says no microphone") {
  VoiceEnv e;
  seed_whisper(e);
  e.mic.open_error = AudioError{AudioError::Code::PermissionDenied, "access denied"};
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(e.notified(app, "Microphone access is blocked in the Windows privacy settings"));
  REQUIRE(app.voice()->mic_blocked());
  REQUIRE_FALSE(e.tray.menu.mic_available);
  app.voice()->open_mic_privacy();
  REQUIRE(e.shell.privacy_opened == 1);
  app.handle(HotkeyEvent{"speak", true});
  REQUIRE(app.textbox().is_open());
  app.shutdown();
}

TEST_CASE("missing recognition model: one notification naming the file") {
  VoiceEnv e;  // no whisper files
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(e.notified(app, "models/whisper/ggml-small-q5_1.bin"));
  app.shutdown();
}

TEST_CASE("Speech input switched off while running: mic closed and kept closed; on again: reopened") {
  VoiceEnv e;
  seed_whisper(e);
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(e.mic.is_open());
  REQUIRE(app.game_settings().set("stt_enabled", false));
  e.pump(app);
  REQUIRE_FALSE(e.mic.is_open());
  e.run(app, 5000);  // the device watcher must not reopen it
  REQUIRE_FALSE(e.mic.is_open());
  app.handle(HotkeyEvent{"speak", true});
  REQUIRE(app.textbox().is_open());  // typing still works
  app.handle(HotkeyEvent{"talk", true});
  REQUIRE(e.notified(app, "Microphone is off"));
  REQUIRE(app.game_settings().set("stt_enabled", true));
  e.pump(app);
  REQUIRE(e.mic.is_open());
  app.shutdown();
}

TEST_CASE("the setting names a Whisper model that is not installed: the installed one is used, no error") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/models/whisper/ggml-small-q5_1.bin"), "x");  // only "small" downloaded
  e.fs.seed(P("D:/ulana/user/games/generic/config.ini"), "[STT]\nstt_model = base-q5_1\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(e.stt);
  REQUIRE(e.stt->last_options.model.filename() == P("ggml-small-q5_1.bin"));
  for (const auto& n : app.notifications().history()) REQUIRE(n.severity != Severity::error);
  app.shutdown();
}

TEST_CASE("no Whisper model at all: one error, speech recognition is not loaded") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE_FALSE(e.stt);
  int n = 0;
  for (const auto& x : app.notifications().history()) n += x.text.find("No speech recognition model") != std::string::npos;
  REQUIRE(n == 1);
  app.shutdown();
}
