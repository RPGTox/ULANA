// The real Winsock loopback listener under the WebSocket transport:
// first free port of 47613..47617, a client upgrades, sends hello, reads the answer; only 127.0.0.1 is bound.
#include <catch2/catch_test_macros.hpp>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "core/protocol/websocket.hpp"
#include "platform/win32/win_network.hpp"

using namespace ulana;
using namespace ulana::protocol;

namespace {
SOCKET connect_to(int port) {
  SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(static_cast<u_short>(port));
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
    ::closesocket(s);
    return INVALID_SOCKET;
  }
  DWORD timeout = 3000;
  ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
  return s;
}
std::string recv_some(SOCKET s) {
  char buf[4096];
  const int n = ::recv(s, buf, sizeof(buf), 0);
  return n > 0 ? std::string(buf, static_cast<std::size_t>(n)) : std::string();
}
std::string masked(std::string_view payload) {
  std::string f;
  f.push_back(static_cast<char>(0x81));
  f.push_back(static_cast<char>(0x80 | payload.size()));  // < 126 bytes in this test
  const char mask[4] = {1, 2, 3, 4};
  f.append(mask, 4);
  for (std::size_t i = 0; i < payload.size(); ++i) f.push_back(static_cast<char>(payload[i] ^ mask[i % 4]));
  return f;
}
}  // namespace

TEST_CASE("loopback WebSocket: upgrade, hello in, answer out", "[protocol][engines]") {
  win32::WinNetwork net;
  std::mutex mu;
  std::condition_variable cv;
  std::vector<std::function<void()>> ui;
  WebSocketTransport t(net,
                       [&](std::function<void()> f) {
                         std::lock_guard lock(mu);
                         ui.push_back(std::move(f));
                         cv.notify_all();
                       },
                       0);
  std::vector<std::string> got;
  t.on_message = [&](std::string m) { got.push_back(std::move(m)); };
  std::string err;
  REQUIRE(t.start(&err));
  REQUIRE(t.port() >= kFirstPort);
  REQUIRE(t.port() <= kLastPort);

  SOCKET c = connect_to(t.port());
  REQUIRE(c != INVALID_SOCKET);
  const std::string up = "GET /ulana/v1 HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                         "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
  ::send(c, up.data(), int(up.size()), 0);
  REQUIRE(recv_some(c).starts_with("HTTP/1.1 101"));
  const std::string hello = R"({"type":"hello_ULANA","id":"s_000001"})";
  const std::string frame = masked(hello);
  ::send(c, frame.data(), int(frame.size()), 0);
  {
    std::unique_lock lock(mu);
    cv.wait_for(lock, std::chrono::seconds(3), [&] { return ui.size() >= 2; });  // connection + message
  }
  for (auto& f : ui) f();
  REQUIRE(got == std::vector<std::string>{hello});
  t.send(R"({"type":"welcome"})", true);
  REQUIRE(recv_some(c) == websocket_frame(R"({"type":"welcome"})"));
  ::closesocket(c);
  t.stop();
}

TEST_CASE("a second transport takes the next port of the range", "[protocol][engines]") {
  win32::WinNetwork net;
  WebSocketTransport a(net, [](std::function<void()>) {}, 0);
  WebSocketTransport b(net, [](std::function<void()>) {}, 0);
  std::string err;
  REQUIRE(a.start(&err));
  REQUIRE(b.start(&err));
  REQUIRE(b.port() > a.port());
  a.stop();
  b.stop();
}
