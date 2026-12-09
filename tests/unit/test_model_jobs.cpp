// CatalogModel, ModelStatus, ModelJob: catalog parsing, what is
// installed per role, and the download / check / convert / install jobs with a fake downloader.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/fs/fake_filesystem.hpp"
#include "core/models/catalog.hpp"
#include "core/models/model_jobs.hpp"
#include "core/models/model_status.hpp"
#include "core/util/sha256.hpp"
#include "fake_downloader.hpp"
#include "test_support.hpp"

using namespace ulana;
using namespace ulana::models;
using json = nlohmann::json;

namespace {
std::string url(const std::string& repo, const std::string& path) { return "https://huggingface.co/" + repo + "/resolve/r1/" + path; }

json src(const std::string& repo, const std::string& path, const std::string& content, bool gated = false) {
  return {{"repo", repo}, {"revision", "r1"}, {"path", path}, {"bytes", content.size()}, {"sha256", sha256_hex(content)},
          {"gated", gated}};
}
json out(const std::string& path, const std::string& content) {
  return {{"path", path}, {"bytes", content.size()}, {"sha256", sha256_hex(content)}};
}

const std::string kVoice = "kokoro-model-bytes-0123456789";
const std::string kVoiceCfg = "{\"a\":1}";
const std::string kWeights = "pocket-weights-abcdefghijklmnopqrstuvwxyz";
const std::string kTokJson = "{\"model\":{}}";
const std::string kGraph = "converted-graph";
const std::string kWhisper = "whisper-small-bytes";

json catalog_json() {
  json kokoro = {{"id", "kokoro"}, {"role", "voice_design"}, {"kind", "download"}, {"display_name", "Kokoro-82M"},
                 {"licence", "apache-2.0-kokoro"}, {"recommended", true},
                 {"sources", {src("onnx-community/Kokoro", "onnx/model_quantized.onnx", kVoice),
                              src("onnx-community/Kokoro", "config.json", kVoiceCfg)}},
                 {"variants", {{"default", {{"default", true}, {"outputs", {out("kokoro/onnx/model_quantized.onnx", kVoice),
                                                                              out("kokoro/config.json", kVoiceCfg)}}}}}},
                 {"manifest", {{"file", "kokoro/manifest.json"}, {"entries", {{{"file", "config.json"}, {"bytes", 7}}}}}},
                 {"future_key", 1}};
  json pocket = {{"id", "pocket_tts:french"}, {"role", "voice_cloning"}, {"kind", "pocket_convert"},
                 {"display_name", "Pocket TTS (French)"}, {"language", "french"}, {"licence", "cc-by-4.0-kyutai"},
                 {"sources", {src("kyutai/pocket-tts", "languages/french/model.safetensors", kWeights, true),
                              src("kyutai/pocket-tts-without-voice-cloning", "languages/french/tokenizer.json", kTokJson)}},
                 {"variants", {{"fp32", {{"default", true}, {"outputs", {out("pocket_tts/french/flow_lm_main.onnx", kGraph)}}}},
                               {"int8", {{"adds_to", "fp32"}, {"outputs", {out("pocket_tts/french/flow_lm_main_int8.onnx", kGraph + "8")}}}}}},
                 {"manifest", {{"file", "pocket_tts/languages_manifest.json"}, {"key", "language"},
                               {"entries", {{{"language", "french"}, {"weights_sha256", "x"}}}}}}};
  json whisper = {{"id", "whisper_small"}, {"role", "speech_recognition"}, {"kind", "download"}, {"display_name", "Whisper small"},
                  {"setting_value", "small-q5_1"}, {"sources", {src("ggerganov/whisper.cpp", "ggml-small-q5_1.bin", kWhisper)}},
                  {"variants", {{"default", {{"default", true}, {"outputs", {out("whisper/ggml-small-q5_1.bin", kWhisper)}}}}}}};
  return {{"format", 1}, {"models", {kokoro, pocket, whisper}}};
}

// Writes the expected outputs (a fake converter); `wrong` writes other bytes.
struct FakeConverter final : IConverter {
  IFileSystem& fs;
  bool wrong = false;
  int calls = 0;
  std::vector<std::string> variants;
  explicit FakeConverter(IFileSystem& f) : fs(f) {}
  std::string convert(const CatalogModel& m, const std::vector<std::string>& v, const std::filesystem::path& src_dir,
                      const std::filesystem::path& out_dir, const CancelToken&, const std::function<void(double)>& progress) override {
    ++calls;
    variants = v;
    if (!fs.exists(src_dir / "languages/french/model.safetensors")) return "sources missing";
    for (const auto& o : m.outputs(v)) {
      const std::string content = wrong ? std::string("bad") : (o.path.find("int8") != std::string::npos ? kGraph + "8" : kGraph);
      (void)fs.create_directories((out_dir / path_from_utf8(o.path)).parent_path(), "test");
      (void)fs.write_atomic(out_dir / path_from_utf8(o.path), content, "test");
    }
    progress(1.0);
    return {};
  }
};

struct Rig {
  FakeFileSystem fs;
  FakeClock clock;
  test::FakeDownloader dl;
  Catalog catalog = Catalog::parse(catalog_json().dump()).value();
  FakeConverter conv{fs};
  std::vector<JobView> events;
  std::unique_ptr<ModelJobs> jobs;
  std::filesystem::path models = P("D:/r/models");

  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/r")}, true));
    fs.set_strict_parents(true);  // like Windows: no file in a missing folder
    REQUIRE(fs.create_directories(P("D:/r"), "test"));
    for (const auto& m : catalog.models())
      for (std::size_t i = 0; i < m.sources.size(); ++i) {
        const auto& s = m.sources[i];
        std::string content;
        if (s.path == "onnx/model_quantized.onnx") content = kVoice;
        else if (s.path == "config.json") content = kVoiceCfg;
        else if (s.path == "languages/french/model.safetensors") content = kWeights;
        else if (s.path == "languages/french/tokenizer.json") content = kTokJson;
        else content = kWhisper;
        dl.files[s.url()] = content;
      }
    make();
  }
  void make() {
    jobs = std::make_unique<ModelJobs>(ModelJobs::Deps{.fs = fs,
                                                       .downloader = dl,
                                                       .catalog = catalog,
                                                       .models_dir = models,
                                                       .clock = clock,
                                                       .run = [](std::function<void()> f) { f(); },
                                                       .post = [](std::function<void()> f) { f(); },
                                                       .on_event = [this](const JobView& v) { events.push_back(v); },
                                                       .converters = {{Kind::PocketConvert, &conv}}});
  }
  JobView last(const std::string& model) { return jobs->job_for(model).value(); }
  std::string start(const std::string& model, std::vector<std::string> variants = {}, bool token = false,
                    bool conversation = false) {
    JobRequest rq{model, std::move(variants), token ? std::optional<Secret>(Secret::typed("hf_test_token")) : std::nullopt};
    auto r = jobs->start(std::move(rq), conversation);
    return r ? *r : "ERROR: " + r.error();
  }
  std::vector<std::filesystem::path> leftovers() {
    std::vector<std::filesystem::path> out;
    for (const auto& f : fs.files())
      if (to_utf8(f).find(".downloads") != std::string::npos) out.push_back(f);
    return out;
  }
};
}  // namespace

