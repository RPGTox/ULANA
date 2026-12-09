// Conversion numerics against vectors made by the Python tools
// the reference files came from (numpy float16, ONNX Runtime quantize_dynamic, gguf-py Q8_0), the safetensors reader, and the
// Pocket TTS template filler on a synthetic graph.
#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/fs/fake_filesystem.hpp"
#include "core/models/numerics.hpp"
#include "core/models/pocket_template.hpp"
#include "core/models/safetensors.hpp"
#include "test_support.hpp"

using namespace ulana;
using namespace ulana::models;
using json = nlohmann::json;

namespace {
json vectors() {
  std::ifstream in(std::filesystem::path(ULANA_TEST_DATA_DIR) / "models" / "numerics_vectors.json", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return json::parse(ss.str());
}
std::vector<float> inputs(const json& v) {
  std::vector<float> x;
  for (const auto& b : v["input_bits"]) x.push_back(std::bit_cast<float>(b.get<std::uint32_t>()));
  return x;
}

// A safetensors file: header JSON + data.
std::string safetensors(const std::vector<std::tuple<std::string, std::string, std::vector<int>, std::string>>& tensors) {
  json h = json::object();
  std::string data;
  for (const auto& [name, dtype, shape, bytes] : tensors) {
    h[name] = {{"dtype", dtype}, {"shape", shape}, {"data_offsets", {data.size(), data.size() + bytes.size()}}};
    data += bytes;
  }
  h["__metadata__"] = {{"format", "pt"}};
  const std::string head = h.dump();
  std::string out(8, '\0');
  for (int i = 0; i < 8; ++i) out[static_cast<std::size_t>(i)] = static_cast<char>((head.size() >> (8 * i)) & 0xFF);
  return out + head + data;
}
std::string f32_bytes(const std::vector<float>& v) { return std::string(reinterpret_cast<const char*>(v.data()), v.size() * 4); }
std::string bf16_bytes(const std::vector<float>& v) {
  std::string s;
  for (float f : v) {
    const auto u = static_cast<std::uint16_t>(std::bit_cast<std::uint32_t>(f) >> 16);
    s += static_cast<char>(u & 0xFF);
    s += static_cast<char>(u >> 8);
  }
  return s;
}
}  // namespace

TEST_CASE("float16 conversion equals numpy astype(float16), round to nearest even, subnormals, overflow") {
  const auto v = vectors();
  const auto x = inputs(v);
  for (std::size_t i = 0; i < x.size(); ++i) {
    INFO(i << ": " << x[i]);
    REQUIRE(f32_to_f16(x[i]) == v["f16_bits"][i].get<std::uint16_t>());
  }
  REQUIRE(f16_to_f32(0x3C00) == 1.0f);
  REQUIRE(f16_to_f32(0x0001) == std::ldexp(1.0f, -24));
  REQUIRE(std::isinf(f16_to_f32(0x7C00)));
  REQUIRE(bf16_to_f32(0x3F80) == 1.0f);
}

TEST_CASE("int8 quantization equals ONNX Runtime quantize_dynamic (scale and values)") {
  const auto v = vectors();
  const auto x = inputs(v);
  const std::span<const float> w(x.data(), 96);
  const float scale = ort_int8_scale(w);
  REQUIRE(std::bit_cast<std::uint32_t>(scale) == v["ort_scale_bits"].get<std::uint32_t>());
  std::vector<std::int8_t> q(96);
  ort_int8_quantize(w, scale, q);
  for (std::size_t i = 0; i < q.size(); ++i) {
    INFO(i);
    REQUIRE(q[i] == v["ort_q"][i].get<int>());
  }
  std::vector<float> zeros(8, 0.0f);
  REQUIRE(ort_int8_scale(zeros) == 1.0f);  // ORT: a zero range uses scale 1
}

TEST_CASE("Q8_0 equals gguf-py's quantize (d as float16, x * (1/d), round half away from zero)") {
  const auto v = vectors();
  const auto x = inputs(v);
  const auto n = v["q8_0_input_count"].get<std::size_t>();
  const auto q = quantize_q8_0(std::span<const float>(x.data(), n));
  REQUIRE(q.size() == v["q8_0_bytes"].size());
  for (std::size_t i = 0; i < q.size(); ++i) {
    INFO(i);
    REQUIRE(q[i] == v["q8_0_bytes"][i].get<int>());
  }
  std::vector<float> zero(32, 0.0f);
  const auto qz = quantize_q8_0(zero);
  REQUIRE(std::all_of(qz.begin(), qz.end(), [](std::uint8_t b) { return b == 0; }));
}

TEST_CASE("transpose of a row-major matrix") {
  const std::vector<float> a{1, 2, 3, 4, 5, 6};  // 2 x 3
  REQUIRE(transpose2d(a, 2, 3) == std::vector<float>{1, 4, 2, 5, 3, 6});
}

TEST_CASE("safetensors: header, names in sorted order, F32 / BF16 / F16 read as float; bad files refused") {
  FakeFileSystem fs;
  const std::vector<float> a{1.5f, -2.0f, 0.25f, 8.0f};
  std::string f16;
  for (float f : a) {
    const auto h = f32_to_f16(f);
    f16 += static_cast<char>(h & 0xFF);
    f16 += static_cast<char>(h >> 8);
  }
  fs.seed(P("D:/r/w.safetensors"), safetensors({{"z.weight", "F32", {2, 2}, f32_bytes(a)},
                                                {"a.bias", "BF16", {4}, bf16_bytes(a)},
                                                {"m.half", "F16", {4}, f16}}));
  auto f = SafetensorsFile::open(fs, P("D:/r/w.safetensors"));
  REQUIRE(f);
  REQUIRE(f->names() == std::vector<std::string>{"a.bias", "m.half", "z.weight"});
  REQUIRE(f->info("z.weight")->shape == std::vector<std::uint64_t>{2, 2});
  REQUIRE(f->read_f32("z.weight").value() == a);
  REQUIRE(f->read_f32("a.bias").value() == a);
  REQUIRE(f->read_f32("m.half").value() == a);
  REQUIRE_FALSE(f->read_f32("nope"));
  fs.seed(P("D:/r/bad.safetensors"), std::string("\x05\0\0\0\0\0\0\0{bad}", 13));
  REQUIRE_FALSE(SafetensorsFile::open(fs, P("D:/r/bad.safetensors")));
  fs.seed(P("D:/r/short.safetensors"), "abc");
  REQUIRE_FALSE(SafetensorsFile::open(fs, P("D:/r/short.safetensors")));
}

TEST_CASE("template filling rebuilds a synthetic graph byte for byte (copy, transpose, int8, int8 scale)") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  const std::vector<float> w{0.1f, -0.2f, 0.3f, -0.4f, 0.5f, -0.6f};  // 2 x 3
  const std::vector<float> b{1.0f, 2.0f, 3.0f};
  fs.seed(P("D:/r/src/model.safetensors"), safetensors({{"layer.weight", "BF16", {2, 3}, bf16_bytes(w)},
                                                        {"layer.bias", "F32", {3}, f32_bytes(b)}}));
  auto st = SafetensorsFile::open(fs, P("D:/r/src/model.safetensors")).value();
  const auto wf = st.read_f32("layer.weight").value();  // bf16-rounded
  // Expected graph: "HEAD" bias(f32 copy) "MID" weight^T(f32) "Q" int8(weight^T) "S" scale "TAIL".
  const auto wt = transpose2d(wf, 2, 3);
  const float scale = ort_int8_scale(wt);
  std::vector<std::int8_t> q(6);
  ort_int8_quantize(wt, scale, q);
  const std::string q_bytes(reinterpret_cast<const char*>(q.data()), 6);
  const std::string scale_bytes(reinterpret_cast<const char*>(&scale), 4);
  const std::vector<std::string> parts{"HEAD", f32_bytes(b), "MID", f32_bytes(wt), "Q", q_bytes, "S", scale_bytes, "TAIL"};
  std::string expected, tpl;
  json holes = json::array();
  const char* names[] = {"bias", "weight_t", "weight_q", "weight_scale"};
  const char* types[] = {"f32", "f32", "int8", "int8_scale"};
  const char* tensors[] = {"layer.bias", "layer.weight", "layer.weight", "layer.weight"};
  const char* transforms[] = {"copy", "transpose", "transpose", "transpose"};
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (i % 2 == 1) {
      const std::size_t k = i / 2;
      holes.push_back({{"name", names[k]}, {"out_offset", expected.size()}, {"length", parts[i].size()},
                       {"tensor", tensors[k]}, {"transform", transforms[k]}, {"out_type", types[k]}});
    } else {
      tpl += parts[i];
    }
    expected += parts[i];
  }
  json map = {{"format", 1}, {"graph", "g"}, {"output_bytes", expected.size()}, {"holes", holes}};
  auto t = PocketTemplate::parse(map.dump()).value();
  REQUIRE(fill_pocket_template(fs, st, tpl, t, P("D:/r/out/g.onnx"), CancelToken::none()).empty());
  REQUIRE(fs.read_bytes(P("D:/r/out/g.onnx")).value() == expected);
  // Refusals: overlapping holes, a template that does not match its map.
  json bad = map;
  bad["holes"][1]["out_offset"] = 2;
  REQUIRE_FALSE(PocketTemplate::parse(bad.dump()));
  REQUIRE_FALSE(fill_pocket_template(fs, st, tpl + "x", t, P("D:/r/out/g.onnx"), CancelToken::none()).empty());
  CancelToken c;
  c.cancel();
  REQUIRE(fill_pocket_template(fs, st, tpl, t, P("D:/r/out/g.onnx"), c) == "cancelled");
}
