// CurlDownloader against local stub servers: whole file, redirect to another host without
// the token, Range resume (206) and restart (200), 401 / 403 / 404, a cut connection, stall detection, cancel.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>

#include "core/fs/fake_filesystem.hpp"
#include "engines/curl_downloader.hpp"
#include "stub_http_server.hpp"

using namespace ulana;
using namespace std::chrono_literals;
using test::StubHttpServer;
using test::StubReply;
using test::StubRequest;

namespace {
const std::string kBody = std::string(5000, 'x') + "end";

std::filesystem::path part() { return std::filesystem::path("D:/r/models/.downloads/j/src/model.bin.part"); }

struct Rig {
  FakeFileSystem fs;
  engines::CurlDownloader dl;
  std::vector<models::DownloadProgress> progress;
  Rig() { fs.set_write_policy(WritePolicy({std::filesystem::path("D:/r")}, true)); }
  models::DownloadResult fetch(const std::string& url, std::optional<Secret> token = std::nullopt,
                               const CancelToken& cancel = CancelToken::none()) {
    models::DownloadRequest rq{url, std::move(token), part(), kBody.size()};
    return dl.fetch(fs, rq, [this](const models::DownloadProgress& p) { progress.push_back(p); }, cancel);
  }
  std::string file() { return fs.read_text(part()).value_or(""); }
};

StubReply whole(const StubRequest& r) {
  StubReply rep;
  rep.content_type = "application/octet-stream";
  std::size_t from = 0;
  for (const auto& h : r.headers)
    if (h.rfind("Range: bytes=", 0) == 0) from = std::stoul(h.substr(13));
  if (from > 0) {
    rep.status = 206;
    rep.headers.push_back("Content-Range: bytes " + std::to_string(from) + "-" + std::to_string(kBody.size() - 1) + "/" +
                          std::to_string(kBody.size()));
  }
  rep.headers.push_back("Content-Length: " + std::to_string(kBody.size() - from));
  rep.pieces.push_back({0ms, kBody.substr(from)});
  return rep;
}
}  // namespace

TEST_CASE("download: whole file, then nothing fetched when it is already whole", "[download]") {
  StubHttpServer s(whole);
  Rig r;
  const std::string url = "http://127.0.0.1:" + std::to_string(s.port()) + "/m/resolve/r1/model.bin";
  auto res = r.fetch(url);
  INFO(res.detail);
  REQUIRE(res.error == models::DownloadError::None);
  REQUIRE(r.file() == kBody);
  REQUIRE(r.fetch(url).error == models::DownloadError::None);
  REQUIRE(s.requests().size() == 1);
}

TEST_CASE("download: Range resume continues the part file; a 200 answer starts it again", "[download]") {
  StubHttpServer s(whole);
  Rig r;
  r.fs.seed(part(), kBody.substr(0, 1000));
  const std::string url = "http://127.0.0.1:" + std::to_string(s.port()) + "/m/model.bin";
  REQUIRE(r.fetch(url).error == models::DownloadError::None);
  REQUIRE(r.file() == kBody);
  REQUIRE(s.requests().at(0).has_header("Range: bytes=1000-"));

  StubHttpServer plain([](const StubRequest&) {
    StubReply rep;
    rep.content_type = "application/octet-stream";
    rep.headers.push_back("Content-Length: " + std::to_string(kBody.size()));
    rep.pieces.push_back({0ms, kBody});
    return rep;
  });
  Rig r2;
  r2.fs.seed(part(), "garbage-prefix");
  REQUIRE(r2.fetch("http://127.0.0.1:" + std::to_string(plain.port()) + "/m/model.bin").error == models::DownloadError::None);
  REQUIRE(r2.file() == kBody);
}

TEST_CASE("download: a redirect to another host is followed without the token", "[download]") {
  StubHttpServer cdn(whole);
  StubHttpServer hub([&](const StubRequest&) {
    StubReply rep;
    rep.status = 302;
    rep.headers.push_back("Location: http://localhost:" + std::to_string(cdn.port()) + "/cdn/model.bin");
    return rep;
  });
  Rig r;
  auto res = r.fetch("http://127.0.0.1:" + std::to_string(hub.port()) + "/kyutai/pocket-tts/resolve/r1/model.bin",
                     Secret::typed("hf_secret_token"));
  INFO(res.detail);
  REQUIRE(res.error == models::DownloadError::None);
  REQUIRE(r.file() == kBody);
  REQUIRE(hub.requests().at(0).has_header("Authorization: Bearer hf_secret_token"));
  REQUIRE_FALSE(cdn.requests().at(0).has_header("Authorization"));
}

TEST_CASE("download: 401, 403, 404 are told apart; the error page is not written", "[download]") {
  for (int status : {401, 403, 404, 500}) {
    StubHttpServer s([status](const StubRequest&) {
      StubReply rep;
      rep.status = status;
      rep.pieces.push_back({0ms, "{\"error\":\"no\"}"});
      return rep;
    });
    Rig r;
    auto res = r.fetch("http://127.0.0.1:" + std::to_string(s.port()) + "/m/model.bin");
    REQUIRE(res.http_status == status);
    REQUIRE(res.error == (status == 401   ? models::DownloadError::Unauthorized
                          : status == 403 ? models::DownloadError::Forbidden
                          : status == 404 ? models::DownloadError::NotFound
                                          : models::DownloadError::Other));
    REQUIRE(r.file().empty());
  }
}

TEST_CASE("download: a cut connection is a network error and keeps what arrived; no server is a network error", "[download]") {
  StubHttpServer s([](const StubRequest&) {
    StubReply rep;
    rep.content_type = "application/octet-stream";
    rep.headers.push_back("Content-Length: " + std::to_string(kBody.size()));
    rep.pieces.push_back({0ms, kBody.substr(0, 2000)});
    return rep;
  });
  Rig r;
  auto res = r.fetch("http://127.0.0.1:" + std::to_string(s.port()) + "/m/model.bin");
  REQUIRE(res.error == models::DownloadError::Network);
  REQUIRE(r.file() == kBody.substr(0, 2000));

  Rig r2;
  REQUIRE(r2.fetch("http://127.0.0.1:1/m/model.bin").error == models::DownloadError::Network);
}

TEST_CASE("download: a stalled transfer stops; cancel stops at once", "[download]") {
  StubHttpServer s([](const StubRequest&) {
    StubReply rep;
    rep.content_type = "application/octet-stream";
    rep.headers.push_back("Content-Length: " + std::to_string(kBody.size()));
    rep.pieces.push_back({0ms, kBody.substr(0, 100)});
    rep.hold_after = 4000ms;
    return rep;
  });
  Rig r;
  r.dl.stall_seconds = 1;
  const auto t0 = std::chrono::steady_clock::now();
  auto res = r.fetch("http://127.0.0.1:" + std::to_string(s.port()) + "/m/model.bin");
  REQUIRE(res.error == models::DownloadError::Stalled);
  REQUIRE(std::chrono::steady_clock::now() - t0 < 3500ms);

  Rig r2;
  CancelToken cancel;
  std::thread stopper([&] {
    std::this_thread::sleep_for(300ms);
    cancel.cancel();
  });
  REQUIRE(r2.fetch("http://127.0.0.1:" + std::to_string(s.port()) + "/m/model.bin", std::nullopt, cancel).error ==
          models::DownloadError::Cancelled);
  stopper.join();
}
