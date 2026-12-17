#pragma once

#include <SDL3/SDL.h>

#include <memory>

#include "core/app/app.hpp"
#include "core/platform/services.hpp"
#include "platform/linux/linux_ui_loop.hpp"
#include "ui/fonts.hpp"
#include "ui/settings_view.hpp"

struct ImGuiContext;

namespace ulana::linux_platform {

class SettingsWindow final : public ISettingsWindow, public Renderable {
 public:
  SettingsWindow() = default;
  ~SettingsWindow() override;

  void set_app(App* app);
  void destroy();

  void show() override;
  void hide() override;
  bool is_open() const override { return window_ != nullptr && visible_; }
  void request_redraw() override;

  bool handle_event(const SDL_Event& event) override;
  bool needs_render() const override { return window_ != nullptr && visible_ && frames_left_ > 0; }
  void render() override;

 private:
  bool create();
  void save_imgui_ini();

  App* app_ = nullptr;
  std::unique_ptr<ui::SettingsView> view_;
  SDL_Window* window_ = nullptr;
  SDL_GLContext gl_context_ = nullptr;
  ImGuiContext* context_ = nullptr;
  ui::Fonts fonts_;
  bool visible_ = false;
  bool sdl_backend_initialized_ = false;
  bool gl_backend_initialized_ = false;
  int frames_left_ = 0;
};

}  // namespace ulana::linux_platform
