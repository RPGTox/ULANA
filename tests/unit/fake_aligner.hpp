// Scripted IPhonemeAligner / IWordPhonemizer for the unit tests.
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>

#include "core/lipsync/phoneme_aligner.hpp"
#include "core/lipsync/word_phonemizer.hpp"

namespace ulana::test {

class FakeAligner final : public lipsync::IPhonemeAligner {
 public:
  struct State {
    std::mutex mu;
    std::condition_variable cv;
    std::set<LanguageCode> languages{"en"};
    std::map<std::string, lipsync::AlignFailure> failures;  // text -> failure
    bool hold = false;                                      // align() waits until released (a slow aligner)
    std::atomic<int> calls{0};
    std::atomic<int> cancelled_seen{0};
    void release() {
      {
        std::lock_guard lock(mu);
        hold = false;
      }
      cv.notify_all();
    }
  };
  explicit FakeAligner(std::shared_ptr<State> s) : s_(std::move(s)) {}

  bool has_language(const LanguageCode& lang) override {
    std::lock_guard lock(s_->mu);
    return s_->languages.count(lang) > 0;
  }

  // One word per line, covering the middle half of the clip, one phone.
  Expected<lipsync::LipTimings, lipsync::AlignFailure> align(const lipsync::AlignRequest& r, const CancelToken& cancel,
                                                            lipsync::AlignStats* stats) override {
    ++s_->calls;
    {
      std::unique_lock lock(s_->mu);
      s_->cv.wait(lock, [&] { return !s_->hold || cancel.cancelled(); });
      if (!s_->languages.count(r.language)) return unexpected(lipsync::AlignFailure::NoModel);
      if (auto f = s_->failures.find(r.text); f != s_->failures.end()) {
        if (stats) stats->detail = "scripted failure";
        return unexpected(f->second);
      }
    }
    if (cancel.cancelled()) {
      ++s_->cancelled_seen;
      return unexpected(lipsync::AlignFailure::Cancelled);
    }
    const int dur = r.audio ? std::max(4, static_cast<int>(r.audio->duration_s() * 1000.0)) : 1000;
    lipsync::LipTimings t;
    t.duration_ms = dur;
    t.language = r.language;
    t.phoneset = "arpabet";
    t.entries = {{lipsync::EntryKind::Silence, 0, dur / 4, "", "sil"},
                 {lipsync::EntryKind::Word, dur / 4, dur * 3 / 4, r.text.empty() ? "x" : r.text, ""},
                 {lipsync::EntryKind::Phone, dur / 4, dur * 3 / 4, "AH", "aa"},
                 {lipsync::EntryKind::Silence, dur * 3 / 4, dur, "", "sil"}};
    return t;
  }

 private:
  std::shared_ptr<State> s_;
};

class FakeWordPhonemizer final : public lipsync::IWordPhonemizer {
 public:
  std::map<std::string, std::string, std::less<>> table;
  std::string ipa(std::string_view word, std::string_view) override {
    const auto it = table.find(word);
    return it == table.end() ? std::string() : it->second;
  }
};

}  // namespace ulana::test
