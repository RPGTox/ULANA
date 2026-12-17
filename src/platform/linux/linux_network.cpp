#include "platform/linux/linux_network.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "core/log/log.hpp"

namespace ulana::linux_platform {
namespace {

class TcpConnection final : public ITcpConnection {
 public:
  TcpConnection(int fd, std::uint64_t id) : fd_(fd), id_(id) {}
  ~TcpConnection() override { close_socket(); }

  bool write(std::string bytes) override {
    std::lock_guard lock(mutex_);
    if (closed_ || fd_ < 0) return false;
    std::size_t done = 0;
    while (done < bytes.size()) {
      const ssize_t n = ::send(fd_, bytes.data() + done, bytes.size() - done, MSG_NOSIGNAL);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) {
        closed_ = true;
        (void)::shutdown(fd_, SHUT_RDWR);
        return false;
      }
      done += static_cast<std::size_t>(n);
    }
    return true;
  }

  void close() override {
    std::lock_guard lock(mutex_);
    if (closed_ || fd_ < 0) return;
    closed_ = true;
    (void)::shutdown(fd_, SHUT_RDWR);
  }

  std::uint64_t id() const override { return id_; }
  int socket() const { return fd_; }

  void close_socket() {
    std::lock_guard lock(mutex_);
    if (fd_ >= 0) {
      (void)::shutdown(fd_, SHUT_RDWR);
      ::close(fd_);
      fd_ = -1;
    }
    closed_ = true;
  }

 private:
  std::mutex mutex_;
  int fd_ = -1;
  std::uint64_t id_ = 0;
  bool closed_ = false;
};

class TcpListener final : public ITcpListener {
 public:
  explicit TcpListener(int port) : port_(port) {}
  ~TcpListener() override { stop(); }

  bool start(std::string* error) override {
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listen_fd_ < 0) {
      if (error) *error = std::string("socket() failed: ") + std::strerror(errno);
      return false;
    }

    int yes = 1;
    (void)::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<std::uint16_t>(port_));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
        ::listen(listen_fd_, 8) != 0) {
      const int saved = errno;
      if (error) *error = "port " + std::to_string(port_) + " unavailable: " + std::strerror(saved);
      ::close(listen_fd_);
      listen_fd_ = -1;
      return false;
    }

    const int flags = ::fcntl(listen_fd_, F_GETFL, 0);
    if (flags >= 0) (void)::fcntl(listen_fd_, F_SETFL, flags | O_NONBLOCK);
    running_.store(true);
    thread_ = std::thread([this] { run(); });
    return true;
  }

  void stop() override {
    if (!running_.exchange(false)) return;
    if (listen_fd_ >= 0) (void)::shutdown(listen_fd_, SHUT_RDWR);
    if (thread_.joinable()) thread_.join();
    if (listen_fd_ >= 0) {
      ::close(listen_fd_);
      listen_fd_ = -1;
    }
    for (auto& [id, connection] : connections_) connection->close_socket();
    connections_.clear();
  }

  int port() const override { return port_; }

 private:
  void accept_ready() {
    for (;;) {
      const int fd = ::accept(listen_fd_, nullptr, nullptr);
      if (fd < 0) {
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return;
        if (running_) log::warn("protocol", "accept() failed: {}", std::strerror(errno));
        return;
      }
      (void)::fcntl(fd, F_SETFD, FD_CLOEXEC);
      int yes = 1;
      (void)::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
      const auto id = ++next_id_;
      auto connection = std::make_shared<TcpConnection>(fd, id);
      connections_.emplace(id, connection);
      if (on_accept) on_accept(connection);
    }
  }

  void close_connection(const std::shared_ptr<TcpConnection>& connection) {
    connections_.erase(connection->id());
    connection->close_socket();
    if (on_closed) on_closed(connection);
  }

  void run() {
    std::vector<char> buffer(64 * 1024);
    while (running_) {
      std::vector<pollfd> descriptors;
      std::vector<std::shared_ptr<TcpConnection>> order;
      descriptors.push_back({listen_fd_, POLLIN, 0});
      for (const auto& [id, connection] : connections_) {
        descriptors.push_back({connection->socket(), POLLIN, 0});
        order.push_back(connection);
      }

      const int ready = ::poll(descriptors.data(), descriptors.size(), 100);
      if (ready < 0) {
        if (errno == EINTR) continue;
        if (running_) log::warn("protocol", "poll() failed: {}", std::strerror(errno));
        break;
      }
      if (ready == 0) continue;
      if (descriptors[0].revents & POLLIN) accept_ready();

      for (std::size_t i = 1; i < descriptors.size(); ++i) {
        const short events = descriptors[i].revents;
        if (!events) continue;
        const auto connection = order[i - 1];
        if (!(events & POLLIN)) {
          close_connection(connection);
          continue;
        }
        const ssize_t got = ::recv(connection->socket(), buffer.data(), buffer.size(), 0);
        if (got > 0) {
          if (on_data) on_data(connection, std::string(buffer.data(), static_cast<std::size_t>(got)));
          continue;
        }
        if (got < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        close_connection(connection);
      }
    }
  }

  int port_ = 0;
  int listen_fd_ = -1;
  std::atomic<bool> running_{false};
  std::thread thread_;
  std::map<std::uint64_t, std::shared_ptr<TcpConnection>> connections_;
  std::uint64_t next_id_ = 0;
};

class InotifyFolderWatcher final : public IFolderWatcher {
 public:
  InotifyFolderWatcher(int fd, int watch, std::function<void()> changed)
      : fd_(fd), watch_(watch), changed_(std::move(changed)), thread_([this] { run(); }) {}
  ~InotifyFolderWatcher() override { stop(); }

  void stop() override {
    if (stopped_.exchange(true)) return;
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) {
      if (watch_ >= 0) (void)::inotify_rm_watch(fd_, watch_);
      ::close(fd_);
      fd_ = -1;
    }
  }

 private:
  void run() {
    alignas(inotify_event) char buffer[16 * 1024];
    pollfd descriptor{fd_, POLLIN, 0};
    while (!stopped_) {
      const int ready = ::poll(&descriptor, 1, 150);
      if (ready < 0) {
        if (errno == EINTR) continue;
        break;
      }
      if (ready == 0 || !(descriptor.revents & POLLIN)) continue;
      bool any = false;
      for (;;) {
        const ssize_t n = ::read(fd_, buffer, sizeof(buffer));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        if (n <= 0) break;
        any = true;
      }
      if (any && changed_) changed_();
    }
  }

  int fd_ = -1;
  int watch_ = -1;
  std::function<void()> changed_;
  std::atomic<bool> stopped_{false};
  std::thread thread_;
};

}  // namespace

std::unique_ptr<ITcpListener> Network::listener(int port) {
  if (port < 1 || port > 65535) return nullptr;
  return std::make_unique<TcpListener>(port);
}

std::unique_ptr<IFolderWatcher> Network::watch(const std::filesystem::path& dir, std::function<void()> changed) {
  const int fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (fd < 0) {
    log::warn("protocol", "inotify unavailable for {}: {}", dir.string(), std::strerror(errno));
    return nullptr;
  }
  const int watch = ::inotify_add_watch(fd, dir.c_str(), IN_CREATE | IN_MOVED_TO | IN_CLOSE_WRITE | IN_MODIFY | IN_DELETE);
  if (watch < 0) {
    log::warn("protocol", "cannot watch {} ({}): polling instead", dir.string(), std::strerror(errno));
    ::close(fd);
    return nullptr;
  }
  return std::make_unique<InotifyFolderWatcher>(fd, watch, std::move(changed));
}

}  // namespace ulana::linux_platform
