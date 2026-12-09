#include "core/target/target_tracker.hpp"

#include "core/log/log.hpp"

namespace ulana {

namespace {
Notification notice(Severity s, std::string text) { return {.severity = s, .text = std::move(text), .source = "target"}; }
}  // namespace

TargetTracker::TargetTracker(IWindowSystem& ws, bool window_tracking, bool overlay_over_window)
    : ws_(ws), tracking_(window_tracking), over_window_(overlay_over_window) {
  if (!can_attach()) state_ = TargetState::normal_window;
}

void TargetTracker::set_state(TargetState s, Events& e) {
  if (s != state_) {
    state_ = s;
    e.changed = true;
  }
}

void TargetTracker::detach() {
  if (window_) ws_.untrack();
  window_.reset();
  fullscreen_flag_ = access_flag_ = false;
}

TargetTracker::Events TargetTracker::attach(const WindowInfo& w, TargetSource source) {
  Events e;
  if (!can_attach()) {
    set_state(TargetState::normal_window, e);
    return e;
  }
  if (window_ && window_->id != w.id) ws_.untrack();
  window_ = w;
  source_ = source;
  ws_.track(w.id);
  e.changed = true;
  log::info("target", "attached to '{}' ({}, pid {})", w.title, w.exe_name, w.pid);
  recompute(e);
  auto flags = refresh_flags();
  for (auto& n : flags.notices) e.notices.push_back(std::move(n));
  return e;
}

TargetTracker::Events TargetTracker::poll(std::string_view active_game, std::string_view target_exe) {
  Events e;
  if (!can_attach()) {
    set_state(TargetState::normal_window, e);
    return e;
  }
  if (!automatic_ || window_) return e;
  static const std::vector<GameProfile> kNone;
  auto r = TargetSelector::find(ws_.list_top_level(), profiles_ ? *profiles_ : kNone, active_game, target_exe,
                                ws_.self_pid(), case_insensitive_);
  if (r.match) {
    last_ambiguous_.clear();
    e = attach(r.match->window, TargetSource::profile);
    e.attached_game = r.match->game_id;
  } else if (!r.ambiguous_games.empty() && r.ambiguous_games != last_ambiguous_) {
    last_ambiguous_ = r.ambiguous_games;
    e.ambiguous_games = r.ambiguous_games;
    e.notices.push_back(notice(Severity::warning, "Several game windows are open: pick the one to attach to from the tray menu (Attach to window)."));
  }
  return e;
}

TargetTracker::Events TargetTracker::attach_user_pick(WindowId id) {
  automatic_ = false;
  auto info = ws_.info(id);
  if (!info) {
    Events e;
    e.notices.push_back(notice(Severity::warning, "That window is gone; pick another one."));
    return e;
  }
  return attach(*info, TargetSource::user_pick);
}

TargetTracker::Events TargetTracker::attach_process(std::uint32_t pid) {
  std::optional<WindowInfo> best;
  for (const auto& w : ws_.list_top_level()) {
    if (w.pid != pid || !w.visible || w.is_tool || w.is_console) continue;
    if (!best || w.client_rect.area() > best->client_rect.area()) best = w;
  }
  if (!best) return {};
  automatic_ = false;
  return attach(*best, TargetSource::profile);
}

TargetTracker::Events TargetTracker::attach_none() {
  Events e;
  automatic_ = false;
  detach();
  source_ = TargetSource::none;
  set_state(TargetState::normal_window, e);
  e.changed = true;
  log::info("target", "no target window: overlay shown as a normal window");
  return e;
}

TargetTracker::Events TargetTracker::set_automatic() {
  Events e;
  automatic_ = true;
  detach();
  source_ = TargetSource::profile;
  set_state(can_attach() ? TargetState::waiting : TargetState::normal_window, e);
  e.changed = true;
  return e;
}

void TargetTracker::recompute(Events& e) {
  if (!window_) {
    set_state(can_attach() && automatic_ ? TargetState::waiting : TargetState::normal_window, e);
    return;
  }
  auto info = ws_.info(window_->id);
  if (!info) {
    log::info("target", "game window closed");
    e.notices.push_back(notice(Severity::info, "The game window was closed; waiting for it to come back."));
    detach();
    automatic_ = true;  // after a closed user pick, wait for any game again
    source_ = TargetSource::profile;
    set_state(TargetState::waiting, e);
    e.changed = true;
    return;
  }
  if (info->client_rect != window_->client_rect || info->scale != window_->scale || info->monitor_id != window_->monitor_id)
    e.changed = true;
  window_ = *info;
  const WindowId fg = ws_.foreground();
  bool front = is_game_window(fg);
  if (!front && fg != 0) {
    auto fg_info = ws_.info(fg);
    front = fg_info && fg_info->pid == ws_.self_pid();  // our own window (text box, settings) in front
  }
  set_state(!window_->minimized && front ? TargetState::attached : TargetState::hidden, e);
}

TargetTracker::Events TargetTracker::on_window_event(const WindowEvent& ev) {
  Events e;
  if (!window_) return e;
  if (ev.kind == WindowEvent::Kind::Destroyed && ev.window != window_->id) return e;
  recompute(e);
  return e;
}

bool TargetTracker::is_game_window(WindowId id) const {
  if (!window_ || id == 0) return false;
  if (id == window_->id) return true;
  const auto info = ws_.info(id);
  return info && info->pid == window_->pid && window_->pid != 0;
}

TargetTracker::Events TargetTracker::refresh_flags() {
  Events e;
  if (!window_) return e;
  auto info = ws_.info(window_->id);
  if (!info) {
    // The game process exited without a destroy event reaching us: detect it here (<= 1 s).
    recompute(e);
    return e;
  }
  // The foreground may have changed without an event reaching us (before, ULANA had no effect until an
  // Alt+Tab): checked again here, at most 1 s late.
  {
    Events front;
    recompute(front);
    if (front.changed) e.changed = true;
    for (auto& n : front.notices) e.notices.push_back(std::move(n));
    if (!window_) return e;
  }
  if (info->exclusive_fullscreen != fullscreen_flag_) {
    fullscreen_flag_ = info->exclusive_fullscreen;
    e.notices.push_back(fullscreen_flag_
                            ? notice(Severity::warning, "The game runs in exclusive fullscreen: the overlay cannot be seen. "
                                                        "Switch the game to borderless or windowed.")
                            : notice(Severity::info, "The game left exclusive fullscreen: the overlay is visible again."));
  }
  if (info->access_mismatch != access_flag_) {
    access_flag_ = info->access_mismatch;
    if (access_flag_) {
      e.notices.push_back(notice(Severity::warning,
                                 "The game seems to run as administrator (or is protected) and ULANA does not: if the overlay "
                                 "or the hotkeys do not work, run both at the same level."));
    }
  }
  return e;
}

}  // namespace ulana
