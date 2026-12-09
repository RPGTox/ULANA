// SttService with FakeStt.
#include <catch2/catch_test_macros.hpp>

#include <mutex>

#include "core/fs/fake_filesystem.hpp"
#include "core/platform/fakes.hpp"
#include "core/stt/fake_stt.hpp"
#include "core/stt/stt_service.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
struct Rig {
  FakeFileSystem fs;
  FakeThreadControl threads;
  std::mutex mu;
  std::vector<UiTask> posted;
  FakeStt* stt = nullptr;
  int created = 0;
  std::unique_ptr<SttService> svc;
  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/r")}, true));
    svc = std::make_unique<SttService>(SttService::Deps{
        fs,
        [this](UiTask t) {
          std::lock_guard lock(mu);
          posted.push_back(std::move(t));
        },
        [this]() -> std::unique_ptr<IStt> {
          ++created;
          auto s = std::make_unique<FakeStt>();
          stt = s.get();
          return s;
        },
        &threads, P("D:/r/user/temp/mic"), nullptr, [] { return std::string("20261120-101500-000"); }});
  }
  void pump() {
    for (int i = 0; i < 10; ++i) {
      svc->wait_idle();
      std::vector<UiTask> b;
      {
        std::lock_guard lock(mu);
        b.swap(posted);
      }
      if (b.empty()) return;
      for (auto& t : b) t.run();
    }
  }
  SttOptions options(const char* model = "small", const char* lang = "fr", bool translate = false) {
    SttOptions o;
    o.model = P("D:/r/models/whisper/ggml-") / (std::string(model) + "-q5_1.bin");
    o.language = lang;
    o.translate = translate;
    return o;
  }
  RecognitionResult hear(double seconds, bool save = false, double speech_s = 2.0) {
    AudioBuffer a;
    a.sample_rate = 16000;
    a.samples.assign(static_cast<std::size_t>(seconds * 16000), 0.1f);
    std::optional<RecognitionResult> r;
    svc->recognize(a, speech_s, save, [&](RecognitionResult x) { r = std::move(x); });
    pump();
    REQUIRE(r);
    return *r;
  }
};
}  // namespace

TEST_CASE("the model loads once on the worker at lower priority; language changes do not reload it") {
  Rig r;
  r.svc->configure(r.options("small", "fr", false));
  r.pump();
  REQUIRE(r.svc->loaded());
  REQUIRE(r.created == 1);
  REQUIRE(r.threads.lowered == 1);
  REQUIRE(r.stt->last_options.language == "fr");
  r.svc->configure(r.options("small", "en", true));
  r.pump();
  REQUIRE(r.created == 1);
  REQUIRE(r.stt->last_options.language == "en");
  REQUIRE(r.stt->last_options.translate);
  r.svc->configure(r.options("base", "en"));
  r.pump();
  REQUIRE(r.created == 2);  // another model file
}

TEST_CASE("changing the graphics card or thread setting reloads the model") {
  Rig r;
  r.svc->configure(r.options("small", "fr"));
  r.pump();
  REQUIRE(r.created == 1);
  auto o = r.options("small", "fr");
  o.use_gpu = true;
  r.svc->configure(o);
  r.pump();
  REQUIRE(r.created == 2);
  REQUIRE(r.stt->last_options.use_gpu);
  o.threads = 8;
  r.svc->configure(o);
  r.pump();
  REQUIRE(r.created == 3);
  REQUIRE(r.stt->last_options.threads == 8);
  r.svc->configure(o);
  r.pump();
  REQUIRE(r.created == 3);  // nothing changed
}

TEST_CASE("not loaded (type only never loads it): recognition reports it") {
  Rig r;
  auto res = r.hear(1.0);
  REQUIRE(res.error);
  REQUIRE(res.error->code == SttError::Code::ModelMissing);
}

TEST_CASE("recognised text is delivered with timings") {
  Rig r;
  r.svc->configure(r.options());
  r.pump();
  r.stt->script("Bonjour, je cherche l'auberge.");
  auto res = r.hear(2.0);
  REQUIRE_FALSE(res.error);
  REQUIRE(res.text == "Bonjour, je cherche l'auberge.");
  REQUIRE(res.duration_s == 2.0);
}

TEST_CASE("save mic input writes user/temp/mic/<timestamp>.wav only when on") {
  Rig r;
  r.svc->configure(r.options());
  r.pump();
  auto off = r.hear(1.0, false);
  REQUIRE(off.saved.empty());
  REQUIRE_FALSE(r.fs.exists(P("D:/r/user/temp/mic/20261120-101500-000.wav")));
  auto on = r.hear(1.0, true);
  REQUIRE(r.fs.exists(P("D:/r/user/temp/mic/20261120-101500-000.wav")));
  REQUIRE_FALSE(on.saved.empty());
}

TEST_CASE("a cancelled recognition delivers no line") {
  Rig r;
  r.svc->configure(r.options());
  r.pump();
  r.stt->script("this must not come out");
  AudioBuffer a;
  a.samples.assign(16000, 0.1f);
  std::optional<RecognitionResult> res;
  const auto t = r.svc->recognize(a, 1.0, false, [&](RecognitionResult x) { res = x; });
  r.svc->cancel(t);
  r.pump();
  REQUIRE(res);
  REQUIRE(res->text.empty());
  REQUIRE(res->error->code == SttError::Code::Cancelled);
}

TEST_CASE("hallucination filter") {
  REQUIRE(filter_hallucinations(" Thank you.", "en", 0.8).empty());
  REQUIRE(filter_hallucinations("Thank you.", "en", 3.0) == "Thank you.");  // long utterance: real
  REQUIRE(filter_hallucinations("[BLANK_AUDIO]", "en", 3.0).empty());
  REQUIRE(filter_hallucinations("(music)", "en", 3.0).empty());
  REQUIRE(filter_hallucinations(" *sighs* Fine, let's go.", "en", 3.0) == "Fine, let's go.");
  REQUIRE(filter_hallucinations("Merci.", "fr", 1.0).empty());
  REQUIRE(filter_hallucinations("Merci pour ton aide, Lae'zel.", "fr", 1.0) == "Merci pour ton aide, Lae'zel.");
  REQUIRE(filter_hallucinations("...", "en", 3.0).empty());
  REQUIRE(filter_hallucinations("Hello there.", "en", 0.5) == "Hello there.");
}
