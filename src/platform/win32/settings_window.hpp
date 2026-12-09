// Settings window: a normal resizable window (never the overlay)
// with its own flip-model swap chain on the shared D3D11 device and its own ImGui context.
// Renders only on input or when the App asks; layout in user/imgui.ini written through
// IFileSystem (io.IniFilename = nullptr); window rect in app.ini (settings_window_rect).
#pragma once

#include <windows.h>
#include <dxgi1_2.h>

#include <memory>

#include "core/app/app.hpp"
#include "core/platform/services.hpp"
#include "platform/win32/d3d_device.hpp"
#include "platform/win32/ui_loop.hpp"
#include "ui/fonts.hpp"
#include "ui/settings_view.hpp"

struct ImGuiContext;

namespace ulana::win32 {

class SettingsWindow final : public ISettingsWindow, public Renderable {
 public:
  SettingsWindow(HINSTANCE instance, D3dDevice& d3d);
  ~SettingsWindow() override;

  // Must be called once the App exists (the view draws the App's state).
  void set_app(App* app);
  void destroy();

  // ISettingsWindow
  void show() override;
  void hide() override;
  bool is_open() const override;
  void request_redraw() override;

  // Renderable
  bool needs_render() const override { return hwnd_ && visible_ && frames_left_ > 0; }
  void render() override;

 private:
  static LRESULT CALLBACK wnd_proc(HWND, UINT, WPARAM, LPARAM);
  LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
  bool create();
  void create_rtv();
  void release_rtv();
  void apply_scale();
  void save_rect();
  void save_imgui_ini();

  HINSTANCE instance_;
  D3dDevice& d3d_;
  App* app_ = nullptr;
  std::unique_ptr<ui::SettingsView> view_;
  HWND hwnd_ = nullptr;
  IDXGISwapChain1* swap_chain_ = nullptr;
  ID3D11RenderTargetView* rtv_ = nullptr;
  ImGuiContext* ctx_ = nullptr;
  ui::Fonts fonts_;
  bool visible_ = false;
  int frames_left_ = 0;
  float applied_scale_ = 0;
};

}  // namespace ulana::win32
