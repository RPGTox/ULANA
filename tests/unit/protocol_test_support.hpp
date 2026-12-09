// Helpers for the game protocol tests: the repository's protocol/schemas loaded into a fake file system, and
// envelopes built in one line.
#pragma once

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include <nlohmann/json.hpp>

#include "core/fs/fake_filesystem.hpp"
#include "core/protocol/envelope.hpp"
#include "core/protocol/schemas.hpp"
#include "test_support.hpp"

namespace protocol_test {

inline std::string read_repo(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// Copies protocol/schemas into `fs` at D:/ulana/protocol/schemas (the dist layout).
inline void seed_schemas(ulana::FakeFileSystem& fs) {
  const auto src = std::filesystem::path(ULANA_SOURCE_DIR) / "protocol" / "schemas";
  for (const auto& e : std::filesystem::directory_iterator(src))
    if (e.is_regular_file()) fs.seed(P("D:/ulana/protocol/schemas") / e.path().filename(), read_repo(e.path()));
}

inline ulana::protocol::SchemaSet load_schemas() {
  ulana::FakeFileSystem fs;
  seed_schemas(fs);
  auto s = ulana::protocol::SchemaSet::load(fs, P("D:/ulana/protocol/schemas"));
  REQUIRE(s);
  return std::move(*s);
}

inline std::string msg(const std::string& type, nlohmann::json data, const std::string& id, const std::string& session = "s1",
                       const std::string& reply_to = "") {
  ulana::protocol::Envelope e;
  e.type = type;
  e.id = id;
  e.session = session;
  e.reply_to = reply_to;
  e.time = 1;
  e.data = std::move(data);
  return ulana::protocol::dump(e);
}

inline nlohmann::json character(const std::string& name, const std::string& gender = "female", bool player = false,
                                const std::string& id = "") {
  nlohmann::json c{{"name", name}, {"gender", gender}};
  if (player) c["is_player"] = true;
  if (!id.empty()) c["unique_id"] = id;
  return c;
}

}  // namespace protocol_test
