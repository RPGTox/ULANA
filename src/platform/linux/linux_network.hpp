#pragma once

#include "core/platform/network.hpp"

namespace ulana::linux_platform {

class Network final : public INetwork {
 public:
  std::unique_ptr<ITcpListener> listener(int port) override;
  std::unique_ptr<IFolderWatcher> watch(const std::filesystem::path& dir, std::function<void()> changed) override;
};

}  // namespace ulana::linux_platform
