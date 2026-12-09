// IWindowSystem for Windows:
// top-level window enumeration, process exe names, restored size, DPI scale, exclusive
// fullscreen check, elevation mismatch; WinEvent hooks for the tracked window posted as
// WindowEvent messages on the UI queue (callbacks arrive on the UI thread).
#pragma once

#include <windows.h>

#include "core/app/messages.hpp"
#include "core/queue.hpp"
#include "core/target/window.hpp"

namespace ulana::win32 {

class WinWindowSystem final : public IWindowSystem {
 public:
  explicit WinWindowSystem(MpscQueue<UiMessage>& queue);
  ~WinWindowSystem() override;

  std::vector<WindowInfo> list_top_level() override;
  std::optional<WindowInfo> info(WindowId id) override;
  WindowId foreground() override;
  std::uint32_t self_pid() override;
  void track(WindowId id) override;
  void untrack() override;

  static HWND to_hwnd(WindowId id) { return reinterpret_cast<HWND>(static_cast<uintptr_t>(id)); }
  static WindowId to_id(HWND h) { return static_cast<WindowId>(reinterpret_cast<uintptr_t>(h)); }

 private:
  static void CALLBACK on_event(HWINEVENTHOOK, DWORD event, HWND h, LONG id_object, LONG id_child, DWORD, DWORD);
  WindowInfo describe(HWND h, bool full) const;

  MpscQueue<UiMessage>& queue_;
  HWND tracked_ = nullptr;
  HWINEVENTHOOK hooks_[3] = {};
  HWINEVENTHOOK foreground_hook_ = nullptr;
  bool self_elevated_ = false;
};

}  // namespace ulana::win32
