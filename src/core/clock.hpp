// IClock: steady time for timers, wall time and local calendar time for logs and file names.
// Local time conversion is behind the interface so the core needs no OS time API.
#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>

namespace ulana {

using SteadyTime = std::chrono::steady_clock::time_point;
using WallTime = std::chrono::system_clock::time_point;

struct LocalTime {
  int year = 1970, month = 1, day = 1, hour = 0, minute = 0, second = 0, millisecond = 0;
};

class IClock {
 public:
  virtual ~IClock() = default;
  virtual SteadyTime now() const = 0;
  virtual WallTime wall_now() const = 0;
  virtual LocalTime to_local(WallTime t) const = 0;
  LocalTime local_now() const { return to_local(wall_now()); }
};

// Real clock using only the C++ standard library (std::localtime under a mutex).
class SystemClock final : public IClock {
 public:
  SteadyTime now() const override { return std::chrono::steady_clock::now(); }
  WallTime wall_now() const override { return std::chrono::system_clock::now(); }
  LocalTime to_local(WallTime t) const override;

 private:
  mutable std::mutex mutex_;
};

// Test clock: time moves only when told. to_local() returns the set local time plus the time
// advanced since it was set.
class FakeClock final : public IClock {
 public:
  SteadyTime now() const override { return steady_; }
  WallTime wall_now() const override { return wall_; }
  LocalTime to_local(WallTime t) const override;

  void advance(std::chrono::milliseconds d) {
    steady_ += d;
    wall_ += d;
  }
  void set_local(LocalTime t) {
    local_base_ = t;
    wall_base_ = wall_;
  }

 private:
  SteadyTime steady_{std::chrono::hours(1000)};
  WallTime wall_{std::chrono::hours(500000)};
  WallTime wall_base_{std::chrono::hours(500000)};
  LocalTime local_base_{2026, 1, 1, 0, 0, 0, 0};
};

}  // namespace ulana
