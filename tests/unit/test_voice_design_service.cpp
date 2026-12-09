// VoiceDesignService with FakeVoiceDesigner (DesignJob.state, DesignedVoiceDescription).
#include <catch2/catch_test_macros.hpp>

#include <mutex>

#include "core/fs/fake_filesystem.hpp"
#include "core/platform/fakes.hpp"
#include "core/text.hpp"
#include "core/tts/blend_chooser.hpp"
#include "core/tts/fake_tts.hpp"
#include "core/tts/voice_design_service.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
struct Rig {
  FakeFileSystem fs;
  FakeClock clock;
  FakeThreadControl threads;
  std::mutex mu;
  std::vector<UiTask> posted;
  FakeVoiceDesigner* designer = nullptr;
  std::optional<TtsError> error;
  std::unique_ptr<VoiceDesignService> svc;
  const std::filesystem::path dir = P("D:/r/user/games/bg3/voices/designed");

  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/r")}, true));
    svc = std::make_unique<VoiceDesignService>(VoiceDesignService::Deps{
        fs, clock,
        [this](UiTask t) {
          std::lock_guard lock(mu);
          posted.push_back(std::move(t));
        },
        [this](std::string_view id) -> std::unique_ptr<IVoiceDesigner> {
          auto d = std::make_unique<FakeVoiceDesigner>(std::string(id));
          d->design_error = error;
          for (const char* p : {"af_bella", "af_sarah", "af_nicole", "am_adam", "am_onyx", "bf_emma"})
            d->preset_list.push_back(preset_from_id(p));
          designer = d.get();
          return d;
        },
        &threads, P("D:/r"), [](std::string_view) { return std::filesystem::path("D:/r/models/kokoro"); }, "0.2.0"});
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
  DesignJobRequest req(const char* name, DesignKind kind = DesignKind::Missing) {
    DesignJobRequest r;
    r.game_id = "bg3";
    r.designed_dir = dir;
    r.voice_name = name;
    r.facts = {.name = "Lae'zel", .race = "Githyanki", .gender = Gender::Female};
    r.kind = kind;
    return r;
  }
};
}  // namespace

TEST_CASE("a missing voice is designed once; json written before wav, with every field") {
  Rig r;
  std::vector<DesignOutcome> got;
  r.svc->request(r.req("FemaleGithHarsh"), [&](const DesignOutcome& o) { got.push_back(o); });
  REQUIRE(r.svc->designing("bg3", "femalegithharsh"));
  r.pump();
  REQUIRE(got.size() == 1);
  REQUIRE(got[0].ok);
  REQUIRE(got[0].voice.source == VoiceSource::Designed);
  REQUIRE_FALSE(r.svc->designing("bg3", "FemaleGithHarsh"));
  // Order of writes: the fake keeps an increasing write time per file.
  auto j = r.fs.stat(r.dir / "FemaleGithHarsh.json"), w = r.fs.stat(r.dir / "FemaleGithHarsh.wav");
  REQUIRE(j);
  REQUIRE(w);
  const bool json_first = j->write_time < w->write_time;
  REQUIRE(json_first);
  auto desc = designed_from_json(*r.fs.read_text(r.dir / "FemaleGithHarsh.json"));
  REQUIRE(desc);
  REQUIRE(desc->voice_name == "FemaleGithHarsh");
  REQUIRE(desc->designer == "kokoro");
  REQUIRE(desc->seed == design_seed("FemaleGithHarsh"));
  REQUIRE(desc->blend);
  REQUIRE(desc->blend->presets.size() >= 2);
  REQUIRE(desc->first_character.name == "Lae'zel");
  REQUIRE(desc->first_character.gender == Gender::Female);
  REQUIRE(desc->kind == "missing");
  REQUIRE(desc->created.size() == 20);  // 2026-11-20T10:15:00Z
  REQUIRE(desc->ulana_version == "0.2.0");
}

TEST_CASE("several requests for the same voice share one design") {
  Rig r;
  int a = 0, b = 0;
  r.svc->request(r.req("MaleOrcBrute"), [&](const DesignOutcome&) { ++a; });
  auto second = r.req("maleorcbrute");
  second.facts.name = "Another orc";
  r.svc->request(second, [&](const DesignOutcome&) { ++b; });
  REQUIRE(r.svc->pending() == 1);
  r.pump();
  REQUIRE(a == 1);
  REQUIRE(b == 1);
  REQUIRE(r.designer->designs == 1);
}

