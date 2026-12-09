// FileBridgeState (out_queue, out_positions, out_seq, game_last_read, in_seen, counters): the file bridge on a fake
// file system and a fake folder watcher.
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include "core/clock.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/platform/fake_network.hpp"
#include "core/protocol/file_bridge.hpp"
#include "core/protocol/game_link.hpp"
#include "core/protocol/memory_transport.hpp"
#include "protocol_test_support.hpp"

using namespace ulana;
using namespace ulana::protocol;
using namespace std::chrono_literals;
using nlohmann::json;

namespace {
const std::filesystem::path kFolder = P("D:/game/Script Extender/ulana");

struct BridgeRig {
  FakeFileSystem fs{true};
  FakeClock clock;
  FakeNetwork net;
  std::vector<std::function<void()>> posted;
  std::vector<json> received;
  int opened = 0;
  std::unique_ptr<FileBridgeTransport> bridge;

  explicit BridgeRig(bool watch = true) {
    net.can_watch = watch;
    fs.set_write_policy(WritePolicy({kFolder}, true));  // Only the bridge folder
    bridge = std::make_unique<FileBridgeTransport>(fs, clock, &net, [this](std::function<void()> f) { posted.push_back(std::move(f)); },
                                                   kFolder);
    bridge->on_message = [this](std::string t) { received.push_back(json::parse(t)); };
    bridge->on_connection = [this](bool open, std::string) { opened += open ? 1 : 0; };
    std::string err;
    REQUIRE(bridge->start(&err));
  }
  void game_writes(const std::string& name, const std::string& content) {
    fs.seed(kFolder / "to_ulana" / name, content);
    if (auto* w = net.watchers[(kFolder / "to_ulana").generic_string()]) w->fire();
    run_posted();
  }
  void run_posted() {
    auto p = std::move(posted);
    posted.clear();
    for (auto& f : p) f();
  }
  std::vector<std::string> out_files() {
    std::vector<std::string> out;
    if (auto l = fs.list(kFolder / "from_ulana"))
      for (const auto& e : *l) out.push_back(e.path.filename().string());
    std::sort(out.begin(), out.end());
    return out;
  }
  json out_file(const std::string& name) { return json::parse(*fs.read_text(kFolder / "from_ulana" / name)); }
  void advance(std::chrono::milliseconds d) {
    clock.advance(d);
    bridge->tick();
  }
};

std::string arr(std::initializer_list<json> msgs) {
  json a = json::array();
  for (const auto& m : msgs) a.push_back(m);
  return a.dump();
}
json hello(const std::string& session) {
  return json::parse(protocol_test::msg("hello_ULANA", {{"protocol", 1}, {"game_id", "bg3"}, {"mod_version", "1"}, {"game_session", session}},
                                        session + "_000001", session));
}
json env(const std::string& type, json data, const std::string& id, const std::string& session) {
  return json::parse(protocol_test::msg(type, std::move(data), id, session));
}
}  // namespace

TEST_CASE("file bridge: layout, a file of several envelopes read in order then deleted", "[protocol]") {
  BridgeRig r;
  REQUIRE(r.fs.exists(kFolder / "to_ulana"));
  REQUIRE(r.fs.exists(kFolder / "from_ulana"));
  r.game_writes("s1_000001.json", arr({hello("s1"), env("heartbeat", json::object(), "s1_000002", "s1")}));
  REQUIRE(r.opened == 1);
  REQUIRE(r.received.size() == 2);
  REQUIRE(r.received[0]["type"] == "hello_ULANA");
  REQUIRE(r.received[1]["type"] == "heartbeat");
  REQUIRE_FALSE(r.fs.exists(kFolder / "to_ulana" / "s1_000001.json"));
}

TEST_CASE("file bridge: ULANA batches for batch_ms, replies go at once, positions replaced", "[protocol]") {
  BridgeRig r;
  r.game_writes("s1_000001.json", arr({hello("s1")}));
  r.bridge->send(R"({"type":"welcome"})", true);  // a reply: at once
  REQUIRE(r.out_files() == std::vector<std::string>{"s1_000001.json"});
  r.bridge->send(R"({"type":"npc_line","n":1})");
  r.bridge->send_positions(R"({"type":"positions","n":1})");
  r.bridge->send_positions(R"({"type":"positions","n":2})");
  r.bridge->send(R"({"type":"npc_line","n":2})");
  r.advance(50ms);
  REQUIRE(r.out_files().size() == 1);  // still batching
  r.advance(60ms);
  REQUIRE(r.out_files() == std::vector<std::string>{"s1_000001.json", "s1_000002.json"});
  const json batch = r.out_file("s1_000002.json");
  REQUIRE(batch.size() == 3);
  REQUIRE(batch[0]["n"] == 1);
  REQUIRE(batch[1]["n"] == 2);
  REQUIRE(batch[2]["type"] == "positions");
  REQUIRE(batch[2]["n"] == 2);  // the latest only
}

TEST_CASE("file bridge: an empty or partial file is retried until it parses, never skipped", "[protocol]") {
  BridgeRig r;
  r.game_writes("s1_000001.json", "");
  REQUIRE(r.received.empty());
  REQUIRE(r.fs.exists(kFolder / "to_ulana" / "s1_000001.json"));
  r.game_writes("s1_000001.json", "[" + hello("s1").dump());  // still being written
  REQUIRE(r.received.empty());
  r.game_writes("s1_000002.json", arr({env("heartbeat", json::object(), "s1_000002", "s1")}));
  REQUIRE(r.received.empty());  // never out of order
  r.fs.seed(kFolder / "to_ulana" / "s1_000001.json", arr({hello("s1")}));
  r.advance(10ms);  // retried on the next tick
  REQUIRE(r.received.size() == 2);
  REQUIRE(r.received[0]["type"] == "hello_ULANA");
}

