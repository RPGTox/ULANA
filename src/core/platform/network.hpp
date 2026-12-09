// Platform seams for the game protocol: a loopback TCP
// listener (the WebSocket transport frames over it) and a folder watcher (the file bridge). No OS type here; the
// Win32 implementations are in src/platform/win32 (Winsock, ReadDirectoryChangesW), the Linux ones will use POSIX
// sockets and inotify. Callbacks run on the implementation's own thread: the core transports post to the UI thread.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace ulana {

class ITcpConnection {
 public:
  virtual ~ITcpConnection() = default;
  virtual bool write(std::string bytes) = 0;  // thread-safe; queued
  virtual void close() = 0;                   // thread-safe
  virtual std::uint64_t id() const = 0;
};

class ITcpListener {
 public:
  virtual ~ITcpListener() = default;
  // Binds 127.0.0.1:<port> only and starts accepting. Set the callbacks first.
  virtual bool start(std::string* error) = 0;
  virtual void stop() = 0;
  virtual int port() const = 0;

  std::function<void(std::shared_ptr<ITcpConnection>)> on_accept;
  std::function<void(std::shared_ptr<ITcpConnection>, std::string bytes)> on_data;
  std::function<void(std::shared_ptr<ITcpConnection>)> on_closed;
};

class IFolderWatcher {
 public:
  virtual ~IFolderWatcher() = default;
  virtual void stop() = 0;
};

class INetwork {
 public:
  virtual ~INetwork() = default;
  virtual std::unique_ptr<ITcpListener> listener(int port) = 0;
  // Calls `changed` (coalesced, on the watcher's thread) when files appear or change in `dir`; nullptr when the
  // platform cannot watch (the file bridge then polls).
  virtual std::unique_ptr<IFolderWatcher> watch(const std::filesystem::path& dir, std::function<void()> changed) = 0;
};

}  // namespace ulana
