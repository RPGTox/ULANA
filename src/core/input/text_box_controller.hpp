// Text box state machine: Closed -> Guard (250 ms) -> Open -> Closing (send / cancel) ->
// [window focus: ReturningFocus, up to 500 ms, retry once] -> Closed.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "core/input/text_edit.hpp"
#include "core/app/messages.hpp"
#include "core/clock.hpp"
#include "core/games/profile.hpp"
#include "core/notify/notification_center.hpp"

namespace ulana {

class TextBoxController {
 public:
  enum class State { closed, guard, open, returning_focus };

  struct Output {
    bool changed = false;
    std::optional<std::string> sent;  // the line (or event text) to deliver
    bool sent_as_event = false;
    bool cancelled = false;
    bool request_focus = false;   // window focus: give the overlay the keyboard
    bool release_focus = false;   // window focus: give the game its keyboard back (again)
    bool focus_not_returned = false;
    std::optional<Notification> notice;
  };

  static constexpr std::size_t kMaxChars = 1000;

  explicit TextBoxController(const IClock& clock) : clock_(clock) {}

  Output open(bool event_mode, TextInputMode mode);
  Output on_key(const KeyEvent& key);        // Enter, Escape, editing and cursor keys (key-capture mode)
  Output on_char(std::string_view utf8);     // typed text (key-capture mode)
  Output on_focus_text(const std::string& text);  // window focus: the overlay field submitted
  Output on_focus_cancel();
  Output on_focus_report(bool game_foreground);
  Output tick();
  Output force_close();
  // Input became forbidden while the box was open: it closes keeping its text; the next open() starts
  // with that text (and its mode).
  Output suspend();
  bool suspended() const { return !kept_.empty() || kept_event_; }
  bool kept_event_mode() const { return kept_event_; }
  void set_input_allowed(bool allowed, std::string reason = {});
  bool input_allowed() const { return input_allowed_; }

  State state() const { return state_; }
  bool is_open() const { return state_ == State::guard || state_ == State::open; }
  bool guard_active() const { return state_ == State::guard; }
  const std::string& text() const { return text_.text(); }
  std::size_t cursor() const { return text_.cursor(); }  // byte offset in text()
  bool event_mode() const { return event_mode_; }
  TextInputMode mode() const { return mode_; }
  std::optional<SteadyTime> deadline() const;

 private:
  Output close(bool send);

  const IClock& clock_;
  State state_ = State::closed;
  TextEdit text_;
  std::string kept_;          // text of a box closed by suspend()
  bool kept_event_ = false;   // that box was in event mode
  bool event_mode_ = false;
  TextInputMode mode_ = TextInputMode::KeyCapture;
  SteadyTime opened_at_{};
  SteadyTime closing_at_{};
  bool retried_ = false;
  bool input_allowed_ = true;
  std::string not_allowed_reason_;
};

}  // namespace ulana
