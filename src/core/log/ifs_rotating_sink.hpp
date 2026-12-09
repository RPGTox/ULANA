// spdlog sink appending through IFileSystem, rotating at max_bytes, keeping max_files files
// (client.log, client.1.log ... client.<max_files-1>.log). Formats the line itself (LF, local time).
#pragma once

#include <filesystem>
#include <mutex>
#include <string>

#include <spdlog/sinks/base_sink.h>

#include "core/clock.hpp"
#include "core/fs/fs.hpp"

namespace ulana::log {

class IfsRotatingSink final : public spdlog::sinks::base_sink<std::mutex> {
 public:
  IfsRotatingSink(IFileSystem& fs, const IClock& clock, std::filesystem::path dir, std::size_t max_bytes, int max_files);

 protected:
  void sink_it_(const spdlog::details::log_msg& msg) override;
  void flush_() override {}

 private:
  std::filesystem::path file(int index) const;
  void rotate();

  IFileSystem& fs_;
  const IClock& clock_;
  std::filesystem::path dir_;
  std::size_t max_bytes_;
  int max_files_;
  std::size_t size_ = 0;
  bool dir_ready_ = false;
};

}  // namespace ulana::log
