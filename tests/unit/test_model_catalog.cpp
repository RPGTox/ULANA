// ModelCatalog.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/fs/fake_filesystem.hpp"
#include "core/tts/model_catalog.hpp"
#include "core/util/sha256.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
void seed_pocket(FakeFileSystem& fs, const char* lang) {
  for (const char* f : {"flow_lm_flow_int8.onnx", "flow_lm_main_int8.onnx", "mimi_decoder_int8.onnx", "mimi_encoder.onnx",
                        "text_conditioner.onnx", "tokenizer.model", "language.tsv"}) {
    fs.seed(P("D:/r/models/pocket_tts/") / lang / f, "x");
  }
}
}  // namespace

TEST_CASE("PocketTTS.cpp language folders: present or missing files named") {
  FakeFileSystem fs;
  seed_pocket(fs, "english");
  fs.seed(P("D:/r/models/pocket_tts/french/tokenizer.model"), "x");
  ModelCatalog cat(fs, P("D:/r/models"));
  REQUIRE(cat.pocket("english", "int8").ok);
  REQUIRE_FALSE(cat.pocket("english").ok);  // fp32 (default) files not seeded
  for (const char* f : {"flow_lm_flow.onnx", "flow_lm_main.onnx", "mimi_decoder.onnx"})
    fs.seed(P("D:/r/models/pocket_tts/english/") / f, "x");
  REQUIRE(cat.pocket("english").ok);
  auto fr = cat.pocket("french");
  REQUIRE_FALSE(fr.ok);
  REQUIRE(fr.missing.size() == 6);
  REQUIRE_FALSE(cat.pocket("dutch").ok);
}

TEST_CASE("manifest sizes are checked (bytes or MB)") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/models/whisper/ggml-small-q5_1.bin"), std::string(1000, 'x'));
  fs.seed(P("D:/r/models/whisper/manifest.json"),
          "\xEF\xBB\xBF[{\"file\": \"ggml-small-q5_1.bin\", \"bytes\": 1000, \"sha256\": \"ab\"},"
          " {\"file\": \"ggml-base-q5_1.bin\", \"bytes\": 5}]");
  fs.seed(P("D:/r/models/whisper/ggml-base-q5_1.bin"), "1234");
  ModelCatalog cat(fs, P("D:/r/models"));
  REQUIRE(cat.whisper("small-q5_1").ok);
  auto base = cat.whisper("base-q5_1");
  REQUIRE_FALSE(base.ok);
  REQUIRE(base.bad_size == std::vector<std::string>{"ggml-base-q5_1.bin"});

  fs.seed(P("D:/r/models/qwen3_tts/qwen3-tts-base-0.6b-q8_0.gguf"), std::string(2 * 1024 * 1024, 'x'));
  fs.seed(P("D:/r/models/qwen3_tts/qwen3-tts-tokenizer-f16.gguf"), "x");
  fs.seed(P("D:/r/models/qwen3_tts/manifest.json"),
          R"([{"file": "qwen3-tts-base-0.6b-q8_0.gguf", "mb": 2.0, "sha256": "ABCDEF0123456789FF"}])");
  REQUIRE(cat.qwen3_speaking().ok);
  REQUIRE_FALSE(cat.qwen3_design().ok);
  REQUIRE(cat.qwen3_model_id() == "qwen3-base-0.6b-q8_0-abcdef012345");
}

TEST_CASE("Kokoro needs its quantized model and preset voices") {
  FakeFileSystem fs;
  ModelCatalog cat(fs, P("D:/r/models"));
  REQUIRE_FALSE(cat.kokoro().ok);
  fs.seed(P("D:/r/models/kokoro/onnx/model_quantized.onnx"), "x");
  fs.seed(P("D:/r/models/kokoro/config.json"), "{}");
  fs.seed(P("D:/r/models/kokoro/tokenizer.json"), "{}");
  fs.seed(P("D:/r/models/kokoro/voices/af_bella.bin"), "x");
  REQUIRE(cat.kokoro().ok);
}

TEST_CASE("PocketTTS.cpp model id includes the weights hash prefix") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/models/pocket_tts/languages_manifest.json"),
          R"([{"language": "french", "weights_sha256": "dd5fe98f5577ecfd56db9af8", "pocket_tts": "v3.3.0"}])");
  ModelCatalog cat(fs, P("D:/r/models"));
  REQUIRE(cat.pocket_model_id("french") == "french-dd5fe98f5577");
  REQUIRE(cat.pocket_model_id("dutch") == "dutch");
}

TEST_CASE("verify hashes the files listed in the manifests") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/models/whisper/a.bin"), "abc");
  fs.seed(P("D:/r/models/whisper/b.bin"), "tampered");
  fs.seed(P("D:/r/models/whisper/manifest.json"),
          "[{\"file\": \"a.bin\", \"sha256\": \"" + sha256_hex("abc") + "\"}, {\"file\": \"b.bin\", \"sha256\": \"" +
              sha256_hex("original") + "\"}]");
  ModelCatalog cat(fs, P("D:/r/models"));
  int last_done = 0, last_total = 0;
  auto bad = cat.verify([&](int d, int t) { last_done = d; last_total = t; }, CancelToken{});
  REQUIRE(bad == std::vector<std::string>{"whisper/b.bin"});
  REQUIRE(last_done == 2);
  REQUIRE(last_total == 2);
}
