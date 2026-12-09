// The "phonemes" lip data of the game output (GamePhonemes) with the fake aligner:
// line_phonemes with the file or a reason, "late" at the line's turn, cancel on drop / stop, the file removed with
// its line, "no model" told once (GameClip, AlignJob).
#include <catch2/catch_test_macros.hpp>

#include <mutex>
#include <thread>
#include <vector>

#include "core/app/game_phonemes.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/lipsync/ls_format.hpp"
#include "fake_aligner.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
const std::filesystem::path kDir = P("D:/ulana/user/temp/game_audio");

struct Rig {
  FakeFileSystem fs;
  std::shared_ptr<test::FakeAligner::State> state = std::make_shared<test::FakeAligner::State>();
  std::mutex mu;
  std::vector<UiTask> tasks;
  std::unique_ptr<lipsync::LipsyncService> svc;
  std::vector<nlohmann::json> sent;
  std::vector<LanguageCode> notices;
  std::vector<std::uint64_t> ready;  // lines released for their turn (lip data known)
  bool no_service = false;
  std::unique_ptr<GamePhonemes> gp;

  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/ulana")}, true));
    fs.set_strict_parents(false);
    svc = std::make_unique<lipsync::LipsyncService>(fs, nullptr, std::make_unique<test::FakeAligner>(state), [this](UiTask t) {
      std::lock_guard lock(mu);
      tasks.push_back(std::move(t));
    });
    gp = std::make_unique<GamePhonemes>(GamePhonemes::Deps{
        .fs = fs,
        .service = [this] { return no_service ? nullptr : svc.get(); },
        .line_id = [](std::uint64_t q) -> std::optional<std::uint64_t> {
          if (q >= 100) return std::nullopt;  // a line the game does not know by an id
          return q + 1000;
        },
        .send = [this](const nlohmann::json& d) { sent.push_back(d); },
        .no_model = [this](const LanguageCode& l) { notices.push_back(l); },
        .ready = [this](std::uint64_t q) { ready.push_back(q); }});
  }
  ~Rig() {
    state->release();
    gp.reset();
    svc->wait_idle();
  }
  void pump() {
    svc->wait_idle();
    std::vector<UiTask> t;
    {
      std::lock_guard lock(mu);
      t.swap(tasks);
    }
    for (auto& x : t) x.run();
  }
  void clip(std::uint64_t id, std::string text = "Hello there", LanguageCode lang = "en", bool wav = true) {
    VoiceLine l;
    l.id = id;
    l.text = std::move(text);
    l.language = std::move(lang);
    auto a = std::make_shared<AudioBuffer>();
    a->samples.assign(48000, 0.0f);
    a->sample_rate = 48000;
    gp->clip_ready(l, a, kDir, wav ? "line_" + std::to_string(id) + ".wav" : std::string());
  }
  void wait_running() {
    while (state->calls == 0) std::this_thread::yield();
  }
};
}  // namespace

TEST_CASE("a clip gets its .ulana.ls next to the wav and line_phonemes with its path", "[lipsync]") {
  Rig r;
  r.clip(1);
  r.pump();
  REQUIRE(r.sent.size() == 1);
  REQUIRE(r.sent[0]["line_id"] == 1001);
  const std::string file = r.sent[0]["file"];
  REQUIRE(file == (kDir / "line_1.ulana.ls").generic_string());
  REQUIRE_FALSE(r.sent[0].contains("reason"));
  auto f = lipsync::parse_ls(*r.fs.read_text(file));
  REQUIRE(f);
  REQUIRE(f->header.audio == "line_1.wav");
  REQUIRE(f->header.line_id == 1001u);
  REQUIRE(*r.gp->field(1) == nlohmann::json{{"file", file}});
  REQUIRE(r.ready == std::vector<std::uint64_t>{1});  // the line may start as soon as its file is written
  r.gp->turn(1);  // the file was there in time: nothing more
  REQUIRE(r.sent.size() == 1);
  r.gp->done(1);  // Removed with its line
  REQUIRE(r.fs.files().empty());
  REQUIRE_FALSE(r.gp->field(1));
}

