// Downloads of model files. The real one is libcurl
// (src/engines/curl_downloader); tests use a fake. A fetch is blocking and runs on the jobs worker thread.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "core/config/secret_store.hpp"
#include "core/fs/fs.hpp"
#include "core/util/cancel.hpp"

namespace ulana::models {

struct DownloadRequest {
  std::string url;
  std::optional<Secret> bearer;        // gated repositories only; never sent to another host on redirect
  std::filesystem::path part_file;     // appended to (resume): bytes already there are not fetched again
  std::uint64_t expected_bytes = 0;
};

enum class DownloadError { None, Unauthorized, Forbidden, NotFound, Network, Stalled, DiskFull, Cancelled, Other };

struct DownloadProgress {
  std::uint64_t done = 0, total = 0;
  double bytes_per_s = 0;
};

struct DownloadResult {
  DownloadError error = DownloadError::None;
  int http_status = 0;
  std::string detail;
};

class IDownloader {
 public:
  virtual ~IDownloader() = default;
  // Writes the file through fs.open_append(part_file); resumes from its size with a Range request (a server
  // that answers 200 to a Range starts the file again).
  virtual DownloadResult fetch(IFileSystem& fs, const DownloadRequest& request,
                               const std::function<void(const DownloadProgress&)>& progress, const CancelToken& cancel) = 0;
};

}  // namespace ulana::models
