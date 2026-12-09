// A tiny HTTP/1.0 server on 127.0.0.1 for the LLM client tests. One thread, one connection at
// a time, "Connection: close" replies (so a streamed body simply ends when the socket closes).
// Test code only: plain sockets (Winsock on Windows).
#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using stub_socket = SOCKET;
#define STUB_CLOSE closesocket
#define STUB_BAD INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using stub_socket = int;
#define STUB_CLOSE close
#define STUB_BAD (-1)
#endif

namespace test {

struct StubRequest {
  std::string method, path, body;
  std::vector<std::string> headers;
  bool has_header(std::string_view part) const {
    for (const auto& h : headers)
      if (h.find(part) != std::string::npos) return true;
    return false;
  }
};

// The reply: status, then body pieces sent one by one with an optional pause before each.
struct StubReply {
  int status = 200;
  std::string content_type = "application/json";
  struct Piece {
    std::chrono::milliseconds pause{0};
    std::string data;
  };
  std::vector<Piece> pieces;
  std::chrono::milliseconds hold_after{0};  // keep the socket open after the last piece
  std::vector<std::string> headers;         // Extra header lines (Location, Content-Length, Content-Range)
};

class StubHttpServer {
 public:
  using Handler = std::function<StubReply(const StubRequest&)>;

  explicit StubHttpServer(Handler h) : handler_(std::move(h)) {
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    listener_ = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = 0;
    bind(listener_, reinterpret_cast<sockaddr*>(&a), sizeof(a));
    listen(listener_, 8);
    socklen_t len = sizeof(a);
    getsockname(listener_, reinterpret_cast<sockaddr*>(&a), &len);
    port_ = ntohs(a.sin_port);
    thread_ = std::thread([this] { run(); });
  }
  ~StubHttpServer() {
    stop_ = true;
    STUB_CLOSE(listener_);
    if (thread_.joinable()) thread_.join();
#ifdef _WIN32
    WSACleanup();
#endif
  }
  std::string base_url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/v1"; }
  int port() const { return port_; }
  std::vector<StubRequest> requests() const {
    std::lock_guard lock(mu_);
    return requests_;
  }

 private:
  void run() {
    while (!stop_) {
      stub_socket c = accept(listener_, nullptr, nullptr);
      if (c == STUB_BAD) return;
      serve(c);
      STUB_CLOSE(c);
    }
  }
  void serve(stub_socket c) {
    std::string in;
    char buf[4096];
    std::size_t header_end = std::string::npos;
    while (header_end == std::string::npos) {
      int n = recv(c, buf, sizeof(buf), 0);
      if (n <= 0) return;
      in.append(buf, static_cast<std::size_t>(n));
      header_end = in.find("\r\n\r\n");
    }
    StubRequest r;
    const std::string head = in.substr(0, header_end);
    std::size_t pos = 0, nl;
    bool first = true;
    std::size_t content_length = 0;
    while ((nl = head.find("\r\n", pos)) != std::string::npos || pos < head.size()) {
      std::string line = head.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
      if (first) {
        r.method = line.substr(0, line.find(' '));
        const auto p1 = line.find(' ') + 1;
        r.path = line.substr(p1, line.find(' ', p1) - p1);
        first = false;
      } else {
        r.headers.push_back(line);
        if (line.rfind("Content-Length:", 0) == 0 || line.rfind("content-length:", 0) == 0)
          content_length = static_cast<std::size_t>(std::stoul(line.substr(15)));
      }
      if (nl == std::string::npos) break;
      pos = nl + 2;
    }
    r.body = in.substr(header_end + 4);
    while (r.body.size() < content_length) {
      int n = recv(c, buf, sizeof(buf), 0);
      if (n <= 0) break;
      r.body.append(buf, static_cast<std::size_t>(n));
    }
    {
      std::lock_guard lock(mu_);
      requests_.push_back(r);
    }
    StubReply reply = handler_(r);
    std::string out = "HTTP/1.0 " + std::to_string(reply.status) + " X\r\nContent-Type: " + reply.content_type +
                      "\r\nConnection: close\r\n";
    for (const auto& h : reply.headers) out += h + "\r\n";
    out += "\r\n";
    send(c, out.data(), static_cast<int>(out.size()), 0);
    for (const auto& p : reply.pieces) {
      if (p.pause.count() > 0) std::this_thread::sleep_for(p.pause);
      if (stop_) return;
      send(c, p.data.data(), static_cast<int>(p.data.size()), 0);
    }
    if (reply.hold_after.count() > 0) {
      const auto until = std::chrono::steady_clock::now() + reply.hold_after;
      while (!stop_ && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }

  Handler handler_;
  stub_socket listener_ = STUB_BAD;
  int port_ = 0;
  std::atomic<bool> stop_{false};
  std::thread thread_;
  mutable std::mutex mu_;
  std::vector<StubRequest> requests_;
};

// One SSE "data:" event with a delta.
inline std::string sse_delta(const std::string& text, const std::string& extra = "") {
  std::string escaped;
  for (char c : text) {
    if (c == '"' || c == '\\') escaped += '\\';
    escaped += c;
  }
  return "data: {\"choices\":[{\"delta\":{\"content\":\"" + escaped + "\"}}]" + extra + "}\n\n";
}

}  // namespace test
