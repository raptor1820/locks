#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

#include "locks/thread_pool.hpp"

TEST(ThreadPoolTest, SubmitReturnsFutureResult) {
  locks::ThreadPool<> pool(4);
  auto future = pool.submit([](int a, int b) { return a + b; }, 2, 3);
  EXPECT_EQ(future.get(), 5);
}

TEST(ThreadPoolTest, ExecutesAllSubmittedTasks) {
  locks::ThreadPool<> pool(4);
  std::atomic<int> counter{0};

  std::vector<std::future<void>> futures;
  futures.reserve(5000);

  for (int i = 0; i < 5000; ++i) {
    futures.emplace_back(pool.submit([&counter]() { counter.fetch_add(1, std::memory_order_relaxed); }));
  }
  for (auto& future : futures) {
    future.get();
  }

  EXPECT_EQ(counter.load(std::memory_order_relaxed), 5000);
}

TEST(ThreadPoolTest, ShutdownDrainsQueuedWork) {
  locks::ThreadPool<> pool(4);
  std::atomic<int> completed{0};

  std::vector<std::future<void>> futures;
  futures.reserve(2000);
  for (int i = 0; i < 2000; ++i) {
    futures.emplace_back(pool.submit([&completed]() { completed.fetch_add(1, std::memory_order_relaxed); }));
  }

  pool.shutdown();
  for (auto& future : futures) {
    future.get();
  }

  EXPECT_EQ(completed.load(std::memory_order_relaxed), 2000);
  EXPECT_THROW(pool.submit([]() {}), std::runtime_error);
}

TEST(ThreadPoolTest, ExceptionsPropagateThroughFuture) {
  locks::ThreadPool<> pool(2);
  auto future = pool.submit([]() -> int { throw std::runtime_error("boom"); });
  EXPECT_THROW(static_cast<void>(future.get()), std::runtime_error);
}

