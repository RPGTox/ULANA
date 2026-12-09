// IDownloader over libcurl: the same TLS settings as the LLM client (system certificate store,
// best-effort revocation), redirects followed (Hugging Face sends files from its CDN), the bearer token sent with
// CURLAUTH_BEARER so curl never forwards it to another host, Range resume (206 continues, 200 starts again), stall
// detection (< 1 KB/s for 60 s), cancel between chunks. Writes through IFileSystem (write policy).
#pragma once

#include "core/models/downloader.hpp"

namespace ulana::engines {

class CurlDownloader final : public models::IDownloader {
 public:
  models::DownloadResult fetch(IFileSystem& fs, const models::DownloadRequest& request,
                               const std::function<void(const models::DownloadProgress&)>& progress,
                               const CancelToken& cancel) override;
  // Tests: shorter stall detection.
  long stall_seconds = 60;
};

}  // namespace ulana::engines
