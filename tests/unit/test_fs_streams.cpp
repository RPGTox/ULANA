// Streamed writes, random-access reads, free space, folder moves, remove_tree.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/fs/fake_filesystem.hpp"
#include "core/text.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("open_append writes, reports its size and appends when reopened") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  {
    auto h = fs.open_append(P("D:/r/models/.downloads/j/a.part"), "test");
    REQUIRE(h);
    REQUIRE((*h)->write("hello"));
    REQUIRE((*h)->flush());
    REQUIRE((*h)->size() == 5);
    REQUIRE((*h)->close());
    REQUIRE_FALSE((*h)->write("x"));  // closed
  }
  auto h2 = fs.open_append(P("D:/r/models/.downloads/j/a.part"), "test");
  REQUIRE(h2);
  REQUIRE((*h2)->size() == 5);
  REQUIRE((*h2)->write(" world"));
  REQUIRE(fs.read_text(P("D:/r/models/.downloads/j/a.part")).value() == "hello world");
  REQUIRE(fs.exists(P("D:/r/models/.downloads/j")));
}

TEST_CASE("open_append outside the root is refused and reported") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  std::vector<std::string> refused;
  fs.set_refusal_handler([&](const std::filesystem::path& p, std::string_view caller) {
    refused.push_back(to_utf8(p) + " by " + std::string(caller));
  });
  auto h = fs.open_append(P("C:/Users/x/AppData/cache.bin"), "downloads");
  REQUIRE_FALSE(h);
  REQUIRE(h.error().code == FsError::Code::OutsideRoot);
  REQUIRE(refused.size() == 1);
  REQUIRE(refused[0] == ts("C:/Users/x/AppData/cache.bin") + " by downloads");
}

TEST_CASE("free space is reported and streamed writes beyond it fail") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  REQUIRE_FALSE(fs.free_space(P("D:/r")).has_value());
  fs.set_free_space(10);
  REQUIRE(fs.free_space(P("D:/r")).value() == 10);
  auto h = fs.open_append(P("D:/r/a.bin"), "t");
  REQUIRE(h);
  REQUIRE((*h)->write("123456"));
  REQUIRE(fs.free_space(P("D:/r")).value() == 4);
  auto r = (*h)->write("123456");
  REQUIRE_FALSE(r);
  REQUIRE(r.error().detail.find("disk full") != std::string::npos);
}

TEST_CASE("open_read reads ranges of a file") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/m.bin"), "0123456789");
  auto h = fs.open_read(P("D:/r/m.bin"));
  REQUIRE(h);
  REQUIRE((*h)->size() == 10);
  REQUIRE((*h)->read_at(2, 3).value() == "234");
  REQUIRE((*h)->read_at(8, 5).value() == "89");
  REQUIRE((*h)->read_at(20, 5).value().empty());
  REQUIRE_FALSE(fs.open_read(P("D:/r/none.bin")));
}

TEST_CASE("a folder is renamed with everything under it; remove_tree deletes a tree") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  REQUIRE(fs.write_atomic(P("D:/r/models/.downloads/j/out/french/a.onnx"), "a", "t"));
  REQUIRE(fs.write_atomic(P("D:/r/models/.downloads/j/out/french/sub/b.txt"), "b", "t"));
  REQUIRE(fs.rename(P("D:/r/models/.downloads/j/out/french"), P("D:/r/models/pocket_tts/french"), "t"));
  REQUIRE(fs.read_text(P("D:/r/models/pocket_tts/french/a.onnx")).value() == "a");
  REQUIRE(fs.read_text(P("D:/r/models/pocket_tts/french/sub/b.txt")).value() == "b");
  REQUIRE_FALSE(fs.exists(P("D:/r/models/.downloads/j/out/french")));
  REQUIRE_FALSE(fs.exists(P("D:/r/models/.downloads/j/out/french/a.onnx")));
  // A folder never replaces an existing one.
  REQUIRE(fs.write_atomic(P("D:/r/x/y.txt"), "y", "t"));
  REQUIRE_FALSE(fs.rename(P("D:/r/x"), P("D:/r/models/pocket_tts/french"), "t"));

  REQUIRE(remove_tree(fs, P("D:/r/models/pocket_tts"), "t"));
  REQUIRE_FALSE(fs.exists(P("D:/r/models/pocket_tts")));
  REQUIRE_FALSE(fs.exists(P("D:/r/models/pocket_tts/french/sub/b.txt")));
  REQUIRE(fs.exists(P("D:/r/models")));
  REQUIRE(remove_tree(fs, P("D:/r/not_there"), "t"));  // nothing to remove is fine
}

TEST_CASE("a write into a folder that does not exist yet creates it (Windows refuses the file otherwise)") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  REQUIRE(fs.write_atomic(P("D:/r/user/games/generic/character_overrides/manual.csv"), "name", "test"));
  REQUIRE(fs.read_text(P("D:/r/user/games/generic/character_overrides/manual.csv")).value() == "name");
  REQUIRE(fs.append(P("D:/r/user/logs/new/a.log"), "x", "test"));
  REQUIRE(fs.open_append(P("D:/r/models/.downloads/job/src/file.bin"), "test"));
  // Outside the write roots: refused, and no folder made.
  REQUIRE_FALSE(fs.write_atomic(P("D:/elsewhere/x/y.txt"), "x", "test"));
  REQUIRE_FALSE(fs.exists(P("D:/elsewhere/x")));
}
