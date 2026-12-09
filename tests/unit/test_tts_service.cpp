// TtsService with FakeTts.
#include <catch2/catch_test_macros.hpp>

#include <mutex>

#include "core/fs/fake_filesystem.hpp"
#include "core/platform/fakes.hpp"
#include "core/tts/fake_tts.hpp"
#include "core/tts/tts_service.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
struct Rig {
  FakeFileSystem fs;
  FakeThreadControl threads;
  std::mutex mu;
  std::vector<UiTask> posted;
  std::vector<std::string> notices;
  FakeTts* pocket = nullptr;  // owned by the service once created
  std::shared_ptr<std::set<std::string>> disk = std::make_shared<std::set<std::string>>();
  std::optional<TtsError> pocket_load_error;
  int created = 0;
  std::unique_ptr<TtsService> svc;

  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/r")}, true));
    fs.seed(P("D:/r/games/bg3/voices/Astarion.wav"), "clip-a");
    fs.seed(P("D:/r/games/bg3/voices/Karlach.wav"), "clip-k");
    svc = std::make_unique<TtsService>(TtsService::Deps{
        fs,
        [this](UiTask t) {
          std::lock_guard lock(mu);
          posted.push_back(std::move(t));
        },
        [this](std::string_view id) -> std::unique_ptr<ITts> {
          ++created;
          auto e = std::make_unique<FakeTts>(std::string(id));
          e->disk_cache = disk;
          e->failing_voices = {"Broken"};
          if (id == "pocket") {
            e->load_error = pocket_load_error;
            pocket = e.get();
          }
          return e;
        },
        &threads, P("D:/r/user"), [this](const std::string& t) { notices.push_back(t); }});
  }
  // Runs the worker to completion and the posted UI tasks, until both are empty.
  void pump() {
    for (int i = 0; i < 20; ++i) {
      svc->wait_idle();
      std::vector<UiTask> batch;
      {
        std::lock_guard lock(mu);
        batch.swap(posted);
      }
      if (batch.empty()) return;
      for (auto& t : batch) t.run();
    }
  }
  void load(const char* engine = "pocket") {
    TtsService::LoadRequest r;
    r.engine_id = engine;
    r.options.language = "en";
    r.options.threads = 2;
    r.model_id = "english-1";
    svc->load(r);
    pump();
  }
  VoiceRef voice(const char* name) { return {name, P("D:/r/games/bg3/voices/") / (std::string(name) + ".wav"), VoiceSource::User}; }
  SynthOutcome say(const char* text, VoiceRef v) {
    std::optional<SynthOutcome> out;
    svc->synthesize({1, text, std::move(v), 48000, {}}, [&](SynthOutcome o) { out = std::move(o); });
    pump();
    REQUIRE(out);
    return *out;
  }
};
}  // namespace

TEST_CASE("load warms up the engine on its worker at lower priority and reports ready") {
  Rig r;
  r.load();
  REQUIRE(r.svc->state().status == EngineStatus::Ready);
  REQUIRE(r.svc->state().engine_id == "pocket");
  REQUIRE(r.pocket->loads == 1);
  REQUIRE(r.pocket->last_options.threads == 2);
  REQUIRE(r.threads.lowered == 1);
}

TEST_CASE("a voice is prepared once, then reused (also from the disk cache after a reload)") {
  Rig r;
  r.load();
  auto first = r.say("Hello there.", r.voice("Astarion"));
  REQUIRE_FALSE(first.error);
  REQUIRE(first.stats.voice_prepared_now);
  REQUIRE(first.audio->sample_rate == 48000);  // converted to the output rate
  REQUIRE(first.audio->duration_s() > 0.3);
  auto second = r.say("And again.", r.voice("Astarion"));
  REQUIRE_FALSE(second.stats.voice_prepared_now);
  REQUIRE(r.pocket->encodes == 1);
  // A new session (engine reload): the clone comes from the disk cache, no new encoding.
  r.load();
  auto third = r.say("Once more.", r.voice("Astarion"));
  REQUIRE(third.stats.voice_from_disk_cache);
  REQUIRE(r.pocket->encodes == 0);  // the reloaded engine never encoded it
  // The cache folder is in the user folder.
  REQUIRE(r.fs.exists(P("D:/r/user/voice_cache/pocket")));
}

TEST_CASE("cache folder refused by the write policy: memory only and one notice") {
  Rig r;
  r.fs.set_write_policy(WritePolicy({P("D:/elsewhere")}, true));
  r.load();
  auto a = r.say("Hello.", r.voice("Astarion"));
  auto b = r.say("Hello.", r.voice("Karlach"));
  REQUIRE_FALSE(a.error);
  REQUIRE_FALSE(b.error);
  REQUIRE(r.notices.size() == 1);
  REQUIRE(r.notices[0].find("voice cache cannot be written") != std::string::npos);
  REQUIRE(r.pocket->disk_cache->empty());
}

TEST_CASE("an unreadable or broken clip is an error the queue can retry") {
  Rig r;
  r.load();
  auto missing = r.say("Hi.", r.voice("Nobody"));
  REQUIRE(missing.error);
  REQUIRE(missing.error->code == TtsError::Code::BadClip);
  r.fs.seed(P("D:/r/games/bg3/voices/Broken.wav"), "x");
  auto broken = r.say("Hi.", r.voice("Broken"));
  REQUIRE(broken.error->code == TtsError::Code::BadClip);
}

TEST_CASE("cancelled lines report Cancelled") {
  Rig r;
  r.load();
  r.pocket->synth_delay = std::chrono::milliseconds(200);
  std::optional<SynthOutcome> out;
  const auto t = r.svc->synthesize({1, "A long line.", r.voice("Astarion"), 48000, {}}, [&](SynthOutcome o) { out = o; });
  r.svc->cancel(t);
  r.pump();
  REQUIRE(out);
  REQUIRE(out->error->code == TtsError::Code::Cancelled);
}

TEST_CASE("pre-clone all reports progress and can be cancelled") {
  Rig r;
  r.load();
  std::vector<std::pair<int, int>> progress;
  std::optional<std::pair<int, int>> done;
  r.svc->prepare_all({r.voice("Astarion"), r.voice("Karlach"), r.voice("Nobody")},
                     [&](int d, int t) { progress.emplace_back(d, t); }, [&](int ok, int failed) { done = {ok, failed}; });
  r.pump();
  REQUIRE(progress.size() == 3);
  REQUIRE(progress.back() == std::make_pair(3, 3));
  REQUIRE(done == std::make_pair(2, 1));
}

TEST_CASE("the engine not loading: lines fail with a reason, no crash") {
  Rig r;
  r.pocket_load_error = TtsError{TtsError::Code::ModelMissing, "models/pocket_tts/french"};
  r.load();
  REQUIRE(r.svc->state().status == EngineStatus::Failed);
  auto out = r.say("Bonjour.", r.voice("Astarion"));
  REQUIRE(out.error->code == TtsError::Code::ModelMissing);
}

TEST_CASE("tts_threads: 0 = 2 with a game present, half the cores without") {
  REQUIRE(resolve_tts_threads(0, true, 20) == 2);
  REQUIRE(resolve_tts_threads(0, false, 20) == 10);
  REQUIRE(resolve_tts_threads(0, false, 2) == 2);
  REQUIRE(resolve_tts_threads(6, true, 20) == 6);
}
