#include "platform/linux/linux_ui_loop.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace ulana::linux_platform {

UiLoop::~UiLoop() {
  queue_.set_wake({});
  if (created_) SDL_Quit();
}

bool UiLoop::create(std::string* error) {
  if (created_) return true;
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
    if (error) *error = SDL_GetError();
    return false;
  }

  wake_event_type_ = SDL_RegisterEvents(1);
  if (wake_event_type_ == static_cast<Uint32>(-1)) {
    if (error) *error = SDL_GetError();
    SDL_Quit();
    return false;
  }

  created_ = true;
  queue_.set_wake([this] { wake(); });
  return true;
}

void UiLoop::wake() {
  if (!created_ || wake_event_type_ == 0) return;
  SDL_Event event{};
  event.type = wake_event_type_;
  (void)SDL_PushEvent(&event);
}

void UiLoop::wake_at(std::chrono::steady_clock::time_point time) {
  if (!wake_ || time < *wake_) wake_ = time;
  wake();
}

void UiLoop::request_quit(int exit_code) {
  quit_ = true;
  exit_code_ = exit_code;
  wake();
}

void UiLoop::dispatch(const SDL_Event& event) {
  if (event.type == SDL_EVENT_QUIT) {
    request_quit(0);
    return;
  }
  if (event.type == wake_event_type_) return;

  for (auto* renderable : renderables_) {
    if (renderable->handle_event(event)) break;
  }
}

int UiLoop::run(const std::function<void(const UiMessage&)>& on_message, const std::function<void()>& on_tick) {
  while (!quit_) {
    int timeout_ms = 1000;
    if (wake_) {
      const auto remaining =
          std::chrono::duration_cast<std::chrono::milliseconds>(*wake_ - std::chrono::steady_clock::now()).count();
      timeout_ms = remaining <= 0 ? 0 : static_cast<int>(std::min<long long>(remaining, std::numeric_limits<int>::max()));
    }
    for (const auto* renderable : renderables_) {
      if (renderable->needs_render()) {
        timeout_ms = 0;
        break;
      }
    }

    SDL_Event event{};
    if (SDL_WaitEventTimeout(&event, timeout_ms)) {
      dispatch(event);
      while (SDL_PollEvent(&event)) dispatch(event);
    }

    queue_.drain([&](UiMessage message) { on_message(message); });
    if (quit_) break;

    if (wake_ && std::chrono::steady_clock::now() >= *wake_) {
      wake_.reset();
      on_tick();
    }

    for (auto* renderable : renderables_) {
      if (renderable->needs_render()) renderable->render();
    }
  }
  return exit_code_;
}

}  // namespace ulana::linux_platform
