// Edge cases not covered elsewhere; each gives a notification + log line and the client
// keeps running. (Covered elsewhere: device unplugged test_audio_devices, missing models
// test_app_voice_output / test_app_microphone, accented names test_voice_library, long/empty text test_text_splitter,
// copied cache test_voice_cache_key + engine test, one missing voice for two characters
// test_voice_design_service, short push-to-talk test_mic_session, Talk while typing
// test_hotkey_router_talk, CPU-bound threads test_tts_service, Qwen OOM test_tts_fallback, read-only
// cache test_tts_service, language without Kokoro preset test_blend_chooser.)
#include <catch2/catch_test_macros.hpp>

#include "core/audio/wav.hpp"
#include "voice_env.hpp"

using namespace ulana;
using test::VoiceEnv;

TEST_CASE("no microphone at all: notification, the mic stays off, typing works") {
  VoiceEnv e;
  e.mic.open_error = AudioError{AudioError::Code::NoDevice, "no capture device"};
  e.mic.device_list.clear();
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(e.notified(app, "No microphone found. Connect one, or allow microphone access in the Windows privacy settings. Typing still works."));
  REQUIRE_FALSE(app.voice()->mic_available());
  REQUIRE_FALSE(e.tray.menu.mic_available);
  app.handle(HotkeyEvent{"talk", true});
  REQUIRE(e.notified(app, "Microphone is off"));
  app.handle(HotkeyEvent{"speak", true});
  REQUIRE(app.textbox().is_open());
  app.shutdown();
}

TEST_CASE("a voice clip shorter than 1.5 s is refused, naming it; the default voice speaks instead") {
  VoiceEnv e;
  AudioBuffer short_clip;
  short_clip.samples.assign(24000, 0.2f);  // 1 s
  e.fs.seed(P("D:/ulana/user/games/generic/voices/Tiny.wav"), encode_wav_pcm16(short_clip));
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  app.voice()->play_test(*app.voice()->library().find("Tiny"), "Hello there.");
  e.run(app, 50);
  REQUIRE(e.notified(app, "Voice 'Tiny' could not be used"));
  REQUIRE(e.engines.at("pocket")->synths == 1);  // spoken with the default voice
  REQUIRE(app.voice()->speaking());
  app.shutdown();
}

TEST_CASE("a voice clip of a normal length is accepted") {
  VoiceEnv e;
  AudioBuffer clip;
  clip.samples.assign(24000 * 5, 0.2f);
  e.fs.seed(P("D:/ulana/user/games/generic/voices/Fine.wav"), encode_wav_pcm16(clip));
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  app.voice()->play_test(*app.voice()->library().find("Fine"), "Hello there.");
  e.run(app, 50);
  REQUIRE_FALSE(e.notified(app, "could not be used"));
  app.shutdown();
}
