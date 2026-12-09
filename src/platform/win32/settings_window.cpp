#include "platform/win32/settings_window.hpp"

#include <cstdio>
#include <format>

#include <dwmapi.h>
#include <shellapi.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include "core/log/log.hpp"
#include "core/text.hpp"
#include "platform/win32/resource_ids.hpp"
#include "ui/theme.hpp"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace ulana::win32 {

namespace {
constexpr wchar_t kClass[] = L"ULANA.Settings";
constexpr int kFrames = 3;  // frames rendered after an event (ImGui settles in 2-3 frames)
}  // namespace

SettingsWindow::SettingsWindow(HINSTANCE instance, D3dDevice& d3d) : instance_(instance), d3d_(d3d) {}

SettingsWindow::~SettingsWindow() { destroy(); }

void SettingsWindow::set_app(App* app) {
  app_ = app;
  view_ = std::make_unique<ui::SettingsView>(*app);
}

bool SettingsWindow::create() {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = instance_;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(kIconApp), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                           GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
  wc.hIconSm = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(kIconApp), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                             GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
  wc.lpszClassName = kClass;
  RegisterClassExW(&wc);

  int x = CW_USEDEFAULT, y = CW_USEDEFAULT, w = 1170, h = 832;
  if (app_) {
    int rx, ry, rw, rh;
    if (std::sscanf(app_->app_settings().get_string("settings_window_rect").c_str(), "%d,%d,%d,%d", &rx, &ry, &rw, &rh) == 4 &&
        rw >= 400 && rh >= 300) {
      // Only reuse the rect when it is still on a monitor (monitor unplugged since).
      RECT r{rx, ry, rx + rw, ry + rh};
      if (MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) {
        x = rx;
        y = ry;
        w = rw;
        h = rh;
      }
    }
  }
  hwnd_ = CreateWindowExW(0, kClass, L"ULANA", WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr, nullptr, instance_, this);
  if (!hwnd_) return false;
  // A dark title bar in the window's grey (Windows 10 2004+ / 11; ignored by older versions).
  const BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
  const COLORREF caption = RGB(0x1B, 0x1A, 0x1F), border = RGB(0x38, 0x33, 0x42);
  DwmSetWindowAttribute(hwnd_, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
  DwmSetWindowAttribute(hwnd_, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
  // A .zip dropped on the window opens the import window. When ULANA runs elevated,
  // Windows filters drops from Explorer unless these messages are allowed through.
  DragAcceptFiles(hwnd_, TRUE);
  ChangeWindowMessageFilterEx(hwnd_, WM_DROPFILES, MSGFLT_ALLOW, nullptr);
  ChangeWindowMessageFilterEx(hwnd_, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
  ChangeWindowMessageFilterEx(hwnd_, 0x0049 /* WM_COPYGLOBALDATA */, MSGFLT_ALLOW, nullptr);

  IDXGIDevice* dxgi_device = nullptr;
  IDXGIAdapter* adapter = nullptr;
  IDXGIFactory2* factory = nullptr;
  d3d_.device()->QueryInterface(IID_PPV_ARGS(&dxgi_device));
  dxgi_device->GetAdapter(&adapter);
  adapter->GetParent(IID_PPV_ARGS(&factory));
  DXGI_SWAP_CHAIN_DESC1 sd{};
  sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.BufferCount = 2;
  sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  const HRESULT hr = factory->CreateSwapChainForHwnd(d3d_.device(), hwnd_, &sd, nullptr, nullptr, &swap_chain_);
  factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
  factory->Release();
  adapter->Release();
  dxgi_device->Release();
  if (FAILED(hr)) {
    log::error("settings", "settings window swap chain failed (0x{:08X})", static_cast<unsigned>(hr));
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    return false;
  }
  create_rtv();

  ImGuiContext* previous = ImGui::GetCurrentContext();
  ctx_ = ImGui::CreateContext();
  ImGui::SetCurrentContext(ctx_);
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;  // never the working directory
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  if (app_) {
    if (auto ini = app_->fs().read_text(app_->root().imgui_ini())) ImGui::LoadIniSettingsFromMemory(ini->data(), ini->size());
    if (!ui::load_fonts(app_->root().fonts_dir(), fonts_)) log::warn("settings", "Noto Sans fonts not found in fonts/: ASCII-only fallback font");
  }
  ImGui_ImplWin32_Init(hwnd_);
  ImGui_ImplDX11_Init(d3d_.device(), d3d_.context());
  apply_scale();
  ImGui::SetCurrentContext(previous);
  return true;
}

void SettingsWindow::apply_scale() {
  const float dpi = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
  const float user = app_ ? static_cast<float>(app_->app_settings().get_float("ui_scale")) : 1.0f;
  const float scale = dpi * user;
  if (scale == applied_scale_) return;
  applied_scale_ = scale;
  ImGuiStyle style;
  ui::apply_theme(style);  // dark grey and dark purple
  style.ScaleAllSizes(scale);
  style.FontScaleDpi = scale;
  ImGui::GetStyle() = style;
}

void SettingsWindow::create_rtv() {
  ID3D11Texture2D* back = nullptr;
  if (SUCCEEDED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&back)))) {
    d3d_.device()->CreateRenderTargetView(back, nullptr, &rtv_);
    back->Release();
  }
}

