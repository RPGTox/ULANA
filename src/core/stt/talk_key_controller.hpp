// TalkKeyController (two keys: Speak = text box, Talk = microphone). Pure mapping from the framework keys to microphone commands.
//   push_to_talk: Talk press = start recording, release = stop and recognise
//   open_mic:     Talk press = mute / unmute
//   type_only, or mic off in the tray: Talk press = notice "Microphone is off"
//   Speak while push-to-talk records: the recording is cancelled (the App opens the text box)
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ulana {

// Input mode (setting stt_input_mode).
enum class InputMode { PushToTalk, OpenMic, TypeOnly };
InputMode parse_input_mode(std::string_view s);

struct TalkContext {
  InputMode mode = InputMode::PushToTalk;
  bool mic_on = true;            // mic_enabled and a microphone is open
  bool recording = false;        // push-to-talk is recording
};

enum class TalkCommand { StartRecording, StopRecording, CancelRecording, ToggleMute, NoticeMicOff };

class TalkKeyController {
 public:
  static std::vector<TalkCommand> on_hotkey(std::string_view action, bool down, const TalkContext& ctx);
};

}  // namespace ulana
