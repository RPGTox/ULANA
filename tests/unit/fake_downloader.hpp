// FakeDownloader for tests: serves files from memory with scripted statuses, interruptions and Range resume.
#pragma once

#include <deque>
#include <map>
#include <mutex>
#include <string>

#include "core/models/downloader.hpp"

namespace ulana::test {

class FakeDownloader final : public models::IDownloader {
 public:
  std::map<std::string, std::string> files;                       // url -> content
  std::map<std::string, std::deque<models::DownloadError>> fails;  // url -> errors returned first, in order
  std::map<std::string, std::size_t> cut_after;                    // url -> stop with Network after n bytes (once)
  std::map<std::string, std::string> wrong_once;                   // url -> wrong content served once
  bool ignore_range = false;                                       // answer 200 to a Range: start again
  std::vector<std::string> requests;                               // url (+ " from N") in order
  std::vector<bool> with_token;
  std::function<void()> during;                                    // called in the middle of a fetch (cancel tests)

  models::DownloadResult fetch(IFileSystem& fs, const models::DownloadRequest& r,
                               const std::function<void(const models::DownloadProgress&)>& progress,
                               const CancelToken& cancel) override {
    std::lock_guard lock(mu_);
    std::uint64_t have = 0;
    if (auto st = fs.stat(r.part_file)) have = st->size;
    requests.push_back(r.url + " from " + std::to_string(have));
    with_token.push_back(r.bearer.has_value() && !r.bearer->empty());
    if (auto it = fails.find(r.url); it != fails.end() && !it->second.empty()) {
      const auto e = it->second.front();
      it->second.pop_front();
      return {e, e == models::DownloadError::Unauthorized ? 401 : e == models::DownloadError::Forbidden ? 403 : 0, "scripted"};
    }
    auto f = files.find(r.url);
    if (f == files.end()) return {models::DownloadError::NotFound, 404, "no such file"};
    std::string content = f->second;
    if (auto w = wrong_once.find(r.url); w != wrong_once.end()) {
      content = w->second;
      wrong_once.erase(w);
      (void)fs.remove(r.part_file, "test");
      have = 0;
    }
    if (ignore_range && have > 0) {
      (void)fs.remove(r.part_file, "test");
      have = 0;
    }
    auto h = fs.open_append(r.part_file, "test");
    if (!h) return {models::DownloadError::Other, 0, h.error().detail};
    std::size_t end = content.size();
    bool cut = false;
    if (auto c = cut_after.find(r.url); c != cut_after.end()) {
      end = std::min(end, static_cast<std::size_t>(have) + c->second);
      cut = end < content.size();
      cut_after.erase(c);
    }
    for (std::size_t at = static_cast<std::size_t>(have); at < end; at += 4) {
      if (during && at >= content.size() / 2) {
        auto d = std::move(during);
        during = nullptr;
        d();
      }
      if (cancel.cancelled()) return {models::DownloadError::Cancelled, 0, "cancelled"};
      const std::size_t n = std::min<std::size_t>(4, end - at);
      if (auto w = (*h)->write(std::string_view(content).substr(at, n)); !w) return {models::DownloadError::DiskFull, 0, "disk full"};
      if (progress) progress({at + n, content.size(), 1000});
    }
    (void)(*h)->close();
    if (cut) return {models::DownloadError::Network, 0, "connection reset"};
    return {models::DownloadError::None, 200, ""};
  }

 private:
  std::recursive_mutex mu_;
};

}  // namespace ulana::test
