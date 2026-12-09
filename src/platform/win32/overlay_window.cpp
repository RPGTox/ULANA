#include "platform/win32/overlay_window.hpp"

#include <algorithm>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include "core/log/log.hpp"
#include "ui/theme.hpp"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace ulana::win32 {

namespace {
constexpr wchar_t kClass[] = L"ULANA.Overlay";
// Layered + no redirection bitmap: content comes only from DirectComposition (per-pixel alpha).
constexpr DWORD kExOverlay = WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED;
constexpr DWORD kExPassive = WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;  // click-through, never activated
constexpr DWORD kExNormal = WS_EX_NOREDIRECTIONBITMAP | WS_EX_APPWINDOW;
constexpr int kFrames = 3;

template <class T>
void release(T*& p) {
  if (p) {
    p->Release();
    p = nullptr;
  }
}
}  // namespace

OverlayWindow::OverlayWindow(HINSTANCE instance, D3dDevice& d3d) : instance_(instance), d3d_(d3d) {}

OverlayWindow::~OverlayWindow() { destroy(); }

bool OverlayWindow::create(const std::filesystem::path& fonts_dir) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = instance_;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  RegisterClassExW(&wc);
  hwnd_ = CreateWindowExW(kExOverlay | kExPassive, kClass, L"ULANA overlay", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr,
                          instance_, this);
  if (!hwnd_) return false;
  SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
  if (!create_graphics()) {
    log::error("overlay", "overlay graphics (DirectComposition) could not be created");
    return false;
  }

  ImGuiContext* previous = ImGui::GetCurrentContext();
  ctx_ = ImGui::CreateContext();
  ImGui::SetCurrentContext(ctx_);
  ImGui::GetIO().IniFilename = nullptr;  // element positions are settings, not imgui.ini
  ui::apply_theme(ImGui::GetStyle());
  if (!ui::load_fonts(fonts_dir, fonts_)) log::warn("overlay", "Noto Sans fonts not found: ASCII-only fallback font");
  ImGui_ImplWin32_Init(hwnd_);
  ImGui_ImplDX11_Init(d3d_.device(), d3d_.context());
  ImGui::SetCurrentContext(previous);
  return true;
}

bool OverlayWindow::create_graphics() {
  IDXGIDevice* dxgi_device = nullptr;
  IDXGIAdapter* adapter = nullptr;
  IDXGIFactory2* factory = nullptr;
  d3d_.device()->QueryInterface(IID_PPV_ARGS(&dxgi_device));
  dxgi_device->GetAdapter(&adapter);
  adapter->GetParent(IID_PPV_ARGS(&factory));
  DXGI_SWAP_CHAIN_DESC1 sd{};
  sd.Width = static_cast<UINT>(width_);
  sd.Height = static_cast<UINT>(height_);
  sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.BufferCount = 2;
  sd.Scaling = DXGI_SCALING_STRETCH;
  sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
  sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
  HRESULT hr = factory->CreateSwapChainForComposition(d3d_.device(), &sd, nullptr, &swap_chain_);
  if (SUCCEEDED(hr)) hr = DCompositionCreateDevice(dxgi_device, IID_PPV_ARGS(&dcomp_));
  if (SUCCEEDED(hr)) hr = dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &dcomp_target_);
  if (SUCCEEDED(hr)) hr = dcomp_->CreateVisual(&dcomp_visual_);
  if (SUCCEEDED(hr)) hr = dcomp_visual_->SetContent(swap_chain_);
  if (SUCCEEDED(hr)) hr = dcomp_target_->SetRoot(dcomp_visual_);
  if (SUCCEEDED(hr)) hr = dcomp_->Commit();
  release(factory);
  release(adapter);
  release(dxgi_device);
  if (FAILED(hr)) return false;
  create_rtv();
  return true;
}

void OverlayWindow::create_rtv() {
  ID3D11Texture2D* back = nullptr;
  if (SUCCEEDED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&back)))) {
    d3d_.device()->CreateRenderTargetView(back, nullptr, &rtv_);
    back->Release();
  }
}

void OverlayWindow::release_rtv() { release(rtv_); }

void OverlayWindow::resize_buffers(int w, int h) {
  w = std::max(1, w);
  h = std::max(1, h);
  if (w == width_ && h == height_) return;
  width_ = w;
  height_ = h;
  release_rtv();
  swap_chain_->ResizeBuffers(0, static_cast<UINT>(w), static_cast<UINT>(h), DXGI_FORMAT_UNKNOWN, 0);
  create_rtv();
}

void OverlayWindow::destroy() {
  if (!hwnd_) return;
  if (ctx_) {
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(ctx_);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(ctx_);
    ImGui::SetCurrentContext(previous == ctx_ ? nullptr : previous);
    ctx_ = nullptr;
  }
  release_rtv();
  release(dcomp_visual_);
  release(dcomp_target_);
  release(dcomp_);
  release(swap_chain_);
  DestroyWindow(hwnd_);
  hwnd_ = nullptr;
}

