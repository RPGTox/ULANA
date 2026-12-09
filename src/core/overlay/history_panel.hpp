// Overlay history view: which lines of the current
// conversation the panel shows. Newest at the bottom, following new lines until the user scrolls up.
// Key capture mode: Up / Down / PageUp / PageDown / Home / End move, Esc closes; window-focus mode:
// the mouse wheel too. Pure logic (UI thread).
#pragma once

#include <string_view>

namespace ulana {

class HistoryPanel {
 public:
  bool is_open() const { return open_; }
  void open() {
    open_ = true;
    scroll_ = 0;
  }
  void close() { open_ = false; }
  void toggle() { open_ ? close() : open(); }

  // A key while the panel is open; true when the panel used it (Esc closes the panel).
  bool on_key(std::string_view code, int total, int visible);
  // Mouse wheel steps (positive = towards older lines).
  void on_wheel(int steps, int total, int visible);

  // Lines hidden below the visible ones (0 = following the newest line).
  int scroll() const { return scroll_; }
  // First visible line index for `total` lines with `visible` rows.
  int first_visible(int total, int visible) const;

 private:
  void move(int by, int total, int visible);

  bool open_ = false;
  int scroll_ = 0;
};

}  // namespace ulana