TEST_CASE("catalog: roles, kinds, sources, variants, outputs; bad entries refused") {
  const auto c = Catalog::parse(catalog_json().dump()).value();
  REQUIRE(c.models().size() == 3);
  const auto* k = c.find("kokoro");
  REQUIRE(k->role == Role::VoiceDesign);
  REQUIRE(k->kind == Kind::Download);
  REQUIRE(k->recommended);
  REQUIRE(k->sources[0].url() == "https://huggingface.co/onnx-community/Kokoro/resolve/r1/onnx/model_quantized.onnx");
  const auto* p = c.find("pocket_tts:french");
  REQUIRE(p->kind == Kind::PocketConvert);
  REQUIRE(p->sources[0].gated);
  REQUIRE(p->outputs({}).size() == 1);         // fp32 only
  REQUIRE(p->outputs({"int8"}).size() == 2);   // int8 adds to fp32
  REQUIRE(c.with_role(Role::SpeechRecognition).size() == 1);
  REQUIRE(c.find("whisper_small")->setting_value == "small-q5_1");

  auto bad = catalog_json();
  bad["models"][0]["sources"][0].erase("sha256");
  REQUIRE_FALSE(Catalog::parse(bad.dump()));
  bad = catalog_json();
  bad["models"][0]["role"] = "dancing";
  REQUIRE_FALSE(Catalog::parse(bad.dump()));
  REQUIRE_FALSE(Catalog::parse("not json"));
}

