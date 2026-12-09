// Root and portable.ini (Root.root, Root.user_root).
#include <catch2/catch_test_macros.hpp>

#include "core/fs/fake_filesystem.hpp"
#include "core/paths.hpp"
#include "core/text.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("no portable.ini: user folder is <root>/user") {
  FakeFileSystem fs;
  auto root = resolve_root(fs, P("D:/ulana"));
  REQUIRE(root);
  REQUIRE(to_utf8(root->root()) == ts("D:/ulana"));
  REQUIRE(to_utf8(root->user_root()) == ts("D:/ulana/user"));
  REQUIRE(to_utf8(root->logs_dir()) == ts("D:/ulana/user/logs"));
  REQUIRE(to_utf8(root->temp_dir()) == ts("D:/ulana/user/temp"));
  REQUIRE(to_utf8(root->secrets_dir()) == ts("D:/ulana/user/secrets"));
  REQUIRE(to_utf8(root->user_game_dir("bg3")) == ts("D:/ulana/user/games/bg3"));
  REQUIRE(to_utf8(root->profiles_dir()) == ts("D:/ulana/games"));
  REQUIRE(to_utf8(root->fonts_dir()) == ts("D:/ulana/fonts"));
  REQUIRE(to_utf8(root->exports_dir()) == ts("D:/ulana/user/exports"));
  REQUIRE(to_utf8(root->user_profiles_dir()) == ts("D:/ulana/user/profiles"));
}

TEST_CASE("relative user_folder is relative to the root") {
  FakeFileSystem fs;
  fs.seed(P("D:/ulana/portable.ini"), "[Portable]\nuser_folder = data/me\n");
  auto root = resolve_root(fs, P("D:/ulana"));
  REQUIRE(root);
  REQUIRE(to_utf8(root->user_root()) == ts("D:/ulana/data/me"));
}

TEST_CASE("absolute user_folder is used as is") {
  FakeFileSystem fs;
  fs.seed(P("D:/ulana/portable.ini"), "[Portable]\nuser_folder = " + ts("E:/ulana-user") + "\n");
  auto root = resolve_root(fs, P("D:/ulana"));
  REQUIRE(root);
  REQUIRE(to_utf8(root->user_root()) == ts("E:/ulana-user"));
}

TEST_CASE("missing key or empty value falls back to 'user'") {
  FakeFileSystem fs;
  fs.seed(P("D:/ulana/portable.ini"), "[Portable]\n; nothing\n");
  REQUIRE(to_utf8(resolve_root(fs, P("D:/ulana"))->user_root()) == ts("D:/ulana/user"));
  fs.seed(P("D:/ulana/portable.ini"), "[Portable]\nuser_folder =\n");
  REQUIRE(to_utf8(resolve_root(fs, P("D:/ulana"))->user_root()) == ts("D:/ulana/user"));
}

TEST_CASE("unreadable portable.ini is an error naming the problem") {
  FakeFileSystem fs;
  fs.seed(P("D:/ulana/portable.ini"), std::string("[Portable]\nuser_folder = a\0b\n", 30));
  auto root = resolve_root(fs, P("D:/ulana"));
  REQUIRE_FALSE(root);
  REQUIRE(root.error().find("portable.ini") != std::string::npos);
}

TEST_CASE("user_folder may not be a file name trick like '..' only") {
  FakeFileSystem fs;
  fs.seed(P("D:/ulana/portable.ini"), "[Portable]\nuser_folder = ../shared-user\n");
  auto root = resolve_root(fs, P("D:/ulana"));
  REQUIRE(root);  // allowed: becomes the declared user root (edge case)
  REQUIRE(to_utf8(root->user_root()) == ts("D:/shared-user"));
}

TEST_CASE("the write policy covers root and user root") {
  FakeFileSystem fs;
  fs.seed(P("D:/ulana/portable.ini"), "[Portable]\nuser_folder = " + ts("E:/u") + "\n");
  auto root = resolve_root(fs, P("D:/ulana"));
  auto pol = root->write_policy(true);
  REQUIRE(pol.allows(P("D:/ulana/x")));
  REQUIRE(pol.allows(P("E:/u/app.ini")));
  REQUIRE_FALSE(pol.allows(P("E:/other")));
}
