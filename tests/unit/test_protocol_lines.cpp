// LineForGame.envelope / LineForGame.audio / LineForGame.start_time: subtitles split for the mod and where they
// show; game-played audio paced on the game's answers with a duration fallback; lip data (envelope, audio,
// preparation gate); look_at.
#include <catch2/catch_test_macros.hpp>

#include "app_protocol_rig.hpp"
#include "core/audio/fake_audio.hpp"
#include "core/audio/lip_envelope.hpp"
#include "core/audio/playback_queue.hpp"
#include "core/protocol/codec.hpp"
#include "fake_line_synth.hpp"

using namespace ulana;
using namespace protocol_test;
using namespace std::chrono_literals;
using nlohmann::json;

namespace {
struct QueueRig {
  FakeClock clock;
  Mixer mixer;
  FakeAudioOutput out;
  test::FakeLineSynth synth;
  std::vector<LineEvent> events;
  std::vector<std::uint64_t> clips, starts, done;
  PlaybackQueue queue;

  explicit QueueRig(ExternalPlayback e)
      : queue(clock, mixer, synth, {.default_voice = nullptr, .on_event = [this](const LineEvent& ev) { events.push_back(ev); }}) {
    REQUIRE(out.open("", mixer));
    queue.set_output_rate(out.sample_rate());
    e.clip_ready = [this](const VoiceLine& l, const std::shared_ptr<const AudioBuffer>&) { clips.push_back(l.id); };
    e.starting = [this](const VoiceLine& l, SteadyTime) { starts.push_back(l.id); };
    e.done = [this](std::uint64_t id) { done.push_back(id); };
    queue.set_external(std::move(e));
  }
  VoiceLine line(std::string text) {
    VoiceLine l;
    l.text = std::move(text);
    l.voice = {"Gale", "D:/v/Gale.wav", VoiceSource::User};
    l.pause_after_s = 0;
    l.kind = LineKind::Npc;
    return l;
  }
  void run(int ms) {
    for (int i = 0; i < ms; ++i) {
      clock.advance(1ms);
      out.pull(out.sample_rate() / 1000);
      queue.tick();
    }
  }
  int count(LineEvent::Kind k) const {
    int n = 0;
    for (const auto& e : events) n += e.kind == k ? 1 : 0;
    return n;
  }
};
}  // namespace

TEST_CASE("npc_line is split to the mod's max_chars with part / parts; audio and envelope once", "[protocol]") {
  engine::GameCommand c{"npc_line", json{{"line_id", 7}, {"speaker", "Gale"}, {"text", "First sentence here. Second sentence there."},
                                         {"duration_s", 4.0}, {"audio", "a.wav"}, {"envelope", {{"rate_hz", 30}, {"values", {0.5}}}}}
                                        .dump()};
  const auto parts = protocol::from_command(c, protocol::LineLimits{25});
  REQUIRE(parts.size() == 2);
  REQUIRE(parts[0].second["part"] == 1);
  REQUIRE(parts[1].second["parts"] == 2);
  REQUIRE(parts[0].second.contains("audio"));
  REQUIRE_FALSE(parts[1].second.contains("envelope"));
  const double total = parts[0].second["duration_s"].get<double>() + parts[1].second["duration_s"].get<double>();
  REQUIRE(total > 3.5);
}

TEST_CASE("game_subtitles: in welcome and settings_changed; game_only turns the overlay subtitles off", "[protocol]") {
  AppRig r;
  r.connect({{"subtitles", {{"max_chars", 80}}}});
  auto out = r.take();
  REQUIRE(AppRig::find(out, "welcome")->at("data")["game_subtitles"] == "game_only");
  r.app->game_settings().set("game_subtitles", std::string("both"));
  out = r.take();
  REQUIRE(AppRig::find(out, "settings_changed")->at("data")["game_subtitles"] == "both");
}

TEST_CASE("switch_debounce_s: in welcome and settings_changed", "[protocol]") {
  AppRig r;
  r.connect({});
  auto out = r.take();
  REQUIRE(AppRig::find(out, "welcome")->at("data")["switch_debounce_s"] == 1.0);
  r.app->game_settings().set("switch_debounce_s", 2.5);
  out = r.take();
  REQUIRE(AppRig::find(out, "settings_changed")->at("data")["switch_debounce_s"] == 2.5);
}

TEST_CASE("the game plays the clip: not in the mixer, finished by its answer", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = true});
  const auto id = r.queue.enqueue(r.line("Hello."));
  r.synth.complete(0.5);
  REQUIRE(r.clips == std::vector<std::uint64_t>{id});
  REQUIRE(r.starts == std::vector<std::uint64_t>{id});
  REQUIRE(r.queue.state(id) == LineState::Playing);
  REQUIRE(r.count(LineEvent::Kind::Started) == 1);
  r.run(100);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 0);
  r.queue.game_answer(id, PlaybackQueue::GameAnswer::Finished);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 1);
  REQUIRE(r.done == std::vector<std::uint64_t>{id});
}

