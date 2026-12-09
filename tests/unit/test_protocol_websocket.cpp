// WebSocket framing byte for byte with a fake connection; the transport on the fake
// loopback listener: port range, one game at a time (busy), messages delivered whole.
#include <catch2/catch_test_macros.hpp>

#include <functional>

#include "core/platform/fake_network.hpp"
#include "core/protocol/websocket.hpp"

using namespace ulana;
using namespace ulana::protocol;

namespace {
// A client frame (masked, as RFC 6455 requires).
std::string client_frame(std::string_view payload, int opcode = 1, bool fin = true) {
  std::string f;
  f.push_back(static_cast<char>((fin ? 0x80 : 0) | opcode));
  const std::uint64_t n = payload.size();
  if (n < 126) {
    f.push_back(static_cast<char>(0x80 | n));
  } else if (n <= 0xFFFF) {
    f.push_back(static_cast<char>(0x80 | 126));
    f.push_back(static_cast<char>((n >> 8) & 0xFF));
    f.push_back(static_cast<char>(n & 0xFF));
  } else {
    f.push_back(static_cast<char>(0x80 | 127));
    for (int i = 7; i >= 0; --i) f.push_back(static_cast<char>((n >> (8 * i)) & 0xFF));
  }
  const unsigned char mask[4] = {0x37, 0xFA, 0x21, 0x3D};
  for (unsigned char m : mask) f.push_back(static_cast<char>(m));
  for (std::size_t i = 0; i < n; ++i) f.push_back(static_cast<char>(payload[i] ^ mask[i % 4]));
  return f;
}

const char* kUpgrade =
    "GET /ulana/v1 HTTP/1.1\r\nHost: 127.0.0.1:47613\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
}  // namespace

TEST_CASE("upgrade handshake answers 101 with the RFC 6455 sample accept key", "[protocol]") {
  WsSession s;
  auto out = s.feed(kUpgrade);
  REQUIRE(out.upgraded);
  REQUIRE(out.to_send.starts_with("HTTP/1.1 101 Switching Protocols\r\n"));
  REQUIRE(out.to_send.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n") != std::string::npos);
  REQUIRE(s.open());
}

TEST_CASE("a non-upgrade request is answered 400; an unknown path 404", "[protocol]") {
  WsSession a;
  auto out = a.feed("GET / HTTP/1.1\r\nHost: x\r\n\r\n");
  REQUIRE(out.to_send.starts_with("HTTP/1.1 400"));
  REQUIRE(out.close);
  WsSession b;
  std::string req = kUpgrade;
  req.replace(req.find("/ulana/v1"), 9, "/other");
  REQUIRE(b.feed(req).to_send.starts_with("HTTP/1.1 404"));
}

TEST_CASE("masked text frames, split across reads, fragmented messages", "[protocol]") {
  WsSession s;
  s.feed(kUpgrade);
  const std::string frame = client_frame(R"({"type":"hello_ULANA"})");
  auto a = s.feed(frame.substr(0, 3));  // partial frame: nothing yet
  REQUIRE(a.messages.empty());
  auto b = s.feed(frame.substr(3));
  REQUIRE(b.messages == std::vector<std::string>{R"({"type":"hello_ULANA"})"});
  // Fragmented: text (not fin) + continuation (fin).
  auto c = s.feed(client_frame("{\"a\":", 1, false) + client_frame("1}", 0, true));
  REQUIRE(c.messages == std::vector<std::string>{"{\"a\":1}"});
  // A 70 000-byte message (64-bit length form is used above 65 535).
  const std::string big(70000, 'x');
  REQUIRE(s.feed(client_frame(big)).messages.at(0).size() == 70000);
}

TEST_CASE("ping -> pong, close -> close, unmasked or oversize -> protocol close", "[protocol]") {
  WsSession s;
  s.feed(kUpgrade);
  auto p = s.feed(client_frame("hi", 9));
  REQUIRE(p.to_send == websocket_frame("hi", 10));
  auto c = s.feed(client_frame("", 8));
  REQUIRE(c.close);
  REQUIRE(c.to_send == websocket_frame("", 8));

  WsSession u;
  u.feed(kUpgrade);
  std::string unmasked = websocket_frame("x");  // server frames are not masked: refused from a client
  REQUIRE(u.feed(unmasked).close);

  WsSession big;
  big.feed(kUpgrade);
  std::string header;
  header.push_back(static_cast<char>(0x81));
  header.push_back(static_cast<char>(0x80 | 127));
  const std::uint64_t n = kMaxMessageBytes + 1;
  for (int i = 7; i >= 0; --i) header.push_back(static_cast<char>((n >> (8 * i)) & 0xFF));
  header += "abcd";
  auto o = big.feed(header);
  REQUIRE(o.close);
  REQUIRE(o.error == "message too big");
}

TEST_CASE("server frames use the right length form", "[protocol]") {
  REQUIRE(websocket_frame("abc").substr(0, 2) == std::string("\x81\x03", 2));
  REQUIRE(static_cast<unsigned char>(websocket_frame(std::string(300, 'a'))[1]) == 126);
  REQUIRE(static_cast<unsigned char>(websocket_frame(std::string(70000, 'a'))[1]) == 127);
}

TEST_CASE("transport: first free port of the range; one game at a time; whole messages to the UI thread", "[protocol]") {
  FakeNetwork net;
  net.busy_ports[47613] = true;
  std::vector<std::function<void()>> ui;
  WebSocketTransport t(net, [&](std::function<void()> f) { ui.push_back(std::move(f)); }, 0);
  std::vector<std::string> got;
  std::vector<bool> conn;
  t.on_message = [&](std::string m) { got.push_back(std::move(m)); };
  t.on_connection = [&](bool open, std::string) { conn.push_back(open); };
  std::string err;
  REQUIRE(t.start(&err));
  REQUIRE(t.port() == 47614);
  auto* l = net.listeners.at(47614);
  auto c1 = l->connect();
  l->client_send(c1, kUpgrade);
  l->client_send(c1, client_frame(R"({"type":"hello_ULANA"})"));
  for (auto& f : ui) f();
  ui.clear();
  REQUIRE(conn == std::vector<bool>{true});
  REQUIRE(got == std::vector<std::string>{R"({"type":"hello_ULANA"})"});
  REQUIRE(c1->take_written().starts_with("HTTP/1.1 101"));
  // A second game: refused busy and closed; the first is not disturbed.
  auto c2 = l->connect();
  l->client_send(c2, kUpgrade);
  const std::string w2 = c2->take_written();
  REQUIRE(w2.find("\"busy\"") != std::string::npos);
  REQUIRE(c2->closed);
  REQUIRE_FALSE(c1->closed);
  // Sending reaches the first client as one text frame.
  t.send("{\"type\":\"welcome\"}", true);
  REQUIRE(c1->take_written() == websocket_frame("{\"type\":\"welcome\"}"));
  // The game closes: the connection is reported lost.
  l->client_close(c1);
  for (auto& f : ui) f();
  REQUIRE(conn == std::vector<bool>{true, false});
}

TEST_CASE("transport: all ports busy -> a clear error", "[protocol]") {
  FakeNetwork net;
  for (int p = kFirstPort; p <= kLastPort; ++p) net.busy_ports[p] = true;
  WebSocketTransport t(net, [](std::function<void()> f) { f(); }, 0);
  std::string err;
  REQUIRE_FALSE(t.start(&err));
  REQUIRE(err == "ports 47613..47617 are all in use");
}
