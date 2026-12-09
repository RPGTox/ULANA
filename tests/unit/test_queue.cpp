// MPSC queue (thread -> UI thread).
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <thread>
#include <vector>

#include "core/queue.hpp"

using namespace ulana;

TEST_CASE("single producer keeps order and wakes the consumer") {
  MpscQueue<int> q;
  int wakes = 0;
  q.set_wake([&] { ++wakes; });
  q.push(1);
  q.push(2);
  q.push(3);
  REQUIRE(wakes == 3);
  std::vector<int> got;
  q.drain([&](int v) { got.push_back(v); });
  REQUIRE(got == std::vector<int>{1, 2, 3});
  q.drain([&](int) { FAIL("queue should be empty"); });
}

TEST_CASE("many producers: nothing lost, per-producer order kept") {
  MpscQueue<std::pair<int, int>> q;
  std::atomic<int> wakes{0};
  q.set_wake([&] { wakes.fetch_add(1); });
  constexpr int kThreads = 4, kEach = 2000;
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&, t] {
      for (int i = 0; i < kEach; ++i) q.push({t, i});
    });
  }
  for (auto& th : threads) th.join();
  std::vector<int> last(kThreads, -1);
  int count = 0;
  q.drain([&](std::pair<int, int> v) {
    REQUIRE(v.second == last[v.first] + 1);
    last[v.first] = v.second;
    ++count;
  });
  REQUIRE(count == kThreads * kEach);
  REQUIRE(wakes.load() == kThreads * kEach);
}
