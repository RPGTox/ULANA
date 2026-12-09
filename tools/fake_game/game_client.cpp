#include "game_client.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <chrono>
#include <format>
#include <fstream>
#include <random>
#include <sstream>
#include <thread>

#include <nlohmann/json.hpp>

#include "core/protocol/websocket.hpp"

namespace ulana::fake_game {

namespace {

using Clock = std::chrono::steady_clock;

class WsClient final : public IGameClient {
 public:
  explicit WsClient(int port) : port_(port) {
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
  }
  ~WsClient() override {
    disconnect();
    WSACleanup();
  }

  bool connect(std::string* error) override {
    disconnect();
    const int first = port_ > 0 ? port_ : 47613, last = port_ > 0 ? port_ : 47617;
    for (int p = first; p <= last; ++p) {
      SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
      sockaddr_in a{};
      a.sin_family = AF_INET;
      a.sin_port = htons(static_cast<u_short>(p));
      a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
        ::closesocket(s);
        continue;
      }
      std::mt19937 rng(static_cast<unsigned>(Clock::now().time_since_epoch().count()));
      std::string raw_key(16, '\0');
      for (auto& c : raw_key) c = static_cast<char>(rng() & 0xFF);
      std::string key;
      {
        static const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (std::size_t i = 0; i < 16; i += 3) {
          const unsigned v = (unsigned(std::uint8_t(raw_key[i])) << 16) | (i + 1 < 16 ? unsigned(std::uint8_t(raw_key[i + 1])) << 8 : 0) |
                             (i + 2 < 16 ? unsigned(std::uint8_t(raw_key[i + 2])) : 0);
          key += b64[(v >> 18) & 63];
          key += b64[(v >> 12) & 63];
          key += i + 1 < 16 ? b64[(v >> 6) & 63] : '=';
          key += i + 2 < 16 ? b64[v & 63] : '=';
        }
      }
      const std::string req = std::format(
          "GET /ulana/v1 HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
          "Sec-WebSocket-Key: {}\r\nSec-WebSocket-Version: 13\r\n\r\n",
          p, key);
      ::send(s, req.data(), int(req.size()), 0);
      std::string resp;
      const auto deadline = Clock::now() + std::chrono::seconds(3);
      while (resp.find("\r\n\r\n") == std::string::npos && Clock::now() < deadline) {
        char buf[1024];
        u_long avail = 0;
        ioctlsocket(s, FIONREAD, &avail);
        if (!avail) {
          std::this_thread::sleep_for(std::chrono::milliseconds(5));
          continue;
        }
        const int n = ::recv(s, buf, sizeof buf, 0);
        if (n <= 0) break;
        resp.append(buf, std::size_t(n));
      }
      const auto end = resp.find("\r\n\r\n");
      if (end == std::string::npos || resp.find(" 101 ") == std::string::npos ||
          resp.find(protocol::websocket_accept_key(key)) == std::string::npos) {
        ::closesocket(s);
        continue;
      }
      buffer_ = resp.substr(end + 4);
      sock_ = s;
      connected_port_ = p;
      return true;
    }
    if (error) *error = port_ > 0 ? std::format("nothing answers on 127.0.0.1:{}", port_) : "no ULANA on 127.0.0.1:47613..47617";
    return false;
  }

  void disconnect() override {
    if (sock_ != INVALID_SOCKET) ::closesocket(sock_);
    sock_ = INVALID_SOCKET;
    buffer_.clear();
  }
  bool connected() const override { return sock_ != INVALID_SOCKET; }

  bool send(const std::string& text) override {
    if (sock_ == INVALID_SOCKET) return false;
    std::string f;
    f += char(0x81);
    const std::size_t n = text.size();
    if (n < 126) {
      f += char(0x80 | n);
    } else if (n < 65536) {
      f += char(0x80 | 126);
      f += char((n >> 8) & 0xFF);
      f += char(n & 0xFF);
    } else {
      f += char(0x80 | 127);
      for (int i = 7; i >= 0; --i) f += char((std::uint64_t(n) >> (8 * i)) & 0xFF);
    }
    const char mask[4] = {0x12, 0x34, 0x56, 0x78};
    f.append(mask, 4);
    for (std::size_t i = 0; i < n; ++i) f += char(text[i] ^ mask[i % 4]);
    return ::send(sock_, f.data(), int(f.size()), 0) == int(f.size());
  }

  std::vector<std::string> receive(int wait_ms) override {
    std::vector<std::string> out;
    const auto deadline = Clock::now() + std::chrono::milliseconds(wait_ms);
    do {
      if (sock_ == INVALID_SOCKET) break;
      u_long avail = 0;
      ioctlsocket(sock_, FIONREAD, &avail);
      if (avail) {
        char buf[8192];
        const int n = ::recv(sock_, buf, sizeof buf, 0);
        if (n <= 0) {
          disconnect();
          break;
        }
        buffer_.append(buf, std::size_t(n));
      }
      parse(out);
      if (!out.empty()) break;
      if (!avail) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    } while (Clock::now() < deadline);
    return out;
  }

  std::string describe() const override { return std::format("WebSocket 127.0.0.1:{}", connected_port_); }

