#include "platform/win32/win_network.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "core/log/log.hpp"
#include "platform/win32/folder_watcher.hpp"

namespace ulana::win32 {

namespace {

class WinTcpConnection final : public ITcpConnection {
 public:
  WinTcpConnection(SOCKET s, std::uint64_t id) : s_(s), id_(id) {}
  ~WinTcpConnection() override { close_socket(); }
  bool write(std::string bytes) override {
    std::lock_guard lock(mu_);
    if (closed_) return false;
    std::size_t done = 0;
    while (done < bytes.size()) {
      const int n = ::send(s_, bytes.data() + done, static_cast<int>(bytes.size() - done), 0);
      if (n == SOCKET_ERROR) {
        closed_ = true;
        ::shutdown(s_, SD_BOTH);
        return false;
      }
      done += static_cast<std::size_t>(n);
    }
    return true;
  }
  void close() override {
    std::lock_guard lock(mu_);
    if (closed_) return;
    closed_ = true;
    ::shutdown(s_, SD_BOTH);  // the poll thread sees it and releases the socket
  }
  std::uint64_t id() const override { return id_; }
  SOCKET socket() const { return s_; }
  void close_socket() {
    std::lock_guard lock(mu_);
    if (s_ != INVALID_SOCKET) {
      ::closesocket(s_);
      s_ = INVALID_SOCKET;
    }
    closed_ = true;
  }

 private:
  std::mutex mu_;
  SOCKET s_;
  std::uint64_t id_;
  bool closed_ = false;
};

class WinTcpListener final : public ITcpListener {
 public:
  explicit WinTcpListener(int port) : port_(port) {}
  ~WinTcpListener() override { stop(); }

  bool start(std::string* error) override {
    listen_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listen_ == INVALID_SOCKET) {
      if (error) *error = "socket() failed";
      return false;
    }
    BOOL exclusive = TRUE;
    ::setsockopt(listen_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port_));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // 127.0.0.1 only
    if (::bind(listen_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        ::listen(listen_, 4) == SOCKET_ERROR) {
      if (error) *error = "port " + std::to_string(port_) + " unavailable (" + std::to_string(WSAGetLastError()) + ")";
      ::closesocket(listen_);
      listen_ = INVALID_SOCKET;
      return false;
    }
    running_ = true;
    thread_ = std::thread([this] { loop(); });
    return true;
  }

  void stop() override {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
    if (listen_ != INVALID_SOCKET) ::closesocket(listen_);
    listen_ = INVALID_SOCKET;
    for (auto& [id, c] : conns_) c->close_socket();
    conns_.clear();
  }

  int port() const override { return port_; }

 private:
  void loop() {
    std::vector<char> buf(64 * 1024);
    while (running_) {
      std::vector<WSAPOLLFD> fds;
      std::vector<std::shared_ptr<WinTcpConnection>> order;
      fds.push_back({listen_, POLLRDNORM, 0});
      for (auto& [id, c] : conns_) {
        fds.push_back({c->socket(), POLLRDNORM, 0});
        order.push_back(c);
      }
      const int n = ::WSAPoll(fds.data(), static_cast<ULONG>(fds.size()), 100);
      if (n <= 0) continue;
      if (fds[0].revents & POLLRDNORM) {
        SOCKET s = ::accept(listen_, nullptr, nullptr);
        if (s != INVALID_SOCKET) {
          BOOL nodelay = TRUE;
          ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
          auto c = std::make_shared<WinTcpConnection>(s, ++next_id_);
          conns_[c->id()] = c;
          if (on_accept) on_accept(c);
        }
      }
      for (std::size_t i = 1; i < fds.size(); ++i) {
        if (fds[i].revents == 0) continue;
        auto c = order[i - 1];
        const int got = (fds[i].revents & (POLLRDNORM | POLLHUP | POLLERR)) ? ::recv(c->socket(), buf.data(), int(buf.size()), 0) : 1;
        if (got > 0 && (fds[i].revents & POLLRDNORM)) {
          if (on_data) on_data(c, std::string(buf.data(), static_cast<std::size_t>(got)));
          continue;
        }
        if (got <= 0) {
          conns_.erase(c->id());
          c->close_socket();
          if (on_closed) on_closed(c);
        }
      }
    }
  }

  int port_;
  SOCKET listen_ = INVALID_SOCKET;
  std::atomic<bool> running_{false};
  std::thread thread_;
  std::map<std::uint64_t, std::shared_ptr<WinTcpConnection>> conns_;  // poll thread only
  std::uint64_t next_id_ = 0;
};

}  // namespace

WinNetwork::WinNetwork() {
  WSADATA d;
  wsa_ok_ = ::WSAStartup(MAKEWORD(2, 2), &d) == 0;
  if (!wsa_ok_) log::error("protocol", "WSAStartup failed: the game protocol's network transport is unavailable");
}

WinNetwork::~WinNetwork() {
  if (wsa_ok_) ::WSACleanup();
}

std::unique_ptr<ITcpListener> WinNetwork::listener(int port) {
  if (!wsa_ok_) return nullptr;
  return std::make_unique<WinTcpListener>(port);
}

std::unique_ptr<IFolderWatcher> WinNetwork::watch(const std::filesystem::path& dir, std::function<void()> changed) {
  return make_folder_watcher(dir, std::move(changed));  // ReadDirectoryChangesW (nullptr: the file bridge polls)
}

}  // namespace ulana::win32
