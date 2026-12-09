// FakeFileSystem, refused writes, quarantine naming.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/fs/quarantine.hpp"
#include "core/text.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("fake file system enforces the write policy and reports refusals") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/ulana")}, true));
  std::vector<std::string> refused;
  fs.set_refusal_handler([&](const std::filesystem::path& p, std::string_view caller) {
    refused.push_back(to_utf8(p) + " by " + std::string(caller));
  });

  REQUIRE(fs.write_atomic(P("D:/ulana/user/app.ini"), "x", "test"));
  auto r = fs.write_atomic(P("C:/Windows/evil.ini"), "x", "config");
  REQUIRE_FALSE(r);
  REQUIRE(r.error().code == FsError::Code::OutsideRoot);
  REQUIRE(refused.size() == 1);
  REQUIRE(refused[0] == ts("C:/Windows/evil.ini") + " by config");
  REQUIRE_FALSE(fs.exists(P("C:/Windows/evil.ini")));

  REQUIRE_FALSE(fs.append(P("C:/x.log"), "x", "log"));
  REQUIRE_FALSE(fs.remove(P("C:/x.log"), "t"));
  REQUIRE_FALSE(fs.create_directories(P("C:/dir"), "t"));
  REQUIRE_FALSE(fs.rename(P("D:/ulana/user/app.ini"), P("C:/moved.ini"), "t"));
  REQUIRE(refused.size() == 5);
}

TEST_CASE("fake file system basic operations") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  REQUIRE(fs.create_directories(P("D:/r/user/logs"), "t"));
  REQUIRE(fs.write_atomic(P("D:/r/user/a.txt"), "hello", "t"));
  REQUIRE(fs.append(P("D:/r/user/a.txt"), " world", "t"));
  REQUIRE(fs.read_text(P("D:/r/user/a.txt")).value() == "hello world");
  REQUIRE(fs.stat(P("D:/r/user/a.txt")).value().size == 11);
  REQUIRE(fs.rename(P("D:/r/user/a.txt"), P("D:/r/user/b.txt"), "t"));
  REQUIRE_FALSE(fs.read_text(P("D:/r/user/a.txt")));
  REQUIRE(fs.read_text(P("D:/r/user/a.txt")).error().code == FsError::Code::NotFound);
  auto list = fs.list(P("D:/r/user")).value();
  REQUIRE(list.size() == 2);  // b.txt and logs/
  REQUIRE(fs.remove(P("D:/r/user/b.txt"), "t"));
  REQUIRE(fs.list(P("D:/r/user")).value().size() == 1);
}

TEST_CASE("write time changes on every write") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  REQUIRE(fs.write_atomic(P("D:/r/f"), "1", "t"));
  const auto t1 = fs.stat(P("D:/r/f")).value().write_time;
  REQUIRE(fs.write_atomic(P("D:/r/f"), "2", "t"));
  const bool changed = fs.stat(P("D:/r/f")).value().write_time != t1;
  REQUIRE(changed);
}

TEST_CASE("quarantine name uses the local time and keeps the extension") {
  LocalTime t{2026, 11, 19, 14, 3, 22, 0};
  REQUIRE(to_utf8(quarantine_name(P("D:/r/user/games/bg3/config.ini"), t)) ==
          ts("D:/r/user/games/bg3/config.corrupt-20261119-140322.ini"));
  REQUIRE(to_utf8(quarantine_name(P("D:/r/user/secret"), t)) == ts("D:/r/user/secret.corrupt-20261119-140322"));
}

TEST_CASE("quarantine moves the file and never overwrites an earlier one") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  clock.set_local({2026, 11, 19, 14, 3, 22, 0});
  REQUIRE(fs.write_atomic(P("D:/r/config.ini"), "bad1", "t"));
  auto first = quarantine(fs, clock, P("D:/r/config.ini"), "config");
  REQUIRE(first);
  REQUIRE(to_utf8(first.value()) == ts("D:/r/config.corrupt-20261119-140322.ini"));
  REQUIRE_FALSE(fs.exists(P("D:/r/config.ini")));

  REQUIRE(fs.write_atomic(P("D:/r/config.ini"), "bad2", "t"));
  auto second = quarantine(fs, clock, P("D:/r/config.ini"), "config");
  REQUIRE(second);
  REQUIRE(to_utf8(second.value()) == ts("D:/r/config.corrupt-20261119-140322-2.ini"));
  REQUIRE(fs.read_text(first.value()).value() == "bad1");
  REQUIRE(fs.read_text(second.value()).value() == "bad2");
}
