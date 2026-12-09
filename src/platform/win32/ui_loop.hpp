// Win32 UI loop: message-only control window "ULANA.Control" (single
// instance activation, tray callbacks), MpscQueue<UiMessage> drained on the UI thread, App ticks
// at requested times, windows rendered only when they ask for it. Sleeps in
// MsgWaitForMultipleObjectsEx otherwise (idle cost ~0).
#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <vector>

#include "core/app/messages.hpp"
#include "core/clock.hpp"
#include "core/platform/services.hpp"
#include "core/queue.hpp"

namespace ulana::win32 {

constexpr UINT WM_APP_ACTIVATE = WM_APP + 1;  // posted by a second instance
constexpr UINT WM_APP_TRAY = WM_APP + 2;      // tray icon callback
constexpr wchar_t kControlClass[] = L"ULANA.Control";

// Something the loop renders when it asks (overlay, settings window).
class Renderable {
 public:
  virtual ~Renderable() = default;
  virtual bool needs_render() const = 0;
  virtual void render() = 0;
};

class UiLoop final : public IWakeTimer {
 public:
  UiLoop();
  ~UiLoop() override;

  bool create(HINSTANCE instance);
  HWND control_window() const { return control_; }
  MpscQueue<UiMessage>& queue() { return queue_; }

  void add_renderable(Renderable* r) { renderables_.push_back(r); }
  // Extra handler for the control window's messages (tray callback, TaskbarCreated).
  void set_control_handler(std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)> h) { control_handler_ = std::move(h); }

  // Runs until request_quit(); calls on_message for each queued message and on_tick when due.
  int run(const std::function<void(const UiMessage&)>& on_message, const std::function<void()>& on_tick);

  // IWakeTimer
  void wake_at(std::chrono::steady_clock::time_point t) override;
  void request_quit(int exit_code) override;

 private:
  static LRESULT CALLBACK control_proc(HWND, UINT, WPARAM, LPARAM);

  HWND control_ = nullptr;
  HANDLE wake_event_ = nullptr;
  MpscQueue<UiMessage> queue_;
  std::vector<Renderable*> renderables_;
  std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)> control_handler_;
  std::optional<std::chrono::steady_clock::time_point> wake_;
  bool quit_ = false;
  int exit_code_ = 0;
};

}  // namespace ulana::win32
