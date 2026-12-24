// Lock-free single-producer / single-consumer ring buffer (SPEC 4.3).
// Capacity must be a power of two. push() is called by one thread only,
// pop() by one other thread only. No allocation after construction.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace og {

template <typename T, size_t Capacity>
class SpscQueue {
  static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0,
                "capacity must be a power of two");

 public:
  bool push(const T& item) {
    const size_t head = head_.load(std::memory_order_relaxed);
    const size_t tail = tail_.load(std::memory_order_acquire);
    if (head - tail >= Capacity) return false;  // full
    buffer_[head & (Capacity - 1)] = item;
    head_.store(head + 1, std::memory_order_release);
    return true;
  }

  bool pop(T& out) {
    const size_t tail = tail_.load(std::memory_order_relaxed);
    const size_t head = head_.load(std::memory_order_acquire);
    if (tail == head) return false;  // empty
    out = buffer_[tail & (Capacity - 1)];
    tail_.store(tail + 1, std::memory_order_release);
    return true;
  }

  // Look at the next item without removing it (consumer side only).
  const T* peek() const {
    const size_t tail = tail_.load(std::memory_order_relaxed);
    const size_t head = head_.load(std::memory_order_acquire);
    if (tail == head) return nullptr;
    return &buffer_[tail & (Capacity - 1)];
  }

  size_t sizeApprox() const {
    return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire);
  }
  bool empty() const { return sizeApprox() == 0; }
  static constexpr size_t capacity() { return Capacity; }

 private:
  alignas(64) std::atomic<size_t> head_{0};  // written by the producer
  alignas(64) std::atomic<size_t> tail_{0};  // written by the consumer
  alignas(64) std::array<T, Capacity> buffer_{};
};

}  // namespace og
