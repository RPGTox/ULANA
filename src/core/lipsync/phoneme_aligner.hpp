// IPhonemeAligner: force-aligns the text a voice engine spoke with its
// finished clip. Real: engines/sphinx_aligner (PocketSphinx); fake: tests/unit/fake_aligner.hpp.
// An instance is confined to one thread (the lipsync worker).
#pragma once

#include <memory>
#include <string>

#include "core/audio/audio_buffer.hpp"
#include "core/expected.hpp"
#include "core/lipsync/lip_timings.hpp"
#include "core/tts/language.hpp"
#include "core/util/cancel.hpp"

namespace ulana::lipsync {

struct AlignRequest {
  std::string text;                           // what the voice engine spoke
  LanguageCode language = "en";
  std::shared_ptr<const AudioBuffer> audio;   // the clip as given to the game (any rate, mono)
};

enum class AlignFailure { NoModel, Failed, Cancelled };

struct AlignStats {
  double convert_ms = 0;  // resampling for the aligner
  double align_ms = 0;    // both passes
  double pass1_ms = 0;    // word pass (search over the line's words with optional silences)
  double pass2_ms = 0;    // phone pass (state alignment)
  int added_words = 0;    // words added to the dictionary for this line
  std::string detail;     // why it failed (logged)
};

class IPhonemeAligner {
 public:
  virtual ~IPhonemeAligner() = default;
  // A model folder exists for the language and loads. Thread-safe (called from the UI thread while align runs).
  virtual bool has_language(const LanguageCode& lang) = 0;
  virtual Expected<LipTimings, AlignFailure> align(const AlignRequest& r, const CancelToken& cancel, AlignStats* stats) = 0;
  // Loads what the language needs (model, decoder) ahead of the first line; on the aligner's thread.
  virtual void warm_up(const LanguageCode& lang) { (void)lang; }
};

// Reason strings of the protocol.
inline const char* reason_of(AlignFailure f) {
  switch (f) {
    case AlignFailure::NoModel: return "no_model";
    case AlignFailure::Failed: return "failed";
    case AlignFailure::Cancelled: return "cancelled";
  }
  return "failed";
}

}  // namespace ulana::lipsync
