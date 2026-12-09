// Single-producer single-consumer lock-free ring: mic frames from the capture
// callback to the UI thread, commands from the UI thread to the audio callback. No allocation
// after construction, no lock: safe in real-time audio callbacks.
#pragma once

#include <atomic>
#include <cstddef>
#include <vector>

namespace ulana {

template <class T>
class SpscRing {
 public:
  explicit SpscRing(std::size_t capacity) : buf_(capacity + 1) {}

  std::size_t capacity() const { return buf_.size() - 1; }

  // Producer side. Returns false (nothing written) when full.
  bool push(const T& v) {
    const std::size_t w = write_.load(std::memory_order_relaxed);
    const std::size_t next = (w + 1) % buf_.size();
    if (next == read_.load(std::memory_order_acquire)) return false;
    buf_[w] = v;
    write_.store(next, std::memory_order_release);
    return true;
  }
  // Writes as many of `n` items as fit; returns how many were written.
  std::size_t push_n(const T* items, std::size_t n) {
    std::size_t done = 0;
    while (done < n && push(items[done])) ++done;
    return done;
  }

  // Consumer side.
  bool pop(T& out) {
    const std::size_t r = read_.load(std::memory_order_relaxed);
    if (r == write_.load(std::memory_order_acquire)) return false;
    out = buf_[r];
    read_.store((r + 1) % buf_.size(), std::memory_order_release);
    return true;
  }
  std::size_t pop_n(T* out, std::size_t n) {
    std::size_t done = 0;
    while (done < n && pop(out[done])) ++done;
    return done;
  }

  std::size_t size() const {
    const std::size_t w = write_.load(std::memory_order_acquire);
    const std::size_t r = read_.load(std::memory_order_acquire);
    return (w + buf_.size() - r) % buf_.size();
  }
  bool empty() const { return size() == 0; }

  // Consumer side: drops everything queued.
  void clear() {
    T dummy{};
    while (pop(dummy)) {
    }
  }

 private:
  std::vector<T> buf_;
  alignas(64) std::atomic<std::size_t> write_{0};
  alignas(64) std::atomic<std::size_t> read_{0};
};

}  // namespace ulana
