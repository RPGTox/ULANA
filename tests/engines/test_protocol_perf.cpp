// The protocol's own delays on this machine, real sockets and a real folder.
//   A line reaches the game at most 100 ms (WebSocket) / 300 ms (file bridge) after ULANA shows it.
//   A request is answered within 200 ms while the game streams positions at 10 Hz.
// The engine is replaced by an immediate answer: this measures the transport, the link and the validation.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <deque>
#include <filesystem>
#include <mutex>

#include "core/clock.hpp"
#include "core/protocol/file_bridge.hpp"
#include "core/protocol/game_link.hpp"
#include "core/protocol/websocket.hpp"
#include "game_client.hpp"
#include "platform/win32/win_filesystem.hpp"
#include "platform/win32/win_network.hpp"

using namespace ulana;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using nlohmann::json;

namespace {

std::filesystem::path repo() { return std::filesystem::path(ULANA_SOURCE_DIR); }

struct Rig {
  SystemClock clock;
  win32::RealFileSystem fs;
  win32::WinNetwork net;
  std::mutex mu;
  std::deque<std::function<void()>> tasks;
  std::optional<protocol::SchemaSet> schemas;
  std::unique_ptr<protocol::ITransport> transport;
  std::unique_ptr<protocol::GameLink> link;
  std::vector<std::string> requests;  // ids that reached the "engine"

  explicit Rig(std::optional<std::filesystem::path> bridge) {
    WritePolicy pol({bridge ? *bridge : std::filesystem::temp_directory_path()}, true);
    fs.set_write_policy(pol);
    auto s = protocol::SchemaSet::load(fs, repo() / "protocol" / "schemas");
    REQUIRE(s);
    schemas = std::move(*s);
    const auto post = [this](std::function<void()> f) {
      std::lock_guard lock(mu);
      tasks.push_back(std::move(f));
    };
    if (bridge) transport = std::make_unique<protocol::FileBridgeTransport>(fs, clock, &net, post, *bridge / "ulana");
    else transport = std::make_unique<protocol::WebSocketTransport>(net, post, 0);
    link = std::make_unique<protocol::GameLink>(protocol::GameLink::Deps{
        .clock = clock,
        .schemas = &*schemas,
        .transport = *transport,
        .accept = [](const protocol::Hello&, std::string*, std::string*) -> std::optional<json> {
          return json{{"ulana_version", "perf"}, {"poll_ms", {{"active", 50}, {"idle", 500}}}, {"batch_ms", 100}};
        },
        .to_engine =
            [this](engine::Request r) {
              requests.push_back(r.id);
              link->ack(engine::Ack{r.id, true, "", engine::codes::kDone, {}});
            },
    });
    std::string err;
    REQUIRE(transport->start(&err));
  }
  void pump() {
    std::deque<std::function<void()>> run;
    {
      std::lock_guard lock(mu);
      run.swap(tasks);
    }
    for (auto& f : run) f();
    link->tick();
  }
  int port() const {
    auto* ws = dynamic_cast<protocol::WebSocketTransport*>(transport.get());
    return ws ? ws->port() : 0;
  }
};

std::string envelope(const std::string& type, json data, int seq) {
  return json{{"type", type}, {"id", std::format("s1_{:06}", seq)}, {"reply_to", ""}, {"session", "s1"}, {"time", 0}, {"data", std::move(data)}}
      .dump();
}

// Pumps ULANA's side and reads the game's until `type` arrives; returns the elapsed time.
std::optional<std::chrono::milliseconds> wait_type(Rig& r, fake_game::IGameClient& c, const std::string& type, std::chrono::milliseconds limit,
                                                   const std::function<void()>& each = {}) {
  const auto t0 = Clock::now();
  while (Clock::now() - t0 < limit) {
    r.pump();
    if (each) each();
    for (const auto& m : c.receive(1))
      if (json::parse(m)["type"] == type) return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0);
  }
  return std::nullopt;
}

void handshake(Rig& r, fake_game::IGameClient& c) {
  std::string err;
  REQUIRE(c.connect(&err));
  c.send(envelope("hello_ULANA", {{"protocol", 1}, {"game_id", "perf"}, {"mod_version", "1"}, {"game_session", "s1"}, {"capabilities", json::object()}}, 1));
  c.flush();
  REQUIRE(wait_type(r, c, "welcome", 3s));
}

engine::GameCommand line(int n) {
  return {"npc_line", json{{"line_id", n}, {"speaker", "Mira"}, {"text", "A line for the game."}, {"duration_s", 2.0}, {"system", false}}.dump()};
}

}  // namespace

TEST_CASE("WebSocket: a line reaches the game within 100 ms", "[protocol][perf]") {
  Rig r(std::nullopt);
  auto c = fake_game::make_ws_client(r.port());
  handshake(r, *c);
  std::chrono::milliseconds worst{0};
  for (int i = 1; i <= 20; ++i) {
    r.link->from_engine(line(i));
    auto d = wait_type(r, *c, "npc_line", 1s);
    REQUIRE(d);
    worst = std::max(worst, *d);
  }
  INFO("worst " << worst.count() << " ms");
  REQUIRE(worst <= 100ms);
}

TEST_CASE("file bridge: a line reaches the game within 300 ms, a request reaches ULANA within 300 ms", "[protocol][perf]") {
  const auto dir = std::filesystem::temp_directory_path() / "ulana_perf_bridge";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  {
    Rig r(dir);
    auto c = fake_game::make_file_client(dir, "s1", 100);
    handshake(r, *c);
    std::chrono::milliseconds worst{0};
    for (int i = 1; i <= 10; ++i) {
      r.link->from_engine(line(i));
      auto d = wait_type(r, *c, "npc_line", 1s);
      REQUIRE(d);
      worst = std::max(worst, *d);
    }
    INFO("worst line " << worst.count() << " ms");
    REQUIRE(worst <= 300ms);
    worst = 0ms;
    for (int i = 2; i <= 11; ++i) {
      c->send(envelope("end_conversation", json::object(), i));
      c->flush();
      auto d = wait_type(r, *c, "result", 1s);
      REQUIRE(d);
      worst = std::max(worst, *d);
    }
    INFO("worst request round trip " << worst.count() << " ms");
    REQUIRE(worst <= 300ms);
  }
  std::filesystem::remove_all(dir);
}

TEST_CASE("requests answered within 200 ms under a 10 Hz position stream", "[protocol][perf]") {
  Rig r(std::nullopt);
  auto c = fake_game::make_ws_client(r.port());
  handshake(r, *c);
  int seq = 1;
  auto next_pos = Clock::now();
  const auto stream = [&] {
    if (Clock::now() < next_pos) return;
    next_pos += 100ms;
    c->send_positions(envelope("positions", {{"entries", {{{"who", "mira"}, {"player", {{"x", 1}, {"y", 0}, {"z", 2}}}}}}}, ++seq));
  };
  std::chrono::milliseconds worst{0};
  for (int i = 0; i < 10; ++i) {
    const auto until = Clock::now() + 300ms;
    while (Clock::now() < until) {
      stream();
      r.pump();
      (void)c->receive(1);
    }
    c->send(envelope("add_character", {{"characters", {{{"name", "Mira"}, {"gender", "female"}}}}}, ++seq));
    auto d = wait_type(r, *c, "result", 1s, stream);
    REQUIRE(d);
    worst = std::max(worst, *d);
  }
  INFO("worst " << worst.count() << " ms");
  REQUIRE(worst <= 200ms);
}
