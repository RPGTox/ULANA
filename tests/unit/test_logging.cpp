// Logging through IFileSystem, rotation, redaction of secrets.
#include <catch2/catch_test_macros.hpp>

#include <regex>
#include <string>

#include "core/clock.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/log/log.hpp"
#include "core/text.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
struct LogFixture {
  FakeFileSystem fs;
  FakeClock clock;
  LogFixture(std::size_t max_bytes = 5 * 1024 * 1024) {
    fs.set_write_policy(WritePolicy({P("D:/r")}, true));
    clock.set_local({2026, 11, 19, 14, 3, 22, 123});
    log::init(fs, clock, P("D:/r/user/logs"), log::Level::trace, max_bytes, 5);
  }
  ~LogFixture() { log::shutdown(); }
  std::string read(const char* name) {
    auto r = fs.read_text(P("D:/r/user/logs") / name);
    return r ? *r : std::string();
  }
};
}  // namespace

TEST_CASE("line format: local time, level, tag, LF") {
  LogFixture f;
  log::info("overlay", "attached to {}", "bg3.exe");
  log::warn("config", "unknown key {}", "x");
  log::flush();
  const auto text = f.read("client.log");
  REQUIRE(text.find("2026-11-19 14:03:22.123 [info] [overlay] attached to bg3.exe\n") != std::string::npos);
  REQUIRE(text.find("[warn] [config] unknown key x\n") != std::string::npos);
  REQUIRE(text.find('\r') == std::string::npos);
}

TEST_CASE("level filter") {
  LogFixture f;
  log::set_level(log::Level::warn);
  log::info("t", "hidden");
  log::error("t", "shown");
  log::flush();
  const auto text = f.read("client.log");
  REQUIRE(text.find("hidden") == std::string::npos);
  REQUIRE(text.find("shown") != std::string::npos);
}

TEST_CASE("rotation keeps at most 5 files of bounded size") {
  LogFixture f(2000);
  const std::string payload(100, 'x');
  for (int i = 0; i < 200; ++i) log::info("t", "{} {}", i, payload);
  log::flush();
  REQUIRE(f.fs.exists(P("D:/r/user/logs/client.log")));
  REQUIRE(f.fs.exists(P("D:/r/user/logs/client.1.log")));
  REQUIRE(f.fs.exists(P("D:/r/user/logs/client.4.log")));
  REQUIRE_FALSE(f.fs.exists(P("D:/r/user/logs/client.5.log")));
  for (const char* n : {"client.log", "client.1.log", "client.2.log", "client.3.log", "client.4.log"}) {
    REQUIRE(f.fs.stat(P("D:/r/user/logs") / n).value().size <= 2000);
  }
  // newest lines are in client.log
  REQUIRE(f.read("client.log").find("199 ") != std::string::npos);
}

TEST_CASE("registered secrets are never written") {
  LogFixture f;
  log::register_secret("sk-or-v1-0123456789abcdef");
  log::info("llm", "key is {}", "sk-or-v1-0123456789abcdef");
  log::flush();
  const auto text = f.read("client.log");
  REQUIRE(text.find("0123456789abcdef") == std::string::npos);
  REQUIRE(text.find("key is ***") != std::string::npos);
}

TEST_CASE("logging before init or after shutdown does nothing and does not crash") {
  log::info("t", "nobody listens");
  SUCCEED();
}

TEST_CASE("a refused log write does not crash the logger") {
  FakeFileSystem fs;
  FakeClock clock;
  fs.set_write_policy(WritePolicy({P("D:/elsewhere")}, true));
  log::init(fs, clock, P("D:/r/user/logs"), log::Level::info, 1024, 5);
  log::info("t", "lost line");
  log::flush();
  log::shutdown();
  REQUIRE_FALSE(fs.exists(P("D:/r/user/logs/client.log")));
}
