// The real conversions, from the official source files,
// give files byte-identical to the reference models (SHA-256 of model_recipes/catalog.json). Skipped unless
// ULANA_POCKET_WEIGHTS (<language>/model.safetensors...) and ULANA_QWEN3_HF (<org>--<name>/...) name their folders.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>

#include "core/models/catalog.hpp"
#include "core/models/pocket_converter.hpp"
#include "core/models/qwen3_gguf_convert.hpp"
#include "core/clock.hpp"
#include "core/models/model_jobs.hpp"
#include "core/util/sha256.hpp"
#include "engines/curl_downloader.hpp"
#include "std_filesystem.hpp"

using namespace ulana;
using namespace ulana::models;

namespace {
std::string file_sha256(IFileSystem& fs, const std::filesystem::path& p) {
  auto h = fs.open_read(p);
  if (!h) return "missing";
  Sha256 s;
  for (std::uint64_t at = 0; at < (*h)->size(); at += 16u << 20) s.update((*h)->read_at(at, 16u << 20).value());
  const auto d = s.finish();
  return to_hex(d.data(), d.size());
}

std::filesystem::path temp_dir(const char* name) {
  auto d = std::filesystem::path(ULANA_ENGINE_TEST_BIN_DIR) / "conversion_tmp" / name;
  std::filesystem::remove_all(d);
  std::filesystem::create_directories(d);
  return d;
}
}  // namespace

TEST_CASE("Pocket TTS conversion of real weights is byte-identical to the reference models (fp32 and int8)", "[pocket_convert]") {
  const char* dev_env = std::getenv("ULANA_POCKET_WEIGHTS");
  if (!dev_env) SKIP("set ULANA_POCKET_WEIGHTS to the folder of the official Pocket TTS weights");
  const std::filesystem::path dev = dev_env;
  const char* langs_env = std::getenv("ULANA_POCKET_LANGS");  // e.g. "english,french" (default: english)
  std::string langs = langs_env ? langs_env : "english";
  if (!std::filesystem::exists(dev / "english" / "model.safetensors")) SKIP("no Pocket TTS weights in ULANA_POCKET_WEIGHTS");
  test::StdFileSystem fs;
  fs.set_write_policy(WritePolicy({std::filesystem::path(ULANA_ENGINE_TEST_BIN_DIR)}, true));
  const std::filesystem::path root = ULANA_SOURCE_DIR;
  auto catalog = Catalog::load(fs, root / "model_recipes" / "catalog.json");
  REQUIRE(catalog);
  PocketConverter conv(fs, root / "model_recipes");
  std::size_t start = 0;
  while (start < langs.size()) {
    const std::size_t comma = langs.find(',', start);
    const std::string lang = langs.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    start = comma == std::string::npos ? langs.size() : comma + 1;
    const CatalogModel* m = catalog->find("pocket_tts:" + lang);
    REQUIRE(m);
    const auto src = temp_dir(("src_" + lang).c_str());
    const auto out = temp_dir(("out_" + lang).c_str());
    for (const auto& s : m->sources) {
      const auto dest = src / s.path;
      std::filesystem::create_directories(dest.parent_path());
      std::filesystem::copy_file(dev / lang / std::filesystem::path(s.path).filename(), dest);
    }
    const auto t0 = std::chrono::steady_clock::now();
    const std::string err = conv.convert(*m, {"int8"}, src, out, CancelToken::none(), nullptr);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    INFO(lang << ": " << err);
    REQUIRE(err.empty());
    UNSCOPED_INFO(lang << " converted in " << secs << " s");
    for (const auto& o : m->outputs({"int8"})) {
      INFO(o.path);
      REQUIRE(file_sha256(fs, out / o.path) == o.sha256);
    }
    WARN("Pocket TTS " << lang << ": fp32 + int8 converted in " << secs << " s, byte-identical to the reference");
    std::filesystem::remove_all(src);
    std::filesystem::remove_all(out);
  }
}

