// Device loss and changes (edge case "device unplugged").
#include <catch2/catch_test_macros.hpp>

#include "voice_env.hpp"

using namespace ulana;
using test::VoiceEnv;

TEST_CASE("output device lost: reopened on the default with a notification, lines stop") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/user/app.ini"), "[AudioDevices]\naudio_output_device = Headphones\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->output_device_in_use() == "Headphones");
  app.voice()->play_test(*app.voice()->library().find("Astarion"), "Hello there.");
  e.run(app, 50);
  REQUIRE(app.voice()->speaking());
  e.output.device_list = {{"Speakers", true}};  // headphones unplugged
  e.output.simulate_lost();
  e.pump(app);
  REQUIRE(e.notified(app, "'Headphones' is not available; using the system default"));
  REQUIRE(app.voice()->output_device_in_use() == "Speakers");
  e.run(app, 50);
  REQUIRE_FALSE(app.voice()->speaking());
  app.shutdown();
}

TEST_CASE("changing the output device in the settings applies to the next line") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  const int opens = e.output.opens;
  REQUIRE(app.app_settings().set("audio_output_device", std::string("Headphones")));
  REQUIRE(e.output.opens == opens + 1);
  REQUIRE(app.voice()->output_device_in_use() == "Headphones");
  app.shutdown();
}

TEST_CASE("microphone lost: listening cancelled, reopened on the default") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/models/whisper/ggml-base-q5_1.bin"), "x");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  app.handle(HotkeyEvent{"talk", true});
  REQUIRE(app.voice()->mic_indicator() == MicIndicator::Recording);
  e.mic.simulate_lost();
  e.pump(app);
  REQUIRE(e.notified(app, "is not available; using the system default"));
  REQUIRE(app.voice()->mic_indicator() == MicIndicator::Off);
  REQUIRE(e.mic.is_open());
  app.shutdown();
}

TEST_CASE("headset plugged back: the output returns to it between lines") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/user/app.ini"), "[AudioDevices]\naudio_output_device = Headphones\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  e.output.device_list = {{"Speakers", true}};  // unplugged
  e.output.simulate_lost();
  e.pump(app);
  REQUIRE(app.voice()->output_device_in_use() == "Speakers");
  e.run(app, 2500);
  REQUIRE(app.voice()->output_device_in_use() == "Speakers");  // still unplugged: no reopen loop
  const int opens = e.output.opens;
  e.output.device_list = {{"Speakers", true}, {"Headphones", false}};  // plugged back
  e.run(app, 2500);
  REQUIRE(app.voice()->output_device_in_use() == "Headphones");
  REQUIRE(e.output.opens == opens + 1);
  e.run(app, 5000);
  REQUIRE(e.output.opens == opens + 1);  // settled
  app.shutdown();
}

TEST_CASE("system default output changes: followed when no device is chosen, not during a line") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->output_device_in_use() == "Speakers");
  app.voice()->play_test(*app.voice()->library().find("Astarion"), "Hello there, this line keeps playing for a while.");
  e.run(app, 50);
  REQUIRE(app.voice()->speaking());
  e.output.device_list = {{"Speakers", false}, {"Headphones", true}};
  e.run(app, 2100);
  if (app.voice()->speaking()) REQUIRE(app.voice()->output_device_in_use() == "Speakers");
  app.voice()->stop();
  e.run(app, 2500);
  REQUIRE(app.voice()->output_device_in_use() == "Headphones");
  app.shutdown();
}

TEST_CASE("several lost signals in a row make one reopen") {
  VoiceEnv e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  const int opens = e.output.opens;
  e.output.simulate_lost();
  e.output.simulate_lost();
  e.output.simulate_lost();
  e.pump(app);
  REQUIRE(e.output.opens == opens + 1);
  app.shutdown();
}

TEST_CASE("microphone unplugged then plugged back: reopened without a restart") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/models/whisper/ggml-small-q5_1.bin"), "x");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->mic_available());
  e.mic.device_list.clear();
  e.mic.open_error = AudioError{AudioError::Code::NoDevice, "no microphone found"};
  e.mic.simulate_lost();
  e.pump(app);
  REQUIRE_FALSE(app.voice()->mic_available());
  e.run(app, 2500);
  REQUIRE_FALSE(app.voice()->mic_available());
  e.mic.device_list = {{"Microphone", true}};
  e.mic.open_error.reset();
  e.run(app, 2500);
  REQUIRE(app.voice()->mic_available());
  REQUIRE(e.mic.is_open());
  app.shutdown();
}

TEST_CASE("microphone hidden by the Windows privacy settings: said as such, back by itself once allowed") {
  VoiceEnv e;
  e.fs.seed(P("D:/ulana/models/whisper/ggml-small-q5_1.bin"), "x");
  e.mic.device_list.clear();  // Windows hides every capture device
  e.mic.open_error = AudioError{AudioError::Code::NoDevice, "no microphone found"};
  e.shell.privacy_blocked = true;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  e.pump(app);
  REQUIRE(app.voice()->mic_blocked());
  REQUIRE(e.notified(app, "Microphone access is blocked in the Windows privacy settings"));
  REQUIRE_FALSE(e.notified(app, "No microphone found"));
  // Allowed again in Windows: the microphone reappears and is reopened without a restart.
  e.shell.privacy_blocked = false;
  e.mic.device_list = {{"Microphone", true}};
  e.mic.open_error.reset();
  e.run(app, 2500);
  REQUIRE(app.voice()->mic_available());
  REQUIRE_FALSE(app.voice()->mic_blocked());
  REQUIRE(e.notified(app, "Microphone available"));
  app.shutdown();
}