TEST_CASE("the shipped catalog parses: 13 models, every source and output with a SHA-256") {
  std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "model_recipes" / "catalog.json", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  auto c = Catalog::parse(ss.str());
  INFO((c ? std::string() : c.error()));
  REQUIRE(c);
  REQUIRE(c->models().size() == 13);
  REQUIRE(c->find("kokoro")->recommended);
  REQUIRE(c->find("pocket_tts:english")->recommended);
  REQUIRE_FALSE(c->find("qwen3_base_0_6b")->recommended);
  for (const auto& m : c->models())
    for (const auto& s : m.sources) {
      INFO(m.id << " " << s.path);
      REQUIRE(s.gated == (s.repo == "kyutai/pocket-tts"));
    }
}

TEST_CASE("model status per role: missing, installed, declined; the Qwen3 tokenizer rule") {
  Rig r;
  auto st = model_status(r.fs, r.models, r.catalog, false, true);
  REQUIRE(st.size() == 3);
  REQUIRE(st[0].role == Role::VoiceDesign);
  REQUIRE(st[0].missing);
  REQUIRE(st[2].declined);
  r.fs.seed(r.models / "kokoro/onnx/model_quantized.onnx", kVoice);
  r.fs.seed(r.models / "kokoro/config.json", "{}");  // wrong size: not installed
  REQUIRE(model_status(r.fs, r.models, r.catalog, false, false)[0].missing);
  r.fs.seed(r.models / "kokoro/config.json", kVoiceCfg);
  st = model_status(r.fs, r.models, r.catalog, false, false);
  REQUIRE_FALSE(st[0].missing);
  REQUIRE(st[0].installed == std::vector<std::string>{"kokoro"});
  REQUIRE(st[1].missing);
}

TEST_CASE("download job: sources checked, installed into models/, manifest written, nothing left behind") {
  Rig r;
  const std::string id = r.start("kokoro");
  REQUIRE(id.rfind("kokoro-", 0) == 0);
  const auto v = r.last("kokoro");
  INFO(v.message);
  REQUIRE(v.state == JobState::Ready);
  REQUIRE(r.fs.read_text(r.models / "kokoro/onnx/model_quantized.onnx").value() == kVoice);
  REQUIRE(r.fs.read_text(r.models / "kokoro/config.json").value() == kVoiceCfg);
  REQUIRE(json::parse(r.fs.read_text(r.models / "kokoro/manifest.json").value())[0]["file"] == "config.json");
  REQUIRE(r.leftovers().empty());
  REQUIRE(installed(r.fs, r.models, *r.catalog.find("kokoro")));
  REQUIRE(std::any_of(r.events.begin(), r.events.end(), [](const JobView& e) { return e.state == JobState::Downloading; }));
  REQUIRE_FALSE(r.jobs->busy());
}

