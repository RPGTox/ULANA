#include "core/input/text_box_controller.hpp"

namespace ulana {

using namespace std::chrono_literals;

namespace {
constexpr auto kGuard = 250ms;
constexpr auto kFocusRetry = 250ms;
constexpr auto kFocusTimeout = 500ms;

std::size_t codepoints(std::string_view s) {
  std::size_t n = 0;
  for (unsigned char c : s) n += (c & 0xC0) != 0x80;
  return n;
}
}  // namespace

std::optional<SteadyTime> TextBoxController::deadline() const {
  switch (state_) {
    case State::guard: return opened_at_ + kGuard;
    case State::returning_focus: return closing_at_ + (retried_ ? kFocusTimeout : kFocusRetry);
    default: return std::nullopt;
  }
}

void TextBoxController::set_input_allowed(bool allowed, std::string reason) {
  input_allowed_ = allowed;
  not_allowed_reason_ = std::move(reason);
}

TextBoxController::Output TextBoxController::open(bool event_mode, TextInputMode mode) {
  Output o;
  if (is_open() || state_ == State::returning_focus) return o;
  if (!input_allowed_) return o;  // the game forbids input: nothing opens, nothing is shown
  state_ = State::guard;
  text_.clear();
  if (!kept_.empty()) {
    text_.set(kept_);  // a box suspended by the game comes back with its text
    kept_.clear();
  }
  kept_event_ = false;
  event_mode_ = event_mode;
  mode_ = mode;
  opened_at_ = clock_.now();
  retried_ = false;
  o.changed = true;
  o.request_focus = mode == TextInputMode::WindowFocus;
  return o;
}

TextBoxController::Output TextBoxController::close(bool send) {
  Output o;
  o.changed = true;
  if (send) {
    o.sent = text_.text();
    o.sent_as_event = event_mode_;
  } else {
    o.cancelled = true;
  }
  text_.clear();
  if (mode_ == TextInputMode::WindowFocus) {
    state_ = State::returning_focus;
    closing_at_ = clock_.now();
    retried_ = false;
    o.release_focus = true;
  } else {
    state_ = State::closed;
  }
  return o;
}

TextBoxController::Output TextBoxController::on_key(const KeyEvent& key) {
  Output o;
  if (!is_open() || !key.down) return o;
  if (key.code == "Enter" || key.code == "NumpadEnter") {
    if (state_ == State::guard) return o;   // keys in flight from the press that opened the box
    if (text_.empty()) return o;            // an empty Enter keeps the box open
    return close(true);
  }
  if (key.code == "Escape") {
    if (state_ == State::guard) return o;
    return close(false);
  }
  // Left / Right / Home / End move the cursor; Backspace / Delete remove around it.
  if (text_.key(key.code)) o.changed = true;
  return o;
}

TextBoxController::Output TextBoxController::on_char(std::string_view utf8) {
  Output o;
  if (!is_open()) return o;
  for (std::size_t i = 0; i < utf8.size();) {
    std::size_t len = 1;
    const auto c = static_cast<unsigned char>(utf8[i]);
    if (c >= 0xF0) len = 4;
    else if (c >= 0xE0) len = 3;
    else if (c >= 0xC0) len = 2;
    if (c < 0x20) {  // control characters are never text
      i += 1;
      continue;
    }
    if (codepoints(text_.text()) >= kMaxChars) break;
    text_.insert(utf8.substr(i, len));
    i += len;
    o.changed = true;
  }
  return o;
}

TextBoxController::Output TextBoxController::on_focus_text(const std::string& text) {
  if (!is_open() || state_ == State::guard || text.empty()) return {};
  text_.clear();
  on_char(text);
  return close(true);
}

TextBoxController::Output TextBoxController::on_focus_cancel() {
  if (!is_open() || state_ == State::guard) return {};
  return close(false);
}

TextBoxController::Output TextBoxController::on_focus_report(bool game_foreground) {
  Output o;
  if (state_ != State::returning_focus || !game_foreground) return o;
  state_ = State::closed;
  o.changed = true;
  return o;
}

TextBoxController::Output TextBoxController::tick() {
  Output o;
  const SteadyTime now = clock_.now();
  if (state_ == State::guard && now >= opened_at_ + kGuard) {
    state_ = State::open;
    o.changed = true;
  } else if (state_ == State::returning_focus) {
    if (!retried_ && now >= closing_at_ + kFocusRetry) {
      retried_ = true;
      o.release_focus = true;  // Windows switches asynchronously: hand the focus back once more
    } else if (retried_ && now >= closing_at_ + kFocusTimeout) {
      state_ = State::closed;
      o.changed = true;
      o.focus_not_returned = true;
    }
  }
  return o;
}

TextBoxController::Output TextBoxController::suspend() {
  Output o;
  if (!is_open()) return o;
  kept_ = text_.text();
  kept_event_ = event_mode_;
  if (kept_.empty()) kept_event_ = event_mode_;
  state_ = State::closed;
  text_.clear();
  o.changed = true;
  o.release_focus = mode_ == TextInputMode::WindowFocus;
  return o;
}

TextBoxController::Output TextBoxController::force_close() {
  Output o;
  if (state_ == State::closed) return o;
  state_ = State::closed;
  text_.clear();
  o.changed = true;
  return o;
}

}  // namespace ulana