TEST_CASE("file bridge: the game's last_read deletes ULANA's files up to it", "[protocol]") {
  BridgeRig r;
  r.game_writes("s1_000001.json", arr({hello("s1")}));
  for (int i = 0; i < 3; ++i) r.bridge->send(R"({"type":"x"})", true);
  REQUIRE(r.out_files().size() == 3);
  r.game_writes("s1_000002.json", arr({env("heartbeat", {{"last_read", 2}}, "s1_000002", "s1")}));
  REQUIRE(r.out_files() == std::vector<std::string>{"s1_000003.json"});
}

TEST_CASE("file bridge: a hello with a new session clears older sessions' files", "[protocol]") {
  BridgeRig r;
  r.game_writes("s1_000001.json", arr({hello("s1")}));
  r.bridge->send(R"({"type":"x"})", true);
  r.fs.seed(kFolder / "to_ulana" / "s1_000009.json", "[");  // a leftover the game never finished
  r.game_writes("s2_000001.json", arr({hello("s2")}));
  REQUIRE_FALSE(r.fs.exists(kFolder / "from_ulana" / "s1_000001.json"));
  REQUIRE_FALSE(r.fs.exists(kFolder / "to_ulana" / "s1_000009.json"));
  r.bridge->send(R"({"type":"welcome"})", true);
  REQUIRE(r.out_files() == std::vector<std::string>{"s2_000001.json"});  // the sequence starts again
}

TEST_CASE("file bridge: without a watcher it polls every 100 ms", "[protocol]") {
  BridgeRig r(false);
  REQUIRE_FALSE(r.bridge->watching());
  r.fs.seed(kFolder / "to_ulana" / "s1_000001.json", arr({hello("s1")}));
  r.advance(50ms);
  REQUIRE(r.received.empty());
  r.advance(60ms);
  REQUIRE(r.received.size() == 1);
}

TEST_CASE("file bridge: nothing is written outside the folder; counters within the budget", "[protocol]") {
  BridgeRig r;
  r.game_writes("s1_000001.json", arr({hello("s1")}));
  // A conversation with 10 Hz positions for 5 s: one batch per 100 ms at most.
  for (int i = 0; i < 50; ++i) {
    r.bridge->send_positions(R"({"type":"positions"})");
    r.advance(100ms);
  }
  const auto c = r.bridge->counters();
  REQUIRE(c.out_per_s <= 10.5);
  for (const auto& f : r.fs.files())
    if (f.generic_string().find(P("D:/game/").generic_string()) == 0)
      REQUIRE(f.generic_string().find(P("D:/game/Script Extender/ulana/").generic_string()) == 0);
}

TEST_CASE("multi transport: the first game is served, a second one is refused busy", "[protocol]") {
  auto a = std::make_unique<MemoryTransport>();
  auto b = std::make_unique<MemoryTransport>();
  MemoryTransport* pa = a.get();
  MemoryTransport* pb = b.get();
  std::vector<std::unique_ptr<ITransport>> v;
  v.push_back(std::move(a));
  v.push_back(std::move(b));
  MultiTransport m(std::move(v));
  std::vector<std::string> got;
  m.on_message = [&](std::string t) { got.push_back(t); };
  std::string err;
  REQUIRE(m.start(&err));
  pa->connect();
  pa->deliver("one");
  pb->connect();
  REQUIRE(pb->dropped);
  REQUIRE(json::parse(pb->take().at(0))["data"]["reason"] == "busy");
  m.send("to a", true);
  REQUIRE(pa->take() == std::vector<std::string>{"to a"});
  REQUIRE(got == std::vector<std::string>{"one"});
}

TEST_CASE("a game lost on one transport frees it: the next game is served on another one, not refused busy", "[protocol]") {
  // Seen in a live run: a file bridge game declared lost kept the bridge active; the next WebSocket game
  // was refused busy.
  auto a = std::make_unique<MemoryTransport>();
  auto b = std::make_unique<MemoryTransport>();
  MemoryTransport* bridge = a.get();
  MemoryTransport* ws = b.get();
  std::vector<std::unique_ptr<ITransport>> v;
  v.push_back(std::move(a));
  v.push_back(std::move(b));
  MultiTransport multi(std::move(v));
  FakeClock clock;
  bool lost = false;
  GameLink link(GameLink::Deps{.clock = clock,
                               .transport = multi,
                               .accept = [](const Hello&, std::string*, std::string*) { return std::optional<json>(json::object()); },
                               .lost = [&](const std::string&, bool) { lost = true; }});
  std::string err;
  REQUIRE(multi.start(&err));
  const auto hello = [](const std::string& s) {
    return protocol_test::msg("hello_ULANA", {{"protocol", 1}, {"game_id", "bg3"}, {"mod_version", "1"}, {"game_session", s}}, s + "_000001", s);
  };
  bridge->connect();
  bridge->deliver(hello("v2"));
  REQUIRE(link.connected());
  clock.advance(std::chrono::seconds(7));  // the bridge game stops answering
  link.tick();
  REQUIRE(lost);
  REQUIRE(bridge->dropped);
  ws->connect();
  ws->deliver(hello("v3"));
  const auto out = ws->take();
  REQUIRE_FALSE(out.empty());
  REQUIRE(json::parse(out.back())["type"] == "welcome");
  REQUIRE(link.connected());
}
