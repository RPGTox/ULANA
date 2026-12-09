// The GGUF writer reproduces a file written by gguf-py byte for byte, and the
// Qwen3 name mapping / quantisation rule equal the Python converters' on every tensor of the official models
// (fixtures made by tools/models/make_gguf_fixture.py). The full conversions are checked against the reference files
// by the engine test [qwen3_convert].
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/models/gguf_writer.hpp"
#include "core/models/numerics.hpp"
#include "core/models/qwen3_gguf_convert.hpp"

using namespace ulana;
using namespace ulana::models;
using json = nlohmann::json;

namespace {
std::string read(const char* name) {
  std::ifstream in(std::filesystem::path(ULANA_TEST_DATA_DIR) / "models" / name, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
std::vector<float> floats(const json& j) {
  std::vector<float> out;
  if (j.is_array() && !j.empty() && j[0].is_array()) {
    for (const auto& row : j)
      for (const auto& v : row) out.push_back(v.get<float>());
  } else {
    for (const auto& v : j) out.push_back(v.get<float>());
  }
  return out;
}
}  // namespace

TEST_CASE("GGUF writer: the same bytes as gguf-py (keys, overwritten key, skipped empty string, F32 / F16 / Q8_0)") {
  const auto in = json::parse(read("tiny_gguf_inputs.json"));
  GgufWriter w("tiny");
  w.add_string("general.name", "Tiny");
  w.add_string("general.type", "model");
  w.add_u32("general.file_type", 7);
  w.add_u32("tiny.count", 7);
  w.add_f32("tiny.rate", 12.5f);
  w.add_i32_array("tiny.ints", {8, 5, 4, 3});
  w.add_string_array("tiny.words", {"a", "b\xC3\xA9", "<|x|>"});
  w.add_string("tiny.empty", "");
  w.add_u32("tiny.count", 9);
  const auto a = floats(in["a"]), b = floats(in["b"]), c = floats(in["c"]);
  w.add_tensor("a.bias", {3}, GgmlType::F32);
  w.add_tensor("b.weight", {2, 4}, GgmlType::F16);
  w.add_tensor("c.weight", {2, 64}, GgmlType::Q8_0);
  std::string out = w.header();
  const auto data = [&](const std::string& bytes, std::size_t i) {
    out += bytes;
    out += GgufWriter::padding_after(w.tensors()[i].bytes);
  };
  data(std::string(reinterpret_cast<const char*>(a.data()), a.size() * 4), 0);
  std::string f16;
  for (float f : b) {
    const auto h = f32_to_f16(f);
    f16 += static_cast<char>(h & 0xFF);
    f16 += static_cast<char>(h >> 8);
  }
  data(f16, 1);
  const auto q = quantize_q8_0(c);
  data(std::string(reinterpret_cast<const char*>(q.data()), q.size()), 2);
  const std::string expected = read("tiny.gguf");
  REQUIRE(out.size() == expected.size());
  REQUIRE(out == expected);
}

TEST_CASE("Qwen3 tensor names and the keep-in-F16 rule equal the Python converters on the official models") {
  const auto doc = json::parse(read("qwen3_names.json"));
  for (const auto& [repo, m] : doc.items()) {
    const Qwen3Target target = m["target"] == "tts" ? Qwen3Target::Tts : Qwen3Target::Tokenizer;
    std::size_t mapped = 0;
    for (const auto& t : m["tensors"]) {
      const std::string hf = t["hf"].get<std::string>();
      INFO(repo << ": " << hf);
      const auto g = qwen3_tensor_name(target, hf);
      if (t["gguf"].is_null()) {
        REQUIRE_FALSE(g.has_value());
        continue;
      }
      REQUIRE(g.has_value());
      REQUIRE(*g == t["gguf"].get<std::string>());
      ++mapped;
      if (!t["quantize"].is_null()) REQUIRE(qwen3_should_quantize(*g) == t["quantize"].get<bool>());
    }
    INFO(repo);
    REQUIRE(mapped > 100);
  }
}