TEST_CASE("the game never answers: the line ends after the start grace, its duration and the grace", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = true, .fallback_grace_s = 0.5, .start_grace_s = 0.2});
  const auto id = r.queue.enqueue(r.line("Hello."));
  r.synth.complete(0.3);
  r.run(900);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 0);
  r.run(200);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 1);
  REQUIRE_FALSE(r.queue.state(id));
}

TEST_CASE("lip preparation: the line starts at lip_ready or after prepare_ms, never dropped or reordered", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = false, .prepare = 300ms});
  const auto a = r.queue.enqueue(r.line("One."));
  const auto b = r.queue.enqueue(r.line("Two."));
  r.synth.complete(0.1);
  REQUIRE(r.queue.state(a) == LineState::Ready);  // waits for its lip data
  r.queue.game_answer(a, PlaybackQueue::GameAnswer::LipReady);
  REQUIRE(r.queue.state(a) == LineState::Playing);
  r.synth.complete(0.1);
  r.run(150);  // a done; b waits for lip_ready or 300 ms after its clip
  REQUIRE(r.queue.state(b) == LineState::Ready);
  r.run(200);
  REQUIRE(r.queue.state(b) == LineState::Playing);  // late lip data: it starts anyway
  REQUIRE(r.starts == std::vector<std::uint64_t>{a, b});
}

TEST_CASE("lip envelope: 30 values per second, 0..1, loudest = 1", "[protocol]") {
  AudioBuffer a;
  a.sample_rate = 24000;
  a.samples.assign(24000, 0.0f);
  for (int i = 12000; i < 24000; ++i) a.samples[std::size_t(i)] = (i % 2) ? 0.5f : -0.5f;
  const auto env = lip_envelope(a);
  REQUIRE(env.size() == 30);
  REQUIRE(env.front() == 0.0f);
  REQUIRE(env.back() == 1.0f);
  for (float v : env) REQUIRE((v >= 0.0f && v <= 1.0f));
}

TEST_CASE("look_at goes only to a mod that declared it", "[protocol]") {
  for (const bool declared : {true, false}) {
    AppRig r;
    r.connect(declared ? json{{"look_at", true}} : json::object());
    r.app->game_settings().set("llm_retries", std::int64_t{0});
    r.app->conversation()->refresh_settings();
    r.llm.say("Gale: Well met.");
    r.send("characters_update", {{"characters", {character("Tav", "female", true, "tav"), character("Gale", "male", false, "gale")}}});
    r.send("add_character", {{"characters", {character("Gale", "male", false, "gale")}}});
    r.settle();
    const auto la = AppRig::find(r.take(), "look_at");
    REQUIRE(la.has_value() == declared);
    if (declared) REQUIRE(la->at("data") == json{{"actor", "gale"}, {"target", "tav"}});
  }
}

TEST_CASE("Notifications display: game_only, overlay_only, both", "[protocol]") {
  AppRig r;
  auto sent = [](const std::vector<nlohmann::json>& out, const std::string& text) {
    int n = 0;
    for (const auto& m : out)
      if (m["type"] == "notification" && m["data"]["text"] == text) ++n;
    return n;
  };
  auto shown = [&](const std::string& text) {
    int n = 0;
    for (const auto& x : r.app->notifications().active()) n += x.text == text ? 1 : 0;
    for (const auto& x : r.app->window_notifications()) n += x.text == text ? 1 : 0;
    return n;
  };
  const auto* d = r.app->game_settings().catalog().find("game_notifications");
  REQUIRE(d != nullptr);
  REQUIRE(d->name == "Notifications display");
  REQUIRE(r.app->game_settings().catalog().find("game_subtitles")->name == "Subtitles display");

  // A mod without the capability: ULANA's alone.
  r.connect();
  r.take();
  r.app->notify(Severity::info, "test", "One.");
  REQUIRE(sent(r.take(), "One.") == 0);
  REQUIRE(shown("One.") == 1);
  r.game->disconnect();
  r.pump();

  // The capability, default game_only: the game alone.
  r.connect({{"notifications", true}});
  r.take();
  REQUIRE(r.app->game_settings().get_string("game_notifications") == "game_only");
  r.app->notify(Severity::warning, "test", "Two.");
  auto out = r.take();
  REQUIRE(sent(out, "Two.") == 1);
  REQUIRE(shown("Two.") == 0);
  for (const auto& m : out)
    if (m["type"] == "notification") REQUIRE(m["data"]["severity"] == "warning");

  REQUIRE(r.app->game_settings().set("game_notifications", std::string("both")));
  r.take();
  r.app->notify(Severity::info, "test", "Three.");
  REQUIRE(sent(r.take(), "Three.") == 1);
  REQUIRE(shown("Three.") == 1);

  REQUIRE(r.app->game_settings().set("game_notifications", std::string("overlay_only")));
  r.take();
  r.app->notify(Severity::info, "test", "Four.");
  REQUIRE(sent(r.take(), "Four.") == 0);
  REQUIRE(shown("Four.") == 1);
}

