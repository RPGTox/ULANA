#pragma once

#include <SDL3/SDL.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/app/messages.hpp"
#include "core/platform/services.hpp"
#include "core/queue.hpp"

namespace ulana::linux_platform {

class Renderable {
 public:
  virtual ~Renderable() = default;
  virtual bool handle_event(const SDL_Event& event) = 0;
  virtual bool needs_render() const = 0;
  virtual void render() = 0;
};

class UiLoop final : public IWakeTimer {
 public:
  UiLoop() = default;
  ~UiLoop() override;

  bool create(std::string* error = nullptr);
  MpscQueue<UiMessage>& queue() { return queue_; }
  void add_renderable(Renderable* renderable) { renderables_.push_back(renderable); }
  int run(const std::function<void(const UiMessage&)>& on_message, const std::function<void()>& on_tick);

  void wake_at(std::chrono::steady_clock::time_point time) override;
  void request_quit(int exit_code) override;

 private:
  void wake();
  void dispatch(const SDL_Event& event);

  MpscQueue<UiMessage> queue_;
  std::vector<Renderable*> renderables_;
  Uint32 wake_event_type_ = 0;
  std::optional<std::chrono::steady_clock::time_point> wake_;
  bool created_ = false;
  bool quit_ = false;
  int exit_code_ = 0;
};

}  // namespace ulana::linux_platform
