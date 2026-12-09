// One background thread running jobs in order: speech recognition and voice
// design workers. Jobs are closures; results go back to the UI thread through PostToUi. The
// thread lowers its own priority and is joined on destruction.
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include "core/platform/services.hpp"

namespace ulana {

class Worker {
 public:
  explicit Worker(IThreadControl* threads) {
    thread_ = std::thread([this, threads] {
      if (threads) threads->lower_current_thread_priority();
      for (;;) {
        std::function<void()> job;
        {
          std::unique_lock lock(mu_);
          cv_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
          if (stop_ && jobs_.empty()) return;
          job = std::move(jobs_.front());
          jobs_.pop_front();
          busy_ = true;
        }
        job();
        {
          std::lock_guard lock(mu_);
          busy_ = false;
        }
        idle_cv_.notify_all();
      }
    });
  }
  ~Worker() {
    {
      std::lock_guard lock(mu_);
      stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
  }
  Worker(const Worker&) = delete;
  Worker& operator=(const Worker&) = delete;

  void post(std::function<void()> job) {
    {
      std::lock_guard lock(mu_);
      jobs_.push_back(std::move(job));
    }
    cv_.notify_one();
  }
  // Blocks until no job is queued or running (tests, shutdown).
  void wait_idle() {
    std::unique_lock lock(mu_);
    idle_cv_.wait(lock, [this] { return jobs_.empty() && !busy_; });
  }

 private:
  std::mutex mu_;
  std::condition_variable cv_, idle_cv_;
  std::deque<std::function<void()>> jobs_;
  bool busy_ = false;
  bool stop_ = false;
  std::thread thread_;
};

}  // namespace ulana
