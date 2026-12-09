// LipsyncService with the fake aligner (AlignJob states).
#include <catch2/catch_test_macros.hpp>

#include <mutex>
#include <vector>

#include "core/fs/fake_filesystem.hpp"
#include "core/lipsync/lipsync_service.hpp"
#include "core/lipsync/ls_format.hpp"
#include "fake_aligner.hpp"
#include "test_support.hpp"

using namespace ulana;
using namespace ulana::lipsync;

namespace {
const std::filesystem::path kDir = P("D:/ulana/user/temp/game_audio");

struct Rig {
  FakeFileSystem fs;
  std::shared_ptr<test::FakeAligner::State> state = std::make_shared<test::FakeAligner::State>();
  std::mutex mu;
  std::vector<UiTask> tasks;
  std::unique_ptr<LipsyncService> svc;
  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/ulana")}, true));
    fs.set_strict_parents(false);
    svc = std::make_unique<LipsyncService>(fs, nullptr, std::make_unique<test::FakeAligner>(state), [this](UiTask t) {
      std::lock_guard lock(mu);
      tasks.push_back(std::move(t));
    });
  }
  // Runs the posted UI tasks (the UI thread).
  void pump() {
    svc->wait_idle();
    std::vector<UiTask> t;
    {
      std::lock_guard lock(mu);
      t.swap(tasks);
    }
    for (auto& x : t) x.run();
  }
  LipsyncService::Job job(std::uint64_t id, std::string text = "Hello", LanguageCode lang = "en") {
    auto audio = std::make_shared<AudioBuffer>();
    audio->samples.assign(24000, 0.0f);  // 1 s
    return {id, {std::move(text), std::move(lang), audio}, kDir / ("line_" + std::to_string(id) + ".ulana.ls"),
            "line_" + std::to_string(id) + ".wav", id + 100};
  }
};
}  // namespace

TEST_CASE("a job writes a complete .ulana.ls and reports its path on the UI thread", "[lipsync]") {
  Rig r;
  std::vector<LipsyncResult> got;
  r.svc->request(r.job(1), [&](LipsyncResult x) { got.push_back(std::move(x)); });
  r.pump();
  REQUIRE(got.size() == 1);
  REQUIRE(got[0].queue_id == 1);
  REQUIRE(got[0].file == kDir / "line_1.ulana.ls");
  REQUIRE(got[0].reason.empty());
  auto text = r.fs.read_text(kDir / "line_1.ulana.ls");
  REQUIRE(text);
  auto f = parse_ls(*text);
  REQUIRE(f);
  REQUIRE(f->header.audio == "line_1.wav");
  REQUIRE(f->header.line_id == 101u);
  REQUIRE(f->header.text == "Hello");
  REQUIRE(f->timings.duration_ms == 1000);
}

TEST_CASE("no model and failures give a reason and no file", "[lipsync]") {
  Rig r;
  r.state->failures["broken"] = AlignFailure::Failed;
  std::vector<LipsyncResult> got;
  r.svc->request(r.job(1, "Bonjour", "fr"), [&](LipsyncResult x) { got.push_back(std::move(x)); });
  r.svc->request(r.job(2, "broken"), [&](LipsyncResult x) { got.push_back(std::move(x)); });
  r.pump();
  REQUIRE(got.size() == 2);
  REQUIRE(got[0].reason == "no_model");
  REQUIRE_FALSE(got[0].file);
  REQUIRE(got[1].reason == "failed");
  REQUIRE(r.fs.files().empty());
  REQUIRE_FALSE(r.svc->has_language("fr"));
  REQUIRE(r.svc->has_language("en"));
}

TEST_CASE("a cancelled job never reports and leaves no file, queued or running", "[lipsync]") {
  Rig r;
  r.state->hold = true;  // the aligner is slow
  int reported = 0;
  r.svc->request(r.job(1), [&](LipsyncResult) { ++reported; });  // running (held)
  r.svc->request(r.job(2), [&](LipsyncResult) { ++reported; });  // queued
  r.svc->request(r.job(3), [&](LipsyncResult) { ++reported; });  // kept
  while (r.state->calls == 0) std::this_thread::yield();
  r.svc->cancel(1);
  r.svc->cancel(2);
  r.state->release();
  r.pump();
  REQUIRE(reported == 1);
  REQUIRE(r.fs.files() == std::vector<std::filesystem::path>{kDir / "line_3.ulana.ls"});
}

TEST_CASE("cancel_all drops every job", "[lipsync]") {
  Rig r;
  r.state->hold = true;
  int reported = 0;
  for (std::uint64_t i = 1; i <= 3; ++i) r.svc->request(r.job(i), [&](LipsyncResult) { ++reported; });
  while (r.state->calls == 0) std::this_thread::yield();
  r.svc->cancel_all();
  r.state->release();
  r.pump();
  REQUIRE(reported == 0);
  REQUIRE(r.fs.files().empty());
}
