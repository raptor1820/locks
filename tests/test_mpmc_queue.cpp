#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "locks/mpmc_bounded_queue.hpp"

TEST(MPMCBoundedQueueTest, SingleThreadedFIFO) {
  locks::MPMCBoundedQueue<int, 8> queue;

  EXPECT_TRUE(queue.try_enqueue(1));
  EXPECT_TRUE(queue.try_enqueue(2));
  EXPECT_TRUE(queue.try_enqueue(3));

  int value = 0;
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 1);
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 2);
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 3);
  EXPECT_FALSE(queue.try_dequeue(value));
}

TEST(MPMCBoundedQueueTest, FullAndEmptyBehavior) {
  locks::MPMCBoundedQueue<int, 4> queue;

  EXPECT_TRUE(queue.try_enqueue(11));
  EXPECT_TRUE(queue.try_enqueue(22));
  EXPECT_TRUE(queue.try_enqueue(33));
  EXPECT_TRUE(queue.try_enqueue(44));
  EXPECT_FALSE(queue.try_enqueue(55));

  int value = 0;
  EXPECT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 11);
  EXPECT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 22);
  EXPECT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 33);
  EXPECT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 44);
  EXPECT_FALSE(queue.try_dequeue(value));
  EXPECT_TRUE(queue.empty());
}

TEST(MPMCBoundedQueueTest, MultiProducerMultiConsumerCorrectness) {
  constexpr std::size_t kProducers = 4;
  constexpr std::size_t kConsumers = 4;
  constexpr std::size_t kItemsPerProducer = 20000;
  constexpr std::size_t kTotalItems = kProducers * kItemsPerProducer;
  constexpr std::size_t kCapacity = 1024;

  locks::MPMCBoundedQueue<std::uint64_t, kCapacity> queue;

  std::atomic<bool> start{false};
  std::atomic<std::size_t> produced{0};
  std::atomic<std::size_t> consumed{0};

  std::vector<std::atomic<int>> seen(kTotalItems);
  for (std::size_t i = 0; i < kTotalItems; ++i) {
    seen[i].store(0, std::memory_order_relaxed);
  }

  std::vector<std::thread> producers;
  std::vector<std::thread> consumers;
  producers.reserve(kProducers);
  consumers.reserve(kConsumers);

  for (std::size_t p = 0; p < kProducers; ++p) {
    producers.emplace_back([&, p]() {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t i = 0; i < kItemsPerProducer; ++i) {
        const std::uint64_t value = static_cast<std::uint64_t>(p * kItemsPerProducer + i);
        while (!queue.try_enqueue(value)) {
          std::this_thread::yield();
        }
        produced.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }

  for (std::size_t c = 0; c < kConsumers; ++c) {
    consumers.emplace_back([&]() {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (;;) {
        std::uint64_t value = 0;
        if (queue.try_dequeue(value)) {
          if (value < kTotalItems) {
            seen[value].fetch_add(1, std::memory_order_relaxed);
          }
          const std::size_t done = consumed.fetch_add(1, std::memory_order_relaxed) + 1;
          if (done >= kTotalItems) {
            break;
          }
        } else {
          if (produced.load(std::memory_order_relaxed) >= kTotalItems &&
              consumed.load(std::memory_order_relaxed) >= kTotalItems) {
            break;
          }
          std::this_thread::yield();
        }
      }
    });
  }

  start.store(true, std::memory_order_release);

  for (std::thread& thread : producers) {
    thread.join();
  }
  for (std::thread& thread : consumers) {
    thread.join();
  }

  EXPECT_EQ(produced.load(std::memory_order_relaxed), kTotalItems);
  EXPECT_EQ(consumed.load(std::memory_order_relaxed), kTotalItems);
  for (std::size_t i = 0; i < kTotalItems; ++i) {
    EXPECT_EQ(seen[i].load(std::memory_order_relaxed), 1);
  }
}

