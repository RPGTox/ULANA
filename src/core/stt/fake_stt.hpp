// Fake speech recognition: scripted results in order, else "heard <n> samples".
#pragma once

#include <atomic>
#include <deque>
#include <mutex>
#include <optional>
#include <string>

#include "core/stt/stt.hpp"

namespace ulana {

class FakeStt final : public IStt {
 public:
  std::optional<SttError> load_error;
  std::atomic<int> loads{0}, transcriptions{0};
  SttOptions last_options;

  void script(std::string text) {
    std::lock_guard lock(mu_);
    results_.push_back(std::move(text));
  }

  Expected<void, SttError> load(const SttOptions& o) override {
    ++loads;
    last_options = o;
    if (load_error) return unexpected(*load_error);
    return {};
  }

  Expected<std::string, SttError> transcribe(const AudioBuffer& pcm, const CancelToken& cancel) override {
    if (cancel.cancelled()) return unexpected(SttError{SttError::Code::Cancelled, ""});
    ++transcriptions;
    std::lock_guard lock(mu_);
    if (!results_.empty()) {
      std::string t = std::move(results_.front());
      results_.pop_front();
      return t;
    }
    return "heard " + std::to_string(pcm.samples.size()) + " samples";
  }

  void set_language(std::string language, bool translate) override {
    last_options.language = std::move(language);
    last_options.translate = translate;
  }

 private:
  std::mutex mu_;
  std::deque<std::string> results_;
};

}  // namespace ulana
