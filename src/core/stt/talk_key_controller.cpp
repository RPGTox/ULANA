#include "core/stt/talk_key_controller.hpp"

namespace ulana {

InputMode parse_input_mode(std::string_view s) {
  if (s == "open_mic") return InputMode::OpenMic;
  if (s == "type_only") return InputMode::TypeOnly;
  return InputMode::PushToTalk;
}

std::vector<TalkCommand> TalkKeyController::on_hotkey(std::string_view action, bool down, const TalkContext& ctx) {
  std::vector<TalkCommand> out;
  if (action == "speak") {
    // The text box opens in every mode (the App does it); a push-to-talk recording is dropped.
    if (down && ctx.recording) out.push_back(TalkCommand::CancelRecording);
    return out;
  }
  if (action != "talk") return out;
  if (!down) {
    if (ctx.recording) out.push_back(TalkCommand::StopRecording);
    return out;
  }
  if (ctx.mode == InputMode::TypeOnly || !ctx.mic_on) {
    out.push_back(TalkCommand::NoticeMicOff);
    return out;
  }
  if (ctx.mode == InputMode::PushToTalk) {
    if (!ctx.recording) out.push_back(TalkCommand::StartRecording);
  } else {
    out.push_back(TalkCommand::ToggleMute);
  }
  return out;
}

}  // namespace ulana
