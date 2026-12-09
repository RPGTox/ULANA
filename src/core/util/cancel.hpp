// Cancellation of a job (waits on the mic, LLM or TTS are cancellable). Copies of
// a token share one flag: the owner keeps one, the worker checks its copy between engine steps.
#pragma once

#include <atomic>
#include <memory>

namespace ulana {

class CancelToken {
 public:
  CancelToken() : flag_(std::make_shared<std::atomic<bool>>(false)) {}
  bool cancelled() const { return flag_->load(std::memory_order_acquire); }
  void cancel() const { flag_->store(true, std::memory_order_release); }
  // A token that is never cancelled.
  static const CancelToken& none() {
    static const CancelToken t;
    return t;
  }

 private:
  std::shared_ptr<std::atomic<bool>> flag_;
};

}  // namespace ulana