TEST_CASE("the game plays the clip: Heard on its line_started, and the duration fallback counts from there", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = true, .fallback_grace_s = 0.2, .start_grace_s = 5.0});
  const auto id = r.queue.enqueue(r.line("Hello."));
  r.synth.complete(0.3);
  REQUIRE(r.count(LineEvent::Kind::Started) == 1);
  REQUIRE(r.events.front().heard_later);
  REQUIRE(r.count(LineEvent::Kind::Heard) == 0);
  r.run(1000);  // the game prepares its lip sync for a second
  REQUIRE(r.count(LineEvent::Kind::Heard) == 0);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 0);  // the fallback waits for the game's start
  r.queue.game_answer(id, PlaybackQueue::GameAnswer::Started);
  REQUIRE(r.count(LineEvent::Kind::Heard) == 1);
  r.queue.game_answer(id, PlaybackQueue::GameAnswer::Started);
  REQUIRE(r.count(LineEvent::Kind::Heard) == 1);  // once
  r.run(400);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 0);
  r.run(200);  // 0.3 s + 0.2 s after line_started
  REQUIRE(r.count(LineEvent::Kind::Finished) == 1);
}

TEST_CASE("the game plays the clip without line_started: Heard after the start grace", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = true, .start_grace_s = 0.5});
  r.queue.enqueue(r.line("Hello."));
  r.synth.complete(2.0);
  r.run(400);
  REQUIRE(r.count(LineEvent::Kind::Heard) == 0);
  r.run(200);
  REQUIRE(r.count(LineEvent::Kind::Heard) == 1);
}

TEST_CASE("ULANA plays the clip: Heard right after Started", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = false});
  r.queue.enqueue(r.line("Hello."));
  r.synth.complete(0.2);
  REQUIRE(r.events.size() == 2);
  REQUIRE(r.events[0].kind == LineEvent::Kind::Started);
  REQUIRE_FALSE(r.events[0].heard_later);
  REQUIRE(r.events[1].kind == LineEvent::Kind::Heard);
  REQUIRE(r.done.empty());  // done only when it is over
}

// The player may pause the game for as long as they like in the middle of a line.
TEST_CASE("game paused, the game plays: the fallback timers stop, the next line waits for the game", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = true, .fallback_grace_s = 1.0, .start_grace_s = 1.0});
  const auto a = r.queue.enqueue(r.line("One."));
  const auto b = r.queue.enqueue(r.line("Two."));
  r.synth.complete(2.0);
  r.synth.complete(1.0);
  r.queue.game_answer(a, PlaybackQueue::GameAnswer::Started);
  r.run(1000);  // 1 s of the 2 s line heard
  r.queue.set_game_paused(true);
  REQUIRE(r.queue.game_paused());
  r.run(600000);  // ten minutes in the pause menu
  REQUIRE(r.queue.state(a) == LineState::Playing);  // not ended by its fallback
  REQUIRE(r.count(LineEvent::Kind::Finished) == 0);
  REQUIRE(r.starts == std::vector<std::uint64_t>{a});  // b's turn did not come
  r.queue.set_game_paused(false);
  r.run(1900);  // 1 s left + 1 s grace: not yet
  REQUIRE(r.queue.state(a) == LineState::Playing);
  r.queue.game_answer(a, PlaybackQueue::GameAnswer::Finished);  // the game's voice ends
  REQUIRE(r.starts == std::vector<std::uint64_t>{a, b});
}

TEST_CASE("game paused, the game plays, no answers: the line ends on the game's time only", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = true, .fallback_grace_s = 0.5, .start_grace_s = 0.5});
  const auto id = r.queue.enqueue(r.line("Hello."));
  r.synth.complete(1.0);
  r.run(200);
  r.queue.set_game_paused(true);  // before the start grace is over
  r.run(5000);
  REQUIRE(r.count(LineEvent::Kind::Heard) == 0);
  r.queue.set_game_paused(false);
  r.run(250);
  REQUIRE(r.count(LineEvent::Kind::Heard) == 0);
  r.run(100);  // 0.2 + 0.3 s = the start grace
  REQUIRE(r.count(LineEvent::Kind::Heard) == 1);
  r.run(700);
  r.queue.set_game_paused(true);
  r.run(5000);
  r.queue.set_game_paused(false);
  r.run(700);  // 0.7 + 0.7 s < 1.0 + 0.5 s
  REQUIRE(r.queue.state(id) == LineState::Playing);
  r.run(150);
  REQUIRE_FALSE(r.queue.state(id));
  REQUIRE(r.count(LineEvent::Kind::Finished) == 1);
}

