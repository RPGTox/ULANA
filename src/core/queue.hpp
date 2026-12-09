// Multi-producer, single-consumer queue: worker threads push, the UI thread drains
// (threads talk through message queues). Standard C++ only; the
// platform gives the wake function (e.g. SetEvent on Windows).
#pragma once

#include <deque>
#include <functional>
#include <mutex>
#include <utility>

namespace ulana {

template <class T>
class MpscQueue {
 public:
  void set_wake(std::function<void()> wake) {
    std::lock_guard lock(mutex_);
    wake_ = std::move(wake);
  }

  void push(T item) {
    std::function<void()> wake;
    {
      std::lock_guard lock(mutex_);
      items_.push_back(std::move(item));
      wake = wake_;
    }
    if (wake) wake();
  }

  // Calls fn for every queued item, in order, outside the lock.
  template <class Fn>
  void drain(Fn&& fn) {
    std::deque<T> batch;
    {
      std::lock_guard lock(mutex_);
      batch.swap(items_);
    }
    for (auto& item : batch) fn(std::move(item));
  }

  bool empty() const {
    std::lock_guard lock(mutex_);
    return items_.empty();
  }

 private:
  mutable std::mutex mutex_;
  std::deque<T> items_;
  std::function<void()> wake_;
};

}  // namespace ulana
