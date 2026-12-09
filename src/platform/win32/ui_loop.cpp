#include "platform/win32/ui_loop.hpp"

#include <algorithm>

namespace ulana::win32 {

UiLoop::UiLoop() { wake_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr); }

UiLoop::~UiLoop() {
  if (control_) DestroyWindow(control_);
  if (wake_event_) CloseHandle(wake_event_);
}

bool UiLoop::create(HINSTANCE instance) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = control_proc;
  wc.hInstance = instance;
  wc.lpszClassName = kControlClass;
  RegisterClassExW(&wc);
  control_ = CreateWindowExW(0, kControlClass, L"ULANA", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, this);
  if (!control_) return false;
  HANDLE ev = wake_event_;
  queue_.set_wake([ev] { SetEvent(ev); });
  return true;
}

void UiLoop::wake_at(std::chrono::steady_clock::time_point t) {
  if (!wake_ || t < *wake_ || *wake_ <= std::chrono::steady_clock::now()) wake_ = t;
}

void UiLoop::request_quit(int exit_code) {
  quit_ = true;
  exit_code_ = exit_code;
  SetEvent(wake_event_);
}

int UiLoop::run(const std::function<void(const UiMessage&)>& on_message, const std::function<void()>& on_tick) {
  while (!quit_) {
    DWORD timeout = INFINITE;
    const auto now = std::chrono::steady_clock::now();
    if (wake_) {
      const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(*wake_ - now).count();
      timeout = ms <= 0 ? 0 : static_cast<DWORD>(std::min<long long>(ms, 24 * 3600 * 1000LL));
    }
    for (auto* r : renderables_) {
      if (r->needs_render()) timeout = 0;
    }
    MsgWaitForMultipleObjectsEx(1, &wake_event_, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);

    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) {
        quit_ = true;
        break;
      }
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    queue_.drain([&](UiMessage m) { on_message(m); });
    if (quit_) break;
    if (wake_ && std::chrono::steady_clock::now() >= *wake_) {
      wake_.reset();
      on_tick();
    }
    for (auto* r : renderables_) {
      if (r->needs_render()) r->render();
    }
  }
  return exit_code_;
}

LRESULT CALLBACK UiLoop::control_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
  }
  auto* self = reinterpret_cast<UiLoop*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self) {
    if (msg == WM_APP_ACTIVATE) {
      self->queue_.push(ActivateRequest{});
      return 0;
    }
    LRESULT result = 0;
    if (self->control_handler_ && self->control_handler_(msg, wp, lp, result)) return result;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace ulana::win32
