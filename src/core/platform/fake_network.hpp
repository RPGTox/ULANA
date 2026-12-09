// Fakes of the protocol's platform seams: a loopback listener whose "client" side is driven by
// the test, and a folder watcher the test fires. Synchronous: callbacks run on the calling thread.
#pragma once

#include <map>
#include <mutex>
#include <vector>

#include "core/platform/network.hpp"

namespace ulana {

class FakeTcpConnection final : public ITcpConnection {
 public:
  explicit FakeTcpConnection(std::uint64_t id) : id_(id) {}
  bool write(std::string bytes) override {
    std::lock_guard lock(mu);
    if (closed) return false;
    written += bytes;
    return true;
  }
  void close() override {
    std::lock_guard lock(mu);
    closed = true;
  }
  std::uint64_t id() const override { return id_; }
  std::string take_written() {
    std::lock_guard lock(mu);
    std::string out;
    out.swap(written);
    return out;
  }

  std::mutex mu;
  std::string written;
  bool closed = false;

 private:
  std::uint64_t id_;
};

class FakeTcpListener final : public ITcpListener {
 public:
  explicit FakeTcpListener(int port, bool busy) : port_(port), busy_(busy) {}
  bool start(std::string* error) override {
    if (busy_) {
      if (error) *error = "port in use";
      return false;
    }
    started = true;
    return true;
  }
  void stop() override { started = false; }
  int port() const override { return port_; }

  // The test's client.
  std::shared_ptr<FakeTcpConnection> connect() {
    auto c = std::make_shared<FakeTcpConnection>(++next_id_);
    if (on_accept) on_accept(c);
    return c;
  }
  void client_send(const std::shared_ptr<FakeTcpConnection>& c, std::string bytes) {
    if (on_data) on_data(c, std::move(bytes));
  }
  void client_close(const std::shared_ptr<FakeTcpConnection>& c) {
    c->close();
    if (on_closed) on_closed(c);
  }

  bool started = false;

 private:
  int port_;
  bool busy_;
  std::uint64_t next_id_ = 0;
};

class FakeFolderWatcher final : public IFolderWatcher {
 public:
  explicit FakeFolderWatcher(std::function<void()> f) : changed(std::move(f)) {}
  void stop() override { stopped = true; }
  void fire() {
    if (!stopped && changed) changed();
  }
  std::function<void()> changed;
  bool stopped = false;
};

class FakeNetwork final : public INetwork {
 public:
  std::unique_ptr<ITcpListener> listener(int port) override {
    auto l = std::make_unique<FakeTcpListener>(port, busy_ports.contains(port));
    listeners[port] = l.get();
    return l;
  }
  std::unique_ptr<IFolderWatcher> watch(const std::filesystem::path& dir, std::function<void()> changed) override {
    if (!can_watch) return nullptr;
    auto w = std::make_unique<FakeFolderWatcher>(std::move(changed));
    watchers[dir.generic_string()] = w.get();
    return w;
  }

  std::map<int, bool> busy_ports;
  std::map<int, FakeTcpListener*> listeners;
  std::map<std::string, FakeFolderWatcher*> watchers;
  bool can_watch = true;
};

}  // namespace ulana
