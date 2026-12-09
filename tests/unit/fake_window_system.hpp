// FakeWindowSystem for tests (IWindowSystem).
#pragma once

#include <algorithm>
#include <optional>
#include <vector>

#include "core/target/window.hpp"

namespace ulana {

class FakeWindowSystem final : public IWindowSystem {
 public:
  std::vector<WindowInfo> list_top_level() override { return windows; }
  std::optional<WindowInfo> info(WindowId id) override {
    for (const auto& w : windows) {
      if (w.id == id) return w;
    }
    return std::nullopt;
  }
  WindowId foreground() override { return fg; }
  std::uint32_t self_pid() override { return own_pid; }
  void track(WindowId id) override { tracked = id; }
  void untrack() override { tracked = 0; }

  WindowInfo& add(WindowId id, std::uint32_t pid, std::string exe, std::string title, Rect restored, bool console = false) {
    WindowInfo w;
    w.id = id;
    w.pid = pid;
    w.exe_name = std::move(exe);
    w.title = std::move(title);
    w.restored_rect = restored;
    w.client_rect = restored;
    w.is_console = console;
    windows.push_back(w);
    return windows.back();
  }
  WindowInfo* get(WindowId id) {
    for (auto& w : windows) {
      if (w.id == id) return &w;
    }
    return nullptr;
  }
  void remove(WindowId id) {
    std::erase_if(windows, [&](const WindowInfo& w) { return w.id == id; });
  }

  std::vector<WindowInfo> windows;
  WindowId fg = 0;
  WindowId tracked = 0;
  std::uint32_t own_pid = 999;
};

}  // namespace ulana
