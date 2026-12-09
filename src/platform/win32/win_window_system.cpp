#include "platform/win32/win_window_system.hpp"

#include <dwmapi.h>
#include <shellapi.h>

#include <string>

#include "platform/win32/win_util.hpp"

namespace ulana::win32 {

namespace {
WinWindowSystem* g_self = nullptr;  // one tracker per process (WinEvent callbacks are static)

std::string exe_name_of(DWORD pid, bool* denied) {
  std::wstring name;
  if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = MAX_PATH * 2;
    if (QueryFullProcessImageNameW(p, 0, buf, &n)) {
      name.assign(buf, n);
      auto slash = name.find_last_of(L"\\/");
      if (slash != std::wstring::npos) name = name.substr(slash + 1);
    }
    CloseHandle(p);
  } else if (denied) {
    *denied = true;
  }
  return narrow(name);
}

// true / false, or nullopt when the token cannot be read (protected or elevated process).
std::optional<bool> process_elevated(DWORD pid) {
  HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!p) return std::nullopt;
  std::optional<bool> result;
  HANDLE token = nullptr;
  if (OpenProcessToken(p, TOKEN_QUERY, &token)) {
    TOKEN_ELEVATION e{};
    DWORD size = 0;
    if (GetTokenInformation(token, TokenElevation, &e, sizeof(e), &size)) result = e.TokenIsElevated != 0;
    CloseHandle(token);
  }
  CloseHandle(p);
  return result;
}

bool exclusive_fullscreen(HWND target) {
  QUERY_USER_NOTIFICATION_STATE state{};
  if (FAILED(SHQueryUserNotificationState(&state))) return false;
  if (state != QUNS_RUNNING_D3D_FULL_SCREEN) return false;
  if (GetForegroundWindow() != target) return false;
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  GetMonitorInfoW(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), &mi);
  RECT r{};
  GetWindowRect(target, &r);
  const bool covers = r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
                      r.bottom >= mi.rcMonitor.bottom;
  const bool captioned = (GetWindowLongPtrW(target, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
  return covers && !captioned;
}
}  // namespace

WinWindowSystem::WinWindowSystem(MpscQueue<UiMessage>& queue) : queue_(queue) {
  g_self = this;
  self_elevated_ = process_elevated(GetCurrentProcessId()).value_or(false);
  // Foreground changes of every process, always on (hotkeys need them even without a target; the
  // overlay taking focus for the text box must not count as "game in background").
  foreground_hook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, on_event, 0, 0, WINEVENT_OUTOFCONTEXT);
}

WinWindowSystem::~WinWindowSystem() {
  untrack();
  if (foreground_hook_) UnhookWinEvent(foreground_hook_);
  if (g_self == this) g_self = nullptr;
}

WindowInfo WinWindowSystem::describe(HWND h, bool full) const {
  WindowInfo w;
  w.id = to_id(h);
  DWORD pid = 0;
  GetWindowThreadProcessId(h, &pid);
  w.pid = pid;
  bool denied = false;
  w.exe_name = exe_name_of(pid, &denied);
  wchar_t cls[256] = {};
  GetClassNameW(h, cls, 256);
  w.class_name = narrow(cls);
  const int n = GetWindowTextLengthW(h);
  std::wstring title(static_cast<size_t>(n), L'\0');
  if (n > 0) GetWindowTextW(h, title.data(), n + 1);
  w.title = narrow(title);
  w.visible = IsWindowVisible(h) != 0;
  w.minimized = IsIconic(h) != 0;
  w.is_console = lstrcmpiW(cls, L"ConsoleWindowClass") == 0 || lstrcmpiW(cls, L"PseudoConsoleWindow") == 0;
  w.is_tool = (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0;
  RECT rc{};
  GetClientRect(h, &rc);
  POINT tl{rc.left, rc.top}, br{rc.right, rc.bottom};
  ClientToScreen(h, &tl);
  ClientToScreen(h, &br);
  w.client_rect = {tl.x, tl.y, br.x - tl.x, br.y - tl.y};
  WINDOWPLACEMENT wp{};
  wp.length = sizeof(wp);
  if (GetWindowPlacement(h, &wp)) {
    const RECT& r = wp.rcNormalPosition;
    w.restored_rect = {r.left, r.top, r.right - r.left, r.bottom - r.top};
  }
  w.monitor_id = static_cast<std::uint64_t>(reinterpret_cast<uintptr_t>(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST)));
  w.scale = GetDpiForWindow(h) / 96.0;
  if (full) {
    w.exclusive_fullscreen = exclusive_fullscreen(h);
    if (pid != GetCurrentProcessId()) {
      // Token unreadable while we are not elevated: the game most likely runs elevated (UIPI then
      // blocks our keyboard hook and focus changes over it). Protected (anti-cheat) processes can
      // look the same, hence the cautious wording of the notification.
      const auto elevated = process_elevated(pid);
      w.access_mismatch = elevated ? (*elevated != self_elevated_) : !self_elevated_;
    }
  }
  return w;
}

std::vector<WindowInfo> WinWindowSystem::list_top_level() {
  struct Ctx {
    const WinWindowSystem* self;
    std::vector<WindowInfo> out;
  } ctx{this, {}};
  EnumWindows(
      [](HWND h, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) != nullptr) return TRUE;
        BOOL cloaked = FALSE;  // UWP / virtual-desktop windows that are "visible" but not shown
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
        c->out.push_back(c->self->describe(h, false));
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&ctx));
  return ctx.out;
}

std::optional<WindowInfo> WinWindowSystem::info(WindowId id) {
  HWND h = to_hwnd(id);
  if (!h || !IsWindow(h)) return std::nullopt;
  return describe(h, true);
}

WindowId WinWindowSystem::foreground() { return to_id(GetForegroundWindow()); }

std::uint32_t WinWindowSystem::self_pid() { return GetCurrentProcessId(); }

void WinWindowSystem::track(WindowId id) {
  untrack();
  tracked_ = to_hwnd(id);
  DWORD pid = 0;
  GetWindowThreadProcessId(tracked_, &pid);
  const DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
  hooks_[0] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, on_event, pid, 0, flags);
  hooks_[1] = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, on_event, pid, 0, flags);
  hooks_[2] = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_DESTROY, nullptr, on_event, pid, 0, flags);
}

void WinWindowSystem::untrack() {
  for (auto& h : hooks_) {
    if (h) UnhookWinEvent(h);
    h = nullptr;
  }
  tracked_ = nullptr;
}

void CALLBACK WinWindowSystem::on_event(HWINEVENTHOOK, DWORD event, HWND h, LONG id_object, LONG id_child, DWORD, DWORD) {
  WinWindowSystem* self = g_self;
  if (!self) return;
  if (event == EVENT_SYSTEM_FOREGROUND) {
    self->queue_.push(WindowEvent{WindowEvent::Kind::Foreground, to_id(h)});
    return;
  }
  if (!self->tracked_) return;
  if (h != self->tracked_ || id_object != OBJID_WINDOW || id_child != CHILDID_SELF) return;
  WindowEvent::Kind kind = WindowEvent::Kind::Geometry;
  switch (event) {
    case EVENT_SYSTEM_MINIMIZESTART: kind = WindowEvent::Kind::Minimized; break;
    case EVENT_SYSTEM_MINIMIZEEND: kind = WindowEvent::Kind::Restored; break;
    case EVENT_OBJECT_DESTROY: kind = WindowEvent::Kind::Destroyed; break;
    default: break;
  }
  self->queue_.push(WindowEvent{kind, to_id(h)});
}

}  // namespace ulana::win32
