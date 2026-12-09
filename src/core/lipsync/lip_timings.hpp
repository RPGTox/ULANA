// Phoneme timings of one audio clip: what a
// .ulana.ls file holds. Pure data, OS-free.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/tts/language.hpp"

namespace ulana::lipsync {

enum class EntryKind { Silence, Word, Phone };

struct LipEntry {
  EntryKind kind = EntryKind::Silence;
  int start_ms = 0;
  int end_ms = 0;
  std::string label;   // word text (Word), phone symbol (Phone), empty (Silence)
  std::string viseme;  // ulana15 class (Phone), "sil" (Silence), empty (Word)

  bool operator==(const LipEntry&) const = default;
};

inline constexpr std::string_view kVisemeSet = "ulana15";
inline constexpr std::string_view kFormatName = "ulana-ls";
inline constexpr int kFormatVersion = 1;

// The 15 mouth shape classes of ulana15.
inline constexpr std::array<std::string_view, 15> kVisemeClasses = {
    "sil", "PP", "FF", "TH", "DD", "kk", "CH", "SS", "nn", "RR", "aa", "E", "ih", "oh", "ou"};
bool is_viseme_class(std::string_view c);

struct LipTimings {
  int duration_ms = 0;  // > 0
  LanguageCode language;
  std::string phoneset;
  std::string visemes{kVisemeSet};
  std::vector<LipEntry> entries;  // tiled, in time order (validate())

  bool operator==(const LipTimings&) const = default;
};

struct LsHeader {
  std::optional<std::uint64_t> line_id;
  std::string audio;  // file name of the clip in the same folder; empty = none
  std::string text;   // the line's text (tabs / newlines written as spaces)
};

struct LsFile {
  LipTimings timings;
  LsHeader header;
};

// The rules of the format (protocol/lipsync/ulana-ls.md); empty string when valid, else the first problem.
std::string validate(const LipTimings& t);

}  // namespace ulana::lipsync
