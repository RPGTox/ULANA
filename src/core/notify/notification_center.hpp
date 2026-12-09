// Notifications: shown in the overlay when it is visible, else listed quietly in the settings
// window (with a tray), else in the settings window, opened (no tray capability); always logged.
// Never a system notification.
// Identical notifications within 10 s are merged with a count.
#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/clock.hpp"

namespace ulana {

enum class Severity { info, warning, error };

struct Notification {
  Severity severity = Severity::info;
  std::string text;
  std::string source;  // log tag
  std::chrono::milliseconds ttl{0};  // 0 = default for the severity
  int count = 1;
  SteadyTime first_shown{};
  SteadyTime last_shown{};

  // "text" or "text (×3)".
  std::string display_text() const;
  SteadyTime expires_at() const { return last_shown + ttl; }
};

class NotificationCenter {
 public:
  struct Routes {
    std::function<bool()> overlay_visible;
    std::function<bool()> has_tray;
    std::function<void(const Notification&)> to_tray;
    std::function<void(const Notification&)> to_window;
    std::function<void(const Notification&)> to_log;  // default: core log
    std::function<void()> changed;                    // overlay list changed (redraw)
    // Shows it in the game (a mod that shows ULANA's notifications); true when the game
    // alone shows it (neither the overlay, the tray nor the settings window does).
    std::function<bool(const Notification&)> to_game;
  };

  explicit NotificationCenter(const IClock& clock);

  void set_routes(Routes routes);
  void notify(Notification n);

  // Notifications currently shown in the overlay (oldest first).
  const std::vector<Notification>& active() const { return active_; }
  // Everything notified (merged entries updated in place), bounded to the last 200.
  const std::vector<Notification>& history() const { return history_; }

  // Removes expired notifications from the active list; true when something changed.
  bool expire();
  std::optional<SteadyTime> next_expiry() const;
  bool has_active_error() const;

 private:
  const IClock& clock_;
  Routes routes_;
  std::vector<Notification> active_;
  std::vector<Notification> history_;
};

}  // namespace ulana
