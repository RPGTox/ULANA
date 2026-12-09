#include "core/overlay/history_panel.hpp"

#include <algorithm>

namespace ulana {

void HistoryPanel::move(int by, int total, int visible) {
  const int max_scroll = std::max(0, total - std::max(1, visible));
  scroll_ = std::clamp(scroll_ + by, 0, max_scroll);
}

bool HistoryPanel::on_key(std::string_view code, int total, int visible) {
  if (!open_) return false;
  const int page = std::max(1, visible - 1);
  if (code == "Escape") close();
  else if (code == "ArrowUp") move(1, total, visible);
  else if (code == "ArrowDown") move(-1, total, visible);
  else if (code == "PageUp") move(page, total, visible);
  else if (code == "PageDown") move(-page, total, visible);
  else if (code == "Home") move(total, total, visible);
  else if (code == "End") scroll_ = 0;
  else return false;
  return true;
}

void HistoryPanel::on_wheel(int steps, int total, int visible) {
  if (open_) move(steps * 3, total, visible);
}

int HistoryPanel::first_visible(int total, int visible) const {
  return std::max(0, total - std::max(1, visible) - scroll_);
}

}  // namespace ulana
