#include "platform/linux/linux_settings_window.hpp"

#include <algorithm>
#include <string_view>

#include <SDL3/SDL_opengl.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include "core/log/log.hpp"
#include "ui/theme.hpp"

namespace ulana::linux_platform {
namespace {
constexpr int kFrames = 3;
}

SettingsWindow::~SettingsWindow() { destroy(); }

void SettingsWindow::set_app(App* app) {
  app_ = app;
  view_ = std::make_unique<ui::SettingsView>(*app);
}

bool SettingsWindow::create() {
  if (window_) return true;
  if (!view_) return false;

  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);

  window_ = SDL_CreateWindow("ULANA", 1170, 832,
                             SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  if (!window_) {
    log::error("settings", "cannot create SDL window: {}", SDL_GetError());
    return false;
  }
  (void)SDL_SetWindowMinimumSize(window_, 520, 360);

  gl_context_ = SDL_GL_CreateContext(window_);
  if (!gl_context_ || !SDL_GL_MakeCurrent(window_, gl_context_)) {
    log::error("settings", "cannot create OpenGL context: {}", SDL_GetError());
    destroy();
    return false;
  }
  (void)SDL_GL_SetSwapInterval(1);

  ImGuiContext* previous = ImGui::GetCurrentContext();
  context_ = ImGui::CreateContext();
  ImGui::SetCurrentContext(context_);
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  ui::apply_theme(ImGui::GetStyle());

  if (app_) {
    if (auto ini = app_->fs().read_text(app_->root().imgui_ini()))
      ImGui::LoadIniSettingsFromMemory(ini->data(), ini->size());
    if (!ui::load_fonts(app_->root().fonts_dir(), fonts_))
      log::warn("settings", "Noto Sans fonts not found in fonts/: using ImGui's default font");
  }

  sdl_backend_initialized_ = ImGui_ImplSDL3_InitForOpenGL(window_, gl_context_);
  if (sdl_backend_initialized_)
    gl_backend_initialized_ = ImGui_ImplOpenGL3_Init("#version 150");

  if (!sdl_backend_initialized_ || !gl_backend_initialized_) {
    log::error("settings", "cannot initialize ImGui SDL3/OpenGL backends");
    if (gl_backend_initialized_) ImGui_ImplOpenGL3_Shutdown();
    if (sdl_backend_initialized_) ImGui_ImplSDL3_Shutdown();
    gl_backend_initialized_ = false;
    sdl_backend_initialized_ = false;
    ImGui::DestroyContext(context_);
    context_ = nullptr;
    ImGui::SetCurrentContext(previous);
    destroy();
    return false;
  }

  ImGui::SetCurrentContext(previous);
  return true;
}

void SettingsWindow::show() {
  if (!create()) return;
  SDL_ShowWindow(window_);
  (void)SDL_RaiseWindow(window_);
  visible_ = true;
  request_redraw();
}

void SettingsWindow::hide() {
  if (!window_) return;
  save_imgui_ini();
  SDL_HideWindow(window_);
  visible_ = false;
}

void SettingsWindow::request_redraw() { frames_left_ = kFrames; }

bool SettingsWindow::handle_event(const SDL_Event& event) {
  if (!window_) return false;

  const Uint32 window_id = SDL_GetWindowID(window_);
  bool belongs_to_window = false;
  switch (event.type) {
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      belongs_to_window = event.window.windowID == window_id;
      break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
      belongs_to_window = event.key.windowID == window_id;
      break;
    case SDL_EVENT_TEXT_INPUT:
      belongs_to_window = event.text.windowID == window_id;
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      belongs_to_window = event.button.windowID == window_id;
      break;
    case SDL_EVENT_MOUSE_MOTION:
      belongs_to_window = event.motion.windowID == window_id;
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      belongs_to_window = event.wheel.windowID == window_id;
      break;
    default:
      break;
  }

  if (context_ && belongs_to_window) {
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(context_);
    ImGui_ImplSDL3_ProcessEvent(&event);
    ImGui::SetCurrentContext(previous);
  }

  if (!belongs_to_window) return false;
  switch (event.type) {
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      hide();
      if (app_) app_->settings_window_closed();
      return true;
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_WHEEL:
      request_redraw();
      break;
    default:
      break;
  }
  return false;
}

void SettingsWindow::save_imgui_ini() {
  if (!app_ || !context_) return;
  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(context_);
  std::size_t size = 0;
  const char* data = ImGui::SaveIniSettingsToMemory(&size);
  (void)app_->fs().write_atomic(app_->root().imgui_ini(), std::string_view(data, size), "imgui");
  ImGui::GetIO().WantSaveIniSettings = false;
  ImGui::SetCurrentContext(previous);
}

void SettingsWindow::destroy() {
  if (context_) {
    ImGuiContext* old_context = context_;
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(old_context);
    save_imgui_ini();
    if (gl_backend_initialized_) ImGui_ImplOpenGL3_Shutdown();
    if (sdl_backend_initialized_) ImGui_ImplSDL3_Shutdown();
    gl_backend_initialized_ = false;
    sdl_backend_initialized_ = false;
    ImGui::DestroyContext(old_context);
    context_ = nullptr;
    ImGui::SetCurrentContext(previous == old_context ? nullptr : previous);
  }

  if (gl_context_) {
    SDL_GL_DestroyContext(gl_context_);
    gl_context_ = nullptr;
  }
  if (window_) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
  }
  visible_ = false;
  frames_left_ = 0;
}

void SettingsWindow::render() {
  if (!window_ || !context_ || !view_ || !gl_context_) return;
  --frames_left_;
  if (!SDL_GL_MakeCurrent(window_, gl_context_)) {
    log::error("settings", "cannot make the OpenGL context current: {}", SDL_GetError());
    frames_left_ = 0;
    return;
  }

  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(context_);
  ImGui_ImplOpenGL3_NewFrame();
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();

  int width = 0, height = 0;
  SDL_GetWindowSize(window_, &width, &height);
  view_->draw(static_cast<float>(width), static_cast<float>(height));
  ImGui::Render();

  int pixel_width = 0, pixel_height = 0;
  SDL_GetWindowSizeInPixels(window_, &pixel_width, &pixel_height);
  glViewport(0, 0, pixel_width, pixel_height);
  glClearColor(0.08f, 0.08f, 0.09f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
  SDL_GL_SwapWindow(window_);

  if (ImGui::GetIO().WantSaveIniSettings) save_imgui_ini();
  if (ImGui::IsAnyItemActive()) frames_left_ = std::max(frames_left_, 1);
  ImGui::SetCurrentContext(previous);
}

}  // namespace ulana::linux_platform
