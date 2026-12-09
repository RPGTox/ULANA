// Voice clip rules: a reference clip must be 1.5 s to 60 s long; above 30 s it is
// accepted with a warning (the engines use the first ~20 s).
#pragma once

#include <string>

namespace ulana {

struct ClipCheck {
  bool ok = true;
  bool warn = false;
  std::string reason;  // why refused / warned, for the notification
};

inline ClipCheck check_clip_duration(double seconds) {
  if (seconds < 1.5) return {false, false, "too short (" + std::to_string(static_cast<int>(seconds * 1000)) + " ms, at least 1.5 s needed)"};
  if (seconds > 60.0) return {false, false, "too long (more than 60 s)"};
  if (seconds > 30.0) return {true, true, "long clip: only the first seconds are used"};
  return {};
}

}  // namespace ulana
