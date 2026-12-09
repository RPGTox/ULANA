#include "platform/win32/tray.hpp"

#include <windowsx.h>

#include "core/log/log.hpp"
#include "platform/win32/resource_ids.hpp"
#include "platform/win32/ui_loop.hpp"
#include "platform/win32/win_util.hpp"

namespace ulana::win32 {

namespace {
constexpr UINT kIconId = 1;
enum MenuId : UINT {
  kToggleOverlay = 100,
  kSettings,
  kMic,
  kUserFolder,
  kLogs,
  kQuit,
  kAttachAuto,
  kAttachNone,
  kAttachFirst = 1000,  // + window index
};

void copy_trunc(wchar_t* dst, size_t cap, const std::wstring& src) {
  const size_t n = std::min(src.size(), cap - 1);
  wmemcpy(dst, src.data(), n);
  dst[n] = L'\0';
}
}  // namespace

WinTray::~WinTray() { destroy(); }

bool WinTray::create(HINSTANCE instance, MpscQueue<UiMessage>& queue) {
  instance_ = instance;
  queue_ = &queue;
  taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");
  const int cx = GetSystemMetrics(SM_CXSMICON), cy = GetSystemMetrics(SM_CYSMICON);
  const int ids[4] = {kIconIdle, kIconConnected, kIconConversation, kIconError};
  for (int i = 0; i < 4; ++i) {
    icons_[i] = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(ids[i]), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR));
  }
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = instance;
  wc.lpszClassName = L"ULANA.Tray";
  RegisterClassExW(&wc);
  // A hidden top-level window (not message-only): popup menus need a window that can be foreground.
  hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"ULANA tray", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                          instance, this);
  if (!hwnd_) return false;
  return add_icon();
}

void WinTray::destroy() {
  if (added_) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    added_ = false;
  }
  if (hwnd_) {
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
  }
  for (auto& i : icons_) {
    if (i) DestroyIcon(i);
    i = nullptr;
  }
}

HICON WinTray::icon_for(TrayState s) const {
  HICON h = icons_[static_cast<int>(s)];
  return h ? h : LoadIconW(nullptr, IDI_APPLICATION);
}

bool WinTray::add_icon() {
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = hwnd_;
  nid.uID = kIconId;
  nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
  nid.uCallbackMessage = WM_APP_TRAY;
  nid.hIcon = icon_for(state_);
  copy_trunc(nid.szTip, std::size(nid.szTip), tooltip_);
  if (!Shell_NotifyIconW(NIM_ADD, &nid)) {
    log::warn("tray", "tray icon could not be added: {}", last_error_text());
    return false;
  }
  nid.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &nid);
  added_ = true;
  return true;
}

void WinTray::set_state(TrayState state) {
  if (state == state_ && added_) return;
  state_ = state;
  if (!added_) return;
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = hwnd_;
  nid.uID = kIconId;
  nid.uFlags = NIF_ICON;
  nid.hIcon = icon_for(state_);
  Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void WinTray::set_tooltip(const std::string& text) {
  const std::wstring w = widen(text);
  if (w == tooltip_) return;
  tooltip_ = w;
  if (!added_) return;
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = hwnd_;
  nid.uID = kIconId;
  nid.uFlags = NIF_TIP | NIF_SHOWTIP;
  copy_trunc(nid.szTip, std::size(nid.szTip), tooltip_);
  Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void WinTray::set_menu(const TrayMenuModel& model) { menu_ = model; }

void WinTray::show_menu() {
  if (provider_) menu_.windows = provider_();
  HMENU menu = CreatePopupMenu();
  HMENU attach = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING, kToggleOverlay, menu_.overlay_visible ? L"Hide overlay" : L"Show overlay");
  AppendMenuW(menu, MF_STRING, kSettings, L"Settings\x2026");
  AppendMenuW(attach, MF_STRING | (menu_.automatic_target ? MF_CHECKED : 0), kAttachAuto, L"Automatic (game profiles)");
  AppendMenuW(attach, MF_STRING, kAttachNone, L"None (normal window)");
  if (!menu_.windows.empty()) AppendMenuW(attach, MF_SEPARATOR, 0, nullptr);
  for (size_t i = 0; i < menu_.windows.size() && i < 40; ++i) {
    std::wstring label = widen(menu_.windows[i].label);
    if (label.size() > 80) label = label.substr(0, 79) + L"\x2026";
    AppendMenuW(attach, MF_STRING, kAttachFirst + static_cast<UINT>(i), label.c_str());
  }
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(attach), L"Attach to window");
  AppendMenuW(menu, MF_STRING | (menu_.mic_available ? 0 : MF_GRAYED) | (menu_.mic_on ? MF_CHECKED : 0), kMic,
              menu_.mic_available ? L"Microphone on" : L"Microphone on (no microphone)");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kUserFolder, L"Open user folder");
  AppendMenuW(menu, MF_STRING, kLogs, L"Open logs");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kQuit, L"Quit");

  POINT pt;
  GetCursorPos(&pt);
  SetForegroundWindow(hwnd_);  // required so the menu closes when clicking elsewhere
  const UINT cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, hwnd_, nullptr);
  PostMessageW(hwnd_, WM_NULL, 0, 0);
  DestroyMenu(menu);  // also destroys the submenu

  TrayCommand c;
  switch (cmd) {
    case 0: return;
    case kToggleOverlay: c.kind = TrayCommand::Kind::ToggleOverlay; break;
    case kSettings: c.kind = TrayCommand::Kind::OpenSettings; break;
    case kUserFolder: c.kind = TrayCommand::Kind::OpenUserFolder; break;
    case kLogs: c.kind = TrayCommand::Kind::OpenLogs; break;
    case kMic: c.kind = TrayCommand::Kind::ToggleMic; break;
    case kQuit: c.kind = TrayCommand::Kind::Quit; break;
    case kAttachAuto: c.kind = TrayCommand::Kind::AttachAuto; break;
    case kAttachNone: c.kind = TrayCommand::Kind::AttachNone; break;
    default:
      if (cmd >= kAttachFirst && cmd - kAttachFirst < menu_.windows.size()) {
        c.kind = TrayCommand::Kind::AttachWindow;
        c.window = menu_.windows[cmd - kAttachFirst].id;
      } else {
        return;
      }
  }
  queue_->push(c);
}

LRESULT CALLBACK WinTray::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
  }
  auto* self = reinterpret_cast<WinTray*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self) {
    if (msg == self->taskbar_created_ && self->taskbar_created_ != 0) {
      self->added_ = false;  // Explorer restarted
      self->add_icon();
      log::info("tray", "taskbar restarted: tray icon added again");
      return 0;
    }
    if (msg == WM_APP_TRAY) {
      switch (LOWORD(lp)) {
        case WM_CONTEXTMENU:
        case WM_RBUTTONUP: self->show_menu(); break;
        case NIN_SELECT:
        case NIN_KEYSELECT:
        case WM_LBUTTONDBLCLK: self->queue_->push(TrayCommand{TrayCommand::Kind::OpenSettings}); break;
        default: break;
      }
      return 0;
    }
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace ulana::win32
