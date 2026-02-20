#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "locks/mpmc_bounded_queue.hpp"

namespace locks {

template <std::size_t QueueCapacity = (1u << 16)>
class ThreadPool {
 public:
  explicit ThreadPool(std::size_t thread_count = std::thread::hardware_concurrency()) {
    if (thread_count == 0) {
      thread_count = 1;
    }

    workers_.reserve(thread_count);
    for (std::size_t i = 0; i < thread_count; ++i) {
      workers_.emplace_back([this]() { worker_loop(); });
    }
  }

  ~ThreadPool() {
    shutdown();
  }

  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;
  ThreadPool(ThreadPool&&) = delete;
  ThreadPool& operator=(ThreadPool&&) = delete;

  template <class F, class... Args>
  auto submit(F&& fn, Args&&... args)
      -> std::future<typename std::invoke_result<F, Args...>::type> {
    using ReturnType = typename std::invoke_result<F, Args...>::type;

    if (!accepting_.load(std::memory_order_acquire)) {
      throw std::runtime_error("ThreadPool is shutting down.");
    }

    auto task_ptr = std::make_shared<std::packaged_task<ReturnType()>>(
        std::bind(std::forward<F>(fn), std::forward<Args>(args)...));
    std::future<ReturnType> result = task_ptr->get_future();

    pending_tasks_.fetch_add(1, std::memory_order_acq_rel);
    if (!accepting_.load(std::memory_order_acquire)) {
      pending_tasks_.fetch_sub(1, std::memory_order_acq_rel);
      throw std::runtime_error("ThreadPool is shutting down.");
    }

    std::function<void()> wrapped = [task_ptr]() { (*task_ptr)(); };
    for (;;) {
      if (tasks_.try_enqueue(wrapped)) {
        return result;
      }
      if (!accepting_.load(std::memory_order_acquire)) {
        pending_tasks_.fetch_sub(1, std::memory_order_acq_rel);
        throw std::runtime_error("ThreadPool is shutting down.");
      }
      std::this_thread::yield();
    }
  }

  void shutdown() noexcept {
    accepting_.store(false, std::memory_order_release);
    stop_requested_.store(true, std::memory_order_release);

    for (std::thread& worker : workers_) {
      if (worker.joinable()) {
        worker.join();
      }
    }
    workers_.clear();
  }

  [[nodiscard]] std::size_t thread_count() const noexcept {
    return workers_.size();
  }

 private:
  void worker_loop() noexcept {
    for (;;) {
      std::function<void()> task;
      if (tasks_.try_dequeue(task)) {
        try {
          task();
        } catch (...) {
          // Tasks submitted via packaged_task report exceptions through futures.
        }
        pending_tasks_.fetch_sub(1, std::memory_order_acq_rel);
        continue;
      }

      if (stop_requested_.load(std::memory_order_acquire) &&
          pending_tasks_.load(std::memory_order_acquire) == 0) {
        break;
      }

      std::this_thread::yield();
    }
  }

  MPMCBoundedQueue<std::function<void()>, QueueCapacity> tasks_{};
  alignas(64) std::atomic<bool> accepting_{true};
  alignas(64) std::atomic<bool> stop_requested_{false};
  alignas(64) std::atomic<std::size_t> pending_tasks_{0};
  std::vector<std::thread> workers_{};
};

}  // namespace locks