TEST_CASE("game paused, ULANA plays: the line is held where it is and goes on, the next one waits", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = false});
  const auto a = r.queue.enqueue(r.line("One."));
  const auto b = r.queue.enqueue(r.line("Two."));
  r.synth.complete(1.0);
  r.synth.complete(1.0);
  r.run(500);
  r.queue.set_game_paused(true);
  r.run(60000);  // a minute paused
  REQUIRE(r.queue.state(a) == LineState::Playing);
  REQUIRE(r.queue.state(b) == LineState::Ready);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 0);
  r.queue.set_game_paused(false);
  r.run(400);  // about 0.5 s of it was left
  REQUIRE(r.queue.state(a) == LineState::Playing);
  r.run(200);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 1);
  REQUIRE(r.queue.state(b) == LineState::Playing);
}

TEST_CASE("game paused between two lines: the next starts after what was left of the pause between them", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = true});
  auto one = r.line("One.");
  one.pause_after_s = 0.5;
  const auto a = r.queue.enqueue(std::move(one));
  const auto b = r.queue.enqueue(r.line("Two."));
  r.synth.complete(1.0);
  r.synth.complete(1.0);
  r.queue.game_answer(a, PlaybackQueue::GameAnswer::Started);
  r.queue.game_answer(a, PlaybackQueue::GameAnswer::Finished);
  r.run(200);
  r.queue.set_game_paused(true);
  r.run(10000);
  REQUIRE(r.queue.state(b) == LineState::Ready);
  r.queue.set_game_paused(false);
  r.run(250);
  REQUIRE(r.queue.state(b) == LineState::Ready);
  r.run(100);
  REQUIRE(r.queue.state(b) == LineState::Playing);
}

TEST_CASE("game paused: a voice test that ULANA plays is not held", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = false});
  r.queue.set_game_paused(true);
  auto t = r.line("Testing.");
  t.kind = LineKind::Test;
  const auto id = r.queue.enqueue(std::move(t));
  r.synth.complete(0.3);
  REQUIRE(r.queue.state(id) == LineState::Playing);
  r.run(400);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 1);
}

TEST_CASE("a voice test is played by ULANA when the game plays the voices, paused or not", "[protocol]") {
  for (const bool paused : {false, true}) {
    QueueRig r(ExternalPlayback{.plays_audio = true, .prepare = 300ms});
    r.queue.set_game_paused(paused);
    auto t = r.line("This is how my new voice sounds.");
    t.kind = LineKind::Test;
    const auto id = r.queue.enqueue(std::move(t));
    r.synth.complete(0.3);
    REQUIRE(r.queue.state(id) == LineState::Playing);
    REQUIRE(r.count(LineEvent::Kind::Heard) == 1);
    r.run(10);
    REQUIRE(r.mixer.playing() == 1);  // audible here, not left to the game
    REQUIRE(r.clips.empty());
    REQUIRE(r.starts.empty());
    r.run(400);
    REQUIRE(r.count(LineEvent::Kind::Finished) == 1);
    REQUIRE(r.queue.idle());
  }
}

TEST_CASE("game paused: a stop still drops everything", "[protocol]") {
  QueueRig r(ExternalPlayback{.plays_audio = false});
  r.queue.enqueue(r.line("One."));
  r.queue.enqueue(r.line("Two."));
  r.synth.complete(1.0);
  r.synth.complete(1.0);
  r.run(100);
  r.queue.set_game_paused(true);
  r.run(100);
  r.queue.stop_all();
  r.run(100);
  REQUIRE(r.queue.idle());
  REQUIRE(r.count(LineEvent::Kind::Finished) == 2);
}

TEST_CASE("game_paused is a fact the link accepts and hands to the app (no result)", "[protocol]") {
  AppRig r;
  r.connect({{"game_paused", true}});
  r.take();
  r.send("game_paused", {{"paused", true}});
  r.pump();
  REQUIRE(r.take().empty());
  r.send("game_paused", {{"paused", "yes"}});
  r.pump();
  REQUIRE(AppRig::find(r.take(), "result"));  // invalid: refused by the schema
}

TEST_CASE("interrupt_speech reaches the engine and is answered", "[protocol]") {
  AppRig r;
  r.connect({{"interrupt_speech", true}});
  r.take();
  r.send("interrupt_speech", {{"reason", "Tav turned to Gale."}});
  r.pump();
  const auto res = AppRig::find(r.take(), "result");
  REQUIRE(res);
  REQUIRE(res->at("data")["code"] == "ignored:no_conversation");
}