TEST_CASE("Qwen3-TTS conversion of the official weights is byte-identical to the reference GGUF files", "[qwen3_convert]") {
  const char* hf_env = std::getenv("ULANA_QWEN3_HF");
  if (!hf_env) SKIP("set ULANA_QWEN3_HF to the folder of the official Qwen3-TTS models");
  const std::filesystem::path hf = hf_env;
  if (!std::filesystem::exists(hf / "Qwen--Qwen3-TTS-Tokenizer-12Hz" / "model.safetensors")) SKIP("no Qwen3-TTS models in ULANA_QWEN3_HF");
  test::StdFileSystem fs;
  fs.set_write_policy(WritePolicy({std::filesystem::path(ULANA_ENGINE_TEST_BIN_DIR)}, true));
  const std::filesystem::path root = ULANA_SOURCE_DIR;
  auto catalog = Catalog::load(fs, root / "model_recipes" / "catalog.json");
  REQUIRE(catalog);
  Qwen3Converter conv(fs);
  const char* which_env = std::getenv("ULANA_QWEN3_MODELS");  // default: the tokenizer and Base 0.6B
  std::string which = which_env ? which_env : "qwen3_tokenizer,qwen3_base_0_6b";
  std::size_t start = 0;
  while (start < which.size()) {
    const std::size_t comma = which.find(',', start);
    const std::string id = which.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    start = comma == std::string::npos ? which.size() : comma + 1;
    const CatalogModel* m = catalog->find(id);
    REQUIRE(m);
    const auto src = hf / (m->sources[0].repo.substr(0, m->sources[0].repo.find('/')) + "--" +
                           m->sources[0].repo.substr(m->sources[0].repo.find('/') + 1));
    const auto out = temp_dir(("out_" + id).c_str());
    const auto t0 = std::chrono::steady_clock::now();
    const std::string err = conv.convert(*m, {}, src, out, CancelToken::none(), nullptr);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    INFO(id << ": " << err);
    REQUIRE(err.empty());
    for (const auto& o : m->outputs({})) {
      INFO(o.path);
      CHECK(file_sha256(fs, out / o.path) == o.sha256);
    }
    WARN(id << " converted in " << secs << " s");
    std::filesystem::remove_all(out);
  }
}

TEST_CASE("a real job downloads a public model from Hugging Face, checks and installs it", "[network]") {
  if (!std::getenv("ULANA_NETWORK_TESTS")) SKIP("set ULANA_NETWORK_TESTS=1 to download from huggingface.co");
  test::StdFileSystem fs;
  const auto root = temp_dir("network_job");
  fs.set_write_policy(WritePolicy({root}, true));
  const std::filesystem::path repo = ULANA_SOURCE_DIR;
  test::StdFileSystem ro;
  auto catalog = Catalog::load(ro, repo / "model_recipes" / "catalog.json");
  REQUIRE(catalog);
  engines::CurlDownloader dl;
  FakeClock clock;
  std::vector<JobView> events;
  ModelJobs jobs(ModelJobs::Deps{.fs = fs, .downloader = dl, .catalog = *catalog, .models_dir = root / "models", .clock = clock,
                                 .run = [](std::function<void()> f) { f(); }, .post = [](std::function<void()> f) { f(); },
                                 .on_event = [&](const JobView& v) { events.push_back(v); }, .converters = {}});
  const auto t0 = std::chrono::steady_clock::now();
  auto id = jobs.start({"whisper_base", {}, std::nullopt}, false);
  REQUIRE(id);
  const auto v = jobs.job_for("whisper_base").value();
  INFO(v.message);
  REQUIRE(v.state == JobState::Ready);
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  REQUIRE(file_sha256(fs, root / "models/whisper/ggml-base-q5_1.bin") == catalog->find("whisper_base")->sources[0].sha256);
  REQUIRE(fs.exists(root / "models/whisper/manifest.json"));
  WARN("whisper_base downloaded and installed in " << secs << " s");
  std::filesystem::remove_all(root);
}
