// SPDX-License-Identifier: MIT
// Copyright (c) ULANA SDK contributors
//
// Minimal RFC 6455 WebSocket client over plain sockets (Winsock / POSIX), loopback only:
// ws://127.0.0.1:<47613..47617>/ulana/v1, one envelope per text frame.
#include "internal.hpp"

#include <atomic>
#include <cctype>
#include <cstring>
#include <mutex>
#include <random>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using sock_t = SOCKET;
static const sock_t kBadSock = INVALID_SOCKET;
static void close_sock(sock_t s) { closesocket(s); }
static bool would_block() { const int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using sock_t = int;
static const sock_t kBadSock = -1;
static void close_sock(sock_t s) { ::close(s); }
static bool would_block() { return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS; }
#endif

#ifdef MSG_NOSIGNAL
static const int kSendFlags = MSG_NOSIGNAL;
#else
static const int kSendFlags = 0;
#endif

namespace ulana_sdk {

namespace {

constexpr int kDefaultFirstPort = 47613;
constexpr int kDefaultLastPort = 47617;
constexpr std::size_t kMaxMessage = 16u * 1024u * 1024u;
std::atomic<int> g_test_first{0};
std::atomic<int> g_test_last{0};

bool net_init() {
#ifdef _WIN32
  static std::once_flag once;
  static bool ok = false;
  std::call_once(once, [] {
    WSADATA wsa;
    ok = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
  });
  return ok;
#else
  return true;
#endif
}

void set_nonblocking(sock_t s, bool on) {
#ifdef _WIN32
  u_long mode = on ? 1 : 0;
  ioctlsocket(s, FIONBIO, &mode);
#else
  const int flags = fcntl(s, F_GETFL, 0);
  fcntl(s, F_SETFL, on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
#endif
}

// 1 = readable / writable, 0 = timeout, -1 = error
int wait_sock(sock_t s, bool write, int timeout_ms) {
  fd_set set;
  FD_ZERO(&set);
  FD_SET(s, &set);
  fd_set err;
  FD_ZERO(&err);
  FD_SET(s, &err);
  timeval tv;
  tv.tv_sec = timeout_ms / 1000;
  tv.tv_usec = (timeout_ms % 1000) * 1000;
  const int r = select(static_cast<int>(s) + 1, write ? nullptr : &set, write ? &set : nullptr, &err, &tv);
  if (r < 0) return -1;
  if (r == 0) return 0;
  if (FD_ISSET(s, &err)) return -1;
  return 1;
}

sock_t connect_loopback(int port, int timeout_ms) {
  sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == kBadSock) return kBadSock;
#ifdef SO_NOSIGPIPE
  int one_np = 1;
  setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one_np, sizeof one_np);
#endif
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<unsigned short>(port));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  set_nonblocking(s, true);
  if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    if (!would_block() || wait_sock(s, true, timeout_ms) != 1) {
      close_sock(s);
      return kBadSock;
    }
    int err = 0;
    socklen_t len = sizeof err;
    if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &len) != 0 || err != 0) {
      close_sock(s);
      return kBadSock;
    }
  }
  set_nonblocking(s, false);
  int one = 1;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
  return s;
}