TEST_CASE("the real voice name is kept when the file name must change") {
  Rig r;
  r.svc->request(r.req("What? Is: This"), nullptr);
  r.pump();
  REQUIRE(r.fs.exists(r.dir / "What_ Is_ This.wav"));
  REQUIRE(designed_from_json(*r.fs.read_text(r.dir / "What_ Is_ This.json"))->voice_name == "What? Is: This");
}

TEST_CASE("a failing design reports the reason and writes nothing") {
  Rig r;
  r.error = TtsError{TtsError::Code::Internal, "onnx failed"};
  std::optional<DesignOutcome> got;
  r.svc->request(r.req("FemaleBroken"), [&](const DesignOutcome& o) { got = o; });
  r.pump();
  REQUIRE(got);
  REQUIRE_FALSE(got->ok);
  REQUIRE(got->error.find("onnx failed") != std::string::npos);
  REQUIRE_FALSE(r.fs.exists(r.dir / "FemaleBroken.json"));
}

TEST_CASE("regenerate: candidate .new files, then keep (old to .previous) or discard") {
  Rig r;
  r.svc->request(r.req("FemaleElf"), nullptr);
  r.pump();
  const std::string original = *r.fs.read_bytes(r.dir / "FemaleElf.wav");
  r.svc->request(r.req("FemaleElf", DesignKind::Regenerate), nullptr);
  r.pump();
  REQUIRE(r.svc->has_candidate(r.dir, "FemaleElf"));
  REQUIRE(r.fs.exists(r.dir / "FemaleElf.new.json"));
  REQUIRE(r.svc->discard(r.dir, "FemaleElf"));
  REQUIRE_FALSE(r.svc->has_candidate(r.dir, "FemaleElf"));
  REQUIRE(*r.fs.read_bytes(r.dir / "FemaleElf.wav") == original);

  r.svc->request(r.req("FemaleElf", DesignKind::Regenerate), nullptr);
  r.pump();
  REQUIRE(r.svc->keep(r.dir, "FemaleElf"));
  REQUIRE(r.fs.exists(r.dir / ".previous" / "FemaleElf.wav"));
  REQUIRE(*r.fs.read_bytes(r.dir / ".previous" / "FemaleElf.wav") == original);
  REQUIRE(r.fs.exists(r.dir / "FemaleElf.wav"));
  REQUIRE_FALSE(r.fs.exists(r.dir / "FemaleElf.new.wav"));
  REQUIRE(designed_from_json(*r.fs.read_text(r.dir / "FemaleElf.json"))->kind == "regenerate");
}

TEST_CASE("each regenerate is a new voice; a first design keeps the name's seed") {
  Rig r;
  r.svc->request(r.req("FemaleElf"), nullptr);
  r.pump();
  const auto first = designed_from_json(*r.fs.read_text(r.dir / "FemaleElf.json"));
  REQUIRE(first->seed == design_seed("FemaleElf"));
  const std::string original = *r.fs.read_bytes(r.dir / "FemaleElf.wav");
  std::vector<std::uint64_t> seeds;
  for (int i = 0; i < 3; ++i) {
    r.clock.advance(std::chrono::seconds(5));
    r.svc->request(r.req("FemaleElf", DesignKind::Regenerate), nullptr);
    r.pump();
    const auto cand = designed_from_json(*r.fs.read_text(r.dir / "FemaleElf.new.json"));
    REQUIRE(cand->seed != first->seed);
    REQUIRE(std::find(seeds.begin(), seeds.end(), cand->seed) == seeds.end());
    seeds.push_back(cand->seed);
    REQUIRE(*r.fs.read_bytes(r.dir / "FemaleElf.new.wav") != original);
    REQUIRE(r.svc->discard(r.dir, "FemaleElf"));
  }
}

TEST_CASE("blend editor: the given blend is used as is") {
  Rig r;
  auto q = r.req("MyBlend", DesignKind::BlendEditor);
  q.blend = BlendSpec{{{"af_bella", 0.7}, {"bf_emma", 0.3}}, "en", {}};
  r.svc->request(q, nullptr);
  r.pump();
  REQUIRE(r.designer->last_request.blend->presets.size() == 2);
  REQUIRE(designed_from_json(*r.fs.read_text(r.dir / "MyBlend.json"))->kind == "blend_editor");
}