TEST_CASE("a cut download resumes from where it stopped; a server ignoring Range starts again") {
  Rig r;
  const auto u = r.catalog.find("kokoro")->sources[0].url();
  r.dl.cut_after[u] = 8;
  r.start("kokoro");
  auto v = r.last("kokoro");
  REQUIRE(v.state == JobState::Failed);
  REQUIRE(v.error == JobError::Network);
  REQUIRE(v.resumable);
  REQUIRE(r.jobs->resume(v.id, std::nullopt, false));
  REQUIRE(r.last("kokoro").state == JobState::Ready);
  REQUIRE(std::find(r.dl.requests.begin(), r.dl.requests.end(), u + " from 8") != r.dl.requests.end());

  Rig r2;
  r2.dl.cut_after[u] = 8;
  r2.dl.ignore_range = true;
  r2.start("kokoro");
  REQUIRE(r2.jobs->resume(r2.last("kokoro").id, std::nullopt, false));
  REQUIRE(r2.last("kokoro").state == JobState::Ready);
  REQUIRE(r2.fs.read_text(r2.models / "kokoro/onnx/model_quantized.onnx").value() == kVoice);
}

TEST_CASE("checked files are not downloaded again after a restart (job.json)") {
  Rig r;
  const auto& k = *r.catalog.find("kokoro");
  r.dl.fails[k.sources[0].url()] = {DownloadError::Network};  // config.json (smaller) first, then the model fails
  r.start("kokoro");
  REQUIRE(r.last("kokoro").state == JobState::Failed);
  const std::size_t before = r.dl.requests.size();
  // ULANA starts again: the job is offered for resume, never started on its own.
  r.make();
  r.jobs->load_pending();
  auto v = r.jobs->jobs().at(0);
  REQUIRE(v.state == JobState::Cancelled);
  REQUIRE(v.resumable);
  REQUIRE(r.dl.requests.size() == before);
  REQUIRE(r.jobs->resume(v.id, std::nullopt, false));
  REQUIRE(r.last("kokoro").state == JobState::Ready);
  // Only the model file was fetched again, not config.json.
  for (std::size_t i = before; i < r.dl.requests.size(); ++i) REQUIRE(r.dl.requests[i].find("config.json") == std::string::npos);
}

TEST_CASE("a wrong file is downloaded again once; twice wrong = checksum failure") {
  Rig r;
  const auto u = r.catalog.find("whisper_small")->sources[0].url();
  r.dl.wrong_once[u] = "garbage";
  r.start("whisper_small");
  REQUIRE(r.last("whisper_small").state == JobState::Ready);

  Rig r2;
  r2.dl.files[u] = "always wrong";
  r2.start("whisper_small");
  REQUIRE(r2.last("whisper_small").state == JobState::Failed);
  REQUIRE(r2.last("whisper_small").error == JobError::Checksum);
  REQUIRE_FALSE(r2.fs.exists(r2.models / "whisper/ggml-small-q5_1.bin"));
}

TEST_CASE("401 / 403 / 404 / disk full give their own message; the token goes only to gated files, never to job.json") {
  Rig r;
  const auto& p = *r.catalog.find("pocket_tts:french");
  r.dl.fails[p.sources[0].url()] = {DownloadError::Unauthorized};
  r.start("pocket_tts:french", {}, true);
  auto v = r.last("pocket_tts:french");
  REQUIRE(v.error == JobError::TokenInvalid);
  REQUIRE(v.message.find("token") != std::string::npos);
  REQUIRE(r.dl.requests.size() == 1);  // the gated file comes first: refused before anything else
  for (const auto& f : r.fs.files())
    if (f.filename() == "job.json") REQUIRE(r.fs.read_text(f).value().find("hf_test_token") == std::string::npos);

  r.dl.fails[p.sources[0].url()] = {DownloadError::Forbidden};
  REQUIRE(r.jobs->resume(v.id, Secret::typed("hf_test_token"), false));
  REQUIRE(r.last("pocket_tts:french").error == JobError::TermsNotAccepted);
  REQUIRE(r.last("pocket_tts:french").message.find("accept") != std::string::npos);

  REQUIRE(r.jobs->resume(v.id, Secret::typed("hf_test_token"), false));
  REQUIRE(r.last("pocket_tts:french").state == JobState::Ready);
  // Token sent with the gated file only.
  for (std::size_t i = 0; i < r.dl.requests.size(); ++i)
    REQUIRE(r.dl.with_token[i] == (r.dl.requests[i].find("kyutai/pocket-tts/") != std::string::npos));

  Rig r3;
  r3.dl.files.erase(r3.catalog.find("whisper_small")->sources[0].url());
  r3.start("whisper_small");
  REQUIRE(r3.last("whisper_small").error == JobError::NotFound);

  Rig r4;
  r4.fs.set_free_space(10);
  REQUIRE(r4.start("kokoro").rfind("ERROR: Not enough free disk space", 0) == 0);
}

