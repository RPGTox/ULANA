// VoiceLibrary (VoiceRef.source, VoiceRef.name; the voice folders).
#include <catch2/catch_test_macros.hpp>

#include "core/fs/fake_filesystem.hpp"
#include "core/tts/voice_library.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
VoiceFolders folders() { return {P("D:/r/user/games/bg3/voices"), P("D:/r/user/games/bg3/voices/designed")}; }
}  // namespace

TEST_CASE("folder priority: user > designed; a profile folder is never read") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/games/bg3/voices/Astarion.wav"), "p");  // an old shipped voice: ignored
  fs.seed(P("D:/r/games/bg3/voices/Shadowheart.wav"), "p");
  fs.seed(P("D:/r/user/profiles/bg3/voices/Gale.wav"), "p");  // an imported profile cannot bring voices either
  fs.seed(P("D:/r/user/games/bg3/voices/astarion.flac"), "u");  // same name, other case: user wins
  fs.seed(P("D:/r/user/games/bg3/voices/designed/Astarion.wav"), "d");
  fs.seed(P("D:/r/user/games/bg3/voices/designed/Narrator.wav"), "d");
  VoiceLibrary lib(fs);
  lib.rescan(folders());
  REQUIRE(lib.size() == 2);
  REQUIRE(lib.find("Shadowheart") == nullptr);
  REQUIRE(lib.find("Gale") == nullptr);
  REQUIRE(lib.find("ASTARION")->source == VoiceSource::User);
  REQUIRE(lib.find("Astarion")->name == "astarion");
  REQUIRE(lib.find("narrator")->source == VoiceSource::Designed);
}

TEST_CASE("only wav, flac and mp3 files are voices; candidates and temp files are skipped") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/user/games/bg3/voices/A.wav"), "x");
  fs.seed(P("D:/r/user/games/bg3/voices/B.MP3"), "x");
  fs.seed(P("D:/r/user/games/bg3/voices/C.ogg"), "x");
  fs.seed(P("D:/r/user/games/bg3/voices/README.md"), "x");
  fs.seed(P("D:/r/user/games/bg3/voices/designed/D.new.wav"), "x");
  fs.seed(P("D:/r/user/games/bg3/voices/designed/E.json"), R"({"voice_name": "E"})");  // no wav: incomplete design
  fs.seed(P("D:/r/user/games/bg3/voices/designed/.previous/F.wav"), "x");
  VoiceLibrary lib(fs);
  lib.rescan(folders());
  REQUIRE(lib.names() == std::vector<std::string>{"A", "B"});
}

TEST_CASE("a designed voice takes its real name from its .json") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/user/games/bg3/voices/designed/What_ Is This_.wav"), "x");
  fs.seed(P("D:/r/user/games/bg3/voices/designed/What_ Is This_.json"), R"({"voice_name": "What? Is This?"})");
  VoiceLibrary lib(fs);
  lib.rescan(folders());
  REQUIRE(lib.find("what? is this?") != nullptr);
  REQUIRE(lib.find("What? Is This?")->name == "What? Is This?");
}

TEST_CASE("names with spaces and accents are found") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/user/games/bg3/voices/\xC3\x89lodie la Brave.wav"), "x");
  VoiceLibrary lib(fs);
  lib.rescan(folders());
  REQUIRE(lib.find("\xC3\xA9lodie la brave") != nullptr);
  REQUIRE(lib.find("") == nullptr);
  REQUIRE(lib.find("Nobody") == nullptr);
}

TEST_CASE("missing folders give an empty library") {
  FakeFileSystem fs;
  VoiceLibrary lib(fs);
  lib.rescan(folders());
  REQUIRE(lib.size() == 0);
}
