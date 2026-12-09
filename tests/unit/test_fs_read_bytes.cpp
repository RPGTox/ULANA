// IFileSystem::read_bytes and check_write.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/fs/fake_filesystem.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("read_bytes returns binary content unchanged") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  const std::string bin("RIFF\0\x01\xff\r\n", 9);
  REQUIRE(fs.write_atomic(P("D:/r/user/a.wav"), bin, "test"));
  auto got = fs.read_bytes(P("D:/r/user/a.wav"));
  REQUIRE(got);
  REQUIRE(*got == bin);
  REQUIRE_FALSE(fs.read_bytes(P("D:/r/user/missing.wav")));
}

TEST_CASE("check_write follows the write policy and never reports a refusal") {
  FakeFileSystem fs;
  WritePolicy pol({P("D:/r")}, true);
  pol.add_root(P("C:/Game/Transport"));
  fs.set_write_policy(pol);
  std::vector<std::string> refused;
  fs.set_refusal_handler([&](const std::filesystem::path&, std::string_view) { refused.push_back("x"); });

  REQUIRE(fs.check_write(P("D:/r/user/voice_cache/pocket/abc")));
  REQUIRE(fs.check_write(P("C:/Game/Transport/reply.json")));
  REQUIRE_FALSE(fs.check_write(P("C:/Users/x/AppData/Local/cache")));
  REQUIRE_FALSE(fs.check_write(P("D:/other/file")));
  REQUIRE(refused.empty());
}
