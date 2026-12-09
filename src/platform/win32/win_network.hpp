// Windows implementation of INetwork: a Winsock loopback listener (one thread, WSAPoll,
// bound to 127.0.0.1 only) and a folder watcher (ReadDirectoryChangesW). Linux counterparts: POSIX sockets + poll,
// inotify.
#pragma once

#include "core/platform/network.hpp"

namespace ulana::win32 {

class WinNetwork final : public INetwork {
 public:
  WinNetwork();
  ~WinNetwork() override;
  std::unique_ptr<ITcpListener> listener(int port) override;
  std::unique_ptr<IFolderWatcher> watch(const std::filesystem::path& dir, std::function<void()> changed) override;

 private:
  bool wsa_ok_ = false;
};

}  // namespace ulana::win32