void SettingsWindow::release_rtv() {
  if (rtv_) {
    rtv_->Release();
    rtv_ = nullptr;
  }
}

void SettingsWindow::destroy() {
  if (!hwnd_) return;
  save_rect();
  if (ctx_) {
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(ctx_);
    save_imgui_ini();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(ctx_);
    ImGui::SetCurrentContext(previous == ctx_ ? nullptr : previous);
    ctx_ = nullptr;
  }
  release_rtv();
  if (swap_chain_) {
    swap_chain_->Release();
    swap_chain_ = nullptr;
  }
  DestroyWindow(hwnd_);
  hwnd_ = nullptr;
  visible_ = false;
}

void SettingsWindow::show() {
  if (!hwnd_ && !create()) return;
  ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(hwnd_);
  visible_ = true;
  request_redraw();
}

void SettingsWindow::hide() {
  if (!hwnd_) return;
  save_rect();
  ShowWindow(hwnd_, SW_HIDE);
  visible_ = false;
}

bool SettingsWindow::is_open() const { return hwnd_ && visible_; }

void SettingsWindow::request_redraw() { frames_left_ = kFrames; }

void SettingsWindow::save_rect() {
  if (!hwnd_ || !app_ || IsIconic(hwnd_)) return;
  WINDOWPLACEMENT wp{};
  wp.length = sizeof(wp);
  if (!GetWindowPlacement(hwnd_, &wp)) return;
  const RECT& r = wp.rcNormalPosition;
  app_->app_settings().set("settings_window_rect",
                           std::format("{},{},{},{}", r.left, r.top, r.right - r.left, r.bottom - r.top));
}

void SettingsWindow::save_imgui_ini() {
  if (!app_) return;
  size_t size = 0;
  const char* data = ImGui::SaveIniSettingsToMemory(&size);
  (void)app_->fs().write_atomic(app_->root().imgui_ini(), std::string_view(data, size), "imgui");
  ImGui::GetIO().WantSaveIniSettings = false;
}

void SettingsWindow::render() {
  if (!hwnd_ || !view_) return;
  --frames_left_;
  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(ctx_);
  apply_scale();
  RECT rc;
  GetClientRect(hwnd_, &rc);
  ImGui_ImplDX11_NewFrame();
  ImGui_ImplWin32_NewFrame();
  ImGui::NewFrame();
  view_->draw(static_cast<float>(rc.right - rc.left), static_cast<float>(rc.bottom - rc.top));
  ImGui::Render();
  const float clear[4] = {0.08f, 0.08f, 0.09f, 1.0f};
  d3d_.context()->OMSetRenderTargets(1, &rtv_, nullptr);
  d3d_.context()->ClearRenderTargetView(rtv_, clear);
  ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
  swap_chain_->Present(1, 0);
  if (ImGui::GetIO().WantSaveIniSettings) save_imgui_ini();
  // Keep drawing while the user types or drags (caret, sliders), at the event rate.
  if (ImGui::IsAnyItemActive()) frames_left_ = std::max(frames_left_, 1);
  ImGui::SetCurrentContext(previous);
}

LRESULT CALLBACK SettingsWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
  }
  auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self && self->hwnd_ == hwnd) return self->handle(msg, wp, lp);
  return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SettingsWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
  if (ctx_) {
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(ctx_);
    const LRESULT r = ImGui_ImplWin32_WndProcHandler(hwnd_, msg, wp, lp);
    ImGui::SetCurrentContext(previous);
    if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) ||
        msg == WM_MOUSELEAVE || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_CHAR) {
      request_redraw();
    }
    if (r) return r;
  }
  switch (msg) {
    case WM_SIZE:
      if (swap_chain_ && wp != SIZE_MINIMIZED) {
        release_rtv();
        swap_chain_->ResizeBuffers(0, LOWORD(lp), HIWORD(lp), DXGI_FORMAT_UNKNOWN, 0);
        create_rtv();
        request_redraw();
      }
      return 0;
    case WM_DPICHANGED: {
      const RECT* r = reinterpret_cast<const RECT*>(lp);
      SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      request_redraw();
      return 0;
    }
    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
      mmi->ptMinTrackSize = {520, 360};
      return 0;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(hwnd_, &ps);
      EndPaint(hwnd_, &ps);
      request_redraw();
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_DROPFILES: {
      // The first file only (one game per archive); the App ignores anything but a .zip.
      HDROP drop = reinterpret_cast<HDROP>(wp);
      const UINT len = DragQueryFileW(drop, 0, nullptr, 0);
      if (len > 0) {
        std::wstring file(len + 1, L'\0');
        DragQueryFileW(drop, 0, file.data(), len + 1);
        file.resize(len);
        if (app_) app_->file_dropped(std::filesystem::path(file));
      }
      DragFinish(drop);
      SetForegroundWindow(hwnd_);
      request_redraw();
      return 0;
    }
    case WM_CLOSE:
      hide();
      if (app_) app_->settings_window_closed();  // quits unless "Stay in the tray" is on
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace ulana::win32
