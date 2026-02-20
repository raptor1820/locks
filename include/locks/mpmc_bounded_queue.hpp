#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace locks {

template <typename T, std::size_t Capacity>
class MPMCBoundedQueue {
  static_assert(Capacity >= 2, "Capacity must be >= 2.");
  static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two.");

  static constexpr std::size_t kMask = Capacity - 1;

  struct alignas(64) Slot {
    std::atomic<std::size_t> sequence{0};
    typename std::aligned_storage<sizeof(T), alignof(T)>::type storage;
  };

  struct alignas(64) PaddedIndex {
    std::atomic<std::size_t> value{0};
  };

 public:
  MPMCBoundedQueue() noexcept {
    for (std::size_t i = 0; i < Capacity; ++i) {
      buffer_[i].sequence.store(i, std::memory_order_relaxed);
    }
  }

  ~MPMCBoundedQueue() noexcept {
    destroy_remaining();
  }

  MPMCBoundedQueue(const MPMCBoundedQueue&) = delete;
  MPMCBoundedQueue& operator=(const MPMCBoundedQueue&) = delete;
  MPMCBoundedQueue(MPMCBoundedQueue&&) = delete;
  MPMCBoundedQueue& operator=(MPMCBoundedQueue&&) = delete;

  template <typename U>
  bool try_enqueue(U&& value) {
    static_assert(std::is_constructible<T, U&&>::value, "Value is not constructible in queue.");

    Slot* slot = nullptr;
    std::size_t pos = enqueue_pos_.value.load(std::memory_order_relaxed);

    for (;;) {
      slot = &buffer_[pos & kMask];
      const std::size_t sequence = slot->sequence.load(std::memory_order_acquire);
      const auto diff = static_cast<std::intptr_t>(sequence) - static_cast<std::intptr_t>(pos);

      if (diff == 0) {
        if (enqueue_pos_.value.compare_exchange_weak(
                pos,
                pos + 1,
                std::memory_order_relaxed,
                std::memory_order_relaxed)) {
          break;
        }
      } else if (diff < 0) {
        return false;
      } else {
        pos = enqueue_pos_.value.load(std::memory_order_relaxed);
      }
    }

    new (&slot->storage) T(std::forward<U>(value));
    slot->sequence.store(pos + 1, std::memory_order_release);
    return true;
  }

  bool try_dequeue(T& out) {
    Slot* slot = nullptr;
    std::size_t pos = dequeue_pos_.value.load(std::memory_order_relaxed);

    for (;;) {
      slot = &buffer_[pos & kMask];
      const std::size_t sequence = slot->sequence.load(std::memory_order_acquire);
      const auto diff =
          static_cast<std::intptr_t>(sequence) - static_cast<std::intptr_t>(pos + 1);

      if (diff == 0) {
        if (dequeue_pos_.value.compare_exchange_weak(
                pos,
                pos + 1,
                std::memory_order_relaxed,
                std::memory_order_relaxed)) {
          break;
        }
      } else if (diff < 0) {
        return false;
      } else {
        pos = dequeue_pos_.value.load(std::memory_order_relaxed);
      }
    }

    T* element = reinterpret_cast<T*>(&slot->storage);
    out = std::move(*element);
    element->~T();
    slot->sequence.store(pos + Capacity, std::memory_order_release);
    return true;
  }

  [[nodiscard]] constexpr std::size_t capacity() const noexcept {
    return Capacity;
  }

  [[nodiscard]] bool empty() const noexcept {
    const std::size_t pos = dequeue_pos_.value.load(std::memory_order_relaxed);
    const Slot& slot = buffer_[pos & kMask];
    const std::size_t sequence = slot.sequence.load(std::memory_order_acquire);
    const auto diff = static_cast<std::intptr_t>(sequence) - static_cast<std::intptr_t>(pos + 1);
    return diff < 0;
  }

 private:
  void destroy_remaining() noexcept {
    std::size_t pos = dequeue_pos_.value.load(std::memory_order_relaxed);
    const std::size_t end = enqueue_pos_.value.load(std::memory_order_relaxed);
    while (pos < end) {
      Slot& slot = buffer_[pos & kMask];
      const std::size_t sequence = slot.sequence.load(std::memory_order_acquire);
      const auto diff = static_cast<std::intptr_t>(sequence) - static_cast<std::intptr_t>(pos + 1);
      if (diff == 0) {
        T* element = reinterpret_cast<T*>(&slot.storage);
        element->~T();
      }
      ++pos;
    }
  }

  alignas(64) std::array<Slot, Capacity> buffer_{};
  PaddedIndex enqueue_pos_{};
  PaddedIndex dequeue_pos_{};
};

}  // namespace locks