TEST_CASE("conversion: the converter's outputs are checked, then the model folder is installed whole") {
  Rig r;
  r.start("pocket_tts:french", {"int8"}, true);
  auto v = r.last("pocket_tts:french");
  INFO(v.message);
  REQUIRE(v.state == JobState::Ready);
  REQUIRE(r.conv.calls == 1);
  REQUIRE(r.conv.variants == std::vector<std::string>{"int8"});
  REQUIRE(r.fs.read_text(r.models / "pocket_tts/french/flow_lm_main.onnx").value() == kGraph);
  REQUIRE(r.fs.read_text(r.models / "pocket_tts/french/flow_lm_main_int8.onnx").value() == kGraph + "8");
  const auto manifest = json::parse(r.fs.read_text(r.models / "pocket_tts/languages_manifest.json").value());
  REQUIRE(manifest[0]["language"] == "french");
  REQUIRE(r.leftovers().empty());

  Rig r2;
  r2.conv.wrong = true;
  r2.start("pocket_tts:french", {}, true);
  REQUIRE(r2.last("pocket_tts:french").error == JobError::OutputMismatch);
  REQUIRE_FALSE(r2.fs.exists(r2.models / "pocket_tts/french"));  // nothing half installed
}

TEST_CASE("conversions are refused during a conversation; downloads are not; converting() is reported") {
  Rig r;
  REQUIRE(r.start("pocket_tts:french", {}, true, /*conversation=*/true).find("End the conversation first") != std::string::npos);
  REQUIRE(r.start("whisper_small", {}, false, /*conversation=*/true).rfind("whisper_small-", 0) == 0);
  REQUIRE_FALSE(r.jobs->converting());
  // A job that waits (run deferred) counts as converting.
  std::vector<std::function<void()>> later;
  ModelJobs held(ModelJobs::Deps{.fs = r.fs, .downloader = r.dl, .catalog = r.catalog, .models_dir = r.models, .clock = r.clock,
                                 .run = [&](std::function<void()> f) { later.push_back(std::move(f)); },
                                 .post = [](std::function<void()> f) { f(); },
                                 .on_event = nullptr,
                                 .converters = {{Kind::PocketConvert, &r.conv}}});
  REQUIRE(held.start({"pocket_tts:french", {}, Secret::typed("t")}, false));
  REQUIRE(held.converting());
  REQUIRE(held.busy());
  REQUIRE_FALSE(held.start({"pocket_tts:french", {}, Secret::typed("t")}, false));  // already being prepared
  for (auto& f : later) f();
  REQUIRE_FALSE(held.converting());
}

TEST_CASE("cancel keeps the downloaded part for a resume") {
  Rig r;
  const auto u = r.catalog.find("kokoro")->sources[0].url();
  r.dl.during = [&] { r.jobs->cancel(r.jobs->jobs().at(0).id); };
  r.start("kokoro");
  auto v = r.last("kokoro");
  REQUIRE(v.state == JobState::Cancelled);
  REQUIRE(v.resumable);
  REQUIRE_FALSE(r.leftovers().empty());
  REQUIRE(r.jobs->resume(v.id, std::nullopt, false));
  REQUIRE(r.last("kokoro").state == JobState::Ready);
  (void)u;
}

TEST_CASE("a read-only folder refuses to start") {
  Rig r;
  r.fs.make_read_only(P("D:/r"));
  r.fs.set_write_policy(WritePolicy({P("D:/other")}, true));
  REQUIRE(r.start("kokoro").find("cannot be written") != std::string::npos);
}
