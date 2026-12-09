// Window model and IWindowSystem.
// No OS types: ids are opaque, titles UTF-8, rects in physical pixels.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/platform/services.hpp"

namespace ulana {

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  long long area() const { return static_cast<long long>(w) * h; }
  bool empty() const { return w <= 0 || h <= 0; }
  bool operator==(const Rect&) const = default;
};

struct WindowInfo {
  WindowId id = 0;
  std::uint32_t pid = 0;
  std::string exe_name;     // file name only, e.g. "bg3_dx11.exe"
  std::string class_name;   // Windows class / X11 WM_CLASS
  std::string title;        // UTF-8
  bool visible = true;
  bool is_console = false;
  bool is_tool = false;
  bool minimized = false;
  Rect client_rect;         // screen coordinates of the client area
  Rect restored_rect;       // window size when not minimized/maximized
  std::uint64_t monitor_id = 0;
  double scale = 1.0;       // monitor scale (DPI / 96)
  bool exclusive_fullscreen = false;
  bool access_mismatch = false;  // e.g. the game runs elevated and ULANA does not
};

class IWindowSystem {
 public:
  virtual ~IWindowSystem() = default;
  virtual std::vector<WindowInfo> list_top_level() = 0;
  virtual std::optional<WindowInfo> info(WindowId id) = 0;
  virtual WindowId foreground() = 0;
  // Process id of ULANA itself (its own windows never count as "another app in front").
  virtual std::uint32_t self_pid() = 0;
  // Start/stop geometry, minimize, foreground and destroy events for one window (WindowEvent
  // messages on the UI queue).
  virtual void track(WindowId id) = 0;
  virtual void untrack() = 0;
};

}  // namespace ulana
