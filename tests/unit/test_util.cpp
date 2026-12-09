// SHA-256, FNV-1a 64, SpscRing, CancelToken.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <thread>

#include "core/util/cancel.hpp"
#include "core/util/fnv.hpp"
#include "core/util/sha256.hpp"
#include "core/util/spsc_ring.hpp"

using namespace ulana;

TEST_CASE("SHA-256 matches the NIST vectors") {
  REQUIRE(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  REQUIRE(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  REQUIRE(sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  const std::string million(1000000, 'a');
  REQUIRE(sha256_hex(million) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  REQUIRE(sha256_hex("abc", 16) == "ba7816bf8f01cfea");
}

TEST_CASE("SHA-256 incremental updates equal one update") {
  Sha256 s;
  s.update("ab");
  s.update("c");
  const auto d = s.finish();
  REQUIRE(to_hex(d.data(), d.size()) == sha256_hex("abc"));
  // Message lengths around the padding boundary (55, 56, 63, 64 bytes).
  for (std::size_t n : {55u, 56u, 63u, 64u, 119u}) {
    const std::string m(n, 'x');
    Sha256 inc;
    for (char c : m) inc.update(std::string_view(&c, 1));
    const auto a = inc.finish();
    REQUIRE(to_hex(a.data(), a.size()) == sha256_hex(m));
  }
}

TEST_CASE("FNV-1a 64 known values") {
  REQUIRE(fnv1a64("") == 0xcbf29ce484222325ull);
  REQUIRE(fnv1a64("a") == 0xaf63dc4c8601ec8cull);
  REQUIRE(fnv1a64("foobar") == 0x85944171f73967e8ull);
  REQUIRE(hex64(0xaf63dc4c8601ec8cull) == "af63dc4c8601ec8c");
  REQUIRE(fnv1a64("\xC3\xA9") != fnv1a64("e"));  // UTF-8 bytes are hashed as they are
}

TEST_CASE("SpscRing wraps, refuses when full, empties") {
  SpscRing<int> r(3);
  REQUIRE(r.empty());
  REQUIRE(r.push(1));
  REQUIRE(r.push(2));
  REQUIRE(r.push(3));
  REQUIRE_FALSE(r.push(4));
  int v = 0;
  REQUIRE(r.pop(v));
  REQUIRE(v == 1);
  REQUIRE(r.push(4));
  int out[4]{};
  REQUIRE(r.pop_n(out, 4) == 3);
  REQUIRE(out[0] == 2);
  REQUIRE(out[2] == 4);
  REQUIRE_FALSE(r.pop(v));
}

TEST_CASE("SpscRing passes every item between two threads in order") {
  SpscRing<int> r(64);
  constexpr int kCount = 200000;
  std::thread producer([&] {
    for (int i = 0; i < kCount;) {
      if (r.push(i)) ++i;
    }
  });
  int expected = 0;
  bool in_order = true;
  while (expected < kCount) {
    int v = 0;
    if (r.pop(v)) {
      in_order = in_order && v == expected;
      ++expected;
    }
  }
  producer.join();
  REQUIRE(in_order);
  REQUIRE(r.empty());
}

TEST_CASE("CancelToken copies share the flag") {
  CancelToken t;
  const CancelToken copy = t;
  REQUIRE_FALSE(copy.cancelled());
  t.cancel();
  REQUIRE(copy.cancelled());
  REQUIRE_FALSE(CancelToken::none().cancelled());
}
