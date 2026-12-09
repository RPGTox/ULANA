#include "core/clock.hpp"

#include <ctime>

namespace ulana {

LocalTime SystemClock::to_local(WallTime t) const {
  const std::time_t secs = std::chrono::system_clock::to_time_t(t);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t.time_since_epoch()).count() % 1000;
  std::tm tm{};
  {
    std::lock_guard lock(mutex_);
    const std::tm* p = std::localtime(&secs);
    if (p) tm = *p;
  }
  return {tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms)};
}

namespace {
// Days from civil date (Howard Hinnant's algorithm), to add offsets to a fake local time.
long long days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const long long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<long long>(doe) - 719468;
}
void civil_from_days(long long z, int& y, int& m, int& d) {
  z += 719468;
  const long long era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const long long yy = static_cast<long long>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  y = static_cast<int>(yy + (m <= 2));
}
}  // namespace

LocalTime FakeClock::to_local(WallTime t) const {
  const long long delta_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t - wall_base_).count();
  const auto& b = local_base_;
  long long total_ms = days_from_civil(b.year, static_cast<unsigned>(b.month), static_cast<unsigned>(b.day)) * 86400000LL +
                       b.hour * 3600000LL + b.minute * 60000LL + b.second * 1000LL + b.millisecond + delta_ms;
  long long days = total_ms / 86400000LL;
  long long rem = total_ms % 86400000LL;
  if (rem < 0) {
    rem += 86400000LL;
    --days;
  }
  LocalTime out;
  civil_from_days(days, out.year, out.month, out.day);
  out.hour = static_cast<int>(rem / 3600000LL);
  out.minute = static_cast<int>(rem / 60000LL % 60);
  out.second = static_cast<int>(rem / 1000LL % 60);
  out.millisecond = static_cast<int>(rem % 1000);
  return out;
}

}  // namespace ulana
