// Simple ITextSink: a sent line (typed, or recognised from the microphone) becomes a
// notification and an info log line; with "voice my own lines" on, it is also spoken with
// the player character's voice. The conversation engine's input replaces it.
#pragma once

#include <functional>

#include "core/input/keyboard.hpp"
#include "core/notify/notification_center.hpp"

namespace ulana {

class NotifyTextSink final : public ITextSink {
 public:
  explicit NotifyTextSink(std::function<void(Notification)> notify) : notify_(std::move(notify)) {}
  void on_player_line(const std::string& text) override;
  void on_event_text(const std::string& text) override;
  // Called with every player line; the App speaks it when voice_player_input is on.
  void set_voice(std::function<void(const std::string&)> speak) { speak_ = std::move(speak); }

 private:
  std::function<void(Notification)> notify_;
  std::function<void(const std::string&)> speak_;
};

}  // namespace ulana
