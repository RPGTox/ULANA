// SphinxAligner: IPhonemeAligner on PocketSphinx 5.1.1. Force-aligns the
// spoken text with the finished clip in two passes (words, then phones), one decoder per language created on
// first use from <root>/aligner/<language>/ and reused. Words not in the dictionary get phones from the
// IWordPhonemizer (espeak-ng IPA -> the folder's ipa_map.tsv). Writes nothing; its log goes to ULANA's log.
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "core/fs/fs.hpp"
#include "core/lipsync/aligner_language.hpp"
#include "core/lipsync/phoneme_aligner.hpp"
#include "core/lipsync/word_phonemizer.hpp"

namespace ulana::engines {

class SphinxAligner final : public lipsync::IPhonemeAligner {
 public:
  // `aligner_root` is <root>/aligner. `phonemizer` may be null (unknown words then fail the line).
  SphinxAligner(IFileSystem& fs, std::filesystem::path aligner_root, std::shared_ptr<lipsync::IWordPhonemizer> phonemizer);
  ~SphinxAligner() override;

  bool has_language(const LanguageCode& lang) override;
  void warm_up(const LanguageCode& lang) override;
  Expected<lipsync::LipTimings, lipsync::AlignFailure> align(const lipsync::AlignRequest& r, const CancelToken& cancel,
                                                            lipsync::AlignStats* stats) override;

 private:
  struct Decoder;
  const lipsync::AlignerLanguage* language(const LanguageCode& lang);  // thread-safe, cached
  Decoder* decoder(const LanguageCode& lang, std::string* error);     // aligner thread only

  IFileSystem& fs_;
  std::filesystem::path root_;
  std::shared_ptr<lipsync::IWordPhonemizer> phonemizer_;
  std::mutex mu_;
  std::map<LanguageCode, std::optional<lipsync::AlignerLanguage>> languages_;
  std::map<LanguageCode, std::unique_ptr<Decoder>> decoders_;
};

}  // namespace ulana::engines
