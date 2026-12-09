// TalkKeyController, the behaviour table for each InputMode value.
#include <catch2/catch_test_macros.hpp>

#include "core/stt/talk_key_controller.hpp"

using namespace ulana;
using C = TalkCommand;

namespace {
std::vector<C> key(const char* action, bool down, InputMode mode, bool mic_on = true, bool recording = false) {
  return TalkKeyController::on_hotkey(action, down, TalkContext{mode, mic_on, recording});
}
}  // namespace

TEST_CASE("push_to_talk: Talk press starts, release stops") {
  REQUIRE(key("talk", true, InputMode::PushToTalk) == std::vector<C>{C::StartRecording});
  REQUIRE(key("talk", false, InputMode::PushToTalk, true, true) == std::vector<C>{C::StopRecording});
  REQUIRE(key("talk", true, InputMode::PushToTalk, true, true).empty());  // already recording
  REQUIRE(key("talk", false, InputMode::PushToTalk, true, false).empty());
}

TEST_CASE("open_mic: Talk press mutes / unmutes") {
  REQUIRE(key("talk", true, InputMode::OpenMic) == std::vector<C>{C::ToggleMute});
  REQUIRE(key("talk", false, InputMode::OpenMic).empty());
}

TEST_CASE("type_only or mic off: Talk only says the microphone is off") {
  REQUIRE(key("talk", true, InputMode::TypeOnly) == std::vector<C>{C::NoticeMicOff});
  REQUIRE(key("talk", true, InputMode::PushToTalk, /*mic_on=*/false) == std::vector<C>{C::NoticeMicOff});
  REQUIRE(key("talk", true, InputMode::OpenMic, /*mic_on=*/false) == std::vector<C>{C::NoticeMicOff});
}

TEST_CASE("Speak opens the text box in every mode; during push-to-talk it cancels the recording") {
  for (auto mode : {InputMode::PushToTalk, InputMode::OpenMic, InputMode::TypeOnly}) {
    REQUIRE(key("speak", true, mode).empty());  // nothing for the mic: the App opens the box
  }
  REQUIRE(key("speak", true, InputMode::PushToTalk, true, true) == std::vector<C>{C::CancelRecording});
  REQUIRE(key("npc_speak_again", true, InputMode::PushToTalk, true, true).empty());
}

TEST_CASE("input mode setting values") {
  REQUIRE(parse_input_mode("push_to_talk") == InputMode::PushToTalk);
  REQUIRE(parse_input_mode("open_mic") == InputMode::OpenMic);
  REQUIRE(parse_input_mode("type_only") == InputMode::TypeOnly);
  REQUIRE(parse_input_mode("bogus") == InputMode::PushToTalk);
}
