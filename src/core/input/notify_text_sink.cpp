#include "core/input/notify_text_sink.hpp"

#include "core/log/log.hpp"

namespace ulana {

void NotifyTextSink::on_player_line(const std::string& text) {
  log::info("input", "player line: {}", text);
  notify_({.severity = Severity::info, .text = "You: " + text, .source = "input"});
  if (speak_) speak_(text);
}

void NotifyTextSink::on_event_text(const std::string& text) {
  log::info("input", "event text: {}", text);
  notify_({.severity = Severity::info, .text = "Event: " + text, .source = "input"});
}

}  // namespace ulana
