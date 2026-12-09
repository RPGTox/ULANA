// Kokoro-82M inference in process: espeak-ng phonemes -> Kokoro token ids ->
// ONNX Runtime (style vector as an input, so any voice blend works) -> 24 kHz audio.
#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ulana::engines::kokoro {

constexpr int kSampleRate = 24000;
constexpr int kStyleDim = 256;
constexpr int kMaxTokens = 510;

// A Kokoro voice: 512 rows of 256-dim style vectors, row index = phoneme token count.
struct Voice {
  std::vector<float> data;  // 512 * 256
  size_t rows() const { return data.size() / kStyleDim; }
};

bool load_voice(const std::filesystem::path& file, Voice& out);

class Kokoro {
 public:
  Kokoro();
  ~Kokoro();

  // models_dir: <...>\kokoro (onnx\<variant>.onnx, tokenizer.json); espeak_parent: the folder that
  // CONTAINS espeak-ng-data. Returns false with error() set.
  bool load(const std::filesystem::path& models_dir, const std::string& variant,
            const std::filesystem::path& espeak_parent, int threads);

  // Text -> Kokoro phoneme string, misaki-style post-processing (English or other language).
  // lang: espeak voice name (en-us, en-gb, fr-fr, ...).
  std::string phonemize(const std::string& text, const std::string& lang);

  // Phonemes -> audio with a given voice; long inputs are split at punctuation (<= 510 tokens).
  bool synthesize(const std::string& phonemes, const Voice& voice, float speed, std::vector<float>& audio);

  const std::string& error() const { return error_; }

 private:
  std::vector<int64_t> tokenize(const std::string& phonemes) const;
  bool run_chunk(const std::vector<int64_t>& ids, const Voice& voice, float speed, std::vector<float>& audio);

  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::string error_;
};

}  // namespace ulana::engines::kokoro
