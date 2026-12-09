#include "engines/curl_downloader.hpp"

#include <curl/curl.h>

#include <chrono>
#include <memory>

#include "core/log/log.hpp"
#include "core/version.hpp"

namespace ulana::engines {

namespace {
struct CurlInit {
  CurlInit() { curl_global_init(CURL_GLOBAL_DEFAULT); }
  ~CurlInit() { curl_global_cleanup(); }
};

struct Ctx {
  IFileSystem* fs = nullptr;
  const models::DownloadRequest* rq = nullptr;
  CURL* easy = nullptr;
  std::unique_ptr<IWriteHandle> out;
  std::uint64_t start_offset = 0;  // bytes in the part file when the body started
  bool body_started = false;
  bool http_error = false;
  bool write_failed = false;
  std::string write_detail;
  const std::function<void(const models::DownloadProgress&)>* progress = nullptr;
  const CancelToken* cancel = nullptr;
  std::chrono::steady_clock::time_point last_report{}, started{};
};

size_t on_write(char* ptr, size_t size, size_t nmemb, void* user) {
  auto* c = static_cast<Ctx*>(user);
  const size_t n = size * nmemb;
  if (!c->body_started) {
    c->body_started = true;
    long status = 0;
    curl_easy_getinfo(c->easy, CURLINFO_RESPONSE_CODE, &status);
    if (status >= 400) c->http_error = true;
    if (status == 200 && c->start_offset > 0) {
      // The server ignored the Range: the file starts again.
      (void)c->out->close();
      c->out.reset();
      (void)c->fs->remove(c->rq->part_file, "model downloads");
      auto h = c->fs->open_append(c->rq->part_file, "model downloads");
      if (!h) {
        c->write_failed = true;
        c->write_detail = h.error().detail;
        return 0;
      }
      c->out = std::move(*h);
      c->start_offset = 0;
    }
  }
  if (c->http_error) return n;  // an error page: read and dropped
  if (auto w = c->out->write(std::string_view(ptr, n)); !w) {
    c->write_failed = true;
    c->write_detail = w.error().detail;
    return 0;
  }
  return n;
}

int on_progress(void* user, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
  auto* c = static_cast<Ctx*>(user);
  if (c->cancel->cancelled()) return 1;
  const auto now = std::chrono::steady_clock::now();
  if (*c->progress && !c->http_error && now - c->last_report >= std::chrono::milliseconds(250)) {
    c->last_report = now;
    const double secs = std::chrono::duration<double>(now - c->started).count();
    models::DownloadProgress p;
    p.done = c->start_offset + static_cast<std::uint64_t>(dlnow);
    p.total = dltotal > 0 ? c->start_offset + static_cast<std::uint64_t>(dltotal) : c->rq->expected_bytes;
    p.bytes_per_s = secs > 0 ? static_cast<double>(dlnow) / secs : 0;
    (*c->progress)(p);
  }
  return 0;
}
}  // namespace

models::DownloadResult CurlDownloader::fetch(IFileSystem& fs, const models::DownloadRequest& rq,
                                             const std::function<void(const models::DownloadProgress&)>& progress,
                                             const CancelToken& cancel) {
  static CurlInit init;
  models::DownloadResult res;
  auto h = fs.open_append(rq.part_file, "model downloads");
  if (!h) {
    res.error = models::DownloadError::Other;
    res.detail = h.error().detail;
    return res;
  }
  Ctx c;
  c.fs = &fs;
  c.rq = &rq;
  c.out = std::move(*h);
  c.start_offset = c.out->size();
  c.progress = &progress;
  c.cancel = &cancel;
  c.started = std::chrono::steady_clock::now();
  if (rq.expected_bytes > 0 && c.start_offset == rq.expected_bytes) return res;  // already whole

  CURL* easy = curl_easy_init();
  c.easy = easy;
  curl_easy_setopt(easy, CURLOPT_URL, rq.url.c_str());
  static const std::string agent = "ULANA/" + std::string(version());
  curl_easy_setopt(easy, CURLOPT_USERAGENT, agent.c_str());
  curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(easy, CURLOPT_VERBOSE, 0L);  // never print headers (token)
  curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, 15000L);
  curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(easy, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA | CURLSSLOPT_REVOKE_BEST_EFFORT));
  curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 5L);
  curl_easy_setopt(easy, CURLOPT_UNRESTRICTED_AUTH, 0L);  // the token never goes to another host
  const std::string token = rq.bearer ? std::string(rq.bearer->reveal()) : std::string();
  if (!token.empty()) {
    curl_easy_setopt(easy, CURLOPT_HTTPAUTH, static_cast<long>(CURLAUTH_BEARER));
    curl_easy_setopt(easy, CURLOPT_XOAUTH2_BEARER, token.c_str());
  }
  const std::string range = std::to_string(c.start_offset) + "-";
  if (c.start_offset > 0) curl_easy_setopt(easy, CURLOPT_RANGE, range.c_str());
  curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1024L);
  curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, stall_seconds);
  curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, on_write);
  curl_easy_setopt(easy, CURLOPT_WRITEDATA, &c);
  curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, on_progress);
  curl_easy_setopt(easy, CURLOPT_XFERINFODATA, &c);
  const CURLcode code = curl_easy_perform(easy);
  long status = 0;
  curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
  curl_easy_cleanup(easy);
  if (c.out) (void)c.out->close();
  res.http_status = static_cast<int>(status);

  if (code == CURLE_ABORTED_BY_CALLBACK || cancel.cancelled()) {
    res.error = models::DownloadError::Cancelled;
    return res;
  }
  if (code == CURLE_WRITE_ERROR && c.write_failed) {
    res.error = models::DownloadError::DiskFull;
    res.detail = c.write_detail;
    return res;
  }
  if (code == CURLE_OK) {
    if (status == 200 || status == 206) return res;
    if (status == 416 && rq.expected_bytes > 0 && c.start_offset >= rq.expected_bytes) return res;
    res.error = status == 401   ? models::DownloadError::Unauthorized
                : status == 403 ? models::DownloadError::Forbidden
                : status == 404 ? models::DownloadError::NotFound
                                : models::DownloadError::Other;
    res.detail = "HTTP " + std::to_string(status);
    return res;
  }
  res.error = code == CURLE_OPERATION_TIMEDOUT ? models::DownloadError::Stalled : models::DownloadError::Network;
  res.detail = curl_easy_strerror(code);
  return res;
}

}  // namespace ulana::engines