TEST_CASE("no wav written: the header has no audio name", "[lipsync]") {
  Rig r;
  r.clip(2, "Hi", "en", false);
  r.pump();
  auto f = lipsync::parse_ls(*r.fs.read_text(kDir / "line_2.ulana.ls"));
  REQUIRE(f);
  REQUIRE(f->header.audio.empty());
}

TEST_CASE("no model for the language: reason no_model at once, told once per connection", "[lipsync]") {
  Rig r;
  r.clip(1, "Bonjour", "fr");
  r.clip(2, "Salut", "fr");
  REQUIRE(r.sent.size() == 2);
  REQUIRE(r.sent[0] == nlohmann::json{{"line_id", 1001}, {"reason", "no_model"}});
  REQUIRE(*r.gp->field(2) == nlohmann::json{{"reason", "no_model"}});
  REQUIRE(r.notices == std::vector<LanguageCode>{"fr"});
  REQUIRE(r.ready == std::vector<std::uint64_t>{1, 2});  // no model: no reason to wait
  r.gp->reset();  // a new connection may tell it again
  r.clip(3, "Encore", "fr");
  REQUIRE(r.notices.size() == 2);
  REQUIRE(r.state->calls == 0);  // the aligner was never asked
}

TEST_CASE("no aligner at all: no_model, nothing written", "[lipsync]") {
  Rig r;
  r.no_service = true;
  r.clip(1);
  REQUIRE(r.sent.size() == 1);
  REQUIRE(r.sent[0]["reason"] == "no_model");
  REQUIRE(r.fs.files().empty());
}

TEST_CASE("a failed alignment gives reason failed and no file", "[lipsync]") {
  Rig r;
  r.state->failures["broken line"] = lipsync::AlignFailure::Failed;
  r.clip(1, "broken line");
  r.pump();
  REQUIRE(r.sent.size() == 1);
  REQUIRE(r.sent[0]["reason"] == "failed");
  REQUIRE(r.fs.files().empty());
  REQUIRE(r.ready == std::vector<std::uint64_t>{1});
}

TEST_CASE("not ready at the line's turn: late once, the job cancelled, its late file never given", "[lipsync]") {
  Rig r;
  r.state->hold = true;  // a slow aligner
  r.clip(1);
  r.wait_running();
  r.gp->turn(1);  // The line starts on time anyway
  REQUIRE(r.sent.size() == 1);
  REQUIRE(r.sent[0] == nlohmann::json{{"line_id", 1001}, {"reason", "late"}});
  REQUIRE(*r.gp->field(1) == nlohmann::json{{"reason", "late"}});
  r.gp->turn(1);  // never twice
  r.state->release();
  r.pump();
  REQUIRE(r.sent.size() == 1);  // no line_phonemes with a file after "late"
  REQUIRE(r.fs.files().empty());
  REQUIRE(r.ready.empty());  // its turn already came
}

TEST_CASE("dropped lines (end, interruption, switch): jobs cancelled, nothing sent, no file left", "[lipsync]") {
  Rig r;
  r.state->hold = true;
  r.clip(1);
  r.clip(2);
  r.clip(3);
  r.wait_running();
  r.gp->done(1);  // running
  r.gp->done(2);  // queued
  r.state->release();
  r.pump();
  REQUIRE(r.sent.size() == 1);
  REQUIRE(r.sent[0]["line_id"] == 1003);
  REQUIRE(r.ready == std::vector<std::uint64_t>{3});  // dropped lines are never released
  r.state->hold = true;
  r.clip(4);
  r.clip(5);
  r.wait_running();
  r.gp->stop_all();  // the game output stops
  r.state->release();
  r.pump();
  REQUIRE(r.sent.size() == 1);
  REQUIRE(r.fs.files().empty());
}

TEST_CASE("a line the game knows by no id: no line_phonemes, but its field is kept for its message", "[lipsync]") {
  Rig r;
  r.clip(150);
  r.pump();
  REQUIRE(r.sent.empty());
  REQUIRE(r.gp->field(150)->contains("file"));
}

TEST_CASE("the lip data of a destroyed GamePhonemes is not given and its file is removed", "[lipsync]") {
  Rig r;
  r.state->hold = true;
  r.clip(1);
  r.wait_running();
  r.gp.reset();  // cancels the job
  r.state->release();
  r.pump();
  REQUIRE(r.sent.empty());
  REQUIRE(r.fs.files().empty());
}
