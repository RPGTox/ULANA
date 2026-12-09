// Raw aligner segments (frames) -> tiled LipTimings: silences
// added before / between / after words, gaps under 10 ms closed, zero-length segments merged, everything
// clamped to the clip. OS-free, unit-tested; the aligner engine only fills RawAlignment.
#pragma once

#include <string>
#include <vector>

#include "core/expected.hpp"
#include "core/lipsync/lip_timings.hpp"
#include "core/lipsync/viseme_map.hpp"

namespace ulana::lipsync {

struct RawPhone {
  std::string phone;
  int start_frame = 0;
  int frames = 0;
};

struct RawWord {
  std::string text;  // as written in the line
  int start_frame = 0;
  int frames = 0;
  std::vector<RawPhone> phones;
};

struct RawAlignment {
  int frame_rate = 100;          // frames per second
  std::vector<RawWord> words;    // the line's words only (no silence / filler entries), in order
};

inline constexpr int kGapCloseMs = 10;

struct TimingsInfo {
  int duration_ms = 0;
  LanguageCode language;
  std::string phoneset;
};

// Phones of a word spread over its frames when no phone pass ran: vowels weigh 2, other phones 1.
std::vector<RawPhone> spread_phones(const std::vector<std::string>& phones, int start_frame, int frames);

Expected<LipTimings, std::string> build_timings(const RawAlignment& raw, const TimingsInfo& info, const VisemeMap& visemes);

}  // namespace ulana::lipsync
