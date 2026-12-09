// Fakes of the platform seams for unit tests.
#pragma once

#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include "core/platform/services.hpp"

namespace ulana {

class FakeTray final : public ITray {
 public:
  void set_state(TrayState s) override { state = s; }
  void set_tooltip(const std::string& t) override { tooltip = t; }
  void set_menu(const TrayMenuModel& m) override { menu = m; }

  TrayState state = TrayState::idle;
  std::string tooltip;
  TrayMenuModel menu;
};

class FakeShell final : public IShell {
 public:
  bool open_folder(const std::filesystem::path& f) override {
    opened.push_back(f);
    return true;
  }
  void fatal_message(const std::string& title, const std::string& text) override { fatal.push_back(title + ": " + text); }
  bool open_mic_privacy_settings() override {
    ++privacy_opened;
    return true;
  }
  bool mic_blocked_by_privacy() const override { return privacy_blocked; }
  bool privacy_blocked = false;
  std::vector<std::filesystem::path> denied_write_roots() const override { return denied; }
  std::vector<std::filesystem::path> denied;
  std::optional<std::filesystem::path> pick_file(const std::string&, const std::string&, const std::string& pattern) override {
    picked_patterns.push_back(pattern);
    return next_pick;
  }
  std::optional<std::filesystem::path> pick_folder(const std::string&) override {
    ++folder_picks;
    return next_pick;
  }
  int folder_picks = 0;
  std::optional<std::filesystem::path> next_pick;  // what the "open file" / "choose a folder" dialog returns
  std::vector<std::string> picked_patterns;

  std::vector<std::filesystem::path> opened;
  std::vector<std::string> fatal;
  int privacy_opened = 0;
};

class FakeThreadControl final : public IThreadControl {
 public:
  void lower_current_thread_priority() override { ++lowered; }
  std::atomic<int> lowered{0};
};

class FakeSettingsWindow final : public ISettingsWindow {
 public:
  void show() override {
    open = true;
    ++shown;
  }
  void hide() override { open = false; }
  bool is_open() const override { return open; }
  void request_redraw() override { ++redraws; }

  bool open = false;
  int shown = 0;
  int redraws = 0;
};

class FakeWakeTimer final : public IWakeTimer {
 public:
  void wake_at(std::chrono::steady_clock::time_point t) override { next = t; }
  void request_quit(int code) override { quit_code = code; }

  std::optional<std::chrono::steady_clock::time_point> next;
  std::optional<int> quit_code;
};

}  // namespace ulana
