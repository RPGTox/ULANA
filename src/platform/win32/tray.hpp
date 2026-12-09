// Tray icon: Shell_NotifyIconW with uID (never a GUID,
// which Windows binds to the exe path and breaks when the portable folder moves),
// NOTIFYICON_VERSION_4, 4 state icons, popup menu, re-added on TaskbarCreated.
// Commands go to the UI queue as TrayCommand messages.
#pragma once

#include <windows.h>
#include <shellapi.h>

#include <functional>
#include <string>
#include <vector>

#include "core/app/messages.hpp"
#include "core/platform/services.hpp"
#include "core/queue.hpp"

namespace ulana::win32 {

class WinTray final : public ITray {
 public:
  ~WinTray() override;
  bool create(HINSTANCE instance, MpscQueue<UiMessage>& queue);
  void destroy();

  void set_state(TrayState state) override;
  void set_tooltip(const std::string& text) override;
  void set_menu(const TrayMenuModel& model) override;
  // Called when the menu opens, to list the windows offered in "Attach to window".
  void set_window_provider(std::function<std::vector<WindowChoice>()> provider) { provider_ = std::move(provider); }

 private:
  static LRESULT CALLBACK wnd_proc(HWND, UINT, WPARAM, LPARAM);
  bool add_icon();
  void show_menu();
  HICON icon_for(TrayState s) const;

  HINSTANCE instance_ = nullptr;
  HWND hwnd_ = nullptr;
  MpscQueue<UiMessage>* queue_ = nullptr;
  UINT taskbar_created_ = 0;
  TrayState state_ = TrayState::idle;
  std::wstring tooltip_ = L"ULANA";
  TrayMenuModel menu_;
  std::function<std::vector<WindowChoice>()> provider_;
  HICON icons_[4] = {};
  bool added_ = false;
};

}  // namespace ulana::win32
