// An App with the game protocol on an in-memory transport: the real schemas, the shipped Generic and BG3
// profiles, a fake LLM, the engine on the caller's thread. The test plays the game: deliver() sends a message,
// take() returns what ULANA sent (parsed), pump() runs the engine and the UI tasks.
#pragma once

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/app/app.hpp"
#include "core/llm/fake_llm.hpp"
#include "core/platform/fakes.hpp"
#include "core/protocol/memory_transport.hpp"
#include "protocol_test_support.hpp"

namespace protocol_test {

inline ulana::PlatformCapabilities rig_caps() {
  ulana::PlatformCapabilities c;
  c.global_keys = c.key_capture = c.overlay_over_window = c.window_tracking = c.tray = true;
  c.path_case_insensitive = true;
  c.platform_key = "windows";
  return c;
}

inline void seed_profile(ulana::FakeFileSystem& fs, const char* game) {
  const auto src = std::filesystem::path(ULANA_SOURCE_DIR) / "games" / game;
  for (const auto& e : std::filesystem::recursive_directory_iterator(src)) {
    if (!e.is_regular_file()) continue;
    fs.seed(P("D:/ulana/games") / game / e.path().lexically_relative(src), read_repo(e.path()));
  }
}

struct AppRig {
  ulana::FakeFileSystem fs{true};
  ulana::FakeClock clock;
  ulana::FakeShell shell;
  ulana::FakeWakeTimer timer;
  ulana::FakeTray tray;
  ulana::llm::FakeLlm llm;
  std::mutex mu;
  std::vector<ulana::UiTask> tasks;
  std::unique_ptr<ulana::App> app;
  ulana::protocol::MemoryTransport* game = nullptr;  // owned by the App
  int seq = 0;
  std::string session = "s1";

  explicit AppRig(bool start = true) {
    seed_profile(fs, "generic");
    seed_profile(fs, "bg3");
    seed_schemas(fs);
    app = std::make_unique<ulana::App>(ulana::AppPlatform{.fs = fs,
                                                          .clock = clock,
                                                          .caps = rig_caps(),
                                                          .shell = shell,
                                                          .timer = timer,
                                                          .tray = &tray,
                                                          .llm = &llm,
                                                          .post = [this](ulana::UiTask t) {
                                                            std::lock_guard lock(mu);
                                                            tasks.push_back(std::move(t));
                                                          },
                                                          .engine_threading = ulana::engine::Engine::Threading::Manual});
    auto t = std::make_unique<ulana::protocol::MemoryTransport>();
    game = t.get();
    app->set_game_transport_for_tests(std::move(t));
    if (start) REQUIRE(app->start(P("D:/ulana")).ok);
  }
  ~AppRig() { app->shutdown(); }

  void pump() {
    for (int i = 0; i < 100; ++i) {
      if (app->conversation()) app->conversation()->run_engine_until_idle();
      std::vector<ulana::UiTask> t;
      {
        std::lock_guard lock(mu);
        t.swap(tasks);
      }
      if (t.empty()) return;
      for (auto& x : t) x.run();
    }
  }
  // Waits for a background summary to end (memories written on the worker).
  void settle() {
    pump();
    for (int i = 0; i < 300 && app->conversation() && app->conversation()->snapshot()->summarizing; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      pump();
    }
  }
  std::string next_id() { return std::format("{}_{:06}", session, ++seq); }

  // Sends one message from the game; returns its id.
  std::string send(const std::string& type, nlohmann::json data) {
    const std::string id = next_id();
    game->deliver(msg(type, std::move(data), id, session));
    pump();
    return id;
  }
  void connect(nlohmann::json capabilities = nlohmann::json::object(), const std::string& game_id = "bg3") {
    if (!capabilities.is_object()) capabilities = nlohmann::json::object();  // {} reads as null
    game->connect();
    send("hello_ULANA", {{"protocol", 1}, {"game_id", game_id}, {"mod_version", "1.0"}, {"game_session", session},
                   {"capabilities", std::move(capabilities)}});
  }
  // Everything ULANA sent since the last call, parsed.
  std::vector<nlohmann::json> take() {
    std::vector<nlohmann::json> out;
    for (auto& s : game->take()) out.push_back(nlohmann::json::parse(s));
    return out;
  }
  static std::vector<std::string> types(const std::vector<nlohmann::json>& ms) {
    std::vector<std::string> out;
    for (const auto& m : ms) out.push_back(m["type"].get<std::string>());
    return out;
  }
  static std::optional<nlohmann::json> find(const std::vector<nlohmann::json>& ms, const std::string& type) {
    for (const auto& m : ms)
      if (m["type"] == type) return m;
    return std::nullopt;
  }
  static std::optional<nlohmann::json> reply_to(const std::vector<nlohmann::json>& ms, const std::string& id) {
    for (const auto& m : ms)
      if (m["type"] == "result" && m["reply_to"] == id) return m;
    return std::nullopt;
  }
};

}  // namespace protocol_test
