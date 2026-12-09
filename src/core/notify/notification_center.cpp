#include "core/notify/notification_center.hpp"

#include <algorithm>
#include <format>

#include "core/log/log.hpp"

namespace ulana {

using namespace std::chrono_literals;

namespace {
constexpr auto kMergeWindow = 10s;
constexpr std::size_t kHistoryMax = 200;

void default_log(const Notification& n) {
  switch (n.severity) {
    case Severity::info: log::info(n.source, "notification: {}", n.text); break;
    case Severity::warning: log::warn(n.source, "notification: {}", n.text); break;
    case Severity::error: log::error(n.source, "notification: {}", n.text); break;
  }
}
}  // namespace

std::string Notification::display_text() const {
  if (count <= 1) return text;
  return std::format("{} (\xC3\x97{})", text, count);  // ×
}

NotificationCenter::NotificationCenter(const IClock& clock) : clock_(clock) {}

void NotificationCenter::set_routes(Routes routes) { routes_ = std::move(routes); }

void NotificationCenter::notify(Notification n) {
  const SteadyTime now = clock_.now();
  if (n.ttl.count() == 0) n.ttl = n.severity == Severity::info ? 5000ms : 8000ms;
  n.first_shown = n.last_shown = now;

  if (routes_.to_log) routes_.to_log(n);
  else default_log(n);

  // Merge with the same message seen in the last 10 s.
  for (auto it = history_.rbegin(); it != history_.rend(); ++it) {
    if (it->text == n.text && it->severity == n.severity && now - it->last_shown <= kMergeWindow) {
      it->count += 1;
      it->last_shown = now;
      n = *it;
      break;
    }
  }
  if (n.count == 1) {
    history_.push_back(n);
    if (history_.size() > kHistoryMax) history_.erase(history_.begin());
  }

  if (routes_.to_game && routes_.to_game(n)) return;  // "Notifications display" = game_only

  const bool overlay = routes_.overlay_visible && routes_.overlay_visible();
  if (overlay) {
    auto existing = std::find_if(active_.begin(), active_.end(),
                                 [&](const Notification& a) { return a.text == n.text && a.severity == n.severity; });
    if (existing != active_.end()) *existing = n;
    else active_.push_back(n);
    if (routes_.changed) routes_.changed();
  } else if (routes_.has_tray && routes_.has_tray()) {
    if (routes_.to_tray) routes_.to_tray(n);
  } else if (routes_.to_window) {
    routes_.to_window(n);
  }
}

bool NotificationCenter::expire() {
  const SteadyTime now = clock_.now();
  const auto before = active_.size();
  std::erase_if(active_, [&](const Notification& n) { return n.expires_at() <= now; });
  const bool changed = active_.size() != before;
  if (changed && routes_.changed) routes_.changed();
  return changed;
}

std::optional<SteadyTime> NotificationCenter::next_expiry() const {
  std::optional<SteadyTime> next;
  for (const auto& n : active_) {
    if (!next || n.expires_at() < *next) next = n.expires_at();
  }
  // Errors shown elsewhere (tray) still end the tray's error state when they expire.
  const SteadyTime now = clock_.now();
  for (const auto& n : history_) {
    if (n.severity == Severity::error && n.expires_at() > now && (!next || n.expires_at() < *next)) next = n.expires_at();
  }
  return next;
}

// Any error still within its display time, wherever it was shown (tray icon "error" state).
bool NotificationCenter::has_active_error() const {
  const SteadyTime now = clock_.now();
  return std::any_of(history_.begin(), history_.end(),
                     [&](const Notification& n) { return n.severity == Severity::error && n.expires_at() > now; });
}

}  // namespace ulana