 private:
  void parse(std::vector<std::string>& out) {
    for (;;) {
      if (buffer_.size() < 2) return;
      const auto b0 = std::uint8_t(buffer_[0]), b1 = std::uint8_t(buffer_[1]);
      std::size_t pos = 2;
      std::uint64_t len = b1 & 0x7F;
      if (len == 126) {
        if (buffer_.size() < 4) return;
        len = (std::uint64_t(std::uint8_t(buffer_[2])) << 8) | std::uint8_t(buffer_[3]);
        pos = 4;
      } else if (len == 127) {
        if (buffer_.size() < 10) return;
        len = 0;
        for (int i = 0; i < 8; ++i) len = (len << 8) | std::uint8_t(buffer_[2 + i]);
        pos = 10;
      }
      if (buffer_.size() < pos + len) return;
      std::string payload = buffer_.substr(pos, std::size_t(len));
      buffer_.erase(0, pos + std::size_t(len));
      const int op = b0 & 0x0F;
      if (op == 8) {
        disconnect();
        return;
      }
      if (op == 9) continue;  // ping: ULANA's liveness is the protocol heartbeat
      if (op == 1 || op == 0) {
        partial_ += payload;
        if (b0 & 0x80) {
          out.push_back(std::move(partial_));
          partial_.clear();
        }
      }
    }
  }

  int port_;
  int connected_port_ = 0;
  SOCKET sock_ = INVALID_SOCKET;
  std::string buffer_, partial_;
};

class FileClient final : public IGameClient {
 public:
  FileClient(std::filesystem::path folder, std::string session, int batch_ms)
      : dir_(std::move(folder) / "ulana"), session_(std::move(session)), batch_ms_(batch_ms) {}

  bool connect(std::string* error) override {
    std::error_code ec;
    std::filesystem::create_directories(dir_ / "to_ulana", ec);
    std::filesystem::create_directories(dir_ / "from_ulana", ec);
    if (ec) {
      if (error) *error = "cannot create " + dir_.generic_string() + ": " + ec.message();
      return false;
    }
    connected_ = true;
    start_ = Clock::now();
    return true;
  }
  void disconnect() override {
    flush();
    connected_ = false;
  }
  bool connected() const override { return connected_; }

  bool send(const std::string& text) override {
    // The session of the file names follows the game's hello / game_session.
    auto e = nlohmann::json::parse(text, nullptr, false);
    if (e.is_object() && (e.value("type", "") == "hello_ULANA" || e.value("type", "") == "game_session")) {
      const std::string s = e["data"].value("game_session", session_);
      if (s != session_) {
        session_ = s;
        out_seq_ = 0;
        in_seq_ = 0;
      }
    }
    queue_.push_back(text);
    if (!batch_start_) batch_start_ = Clock::now();
    return true;
  }
  void send_positions(const std::string& text) override {
    positions_ = text;
    if (!batch_start_) batch_start_ = Clock::now();
  }
  void flush() override {
    if (queue_.empty() && positions_.empty()) return;
    std::string body = "[";
    for (std::size_t i = 0; i < queue_.size(); ++i) body += (i ? "," : "") + queue_[i];
    if (!positions_.empty()) body += (queue_.empty() ? "" : ",") + positions_;
    body += "]";
    queue_.clear();
    positions_.clear();
    batch_start_.reset();
    const auto name = std::format("{}_{:06}.json", session_, ++out_seq_);
    const auto tmp = dir_ / "to_ulana" / (name + ".tmp");
    { std::ofstream(tmp, std::ios::binary) << body; }
    std::error_code ec;
    std::filesystem::rename(tmp, dir_ / "to_ulana" / name, ec);
    ++files_out_;
  }

  std::vector<std::string> receive(int wait_ms) override {
    std::vector<std::string> out;
    const auto deadline = Clock::now() + std::chrono::milliseconds(wait_ms);
    do {
      if (batch_start_ && Clock::now() - *batch_start_ >= std::chrono::milliseconds(batch_ms_)) flush();
      const auto next = dir_ / "from_ulana" / std::format("{}_{:06}.json", session_, in_seq_ + 1);
      std::ifstream f(next, std::ios::binary);
      if (f) {
        std::stringstream ss;
        ss << f.rdbuf();
        auto arr = nlohmann::json::parse(ss.str(), nullptr, false);
        if (arr.is_array()) {
          ++in_seq_;
          ++files_in_;
          for (const auto& e : arr) out.push_back(e.dump());
          break;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    } while (Clock::now() < deadline);
    return out;
  }
  std::string describe() const override { return "file bridge " + dir_.generic_string(); }
  std::string report() const override {
    const double s = std::max(0.001, std::chrono::duration<double>(Clock::now() - start_).count());
    return std::format("file bridge: {} files to ULANA ({:.1f}/s), {} files from ULANA ({:.1f}/s) over {:.1f} s", files_out_,
                       files_out_ / s, files_in_, files_in_ / s, s);
  }
  std::optional<std::int64_t> last_read() const override { return in_seq_; }

 private:
  std::filesystem::path dir_;
  std::string session_;
  int batch_ms_;
  bool connected_ = false;
  std::vector<std::string> queue_;
  std::string positions_;
  std::optional<Clock::time_point> batch_start_;
  std::int64_t out_seq_ = 0, in_seq_ = 0;
  std::uint64_t files_in_ = 0, files_out_ = 0;
  Clock::time_point start_{};
};

}  // namespace

std::unique_ptr<IGameClient> make_ws_client(int port) { return std::make_unique<WsClient>(port); }
std::unique_ptr<IGameClient> make_file_client(const std::filesystem::path& folder, const std::string& session, int batch_ms) {
  return std::make_unique<FileClient>(folder, session, batch_ms);
}

}  // namespace ulana::fake_game
