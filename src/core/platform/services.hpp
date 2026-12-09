// Platform seams used by the App. No OS type here: windows are opaque
// ids, text is UTF-8. Each has a Win32 implementation (src/platform/win32) and a fake
// (core/platform/fakes.hpp).
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core/notify/notification_center.hpp"

namespace ulana {

using WindowId = std::uint64_t;  // 0 = none

enum class TrayState { idle, connected, conversation, error };

struct WindowChoice {
  WindowId id = 0;
  std::string label;  // "title — exe"
};

struct TrayMenuModel {
  bool overlay_visible = true;
  bool mic_available = false;  // A microphone can be used (device present, access allowed)
  bool mic_on = false;         // mic_enabled (checked item)
  std::vector<WindowChoice> windows;
  std::string attached_label;  // current target, for the submenu header
  bool automatic_target = true;
};

class ITray {
 public:
  virtual ~ITray() = default;
  virtual void set_state(TrayState state) = 0;
  virtual void set_tooltip(const std::string& text) = 0;
  virtual void set_menu(const TrayMenuModel& model) = 0;
};

class IShell {
 public:
  virtual ~IShell() = default;
  virtual bool open_folder(const std::filesystem::path& folder) = 0;
  virtual void fatal_message(const std::string& title, const std::string& text) = 0;
  // Opens the system page that allows apps to use the microphone (Windows privacy settings);
  // false when the platform has none.
  virtual bool open_mic_privacy_settings() { return false; }
  // True when the system's privacy settings keep desktop apps from the microphone.
  // Windows then hides every capture device, so the audio library only sees "no microphone".
  virtual bool mic_blocked_by_privacy() const { return false; }
  // The system's own folders, where an imported game may never ask ULANA to write
  // (transport folders). Empty when the platform names none.
  virtual std::vector<std::filesystem::path> denied_write_roots() const { return {}; }
  // The system's "open file" dialog, showing files matching `pattern` ("*.zip",
  // described by `kind`). nullopt when cancelled or when the platform has none. Windows remembers the folder last
  // used (its own registry entries: an accepted exception to writing only in ULANA's folder).
  virtual std::optional<std::filesystem::path> pick_file(const std::string& title, const std::string& kind,
                                                         const std::string& pattern) {
    (void)title;
    (void)kind;
    (void)pattern;
    return std::nullopt;
  }
  // The system's "choose a folder" dialog, for a game mod's folder setting. nullopt when
  // cancelled or when the platform has none.
  virtual std::optional<std::filesystem::path> pick_folder(const std::string& title) {
    (void)title;
    return std::nullopt;
  }
  // Opens an https:// page in the default browser (the Hugging Face terms page); false when not possible.
  virtual bool open_url(const std::string& url) {
    (void)url;
    return false;
  }
};

// Worker threads (TTS, voice design, speech recognition) lower their own
// priority so the game keeps the processor.
class IThreadControl {
 public:
  virtual ~IThreadControl() = default;
  virtual void lower_current_thread_priority() = 0;
};

// The settings window (a normal window drawing ui/SettingsView).
class ISettingsWindow {
 public:
  virtual ~ISettingsWindow() = default;
  virtual void show() = 0;  // opens or brings forward
  virtual void hide() = 0;
  virtual bool is_open() const = 0;
  virtual void request_redraw() = 0;
};

// The UI loop's timer: the App asks to be ticked at a time (debounce, expiry, polls, guards).
class IWakeTimer {
 public:
  virtual ~IWakeTimer() = default;
  virtual void wake_at(std::chrono::steady_clock::time_point t) = 0;
  virtual void request_quit(int exit_code) = 0;
};

}  // namespace ulana