bool send_all(sock_t s, const char* data, std::size_t size) {
  while (size > 0) {
    const int chunk = static_cast<int>(size > (1 << 20) ? (1 << 20) : size);
    const int n = ::send(s, data, chunk, kSendFlags);
    if (n <= 0) return false;
    data += n;
    size -= static_cast<std::size_t>(n);
  }
  return true;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trim(const std::string& s) {
  std::size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
  return s.substr(a, b - a);
}

class WsTransport final : public Transport {
public:
  WsTransport(int first, int last) : first_(first), last_(last), rng_(std::random_device{}()) {}
  ~WsTransport() override { close(); }

  bool open(std::string& detail) override {
    close();
    if (!net_init()) {
      detail = "network_unavailable";
      return false;
    }
    int first = first_, last = last_;
    if (g_test_first.load() > 0) {
      first = g_test_first.load();
      last = g_test_last.load();
    }
    for (int port = first; port <= last; ++port) {
      sock_t s = connect_loopback(port, 300);
      if (s == kBadSock) continue;
      if (upgrade(s, port)) {
        s_ = s;
        return true;
      }
      close_sock(s);
    }
    detail = "no_ulana";
    return false;
  }

  bool send(const json& env, bool) override {
    if (s_ == kBadSock) return false;
    return send_frame(0x1, env.dump(-1, ' ', false, json::error_handler_t::replace));
  }

  bool pump(std::vector<json>& in, int wait_ms) override {
    if (s_ == kBadSock) return false;
    const std::size_t before = in.size();
    if (!parse_frames(in)) return fail();
    if (in.size() != before) wait_ms = 0;
    for (;;) {
      const int r = wait_sock(s_, false, wait_ms);
      if (r < 0) return fail();
      if (r == 0) return true;
      char buf[65536];
      const int n = recv(s_, buf, sizeof buf, 0);
      if (n <= 0) return fail();
      rx_.append(buf, static_cast<std::size_t>(n));
      if (!parse_frames(in)) return fail();
      wait_ms = 0;  // drain what is already there, then return
    }
  }

  void close() override {
    if (s_ != kBadSock) {
      close_sock(s_);
      s_ = kBadSock;
    }
    rx_.clear();
    frag_.clear();
    in_frag_ = false;
  }

  int idle_wait_ms() const override { return 0; }

private:
  bool fail() {
    close();
    return false;
  }

  bool upgrade(sock_t s, int port) {
    std::uint8_t raw[16];
    for (auto& b : raw) b = static_cast<std::uint8_t>(rng_() & 0xFF);
    const std::string key = base64(raw, sizeof raw);
    const std::string req = "GET /ulana/v1 HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                            "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key +
                            "\r\nSec-WebSocket-Version: 13\r\n\r\n";
    if (!send_all(s, req.data(), req.size())) return false;
    std::string resp;
    const std::int64_t deadline = mono_ms() + 2000;
    std::size_t end = std::string::npos;
    while ((end = resp.find("\r\n\r\n")) == std::string::npos) {
      const std::int64_t left = deadline - mono_ms();
      if (left <= 0 || resp.size() > 16384) return false;
      if (wait_sock(s, false, static_cast<int>(left)) != 1) return false;
      char buf[4096];
      const int n = recv(s, buf, sizeof buf, 0);
      if (n <= 0) return false;
      resp.append(buf, static_cast<std::size_t>(n));
    }
    const std::string head = resp.substr(0, end);
    std::size_t line_end = head.find("\r\n");
    const std::string status = head.substr(0, line_end);
    if (status.find(" 101") == std::string::npos) return false;
    bool accept_ok = false, upgrade_ok = false;
    const std::string expected = websocket_accept(key);
    std::size_t pos = line_end == std::string::npos ? head.size() : line_end + 2;
    while (pos < head.size()) {
      std::size_t e = head.find("\r\n", pos);
      if (e == std::string::npos) e = head.size();
      const std::string line = head.substr(pos, e - pos);
      pos = e + 2;
      const std::size_t colon = line.find(':');
      if (colon == std::string::npos) continue;
      const std::string name = lower(trim(line.substr(0, colon)));
      const std::string value = trim(line.substr(colon + 1));
      if (name == "sec-websocket-accept") accept_ok = value == expected;
      if (name == "upgrade") upgrade_ok = lower(value) == "websocket";
    }
    if (!accept_ok || !upgrade_ok) return false;
    rx_ = resp.substr(end + 4);
    frag_.clear();
    in_frag_ = false;
    return true;
  }

  bool send_frame(int opcode, const std::string& payload) {
    std::string frame;
    frame.reserve(payload.size() + 14);
    frame += static_cast<char>(0x80 | opcode);
    const std::size_t n = payload.size();
    if (n < 126) {
      frame += static_cast<char>(0x80 | n);
    } else if (n <= 0xFFFF) {
      frame += static_cast<char>(0x80 | 126);
      frame += static_cast<char>((n >> 8) & 0xFF);
      frame += static_cast<char>(n & 0xFF);
    } else {
      frame += static_cast<char>(0x80 | 127);
      for (int i = 7; i >= 0; --i) frame += static_cast<char>((static_cast<std::uint64_t>(n) >> (8 * i)) & 0xFF);
    }
    std::uint8_t mask[4];
    const std::uint32_t r = static_cast<std::uint32_t>(rng_());
    for (int i = 0; i < 4; ++i) mask[i] = static_cast<std::uint8_t>(r >> (8 * i));
    frame.append(reinterpret_cast<const char*>(mask), 4);
    const std::size_t start = frame.size();
    frame += payload;
    for (std::size_t i = 0; i < n; ++i) frame[start + i] = static_cast<char>(frame[start + i] ^ mask[i & 3]);
    if (!send_all(s_, frame.data(), frame.size())) {
      close();
      return false;
    }
    return true;
  }

  static void deliver(const std::string& text, std::vector<json>& in) {
    json env = json::parse(text, nullptr, false);
    if (!env.is_discarded() && valid_envelope(env)) in.push_back(std::move(env));
  }

  // Parses every complete frame in rx_; false = close frame or protocol error.
  bool parse_frames(std::vector<json>& in) {
    for (;;) {
      if (rx_.size() < 2) return true;
      const auto* p = reinterpret_cast<const std::uint8_t*>(rx_.data());
      const bool fin = (p[0] & 0x80) != 0;
      const int op = p[0] & 0x0F;
      const bool masked = (p[1] & 0x80) != 0;
      std::uint64_t len = p[1] & 0x7F;
      std::size_t hdr = 2;
      if (len == 126) {
        if (rx_.size() < 4) return true;
        len = (std::uint64_t(p[2]) << 8) | p[3];
        hdr = 4;
      } else if (len == 127) {
        if (rx_.size() < 10) return true;
        len = 0;
        for (int i = 0; i < 8; ++i) len = (len << 8) | p[2 + i];
        hdr = 10;
      }
      if (len > kMaxMessage) return false;
      const std::size_t mask_at = hdr;
      if (masked) hdr += 4;
      if (rx_.size() < hdr + len) return true;
      std::string payload = rx_.substr(hdr, static_cast<std::size_t>(len));
      if (masked)
        for (std::size_t i = 0; i < payload.size(); ++i)
          payload[i] = static_cast<char>(payload[i] ^ rx_[mask_at + (i & 3)]);
      rx_.erase(0, hdr + static_cast<std::size_t>(len));
      switch (op) {
        case 0x0:  // continuation
          if (!in_frag_) return false;
          frag_ += payload;
          if (frag_.size() > kMaxMessage) return false;
          if (fin) {
            in_frag_ = false;
            deliver(frag_, in);
            frag_.clear();
          }
          break;
        case 0x1:
        case 0x2:
          if (in_frag_) return false;
          if (fin) {
            deliver(payload, in);
          } else {
            frag_ = payload;
            in_frag_ = true;
          }
          break;
        case 0x8:  // close: answer with the same status, then the connection is lost
          send_frame(0x8, payload.substr(0, payload.size() >= 2 ? 2 : 0));
          return false;
        case 0x9:
          if (!send_frame(0xA, payload)) return false;
          break;
        case 0xA:
          break;
        default:
          return false;
      }
    }
  }

  int first_, last_;
  sock_t s_ = kBadSock;
  std::string rx_, frag_;
  bool in_frag_ = false;
  std::mt19937 rng_;
};

}  // namespace

std::unique_ptr<Transport> make_websocket_transport(int port_first, int port_last) {
  if (port_first <= 0) {
    port_first = kDefaultFirstPort;
    port_last = kDefaultLastPort;
  }
  return std::make_unique<WsTransport>(port_first, port_last);
}

void set_port_range_for_tests(int first, int last) {
  g_test_first = first;
  g_test_last = last;
}

}  // namespace ulana_sdk
