// VoiceCacheKey.
#include <catch2/catch_test_macros.hpp>

#include "core/fs/fake_filesystem.hpp"
#include "core/text.hpp"
#include "core/tts/voice_cache_key.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("the same content at another path gives the same key") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  fs.seed(P("D:/r/games/bg3/voices/Astarion.wav"), "RIFF-content-1");
  fs.seed(P("E:/copy/games/bg3/voices/Astarion.wav"), "RIFF-content-1");
  ClipHasher h(fs);
  const auto a = h.sha256_of(P("D:/r/games/bg3/voices/Astarion.wav"));
  const auto b = h.sha256_of(P("E:/copy/games/bg3/voices/Astarion.wav"));
  REQUIRE(a);
  REQUIRE(a == b);
  REQUIRE(voice_cache_key("pocket", "english-fb0dc01b0d4d", "int8", *a) ==
          voice_cache_key("pocket", "english-fb0dc01b0d4d", "int8", *b));
}

TEST_CASE("one byte changed gives a new key (the clip is prepared again)") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  const auto clip = P("D:/r/user/games/bg3/voices/Lae.wav");
  REQUIRE(fs.write_atomic(clip, "RIFF-aaaa", "t"));
  ClipHasher h(fs);
  const auto k1 = voice_cache_key("pocket", "m", "int8", *h.sha256_of(clip));
  REQUIRE(fs.write_atomic(clip, "RIFF-aaab", "t"));  // new size or time: the memo is refreshed
  const auto k2 = voice_cache_key("pocket", "m", "int8", *h.sha256_of(clip));
  REQUIRE(k1 != k2);
}

TEST_CASE("engine, model id and precision are part of the key") {
  const std::string sha(64, 'a');
  const auto base = voice_cache_key("pocket", "english-1", "int8", sha);
  REQUIRE(base.size() == 16);
  REQUIRE(base != voice_cache_key("qwen3", "english-1", "int8", sha));
  REQUIRE(base != voice_cache_key("pocket", "french-1", "int8", sha));
  REQUIRE(base != voice_cache_key("pocket", "english-1", "fp32", sha));
}

TEST_CASE("cache folder layout") {
  REQUIRE(to_utf8(voice_cache_dir(P("D:/r/user"), "pocket", "0123456789abcdef")) ==
          ts("D:/r/user/voice_cache/pocket/0123456789abcdef"));
}

TEST_CASE("an unreadable clip has no hash") {
  FakeFileSystem fs;
  ClipHasher h(fs);
  REQUIRE_FALSE(h.sha256_of(P("D:/r/missing.wav")));
}
