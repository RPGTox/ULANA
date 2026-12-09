// Target state machine: Waiting ->
// Attached <-> Hidden, destroyed -> Waiting, "none" -> NormalWindow. Without the window tracking
// or overlay-over-window capability only NormalWindow is used.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/app/messages.hpp"
#include "core/notify/notification_center.hpp"
#include "core/target/target_selector.hpp"
#include "core/target/window.hpp"

namespace ulana {

enum class TargetState { waiting, attached, hidden, normal_window };
enum class TargetSource { profile, user_pick, none };

class TargetTracker {
 public:
  struct Events {
    bool changed = false;                     // state or geometry changed: update the overlay
    std::optional<std::string> attached_game;  // a profile window was attached: switch to that game
    std::vector<Notification> notices;
    std::vector<std::string> ambiguous_games;  // several games found: ask the user
  };

  TargetTracker(IWindowSystem& ws, bool window_tracking, bool overlay_over_window);

  void set_profiles(const std::vector<GameProfile>* profiles) { profiles_ = profiles; }
  void set_case_insensitive(bool ci) { case_insensitive_ = ci; }

  // Automatic mode: look for a game window while waiting (call every ~2 s).
  Events poll(std::string_view active_game, std::string_view target_exe);
  Events attach_user_pick(WindowId id);
  // The connected game mod's process; its largest visible window. No window yet: nothing changes.
  Events attach_process(std::uint32_t pid);
  Events attach_none();
  Events set_automatic();
  Events on_window_event(const WindowEvent& e);
  // Exclusive fullscreen / access mismatch, and whether the game is in front (call at ~1 Hz while attached): a
  // foreground change Windows did not report is caught here, so ULANA never stays off until an Alt+Tab.
  Events refresh_flags();
  // The window is the game's: the attached one, or another top-level window of the same process (a game that
  // brings a second window of its own to the front, e.g. after a load or a mode change).
  bool is_game_window(WindowId id) const;

  TargetState state() const { return state_; }
  TargetSource source() const { return source_; }
  bool automatic() const { return automatic_; }
  const std::optional<WindowInfo>& window() const { return window_; }
  bool can_attach() const { return tracking_ && over_window_; }

 private:
  Events attach(const WindowInfo& w, TargetSource source);
  void detach();
  void recompute(Events& e);
  void set_state(TargetState s, Events& e);

  IWindowSystem& ws_;
  bool tracking_;
  bool over_window_;
  bool case_insensitive_ = true;
  const std::vector<GameProfile>* profiles_ = nullptr;
  TargetState state_ = TargetState::waiting;
  TargetSource source_ = TargetSource::profile;
  bool automatic_ = true;
  std::optional<WindowInfo> window_;
  bool fullscreen_flag_ = false;
  bool access_flag_ = false;
  std::vector<std::string> last_ambiguous_;
};

}  // namespace ulana
