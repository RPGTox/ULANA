// Protocol log: every message in and out, one line each, in user/logs/protocol.log, so a mod's
// behaviour can be replayed. Written through IFileSystem; rotated to protocol.1.log past 5 MB. No message carries
// a secret. OS-free.
#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

#include "core/clock.hpp"
#include "core/fs/fs.hpp"

namespace ulana::protocol {

class ProtocolLog {
 public:
  ProtocolLog(IFileSystem& fs, const IClock& clock, std::filesystem::path dir, std::size_t max_bytes = 5u << 20);
  // `direction`: "in" (from the game), "out" (to the game), or a note ("connected", "refused"...).
  void write(std::string_view direction, std::string_view text);

 private:
  IFileSystem& fs_;
  const IClock& clock_;
  std::filesystem::path dir_;
  std::size_t max_bytes_;
  std::size_t size_ = 0;
  bool ready_ = false;
  std::mutex mu_;
};

}  // namespace ulana::protocol
