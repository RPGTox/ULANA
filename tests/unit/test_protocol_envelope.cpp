// Envelopes, batches, ids that
// sort in sending order; SHA-1 and base64 for the WebSocket handshake.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

#include "core/protocol/envelope.hpp"
#include "core/util/sha1.hpp"

using namespace ulana;
using namespace ulana::protocol;

TEST_CASE("an envelope parses and dumps back; unknown data fields are kept", "[protocol]") {
  auto e = parse_envelope(R"({"type":"add_character","id":"s1_000001","reply_to":null,"session":"s1","time":5,
                              "data":{"characters":[{"name":"Lydia","gender":"female"}],"future_field":3}})");
  REQUIRE(e);
  REQUIRE(e->type == "add_character");
  REQUIRE(e->id == "s1_000001");
  REQUIRE(e->reply_to.empty());
  REQUIRE(e->time == 5);
  REQUIRE(e->data["future_field"] == 3);
  auto back = parse_envelope(dump(*e));
  REQUIRE(back);
  REQUIRE(back->data == e->data);
  REQUIRE(to_json(*e)["reply_to"].is_null());
}

TEST_CASE("a broken envelope names its first problem", "[protocol]") {
  REQUIRE(parse_envelope("{nope").error() == "not valid JSON");
  REQUIRE(parse_envelope("[1]").error() == "a message must be a JSON object");
  REQUIRE(parse_envelope(R"({"id":"a_000001"})").error() == "missing \"type\"");
  REQUIRE(parse_envelope(R"({"type":"x"})").error() == "missing \"id\"");
  REQUIRE(parse_envelope(R"({"type":3,"id":"a"})").error() == "\"type\" must be a string");
  REQUIRE(parse_envelope(R"({"type":"x","id":"a","data":[]})").error() == "\"data\" must be an object");
  REQUIRE(parse_envelope(R"({"type":"x","id":"a","time":"now"})").error() == "\"time\" must be an integer");
}

TEST_CASE("a batch is a list of envelopes, or one", "[protocol]") {
  REQUIRE(parse_batch(R"([{"type":"a"},{"type":"b"}])")->size() == 2);
  REQUIRE(parse_batch(R"({"type":"a"})")->size() == 1);
  REQUIRE_FALSE(parse_batch("3"));
  REQUIRE_FALSE(parse_batch(""));
}

TEST_CASE("ids sort in sending order", "[protocol]") {
  IdSequence ids("u");
  std::vector<std::string> v;
  for (int i = 0; i < 1200; ++i) v.push_back(ids.next());
  REQUIRE(v.front() == "u_000001");
  REQUIRE(std::is_sorted(v.begin(), v.end()));
  REQUIRE(id_seq("s7f2_000042") == std::optional<std::uint64_t>(42));
  REQUIRE_FALSE(id_seq("nounderscore"));
  REQUIRE_FALSE(id_seq("a_12x"));
}

TEST_CASE("SHA-1 (RFC 3174) and base64 give the WebSocket accept key", "[protocol]") {
  const auto d = sha1("abc");
  REQUIRE(base64_encode(std::string(reinterpret_cast<const char*>(d.data()), d.size())) == "qZk+NkcGgWq6PiVxeFDCbJzQ2J0=");
  REQUIRE(base64_encode("") == "");
  REQUIRE(base64_encode("f") == "Zg==");
  REQUIRE(base64_encode("fo") == "Zm8=");
  REQUIRE(base64_encode("foo") == "Zm9v");
  // RFC 6455 section 1.3 sample.
  const auto k = sha1(std::string("dGhlIHNhbXBsZSBub25jZQ==") + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
  REQUIRE(base64_encode(std::string(reinterpret_cast<const char*>(k.data()), k.size())) == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}
