// Overlay window: an
// external transparent, topmost, click-through window over the target's client area, drawn with
// a DirectComposition premultiplied-alpha swap chain on the shared D3D11 device. Never injected.
// Without a target it becomes a normal window ("none"). Renders only when the model or the
// geometry changes.
#pragma once

#include <windows.h>
#include <dcomp.h>
#include <dxgi1_2.h>

#include <functional>
#include <string>

#include "core/platform/overlay.hpp"
#include "platform/win32/d3d_device.hpp"
#include "platform/win32/ui_loop.hpp"
#include "ui/fonts.hpp"
#include "ui/overlay_view.hpp"

struct ImGuiContext;

namespace ulana::win32 {

class OverlayWindow final : public IOverlay, public Renderable {
 public:
  OverlayWindow(HINSTANCE instance, D3dDevice& d3d);
  ~OverlayWindow() override;

  bool create(const std::filesystem::path& fonts_dir);
  void destroy();
  HWND hwnd() const { return hwnd_; }
  ui::OverlayView& view() { return view_; }

  // IOverlay
  void attach(WindowId target) override;
  void detach() override;
  void show_normal_window() override;
  void set_visible(bool visible) override;
  bool visible() const override { return shown_; }
  void set_model(const OverlayModel& model) override;
  void set_click_through(bool click_through) override;
  void request_focus() override;
  void release_focus() override;
  void update_geometry() override;
  WindowId window_id() const override { return static_cast<WindowId>(reinterpret_cast<uintptr_t>(hwnd_)); }

  // Renderable
  bool needs_render() const override { return hwnd_ && shown_ && frames_left_ > 0; }
  void render() override;

 private:
  static LRESULT CALLBACK wnd_proc(HWND, UINT, WPARAM, LPARAM);
  LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
  bool create_graphics();
  void resize_buffers(int w, int h);
  void create_rtv();
  void release_rtv();
  void apply_mode();
  void apply_shown();

  HINSTANCE instance_;
  D3dDevice& d3d_;
  HWND hwnd_ = nullptr;
  HWND target_ = nullptr;
  bool normal_mode_ = false;
  bool want_visible_ = false;
  bool shown_ = false;
  bool interactive_ = false;
  int width_ = 16, height_ = 16;
  float dpi_scale_ = 1.0f;
  int frames_left_ = 0;
  IDXGISwapChain1* swap_chain_ = nullptr;
  ID3D11RenderTargetView* rtv_ = nullptr;
  IDCompositionDevice* dcomp_ = nullptr;
  IDCompositionTarget* dcomp_target_ = nullptr;
  IDCompositionVisual* dcomp_visual_ = nullptr;
  ImGuiContext* ctx_ = nullptr;
  ui::Fonts fonts_;
  ui::OverlayView view_;
  OverlayModel model_;
};

}  // namespace ulana::win32
