#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "locks/mpmc_bounded_queue.hpp"

namespace {

constexpr std::size_t kQueueCapacity = 1u << 16;

template <typename T, std::size_t Capacity>
class MutexBoundedQueue {
 public:
  bool try_enqueue(const T& value) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (size_ == Capacity) {
      return false;
    }

    data_[tail_] = value;
    tail_ = (tail_ + 1) % Capacity;
    ++size_;
    return true;
  }

  bool try_dequeue(T& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (size_ == 0) {
      return false;
    }

    out = data_[head_];
    head_ = (head_ + 1) % Capacity;
    --size_;
    return true;
  }

 private:
  std::array<T, Capacity> data_{};
  std::size_t head_{0};
  std::size_t tail_{0};
  std::size_t size_{0};
  std::mutex mutex_{};
};

struct BenchmarkResult {
  double elapsed_seconds{0.0};
  double throughput_ops_per_sec{0.0};
  std::uint64_t total_ops{0};
  std::uint64_t checksum{0};
};

std::size_t parse_positive_int(const char* value, const char* name) {
  char* end = nullptr;
  const unsigned long long parsed = std::strtoull(value, &end, 10);
  if (end == value || *end != '\0' || parsed == 0) {
    throw std::invalid_argument(std::string("Invalid value for ") + name + ": " + value);
  }
  return static_cast<std::size_t>(parsed);
}

template <typename QueueType>
BenchmarkResult run_benchmark(
    std::size_t producer_count,
    std::size_t consumer_count,
    std::size_t items_per_producer) {
  QueueType queue;
  const std::uint64_t total_items =
      static_cast<std::uint64_t>(producer_count) * static_cast<std::uint64_t>(items_per_producer);

  std::atomic<bool> start{false};
  std::atomic<std::uint64_t> produced{0};
  std::atomic<std::uint64_t> consumed{0};
  std::atomic<std::uint64_t> checksum{0};

  std::vector<std::thread> producers;
  std::vector<std::thread> consumers;
  producers.reserve(producer_count);
  consumers.reserve(consumer_count);

  for (std::size_t p = 0; p < producer_count; ++p) {
    producers.emplace_back([&, p]() {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t i = 0; i < items_per_producer; ++i) {
        const std::uint64_t item =
            static_cast<std::uint64_t>(p) * static_cast<std::uint64_t>(items_per_producer) + i;
        while (!queue.try_enqueue(item)) {
          std::this_thread::yield();
        }
        produced.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }

  for (std::size_t c = 0; c < consumer_count; ++c) {
    consumers.emplace_back([&]() {
      std::uint64_t local_checksum = 0;
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (;;) {
        std::uint64_t item = 0;
        if (queue.try_dequeue(item)) {
          local_checksum += item;
          const std::uint64_t done = consumed.fetch_add(1, std::memory_order_relaxed) + 1;
          if (done >= total_items) {
            break;
          }
        } else {
          if (produced.load(std::memory_order_relaxed) >= total_items &&
              consumed.load(std::memory_order_relaxed) >= total_items) {
            break;
          }
          std::this_thread::yield();
        }
      }
      checksum.fetch_add(local_checksum, std::memory_order_relaxed);
    });
  }

  const auto begin = std::chrono::steady_clock::now();
  start.store(true, std::memory_order_release);

  for (std::thread& thread : producers) {
    thread.join();
  }
  for (std::thread& thread : consumers) {
    thread.join();
  }

  const auto end = std::chrono::steady_clock::now();
  const std::chrono::duration<double> elapsed = end - begin;

  const std::uint64_t produced_count = produced.load(std::memory_order_relaxed);
  const std::uint64_t consumed_count = consumed.load(std::memory_order_relaxed);
  if (produced_count != total_items || consumed_count != total_items) {
    throw std::runtime_error("Benchmark lost items.");
  }

  const std::uint64_t total_ops = total_items * 2;
  const double throughput = static_cast<double>(total_ops) / elapsed.count();
  return BenchmarkResult{elapsed.count(), throughput, total_ops, checksum.load()};
}

void print_result(const char* label, const BenchmarkResult& result) {
  std::cout << label << ":\n";
  std::cout << "  elapsed:   " << result.elapsed_seconds << " s\n";
  std::cout << "  ops:       " << result.total_ops << '\n';
  std::cout << "  throughput " << result.throughput_ops_per_sec << " ops/s\n";
  std::cout << "  checksum:  " << result.checksum << "\n\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::size_t producers = std::max<std::size_t>(1, std::thread::hardware_concurrency() / 2);
  std::size_t consumers = producers;
  std::size_t items_per_producer = 500000;

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--producers" && i + 1 < argc) {
      producers = parse_positive_int(argv[++i], "--producers");
    } else if (arg == "--consumers" && i + 1 < argc) {
      consumers = parse_positive_int(argv[++i], "--consumers");
    } else if (arg == "--items" && i + 1 < argc) {
      items_per_producer = parse_positive_int(argv[++i], "--items");
    } else if (arg == "--help") {
      std::cout << "Usage: queue_benchmark [--producers N] [--consumers N] [--items M]\n";
      return 0;
    } else {
      std::cerr << "Unknown argument: " << arg << '\n';
      return 1;
    }
  }

  std::cout << "Benchmark configuration\n";
  std::cout << "  producers: " << producers << '\n';
  std::cout << "  consumers: " << consumers << '\n';
  std::cout << "  items/producer: " << items_per_producer << '\n';
  std::cout << "  queue capacity: " << kQueueCapacity << "\n\n";

  using LockFreeQueue = locks::MPMCBoundedQueue<std::uint64_t, kQueueCapacity>;
  using MutexQueue = MutexBoundedQueue<std::uint64_t, kQueueCapacity>;

  const BenchmarkResult lockfree = run_benchmark<LockFreeQueue>(producers, consumers, items_per_producer);
  const BenchmarkResult mutex = run_benchmark<MutexQueue>(producers, consumers, items_per_producer);

  print_result("Lock-free MPMC", lockfree);
  print_result("Mutex baseline", mutex);

  const double speedup = lockfree.throughput_ops_per_sec / mutex.throughput_ops_per_sec;
  std::cout << "Speedup (lock-free / mutex): " << speedup << "x\n";
  return 0;
}
