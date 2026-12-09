// The centered Mixer with FakeAudioOutput (no allocation in render).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <new>

#include "core/audio/fake_audio.hpp"
#include "core/audio/mixer.hpp"

using namespace ulana;
using Catch::Matchers::WithinAbs;

// Counting allocator: counts allocations made while g_count_allocs is set (render must make none).
namespace {
std::atomic<bool> g_count_allocs{false};
std::atomic<int> g_allocs{0};
}  // namespace
void* operator new(std::size_t n) {
  if (g_count_allocs.load(std::memory_order_relaxed)) g_allocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {
std::vector<float> constant(std::size_t n, float v) { return std::vector<float>(n, v); }
}  // namespace

TEST_CASE("a centered voice plays to the end and is reported started and finished") {
  Mixer m;
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  const auto line = constant(48000, 0.5f);  // 1 s at 48 kHz
  REQUIRE(m.play(7, line.data(), line.size(), {1, 1}));
  auto first = out.pull(480);
  REQUIRE_THAT(first[0], WithinAbs(0.5, 1e-6));
  REQUIRE_THAT(first[1], WithinAbs(0.5, 1e-6));
  auto ev = m.poll_events();
  REQUIRE(ev.size() == 1);
  REQUIRE(ev[0].kind == MixerEvent::Kind::Started);
  REQUIRE(m.playing() == 1);
  for (int i = 0; i < 100; ++i) out.pull(480);  // the remaining 0.99 s and a bit more
  ev = m.poll_events();
  REQUIRE(ev.size() == 1);
  REQUIRE(ev[0].kind == MixerEvent::Kind::Finished);
  REQUIRE_FALSE(ev[0].interrupted);
  REQUIRE(m.playing() == 0);
  REQUIRE(out.pull(16)[0] == 0.0f);
}

TEST_CASE("master x voice volume is applied (smoothed)") {
  Mixer m;
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  m.set_volume(0.5f);
  const auto line = constant(48000, 0.8f);
  m.play(1, line.data(), line.size(), {1, 1});
  out.pull(48000 / 2);  // settle
  auto buf = out.pull(4);
  REQUIRE_THAT(buf[0], WithinAbs(0.4, 1e-3));
}

TEST_CASE("stop fades out within 20 ms and is silent within 100 ms") {
  Mixer m;
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  const auto line = constant(48000 * 3, 0.5f);
  m.play(3, line.data(), line.size(), {1, 1});
  out.pull(4800);
  m.poll_events();
  REQUIRE(m.stop(3));
  auto fade = out.pull(960);  // 20 ms at 48 kHz
  REQUIRE(fade[0] > 0.45f);           // starts from the current level: no click
  REQUIRE(std::abs(fade[2 * 959]) < 0.01f);
  for (int i = 1; i < 960; ++i) REQUIRE(fade[2 * i] <= fade[2 * (i - 1)] + 1e-6f);  // monotonic fade
  auto ev = m.poll_events();
  REQUIRE(ev.size() == 1);
  REQUIRE(ev[0].interrupted);
  REQUIRE(out.pull(4800)[100] == 0.0f);  // silent long before 100 ms
}

TEST_CASE("stop_all ends every voice; finished voices report once") {
  Mixer m;
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  const auto a = constant(48000, 0.1f), b = constant(48000, 0.2f);
  m.play(1, a.data(), a.size(), {1, 1});
  m.play(2, b.data(), b.size(), {1, 1});
  out.pull(100);
  m.poll_events();
  m.stop_all();
  out.pull(2000);
  auto ev = m.poll_events();
  REQUIRE(ev.size() == 2);
  REQUIRE(m.playing() == 0);
}

TEST_CASE("an empty buffer is reported finished at once") {
  Mixer m;
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  m.play(9, nullptr, 0, {1, 1});
  out.pull(10);
  auto ev = m.poll_events();
  REQUIRE(ev.size() == 1);
  REQUIRE(ev[0].kind == MixerEvent::Kind::Finished);
}

TEST_CASE("render makes no allocation (audio thread rule)") {
  Mixer m;
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  const auto line = constant(48000, 0.5f);
  std::vector<float> buf(2 * 512);
  m.play(1, line.data(), line.size(), {1, 1});
  m.set_gains(1, {0.2f, 0.9f});
  g_allocs = 0;
  g_count_allocs = true;
  for (int i = 0; i < 50; ++i) m.render(buf.data(), 512, 48000);
  m.stop(1);
  for (int i = 0; i < 10; ++i) m.render(buf.data(), 512, 48000);
  g_count_allocs = false;
  REQUIRE(g_allocs.load() == 0);
}

TEST_CASE("a paused voice is held where it is, as long as needed, then goes on to its end (game paused)") {
  Mixer m;
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  const auto line = constant(48000, 0.5f);  // 1 s
  m.play(3, line.data(), line.size(), {1, 1});
  for (int i = 0; i < 50; ++i) out.pull(480);  // 0.5 s played
  m.pause(3);
  out.pull(4800);  // the 20 ms fade, then silence
  for (int i = 0; i < 1000; ++i) REQUIRE(out.pull(480)[0] == 0.0f);  // 10 s paused: silent, not finished
  m.poll_events();
  REQUIRE(m.playing() == 1);
  m.resume(3);
  out.pull(4800);  // fade in
  REQUIRE_THAT(out.pull(480)[0], WithinAbs(0.5, 1e-6));
  REQUIRE(m.poll_events().empty());
  for (int i = 0; i < 30; ++i) out.pull(480);  // ~0.37 s were left: still before its end
  REQUIRE(m.poll_events().empty());
  for (int i = 0; i < 10; ++i) out.pull(480);
  const auto ev = m.poll_events();
  REQUIRE(ev.size() == 1);
  REQUIRE(ev[0].kind == MixerEvent::Kind::Finished);
  REQUIRE_FALSE(ev[0].interrupted);
}

TEST_CASE("a paused voice still stops") {
  Mixer m;
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  const auto line = constant(48000, 0.5f);
  m.play(4, line.data(), line.size(), {1, 1});
  out.pull(480);
  m.pause(4);
  out.pull(4800);
  m.stop(4);
  out.pull(4800);
  const auto ev = m.poll_events();
  REQUIRE(ev.size() == 2);
  REQUIRE(ev[1].kind == MixerEvent::Kind::Finished);
  REQUIRE(ev[1].interrupted);
  REQUIRE(m.playing() == 0);
}