void OverlayWindow::apply_mode() {
  LONG_PTR style = normal_mode_ ? (WS_OVERLAPPEDWINDOW) : WS_POPUP;
  LONG_PTR ex = normal_mode_ ? kExNormal : (kExOverlay | (interactive_ ? 0 : kExPassive));
  SetWindowLongPtrW(hwnd_, GWL_STYLE, style | (shown_ ? WS_VISIBLE : 0));
  SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
  if (!normal_mode_) SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
  SetWindowTextW(hwnd_, normal_mode_ ? L"ULANA" : L"ULANA overlay");
  SetWindowPos(hwnd_, normal_mode_ ? HWND_NOTOPMOST : HWND_TOPMOST, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void OverlayWindow::attach(WindowId target) {
  const bool was_normal = normal_mode_;
  target_ = reinterpret_cast<HWND>(static_cast<uintptr_t>(target));
  normal_mode_ = false;
  if (was_normal) apply_mode();
  update_geometry();
}

void OverlayWindow::detach() {
  target_ = nullptr;
  set_visible(false);
}

void OverlayWindow::show_normal_window() {
  target_ = nullptr;
  if (!normal_mode_) {
    normal_mode_ = true;
    apply_mode();
    // A readable default size on the primary monitor.
    const int w = 960, h = 540;
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    SetWindowPos(hwnd_, nullptr, wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2, w, h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
  }
  RECT rc;
  GetClientRect(hwnd_, &rc);
  resize_buffers(rc.right - rc.left, rc.bottom - rc.top);
  dpi_scale_ = GetDpiForWindow(hwnd_) / 96.0f;
  frames_left_ = kFrames;
}

void OverlayWindow::apply_shown() {
  const bool show = want_visible_ && (target_ || normal_mode_);
  if (show == shown_) return;
  shown_ = show;
  ShowWindow(hwnd_, show ? (normal_mode_ ? SW_SHOW : SW_SHOWNOACTIVATE) : SW_HIDE);
  if (show) frames_left_ = kFrames;
}

void OverlayWindow::set_visible(bool visible) {
  want_visible_ = visible;
  apply_shown();
}

void OverlayWindow::update_geometry() {
  if (!hwnd_ || normal_mode_ || !target_) return;
  RECT r{};
  GetClientRect(target_, &r);
  POINT tl{r.left, r.top}, br{r.right, r.bottom};
  ClientToScreen(target_, &tl);
  ClientToScreen(target_, &br);
  const int w = std::max<LONG>(1, br.x - tl.x), h = std::max<LONG>(1, br.y - tl.y);
  SetWindowPos(hwnd_, HWND_TOPMOST, tl.x, tl.y, w, h, SWP_NOACTIVATE);
  resize_buffers(w, h);
  dpi_scale_ = GetDpiForWindow(target_) / 96.0f;
  frames_left_ = kFrames;
}

void OverlayWindow::set_model(const OverlayModel& model) {
  model_ = model;
  frames_left_ = kFrames;
}

void OverlayWindow::set_click_through(bool click_through) {
  if (normal_mode_) return;
  const bool interactive = !click_through;
  if (interactive == interactive_) return;
  interactive_ = interactive;
  LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
  ex = interactive ? (ex & ~static_cast<LONG_PTR>(kExPassive)) : (ex | kExPassive);
  SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
  SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void OverlayWindow::request_focus() {
  // Window-focus mode: make the overlay clickable and take the keyboard focus. Windows
  // only lets the foreground thread move the foreground: attach to it for the call.
  set_click_through(false);
  HWND fg = GetForegroundWindow();
  const DWORD fg_thread = GetWindowThreadProcessId(fg, nullptr);
  const DWORD me = GetCurrentThreadId();
  if (fg_thread && fg_thread != me && AttachThreadInput(me, fg_thread, TRUE)) {
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    AttachThreadInput(me, fg_thread, FALSE);
  } else {
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
  }
  frames_left_ = kFrames;
}

void OverlayWindow::release_focus() {
  set_click_through(true);
  if (target_) SetForegroundWindow(target_);
  frames_left_ = kFrames;
}

void OverlayWindow::render() {
  if (!hwnd_) return;
  --frames_left_;
  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(ctx_);
  ImGui_ImplDX11_NewFrame();
  ImGui_ImplWin32_NewFrame();
  ImGui::NewFrame();
  view_.draw(model_, static_cast<float>(width_), static_cast<float>(height_), dpi_scale_, fonts_);
  ImGui::Render();
  const float clear[4] = {0, 0, 0, 0};  // fully transparent (premultiplied)
  d3d_.context()->OMSetRenderTargets(1, &rtv_, nullptr);
  d3d_.context()->ClearRenderTargetView(rtv_, clear);
  D3D11_VIEWPORT vp{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
  d3d_.context()->RSSetViewports(1, &vp);
  ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
  swap_chain_->Present(1, 0);
  dcomp_->Commit();
  if (model_.textbox.focus_mode && model_.textbox.open && ImGui::IsAnyItemActive()) frames_left_ = std::max(frames_left_, 1);
  ImGui::SetCurrentContext(previous);
}

LRESULT CALLBACK OverlayWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
  }
  auto* self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self && self->hwnd_ == hwnd) return self->handle(msg, wp, lp);
  return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT OverlayWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
  if (!normal_mode_ && !interactive_) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
  }
  if (ctx_) {
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(ctx_);
    const LRESULT r = ImGui_ImplWin32_WndProcHandler(hwnd_, msg, wp, lp);
    ImGui::SetCurrentContext(previous);
    if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) || msg == WM_CHAR)
      frames_left_ = kFrames;
    if (r) return r;
  }
  switch (msg) {
    case WM_SIZE:
      if (normal_mode_ && swap_chain_ && wp != SIZE_MINIMIZED) {
        resize_buffers(LOWORD(lp), HIWORD(lp));
        frames_left_ = kFrames;
      }
      return 0;
    case WM_DPICHANGED:
      if (normal_mode_) {
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        dpi_scale_ = HIWORD(wp) / 96.0f;
      }
      frames_left_ = kFrames;
      return 0;
    case WM_CLOSE:
      return 0;  // the overlay is hidden from the tray menu, never closed
    default: break;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace ulana::win32
